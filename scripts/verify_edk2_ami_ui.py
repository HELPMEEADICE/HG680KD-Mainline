"""Verify the HG680KD setup and Linux EFI Stub through a volatile COM4/TFTP boot."""

import argparse
from binascii import crc32
from hashlib import sha256
import json
from pathlib import Path
import re
import socket
import subprocess

import serial

from boot_efistub_736 import BL31, BL31_SHA256, await_uboot, checked_image, start_linux, tftp_boot
from pack_edk2_mv320 import LOAD_ADDRESS, pack
from serial_boot import Console, PROMPT, SHELL_PROMPT
from verify_edk2_gop import GOP_CLOCKS, MMIO, USB_MMIO, check_receiver, verify_memmap
from verify_edk2_mv320 import ANSI, BL31_ADDRESS, FAILURE, SHELL, send_shell_line, shell_command


FIRMWARE = "hg680kd-edk2-ami.uImage"
FULLSCREEN_FIRMWARE = "hg680kd-edk2-ami-fullscreen.uImage"
TITLE = b"HG680KD Firmware Setup"
RIGHT = b"\x1b[C"
LEFT = b"\x1b[D"
UP = b"\x1b[A"
DOWN = b"\x1b[B"
ENTER = b"\r"
ESC = b"\x1b"
F10 = b"\x1bOY"
CLOCK = re.compile(rb"\[(\d\d:\d\d:\d\d)\]")
DATE = re.compile(rb"\[(\d{4}-\d\d-\d\d)\]")
RESET_CONFIRMATION = b"Save changes and reset?"


def capture(device, path):
    subprocess.run([
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin", "-n",
        "-f", "dshow", "-video_size", "1920x1080", "-framerate", "30",
        "-vcodec", "mjpeg", "-i", f"video={device}", "-ss", "0.65",
        "-frames:v", "1", "-threads", "1", "-update", "1", str(path),
    ], timeout=20, check=True)


def form_title(name):
    return re.compile(rb"\x1b\[0?[46];0*5H" + re.escape(name.encode()) + rb" +")


def form_ready(console, name):
    result = console.expect(form_title(name), timeout=12)
    if FAILURE.search(result):
        raise RuntimeError(f"UEFI failure entering {name}")
    console.capture(0.6)
    return result


def switch(console, key, name):
    console.record(f"\n[host] COM4 switch to {name}\n".encode())
    console.port.write(key)
    return form_ready(console, name)


def read_linux(console, command):
    console.port.write(command.encode("ascii") + b"\r")
    return console.expect(SHELL_PROMPT, timeout=20)


def reboot_ram_linux(console):
    console.port.write(b"\r")
    console.expect(SHELL_PROMPT, timeout=5)
    result = read_linux(console, "uname -r; cat /proc/mounts; cat /proc/partitions")
    if (b"\n7.3.6-hg680kd-arm64-efistub" not in result or
            not re.search(rb"(?m)^rootfs / rootfs ", result) or
            re.search(rb"(?m)^ *\d+ +\d+ +\d+ +\S+", result)):
        raise RuntimeError("COM4 is not running the verified, diskless Linux EFI Stub initramfs")
    console.record(b"\n[host] Reboot diskless RAM Linux with COM4 open; intercept U-Boot.\n")
    console.port.write(b"reboot -f\r")
    await_uboot(console, 35)


def check_monitor(console, device, output, log_path):
    first = console.expect(CLOCK, timeout=5)
    capture(device, output / "hw-monitor.png")
    console.capture(2.2)
    second = console.expect(CLOCK, timeout=5)
    capture(device, output / "hw-monitor-later.png")
    first_clock = CLOCK.search(first)[1]
    second_clock = CLOCK.search(second)[1]
    if first_clock == second_clock:
        raise RuntimeError("H/W Monitor did not advance the displayed clock")
    console.capture(0.3)
    trace = log_path.read_bytes().split(b"[host] COM4 switch to H/W Monitor\n")[-1]
    temperature = [float(value) for value in re.findall(rb"\[(-?\d+\.\d) \xc2\xb0C  \(uncal\.\)\]", trace)]
    adc = [int(value) for value in re.findall(rb"\[(\d+) / 1023\]", trace)]
    raw = re.findall(rb"\[(0x[0-9A-F]{8}) / (0x[0-9A-F]{8})\]", trace)
    if (not temperature or not all(0 < value < 110 for value in temperature) or
            not adc or not all(0 < value < 1023 for value in adc) or
            len(raw) < 3 or not re.search(rb"\[\d+ MHz \(APLL\)\]", trace)):
        raise RuntimeError("H/W Monitor did not report a valid ADC, temperature, and APLL clock")
    for pair in raw[:2]:
        for value in pair:
            register = int(value, 16)
            if any(not 0 < ((register >> shift) & 1023) < 1023 for shift in (0, 16)):
                raise RuntimeError("TSENSOR raw ADC half-word is empty or saturated")
    return {"rtc_samples": [first_clock.decode(), second_clock.decode()],
            "temperature_c": sorted(set(temperature)), "adc_mean": sorted(set(adc)),
            "initial_tsensor": [value.decode() for pair in raw[:2] for value in pair],
            "apll": [value.decode() for value in raw[2]]}


def check_boot_manager(console, device, output):
    console.port.write(UP)
    console.expect(b"Open the standard UEFI list", timeout=5)
    console.port.write(ENTER)
    menu = console.expect(b"Boot Manager Menu", timeout=12)
    if FAILURE.search(menu):
        raise RuntimeError("standard Boot Manager reported a firmware error")
    console.capture(0.7)
    capture(device, output / "standard-boot-manager.png")
    console.port.write(ESC)
    console.expect(TITLE, timeout=8)
    form_ready(console, "Boot")


def check_memmap(console, output, fd):
    console.expect(SHELL, timeout=18)
    console.capture(0.6)
    memory = verify_memmap(
        shell_command(console, "memmap -sfo"),
        output / "memmap.csv",
        tuple((lo, 0xf8a24000 if lo == 0xf8a22000 else hi) for lo, hi in MMIO) + USB_MMIO,
    )
    for command, expected in (
        ("dxecheck", (b"DXECHECK Success", f"RAM FD CRC32={crc32(fd):08x}".encode())),
        ("dxecheck usb", (b"f9890000", b"f98a0000")),
    ):
        result = ANSI.sub(b"", shell_command(console, command, timeout=20)).lower()
        if any(marker.lower() not in result for marker in expected):
            raise RuntimeError(f"{command} did not report the expected platform state")
    send_shell_line(console, "exit")
    console.expect(TITLE, timeout=15)
    return memory


def check_discard(console, log_path):
    trace = log_path.read_bytes().split(b"[host] COM4 switch to Main\n")[-1]
    original = DATE.search(trace)[1]
    console.port.write(UP)
    console.expect(b"Enter cycles hours", timeout=5)
    console.port.write(UP)
    console.expect(b"Enter cycles year", timeout=5)
    console.port.write(b"+")
    changed = console.expect(DATE, timeout=5)
    if DATE.search(changed)[1] == original:
        raise RuntimeError("plus did not change the selected date field")
    console.expect(b"Clock changes pending", timeout=5)
    console.record(b"\n[host] COM4 Esc discards the pending System Date edit.\n")
    console.port.write(ESC)
    console.expect(SHELL, timeout=18)
    console.capture(0.6)
    send_shell_line(console, "exit")
    console.expect(TITLE, timeout=15)
    resumed = console.expect(DATE, timeout=8)
    if DATE.search(resumed)[1] != original:
        raise RuntimeError("discarded date edit appeared in the next Setup session")
    console.capture(0.5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", type=Path, help="final firmware, BL31, and SHA256SUMS")
    parser.add_argument("output", type=Path, help="new directory for COM4 log and screenshots")
    parser.add_argument("--bind", default="192.168.6.172")
    parser.add_argument("--peer", default="192.168.6.249")
    parser.add_argument("--camera", default="USB2 Video")
    parser.add_argument("--wait", type=int, default=180)
    parser.add_argument("--fullscreen", action="store_true",
                        help="check the 120x28 fullscreen layout and direct Linux boot")
    parser.add_argument("--pause-before-linux", action="store_true",
                        help="wait for Enter from the board USB keyboard on the Boot page")
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--at-prompt", action="store_true")
    source.add_argument("--reboot-ram-linux", action="store_true")
    args = parser.parse_args()
    args.output.mkdir(parents=True)

    sums = {name: digest for digest, name in
            (line.split() for line in (args.stage / "SHA256SUMS").read_text("ascii").splitlines())}
    name = FULLSCREEN_FIRMWARE if args.fullscreen else FIRMWARE
    firmware = checked_image(args.stage, name, sums[name])
    if pack(firmware[64:]) != firmware:
        raise ValueError("invalid EDK II legacy uImage")
    bl31 = checked_image(args.stage, BL31, BL31_SHA256)

    port = serial.Serial(baudrate=115200, bytesize=8, parity="N", stopbits=1,
                         timeout=0.08, write_timeout=3)
    port.port = "COM4"
    port.dtr = port.rts = False
    log_path = args.output / "serial-ram.txt"
    with log_path.open("xb") as log, port, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as listener:
        listener.bind((args.bind, 1069))
        listener.settimeout(18)
        console = Console(port, log)
        console.record(f"[host] Firmware SHA256 {sha256(firmware).hexdigest()}\n".encode())
        if args.at_prompt:
            port.write(b"\r")
            console.expect(PROMPT, timeout=5)
        elif args.reboot_ram_linux:
            reboot_ram_linux(console)
        else:
            console.record(b"[host] COM4 and TFTP ready; waiting for the U-Boot prompt.\n")
            await_uboot(console, args.wait)

        console.capture(0.3)
        files = (
            (BL31, bl31, BL31_ADDRESS), (name, firmware, LOAD_ADDRESS),
        )
        boot = tftp_boot(console, listener, args.bind, args.peer, files, menu=TITLE)
        form_ready(console, "Main")
        clocks = GOP_CLOCKS.search(boot)
        if clocks is None:
            raise RuntimeError("missing GOP 1080p60 initialization trace")
        receiver = check_receiver(clocks)
        (args.output / "hdmi-signal.json").write_text(json.dumps(receiver, indent=2) + "\n", "utf-8")
        capture(args.camera, args.output / "main.png")

        if args.fullscreen:
            trace = log_path.read_bytes()
            for marker in (b"Column = 120, Row = 28, Scale = 2", b"\x1b[04;005HMain",
                           b"\x1b[28;001H", b"EL2h"):
                if marker not in trace:
                    raise RuntimeError(f"missing fullscreen or EL2h evidence: {marker!r}")

            switch(console, RIGHT, "Advanced")
            switch(console, RIGHT, "Chipset")
            capture(args.camera, args.output / "chipset.png")
            switch(console, RIGHT, "H/W Monitor")
            readings = check_monitor(console, args.camera, args.output, log_path)
            if b"[1250 MHz (APLL)]" not in log_path.read_bytes():
                raise RuntimeError("missing 1250 MHz APLL reading")
            switch(console, RIGHT, "Boot")
            capture(args.camera, args.output / "boot.png")
            switch(console, LEFT, "H/W Monitor")
            switch(console, RIGHT, "Boot")
            start_linux(console, send_enter=not args.pause_before_linux)
            runtime = read_linux(console, "uname -r; cat /sys/firmware/efi/systab; cat /proc/mounts; cat /proc/partitions")
            if (b"ACPI20=0x" not in runtime or b"7.3.6-hg680kd-arm64-efistub" not in runtime or
                    not re.search(rb"(?m)^rootfs / rootfs ", runtime) or
                    re.search(rb"(?m)^ *\d+ +\d+ +\d+ +\S+", runtime)):
                raise RuntimeError("Linux did not report the approved diskless EFI Stub release and ACPI20")
            (args.output / "linux-runtime.txt").write_bytes(runtime)
            (args.output / "verified.json").write_text(
                json.dumps({"columns": 120, "rows": 28, "scale": 2, "monitor": readings},
                           indent=2) + "\n", "utf-8"
            )
            return

        switch(console, RIGHT, "Advanced")
        capture(args.camera, args.output / "advanced.png")
        port.write(DOWN)
        console.expect(b"Set the serial console", timeout=5)
        port.write(ENTER)
        console.expect(TITLE, timeout=8)
        console.expect(b"COM4 defaults restored.", timeout=8)
        console.capture(0.3)
        switch(console, RIGHT, "Chipset")
        capture(args.camera, args.output / "chipset.png")
        switch(console, RIGHT, "H/W Monitor")
        readings = check_monitor(console, args.camera, args.output, log_path)
        switch(console, RIGHT, "Boot")
        capture(args.camera, args.output / "boot.png")
        check_boot_manager(console, args.camera, args.output)
        switch(console, RIGHT, "Save & Exit")
        capture(args.camera, args.output / "save-exit.png")

        port.write(F10)
        console.expect(RESET_CONFIRMATION, timeout=5)
        port.write(ESC)
        console.capture(2.2)
        switch(console, RIGHT, "Main")
        check_discard(console, log_path)
        port.write(UP)
        console.expect(b"Enter cycles hours", timeout=5)
        port.write(b"+")
        console.expect(b"Clock changes pending", timeout=5)
        port.write(ENTER)
        console.capture(0.4)
        port.write(b"-")
        console.expect(b"Clock changes pending", timeout=5)
        switch(console, LEFT, "Save & Exit")
        port.write(UP)
        console.expect(b"Open the UEFI Shell", timeout=5)
        port.write(ENTER)
        memory = check_memmap(console, args.output, firmware[64:])
        form_ready(console, "Save & Exit")

        console.record(b"\n[host] Confirm F10 save and reset with COM4 armed to intercept U-Boot.\n")
        before_reset = log.tell()
        port.write(F10)
        console.expect(RESET_CONFIRMATION, timeout=5)
        port.write(ENTER)
        await_uboot(console, 35)
        reset_trace = log_path.read_bytes()[before_reset:]
        if b"HG680KD Setup: SetTime returned Success" not in reset_trace:
            raise RuntimeError("SetTime was not confirmed before the reset")
        console.capture(0.3)
        tftp_boot(console, listener, args.bind, args.peer, files, menu=TITLE)
        form_ready(console, "Main")
        switch(console, LEFT, "Save & Exit")
        switch(console, LEFT, "Boot")

        if args.pause_before_linux:
            console.record(b"\n[host] Waiting for board USB keyboard Enter on the Linux item.\n")
            # The same markers as the COM4 activation below, with no host input.
            start_linux(console, send_enter=False)
        else:
            start_linux(console)
        runtime = read_linux(console, "cat /sys/firmware/efi/systab; cat /proc/iomem; cat /proc/partitions; uname -r")
        if (b"ACPI20=0x" not in runtime or b"7.3.6-hg680kd-arm64-efistub" not in runtime or
                re.search(rb"(?m)^ *\d+ +\d+ +\d+ +\S+", runtime)):
            raise RuntimeError("Linux did not report the approved diskless EFI Stub release and ACPI20")
        (args.output / "linux-runtime.txt").write_bytes(runtime)
        (args.output / "verified.json").write_text(
            json.dumps({"monitor": readings, "ddr": memory, "discarded_date_edit": True,
                        "set_time_and_reset": True}, indent=2) + "\n", "utf-8"
        )


if __name__ == "__main__":
    main()
