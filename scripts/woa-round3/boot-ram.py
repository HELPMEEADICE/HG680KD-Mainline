"""Boot the Round 3 Kingston on HG680KD over COM4 and TFTP."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from pathlib import Path
import re
import socket
import sys

import serial

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from pack_edk2_mv320 import LOAD_ADDRESS, pack
from serial_boot import Console, PROMPT
from tftp_send import serve
from verify_edk2_gop import BOOT_MENU, FRONT_PAGE, key
from verify_edk2_mv320 import ANSI, BL31_ADDRESS, FAILURE, SHELL, send_shell_line, shell_command


TEST_DISK = re.compile(
    rb"(?im)^\s*(FS[0-9]+):[^\r\n]*Alias[^\r\n]*\r?\n\s*"
    rb"[^\r\n]*00008AF90000000000[^\r\n]*?/HD\(1,MBR,(?:0x)?5845BFEB(?:[,)]|\s)"
)
SEC_EL2 = b"HG680KD EDK II SEC: EL2 "
ENTRY = {
    "fallback": r"\EFI\BOOT\BOOTAA64.EFI",
    "named": r"\EFI\Microsoft\Boot\bootmgfw.efi",
}


def digest(path, expected):
    data = path.read_bytes()
    if sha256(data).hexdigest() != expected:
        raise ValueError(f"unexpected SHA256 for {path}")
    return data


def transfer(console, listener, peer, files):
    with ThreadPoolExecutor(max_workers=1) as pool:
        for path, data, address in files:
            sender = pool.submit(serve, listener, path.name, data, peer)
            reply = console.command(f"tftpboot {address:x} {path.name}", timeout=25)
            sender.result(timeout=4)
            if f"Bytes transferred = {len(data)} ".encode() not in reply:
                raise RuntimeError(f"incomplete TFTP transfer for {path.name}")
            console.verify(data, address)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", type=Path)
    parser.add_argument("log", type=Path)
    parser.add_argument("--entry", choices=ENTRY, default="fallback")
    parser.add_argument("--bind", default="192.168.6.172")
    parser.add_argument("--peer", default="192.168.6.249")
    parser.add_argument("--wait", type=int, default=180, help="seconds to wait for cold boot")
    parser.add_argument("--at-prompt", action="store_true", help="board is already at the U-Boot prompt")
    parser.add_argument("--handoff-debugger", action="store_true")
    args = parser.parse_args()

    firmware = args.stage / "hg680kd-edk2-woa.uImage"
    sums = (args.stage / "SHA256SUMS").read_text(encoding="ascii").splitlines()
    firmware_sha = next(line.split()[0] for line in sums if line.split()[-1] == firmware.name)
    image = digest(firmware, firmware_sha)
    if pack(image[64:]) != image:
        raise ValueError("invalid EDK II legacy uImage")
    bl31 = args.stage / "hg680kd-bl31-el2-tftp.bin"
    bl31_sha = "9d1db6900f4545114533204ce0ff0d35b69bf219061b064811064042cda4532c"
    monitor = digest(bl31, bl31_sha)
    port = serial.Serial(baudrate=115200, bytesize=8, parity="N", stopbits=1,
                         timeout=0.08, write_timeout=3)
    port.port = "COM4"
    port.dtr = port.rts = False
    with args.log.open("xb") as log, port, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as listener:
        listener.bind((args.bind, 1069))
        listener.settimeout(18)
        console = Console(port, log)
        console.record(f"[host] Firmware SHA256 {firmware_sha}\n[host] BL31 SHA256 {bl31_sha}\n".encode())
        if args.at_prompt:
            port.write(b"\r")
        else:
            console.record(b"[host] COM4 and TFTP ready; awaiting physical cold boot.\n")
            console.expect(b"Bootrom start", timeout=args.wait)
        console.expect(PROMPT, timeout=30)
        console.capture(0.3)
        for command in (f"setenv ipaddr {args.peer}", f"setenv serverip {args.bind}",
                        "setenv tftpdstp 1069", "setenv autostart no", "mw.b 10000000 0 10"):
            console.command(command)
        console.verify(bytes(16), 0x10000000)
        transfer(console, listener, args.peer, ((bl31, monitor, BL31_ADDRESS), (firmware, image, LOAD_ADDRESS)))

        port.write(f"bootm {LOAD_ADDRESS:x}\r".encode())
        boot = console.expect(re.compile(re.escape(FRONT_PAGE) + rb"|Loading driver at .*bootmgfw\.efi"), timeout=60)
        if FAILURE.search(boot) or SEC_EL2 not in boot:
            raise RuntimeError("firmware exception or unexpected exception level")
        if FRONT_PAGE in boot:
            console.capture(0.6)
            key(console, "Down to Device Manager", b"\x1b[B", b"to the Device Manager")
            key(console, "Down to Boot Manager", b"\x1b[B", b"to the Boot Manager")
            key(console, "Enter Boot Manager", b"\r", BOOT_MENU)
            key(console, "Enter UEFI Shell", b"\r", SHELL)
            mappings = ANSI.sub(b"", shell_command(console, "map -r", timeout=20))
            matches = TEST_DISK.findall(mappings)
            if len(matches) != 1:
                raise RuntimeError("could not uniquely match Kingston on the dedicated xHCI port")
            drive = matches[0].decode("ascii")
            prompt = re.compile(re.escape((drive + ":\\>").encode("ascii")), re.I)
            shell_command(console, drive + ":", prompt=prompt)
            send_shell_line(console, ENTRY[args.entry])
            verdict = console.expect(re.compile(rb"can be loaded after EndOfDxe|Access Denied"), timeout=35)
            if b"Access Denied" in verdict:
                raise RuntimeError(f"EDK II denied {ENTRY[args.entry]}")
        elif b"0X5845BFEB" not in boot.upper():
            raise RuntimeError("BDS boot did not show the Kingston MBR signature")
        if args.handoff_debugger:
            console.expect(b"BD: Boot Debugger Initialized", timeout=45)
            console.record(b"\n[host] Releasing COM4 for the Windows debugger.\n")
        else:
            console.capture(90)


if __name__ == "__main__":
    main()
