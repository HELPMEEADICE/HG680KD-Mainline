"""Run the HG680KD volatile UEFI Shell trial over one COM4 handle."""

import argparse
from binascii import crc32
from concurrent.futures import ThreadPoolExecutor
import csv
from hashlib import sha256
from ipaddress import IPv4Address
from pathlib import Path
import re
import socket
from time import monotonic, sleep

import serial

from pack_edk2_mv320 import FD_BASE, FD_SIZE, LOAD_ADDRESS, pack
from serial_boot import Console, PROMPT
from tftp_send import serve

SHELL = b"Shell>"
LINUX = re.compile(rb"(?:\r|\n)[^\r\n]*root@hg680kd:[^\r\n]*# ")
ANSI = re.compile(rb"\x1b\[[0-?]*[ -/]*[@-~]")
FAILURE = re.compile(rb"SEC exception|Synchronous Exception|SError|ASSERT \[|Missing Architectural Protocol", re.I)
BL31_ADDRESS = 0x08020000
EL2_BL31_SHA256 = "5dd85cb1c7420d145d029546de9ba1fbca5fa40060eb2e8de7633feb58fe940e"
RAM_END = 0x05000000
MMIO = ((0xF1000000, 0xF1010000), (0xF1040000, 0xF10C0000),
        (0xF8A2C000, 0xF8A2D000), (0xF8B00000, 0xF8B01000))


def parse_memmap(output):
    clean = ANSI.sub(b"", output).decode("ascii", errors="replace").replace("\r", "")
    records = re.findall(r'MemoryMap,(?:"[\w ()]+",)(?:"[0-9A-Fa-f]+",){3}"[0-9A-Fa-f]+"',
                         clean.replace("\n", ""))
    rows = []
    for kind, low, high, pages, _ in (row[1:] for row in csv.reader(records)):
        start, end, count = int(low, 16), int(high, 16) + 1, int(pages, 16)
        if not count or start % 4096 or end - start != count * 4096:
            raise ValueError(f"invalid page span in {kind}: {start:#x}..{end:#x}")
        rows.append((start, end, kind))

    if not rows or not any(kind == "Available" for _, _, kind in rows):
        raise ValueError("memmap returned no conventional memory")
    rows.sort()
    return records, rows


def verify_memmap(output, destination):
    records, rows = parse_memmap(output)
    last = 0
    ram_end = FD_BASE
    for start, end, kind in rows:
        if start < last:
            raise ValueError(f"overlapping memmap descriptors at {start:#x}")
        if kind == "MemoryMappedIO":
            if not any(low <= start < end <= high for low, high in MMIO):
                raise ValueError(f"unapproved MMIO: {start:#x}..{end:#x}")
        else:
            if start != ram_end or end > RAM_END:
                raise ValueError(f"unexpected RAM span: {start:#x}..{end:#x}")
            ram_end = end
        last = end

    if ram_end != RAM_END:
        raise ValueError(f"incomplete RAM map ending at {ram_end:#x}")
    if not any(start == FD_BASE and end == FD_BASE + FD_SIZE and kind == "Reserved"
               for start, end, kind in rows):
        raise ValueError("firmware volume is missing its reserved descriptor")
    destination.write_text("\n".join(records) + "\n", encoding="ascii")
    return len(rows)


def send_shell_line(console, command):
    # TerminalDxe polls every 20 ms, and the PL011 accepts 16 bytes per FIFO.
    data = command.encode("ascii") + b"\r"
    for offset in range(0, len(data), 8):
        if offset:
            sleep(0.030)
        console.port.write(data[offset:offset + 8])


def shell_command(console, command, prompt=SHELL, timeout=15):
    send_shell_line(console, command)
    result = console.expect(prompt, timeout=timeout)
    if FAILURE.search(result):
        raise RuntimeError(f"firmware exception or assertion during {command}")
    return result


def boot_to(console, listener, transfers, peer, bind, level, ready):
    for command in (f"setenv ipaddr {peer}", f"setenv serverip {bind}",
                    "setenv tftpdstp 1069", "setenv autostart no"):
        console.command(command)
    if b"4096 blocks read: OK" not in console.command("mmc read 0 8020000 10000 1000"):
        raise RuntimeError("stock BL31 read failed")
    if b"==> fa236592" not in console.command("crc32 8020000 40000"):
        raise RuntimeError("stock BL31 RAM prefix differs from fa236592")

    with ThreadPoolExecutor(max_workers=1) as pool:
        for path, data, address in transfers:
            sender = pool.submit(serve, listener, path.name, data, str(peer))
            reply = console.command(f"tftpboot {address:x} {path.name}", timeout=25)
            sender.result(timeout=4)
            if f"Bytes transferred = {len(data)} ".encode() not in reply:
                raise RuntimeError(f"incomplete TFTP transfer for {path.name}")
            console.verify(data, address)

    console.port.write(f"bootm {LOAD_ADDRESS:x}\r".encode())
    boot = console.expect(ready, timeout=45)
    if FAILURE.search(boot) or f"HG680KD EDK II SEC: EL{level} ".encode() not in boot:
        raise RuntimeError("firmware reported a fault or an unexpected EL")
    return boot


def boot_shell(console, listener, transfers, peer, bind, level):
    return boot_to(console, listener, transfers, peer, bind, level, SHELL)


def check_dxe(console, fd):
    for command in ("dh", "drivers", "devices"):
        result = ANSI.sub(b"", shell_command(console, command))
        if not re.search(rb"(?mi)^\s*[0-9a-f]{2,}", result) or b"not recognized" in result.lower():
            raise RuntimeError(f"{command} did not enumerate handles")

    send_shell_line(console, "dxecheck")
    before = console.expect(b"Stall start 1000000 us", timeout=12)
    start = monotonic()
    after = console.expect(b"Stall end measured=", timeout=4)
    elapsed = monotonic() - start
    result = before + after + console.expect(SHELL, timeout=12)
    if FAILURE.search(result) or b"DXECHECK Success" not in result or not 0.90 <= elapsed <= 1.15:
        raise RuntimeError(f"DXE checks failed or serial Stall interval was {elapsed:.3f} s")
    if f"ram fd crc32={crc32(fd):08x}".encode() not in result.lower():
        raise RuntimeError("Shell FD CRC32 differs from the TFTP payload")
    console.record(f"\n[host] COM4 Stall marker interval {elapsed:.3f} s.\n".encode())


def return_to_uboot(console, command):
    send_shell_line(console, command)
    output = b""
    watchdog_timing_ok = True
    if command.startswith("dxecheck watchdog"):
        masked = command.endswith("irq-off")
        mode = b"masked" if masked else b"enabled"
        output = console.expect(b"DXECHECK watchdog arm 2 s IRQ=" + mode)
        start = monotonic()
        output += console.expect(b"Bootrom start", timeout=8)
        elapsed = monotonic() - start
        callback = b"UEFI watchdog callback elapsed=" in output
        psci = b"HG680KD watchdog expired: requesting PSCI reset" in output
        expected = 3 if masked else 2
        watchdog_timing_ok = (abs(elapsed - expected) <= 0.45 and
                              callback == (not masked) and psci == (not masked))
        console.record(f"\n[host] {command} reached BootROM in {elapsed:.3f} s.\n".encode())

    output += console.expect(PROMPT, timeout=45)
    # The autoboot interrupt sends several Ctrl-C bytes. Drain their extra
    # prompts before issuing another U-Boot command on the same serial handle.
    console.capture(0.30)
    if b"Bootrom start" not in output or FAILURE.search(output):
        raise RuntimeError("expected a clean reset through BootROM to U-Boot")
    if not watchdog_timing_ok:
        raise RuntimeError(f"unexpected watchdog path or reset time {elapsed:.3f} s")
    if command == "exit" and b"HG680KD Shell returned to BDS: Success. Resetting." not in output:
        raise RuntimeError("Shell exit did not report a successful return to BDS")
    if command.startswith("dxecheck ") and not command.startswith("dxecheck watchdog"):
        action = command.split()[1].encode("ascii")
        if b"DXECHECK gRT->ResetSystem " + action not in output:
            raise RuntimeError("reset did not originate in the gRT test")
    console.record(f"\n[host] {command} returned to U-Boot.\n".encode())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("log", type=Path)
    parser.add_argument("--bind", type=IPv4Address, default="192.168.6.172")
    parser.add_argument("--peer", type=IPv4Address, default="192.168.6.249")
    parser.add_argument("--overlay", type=Path, help="verified EL2 BL31 RAM image")
    parser.add_argument("--reboot-linux", action="store_true")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--exit-shell", action="store_true", help="verify the platform reset on Shell exit")
    mode.add_argument("--dxe-base", action="store_true", help="run the complete DXE acceptance suite")
    args = parser.parse_args()

    image = args.image.read_bytes()
    if pack(image[64:]) != image:
        raise ValueError("expected the HG680KD fixed-address uImage")
    transfers = [(args.image, image, LOAD_ADDRESS)]
    if args.overlay:
        overlay = args.overlay.read_bytes()
        if len(overlay) != 0x40000 or sha256(overlay).hexdigest() != EL2_BL31_SHA256:
            raise ValueError("EL2 overlay does not match the accepted BL31 SHA256")
        transfers.append((args.overlay, overlay, BL31_ADDRESS))
    if any(not re.fullmatch(r"[A-Za-z0-9._-]+", path.name) for path, _, _ in transfers):
        raise ValueError("TFTP filenames must use ASCII letters, digits, dots, underscores or hyphens")

    port = serial.Serial(baudrate=115200, bytesize=serial.EIGHTBITS,
                         parity=serial.PARITY_NONE, stopbits=serial.STOPBITS_ONE,
                         timeout=0.08, write_timeout=3)
    port.port = "COM4"
    port.dtr = port.rts = False
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as listener, port, args.log.open("xb") as log:
        listener.bind((str(args.bind), 1069))
        listener.settimeout(18)
        console = Console(port, log)
        for path, data, _ in transfers:
            console.record(f"[host] {path.name} SHA256 {sha256(data).hexdigest()}\n".encode())

        port.write(b"\r")
        if args.reboot_linux:
            console.expect(LINUX, timeout=5)
            port.write(b"unset HISTFILE; uname -r; findmnt -n -o SOURCE,OPTIONS /\r")
            baseline = console.expect(LINUX, timeout=5)
            if b"7.3.6-hg680kd-arm64-usb-final" not in baseline:
                raise RuntimeError("expected the deployed Linux 7.3.6 baseline")
            port.write(b"reboot -f\r")
            console.watch_uboot(45)
        else:
            console.expect(PROMPT, timeout=8)

        console.capture(0.30)
        level = 2 if args.overlay else 1
        boot_shell(console, listener, transfers, args.peer, args.bind, level)
        version = shell_command(console, "ver")
        if b"UEFI" not in version or b"EDK II HG680KD" not in version:
            raise RuntimeError("unexpected UEFI Shell version response")
        memmap = shell_command(console, "memmap -sfo")
        count = verify_memmap(memmap, args.log.with_suffix(".memmap.csv"))
        console.record(f"\n[host] Verified {count} non-overlapping descriptors and the full 48 MiB RAM window.\n".encode())
        if args.dxe_base:
            check_dxe(console, image[64:])
        return_to_uboot(console, "exit" if args.exit_shell else "reset -c")
        if args.dxe_base:
            for command in ("exit", "dxecheck cold", "dxecheck warm", "dxecheck shutdown",
                            "dxecheck watchdog", "dxecheck watchdog-irq-off"):
                boot_shell(console, listener, transfers, args.peer, args.bind, level)
                return_to_uboot(console, command)


if __name__ == "__main__":
    main()
