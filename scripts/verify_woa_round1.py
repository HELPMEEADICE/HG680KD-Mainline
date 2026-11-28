"""TFTP the HG680KD WoA Round 1 images and collect RAM-only ACPI evidence."""

import argparse
from binascii import crc32
from hashlib import sha256
from ipaddress import IPv4Address
import json
from pathlib import Path
import re
import socket
import struct
import subprocess

from PIL import Image
import serial

from pack_edk2_mv320 import LOAD_ADDRESS, pack
from serial_boot import Console, PROMPT
from verify_edk2_gop import GOP_CLOCKS, RESERVED, check_receiver
from verify_edk2_mv320 import BL31_ADDRESS, EL2_BL31_SHA256, boot_to, send_shell_line

LINUX_PROMPT = re.compile(rb"(?:\r|\n)WOA1# ")
PAYLOAD_BASE = 0x10000000
TABLES = ("FACP", "APIC", "GTDT", "SPCR", "DBG2", "DSDT")


def linux_command(console, command, timeout=20):
    send_shell_line(console, command)
    return console.expect(LINUX_PROMPT, timeout=timeout).replace(b"\r", b"")


def read_tables(console, prefix):
    tables = {}
    for name in TABLES:
        output = linux_command(console, f"/bin/woa-diag hex /sys/firmware/acpi/tables/{name}")
        lines = re.findall(rb"(?m)^[0-9a-f]{2,64}$", output)
        data = bytes.fromhex(b"".join(lines).decode("ascii"))
        if len(data) < 36 or data[:4] != name.encode() or sum(data) % 256:
            raise ValueError(f"invalid runtime ACPI table {name}")
        if struct.unpack_from("<I", data, 4)[0] != len(data):
            raise ValueError(f"invalid runtime ACPI length for {name}")
        prefix.with_suffix(f".{name}.aml").write_bytes(data)
        tables[name] = {"length": len(data), "revision": data[8], "sha256": sha256(data).hexdigest()}
    return tables


def irq_counts(output):
    counts = {}
    for line in output.decode("ascii", errors="replace").splitlines():
        match = re.search(r"^\s*\d+:\s+((?:\d+\s+){4})GICv3\s+(95|96)\s+Level\s+.*xhci", line)
        if match:
            counts[int(match[2])] = sum(map(int, match[1].split()))
    return counts


def runtime_mappings(boot):
    pattern = rb"WOA1: RTMAP type=(\d+) PA=(0x[\da-f]+) VA=(0x[\da-f]+) pages=(\d+)"
    return [{"type": int(kind), "pa": int(pa, 16), "va": int(va, 16), "pages": int(pages)}
            for kind, pa, va, pages in re.findall(pattern, boot)]


def verify_reservations(boot):
    # EFI debug lists physical descriptors after the stub hands off the final map.
    text = boot.decode("ascii", errors="replace")
    reserved = {(int(start, 16), int(end, 16) + 1) for start, end in re.findall(
        r"(0x[0-9a-f]+)-(0x[0-9a-f]+)\s+\[Reserved\s", text)}
    system_ram = [(int(start, 16), int(end, 16) + 1) for start, end in re.findall(
        r"(?m)^\s*([0-9a-f]+)-([0-9a-f]+)\s+: System RAM\s*$", text)]
    return reserved, system_ram


def capture_bars(boot, prefix):
    clocks = GOP_CLOCKS.search(boot)
    if clocks is None:
        raise RuntimeError("missing GOP clock evidence")
    receiver = check_receiver(clocks)
    capture = prefix.with_suffix(".gop.png")
    subprocess.run([
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "dshow",
        "-video_size", "1920x1080", "-framerate", "30", "-vcodec", "mjpeg", "-i",
        "video=USB2 Video", "-ss", "1", "-frames:v", "1", "-threads", "1", str(capture),
    ], check=True, timeout=20, capture_output=True)
    with Image.open(capture) as opened:
        frame = opened.convert("RGB")
        colors = [frame.getpixel((160 + i * 320, 540)) for i in range(6)]
    for color, expected in zip(colors, ((255,0,0), (0,255,0), (0,0,255),
                                         (255,255,255), (0,0,0), (255,255,0))):
        if any(abs(a - b) > 65 for a, b in zip(color, expected)):
            raise RuntimeError(f"incorrect post-EBS GOP bars: {colors!r}")
    return {"receiver": receiver, "rgb_samples": colors}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("linux", type=Path)
    parser.add_argument("overlay", type=Path)
    parser.add_argument("log", type=Path)
    parser.add_argument("--bind", type=IPv4Address, default="192.168.6.172")
    parser.add_argument("--peer", type=IPv4Address, default="192.168.6.249")
    parser.add_argument("--cold", action="store_true", help="wait for a physical power cycle and BootROM")
    parser.add_argument("--capture", action="store_true", help="capture HDMI after the Linux probes")
    args = parser.parse_args()

    firmware = args.firmware.read_bytes()
    linux = args.linux.read_bytes()
    overlay = args.overlay.read_bytes()
    if pack(firmware[64:]) != firmware:
        raise ValueError("invalid fixed-address EDK II uImage")
    if len(overlay) != 0x40000 or sha256(overlay).hexdigest() != EL2_BL31_SHA256:
        raise ValueError("invalid verified EL2 overlay")
    if not linux.startswith(b"MZ") or linux[56:60] != b"ARM\x64" or len(linux) > 0x4000000 - 16:
        raise ValueError("invalid EFI-stub ARM64 Image")
    payload = struct.pack("<8sII", b"HGWOAR1\0", len(linux), crc32(linux)) + linux
    transfers = ((args.firmware, firmware, LOAD_ADDRESS), (args.overlay, overlay, BL31_ADDRESS),
                 (Path("woa1-linux.tftp"), payload, PAYLOAD_BASE))
    for path, _, _ in transfers:
        if not re.fullmatch(r"[A-Za-z0-9._-]+", path.name):
            raise ValueError("TFTP filename outside the accepted character set")

    port = serial.Serial(baudrate=115200, timeout=0.08, write_timeout=3)
    port.port = "COM4"
    port.dtr = port.rts = False
    result = {"cold": args.cold}
    failures = []
    with args.log.open("xb") as log, port, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as listener:
        listener.bind((str(args.bind), 1069))
        listener.settimeout(18)
        console = Console(port, log)
        for path, data, address in transfers:
            console.record(f"[host] {path.name} @{address:#010x} SHA256 {sha256(data).hexdigest()}\n".encode())
        if args.cold:
            console.record(b"[host] Awaiting physical power cycle on COM4.\n")
            console.expect(b"Bootrom start", timeout=120)
            console.expect(PROMPT, timeout=30)
        else:
            port.write(b"\r")
            console.expect(PROMPT, timeout=5)
        console.capture(0.25)

        boot = boot_to(console, listener, transfers, args.peer, args.bind, 2, b"WOA1: Linux ready")
        console.expect(LINUX_PROMPT)
        try:
            result["tables"] = read_tables(console, args.log)
            before = irq_counts(linux_command(console, "cat /proc/interrupts"))
            usb = linux_command(console, "/bin/woa-diag usb; echo USB_PROBE_STATUS=$?")
            after = irq_counts(linux_command(console, "cat /proc/interrupts"))
            result["xhci_irq_before"] = before
            result["xhci_irq_after"] = after
            if b"USB_PROBE_STATUS=0" not in usb or any(after.get(irq, 0) <= before.get(irq, 0) for irq in (95, 96)):
                failures.append("both xHCI GSI counts must grow during descriptor reads")

            result["runtime_map"] = runtime_mappings(boot)
            if b"WOA1: RT PASS" not in boot or not result["runtime_map"] or not all(
                    region["pa"] != region["va"] for region in result["runtime_map"]):
                failures.append("Runtime calls or non-identity mappings missing")
            result["cpu_counter"] = {int(cpu): int(frequency) for cpu, frequency in
                                     re.findall(rb"WOA1: TIMER cpu=(\d+) CNTFRQ=(\d+)", boot)}
            if result["cpu_counter"] != dict.fromkeys(range(4), 24000000) or b"timer probe failed" in boot:
                failures.append("24 MHz timer not confirmed on all four CPUs")
            reserved, system_ram = verify_reservations(boot)
            result["efi_reserved_ranges"] = sorted(reserved)
            result["linux_ram_ranges"] = system_ram
            if not set(RESERVED) <= reserved or not system_ram or any(
                    start < 0x07800000 and end > 0x07000000 for start, end in system_ram):
                failures.append("EFI reservations or Linux GOP exclusion incomplete")
            if args.capture:
                result["gop"] = capture_bars(boot, args.log)
        finally:
            # Stop the next autoboot so this trial never enters the installed USB Linux.
            send_shell_line(console, "reboot -f")
            console.expect(b"Bootrom start", timeout=18)
            console.expect(PROMPT, timeout=30)
            result["returned_to_uboot"] = True
            result["failures"] = failures
            args.log.with_suffix(".json").write_text(json.dumps(result, indent=2) + "\n", encoding="ascii")

    if failures:
        raise RuntimeError("; ".join(failures))


if __name__ == "__main__":
    main()
