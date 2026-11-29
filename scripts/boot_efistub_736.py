"""Select the HG680KD Linux EFI Stub option after a COM4/TFTP RAM boot."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from pathlib import Path
import re
import socket
import subprocess
from time import monotonic, sleep

import serial

from pack_edk2_mv320 import LOAD_ADDRESS, pack
from serial_boot import Console, PROMPT, SHELL_PROMPT
from tftp_send import serve
from verify_edk2_gop import FRONT_PAGE, key
from verify_edk2_mv320 import BL31_ADDRESS, FAILURE


MENU = re.compile(rb"\x1b\[\d+;\d+HHG680KD Linux 7\.3\.6 \(EFI Stub\)")
BL31 = "hg680kd-bl31-el2-tftp.bin"
BL31_SHA256 = "9d1db6900f4545114533204ce0ff0d35b69bf219061b064811064042cda4532c"
FIRMWARE = "hg680kd-edk2-linux.uImage"


def checked_image(stage, name, expected):
    data = (stage / name).read_bytes()
    if sha256(data).hexdigest() != expected:
        raise ValueError(f"unexpected SHA256 for {name}")
    return data


def await_uboot(console, timeout):
    deadline = monotonic() + timeout
    window = bytearray()
    interrupting = False
    next_interrupt = 0.0
    while monotonic() < deadline:
        data = console.port.read(console.port.in_waiting or 1)
        if data:
            console.record(data)
            window.extend(data)
            if b"starting USB..." in window or b"Starting kernel ..." in window:
                raise RuntimeError("U-Boot started stock autoboot before reaching the RAM test prompt")
            if PROMPT in window:
                return
            if b"U-Boot " in window:
                interrupting = True
            del window[:-4096]
        if interrupting and monotonic() >= next_interrupt:
            console.port.write(b"\x03")
            next_interrupt = monotonic() + 0.08
    raise TimeoutError("U-Boot prompt did not appear on COM4")


def tftp_boot(console, listener, bind, peer, files, menu=FRONT_PAGE):
    for command in (f"setenv ipaddr {peer}", f"setenv serverip {bind}",
                    "setenv tftpdstp 1069", "setenv autostart no"):
        console.command(command)
    with ThreadPoolExecutor(max_workers=1) as pool:
        for name, data, address in files:
            sender = pool.submit(serve, listener, name, data, peer)
            reply = console.command(f"tftpboot {address:x} {name}", timeout=25)
            sender.result(timeout=4)
            if f"Bytes transferred = {len(data)} ".encode() not in reply:
                raise RuntimeError(f"incomplete TFTP transfer for {name}")
            console.verify(data, address)
    console.port.write(f"bootm {LOAD_ADDRESS:x}\r".encode())
    boot = console.expect(menu, timeout=60)
    if (FAILURE.search(boot) or b"HG680KD EDK II SEC: EL2 " not in boot or
            b"HG680KD Linux EFI Stub boot option: Success" not in boot):
        raise RuntimeError("EDK II fault, wrong exception level, or Kingston option could not be registered")
    return boot


def start_linux(console, send_enter=True):
    if send_enter:
        console.record(b"\n[host] COM4 Select HG680KD Linux 7.3.6 (EFI Stub)\n")
        console.port.write(b"\r")
    boot = console.expect(SHELL_PROMPT, timeout=95 if send_enter else 180)
    for marker in (b"5845BFEB", rb"\EFI\Linux\Image.efi",
                   rb"FSOpen: Open 'EFI\Linux\hi3798mv320-fiberhome-hg680kd-arm64.dtb' Success",
                   b"XhcClearBiosOwnership: called to clear BIOS ownership",
                   b"Remapping and enabling EFI services.", b"7.3.6-hg680kd-arm64-efistub"):
        if marker.lower() not in boot.lower():
            raise RuntimeError(f"missing Linux boot evidence: {marker!r}")
    if FAILURE.search(boot):
        raise RuntimeError("firmware or Linux exception during EFI handoff")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", type=Path)
    parser.add_argument("log", type=Path)
    parser.add_argument("--bind", default="192.168.6.172")
    parser.add_argument("--peer", default="192.168.6.249")
    parser.add_argument("--wait", type=int, default=240, help="seconds to wait for cold boot")
    parser.add_argument("--at-prompt", action="store_true", help="board is already at the U-Boot prompt")
    parser.add_argument("--capture-video", help="DirectShow capture device for the GOP-to-VDP transition")
    args = parser.parse_args()

    sums = {name: value for value, name in
            (line.split() for line in (args.stage / "SHA256SUMS").read_text(encoding="ascii").splitlines())}
    firmware = checked_image(args.stage, FIRMWARE, sums[FIRMWARE])
    if pack(firmware[64:]) != firmware:
        raise ValueError("invalid EDK II legacy uImage")
    monitor = checked_image(args.stage, BL31, BL31_SHA256)
    port = serial.Serial(baudrate=115200, bytesize=8, parity="N", stopbits=1,
                         timeout=0.08, write_timeout=3)
    port.port = "COM4"
    port.dtr = port.rts = False
    with args.log.open("xb") as log, port, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as listener:
        listener.bind((args.bind, 1069))
        listener.settimeout(18)
        console = Console(port, log)
        console.record(f"[host] Firmware SHA256 {sums[FIRMWARE]}\n[host] BL31 SHA256 {BL31_SHA256}\n".encode())
        if args.at_prompt:
            port.write(b"\r")
            console.expect(PROMPT, timeout=10)
        else:
            console.record(b"[host] COM4 and TFTP ready; awaiting physical cold boot.\n")
            await_uboot(console, args.wait)
        console.capture(0.3)
        tftp_boot(console, listener, args.bind, args.peer,
                  ((BL31, monitor, BL31_ADDRESS), (FIRMWARE, firmware, LOAD_ADDRESS)))
        console.capture(0.6)
        key(console, "Down to Device Manager", b"\x1b[B", b"to the Device Manager")
        key(console, "Down to Boot Manager", b"\x1b[B", b"to the Boot Manager")
        key(console, "Enter Boot Manager", b"\r", MENU)
        if args.capture_video:
            with args.log.with_suffix(".capture.log").open("xb") as capture_log:
                with subprocess.Popen([
                    "ffmpeg", "-hide_banner", "-loglevel", "warning", "-nostdin", "-n",
                    "-f", "dshow", "-video_size", "1920x1080", "-framerate", "30", "-vcodec", "mjpeg",
                    "-i", f"video={args.capture_video}", "-t", "18", "-an", "-c:v", "copy",
                    str(args.log.with_suffix(".mkv")),
                ], stderr=capture_log) as capture:
                    try:
                        sleep(2)
                        start_linux(console)
                        if capture.wait(timeout=25):
                            raise RuntimeError("GOP-to-VDP HDMI capture failed")
                    finally:
                        if capture.poll() is None:
                            capture.terminate()
        else:
            start_linux(console)
        console.record(b"\n[host] Linux EFI Stub reached the built-in RAM shell.\n")


if __name__ == "__main__":
    main()
