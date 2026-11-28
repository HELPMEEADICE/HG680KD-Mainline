"""Verify a volatile HG680KD FrontPage boot with COM4 and an MS2131 capture card."""

import argparse
from hashlib import sha256
from ipaddress import IPv4Address
import json
from pathlib import Path
import re
import socket
import subprocess
from time import sleep

from PIL import Image, ImageChops
import serial

from hdmi_receiver import native_snapshot
from pack_edk2_mv320 import FD_BASE, FD_SIZE, LOAD_ADDRESS, pack
from serial_boot import Console, PROMPT
from verify_edk2_mv320 import (ANSI, BL31_ADDRESS, EL2_BL31_SHA256, FAILURE, SHELL,
                              boot_to, check_dxe, parse_memmap, return_to_uboot, shell_command)

DDR_END = 0x80000000
RESERVED = ((0, 0x01000000), (FD_BASE, FD_BASE + FD_SIZE), (0x053e0000, 0x05be0000),
            (0x063dc000, 0x063e0000), (0x07000000, 0x07800000), (0x08000000, 0x08400000),
            (0x17ff8000, 0x18000000), (0x7f67f000, DDR_END))
MMIO = ((0xf1000000, 0xf1010000), (0xf1040000, 0xf10c0000), (0xf8a22000, 0xf8a23000),
        (0xf8a2c000, 0xf8a2d000), (0xf8b00000, 0xf8b01000), (0xf8cc0000, 0xf8cd0000),
        (0xf8ce0000, 0xf8ce2000), (0xf8d30000, 0xf8d31000))
SIZE = (1920, 1080)
CAPTURE_FRAMES = 15
FRONT_PAGE = b"Select Language"
BOOT_MENU = re.compile(rb"\x1b\[\d+;\d+HUEFI Shell\x1b")
GOP_CLOCKS = re.compile(rb"HG680KD GOP 1920x1080 RGB8 SDR: pixel=(\d+) kHz TMDS=(\d+) kHz G0=07000000")


def verify_memmap(output, destination):
    records, rows = parse_memmap(output)
    last = 0
    ddr_end = 0
    available = 0
    for start, end, kind in rows:
        if start < last:
            raise ValueError(f"overlapping descriptors at {start:#x}")
        last = end
        if kind == "MemoryMappedIO":
            if not any(low <= start < end <= high for low, high in MMIO):
                raise ValueError(f"unexpected MMIO span {start:#x}..{end:#x}")
            continue
        if start != ddr_end or end > DDR_END:
            raise ValueError(f"unexpected DDR span {start:#x}..{end:#x}")
        ddr_end = end
        if kind == "Available":
            available += end - start

    if ddr_end != DDR_END:
        raise ValueError(f"incomplete DDR map ends at {ddr_end:#x}")
    actual_reserved = [(start, end) for start, end, kind in rows if kind == "Reserved"]
    if actual_reserved != list(RESERVED):
        raise ValueError(f"incorrect DDR reservations: {actual_reserved!r}")

    destination.write_text("\n".join(records) + "\n", encoding="ascii")
    reserved = sum(end - start for start, end in RESERVED)
    return {"descriptors": len(rows), "ddr_bytes": DDR_END, "reserved_bytes": reserved,
            "system_memory_bytes": DDR_END - reserved, "available_bytes": available}


def capture_screen(device, filename):
    result = subprocess.run([
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "dshow", "-video_size", "1920x1080",
        "-framerate", "30", "-vcodec", "mjpeg", "-i", f"video={device}",
        # DirectShow may deliver frames queued before the HDMI mode changed.
        "-ss", "1", "-frames:v", str(CAPTURE_FRAMES),
        "-pix_fmt", "rgb24", "-threads", "1", "-f", "rawvideo", "pipe:1",
    ], check=True, capture_output=True, timeout=22)
    stride = SIZE[0] * SIZE[1] * 3
    if len(result.stdout) != stride * CAPTURE_FRAMES:
        raise RuntimeError("incomplete UVC frame capture")

    reference = None
    least_blue = 1.0
    least_white = 1.0
    most_changed = 0.0
    for index in range(CAPTURE_FRAMES):
        frame = Image.frombytes("RGB", SIZE, result.stdout[index * stride:(index + 1) * stride])
        thumb = frame.resize((480, 270), Image.Resampling.NEAREST)
        pixels = list(thumb.getdata())
        blue = sum(b > 70 and b > r + 40 and b > g + 40 for r, g, b in pixels) / len(pixels)
        white = sum(min(r, g, b) > 180 and max(r, g, b) - min(r, g, b) < 35 for r, g, b in pixels) / len(pixels)
        least_blue = min(least_blue, blue)
        least_white = min(least_white, white)
        if reference is None:
            reference = thumb
            frame.save(filename)
        difference = ImageChops.difference(reference, thumb)
        changed = sum(max(pixel) > 22 for pixel in difference.getdata()) / len(pixels)
        most_changed = max(most_changed, changed)

    if least_blue < 0.14 or least_white < 0.001 or most_changed > 0.001:
        raise RuntimeError(f"unexpected frame content for {filename.name}: "
                           f"blue={least_blue:.4f}, white={least_white:.4f}, changed={most_changed:.4f}")
    return {"frames": CAPTURE_FRAMES, "uvc_fps": 30, "min_blue_fraction": least_blue,
            "min_white_fraction": least_white, "max_changed_fraction": most_changed}


def check_receiver(clocks):
    for _ in range(8):
        rx = native_snapshot()
        if rx["geometry_consistent"] and rx["vic"] == 16:
            break
        sleep(0.5)

    if (rx["pixel_active"] != [1920, 1080] or rx["pixel_total"] != [2200, 1125] or
        rx["front"] != [88, 4] or rx["sync"] != [44, 5] or rx["back"] != [148, 36] or
        not rx["geometry_consistent"] or not rx["avi_checksum_ok"] or rx["vic"] != 16 or
        rx["avi_colorspace"] != 0 or rx["gcp_reported_bpc"] != 8 or rx["drm_eotf"] != 0):
        raise RuntimeError(f"unexpected HDMI receiver state: {rx}")

    pixel_khz, tmds_khz = (int(value) for value in clocks.groups())
    if abs(pixel_khz - 148500) > 8 or abs(tmds_khz - 148500) > 8:
        raise RuntimeError("TX clock outside the 1080p60 window")
    rx["tx_pixel_khz"] = pixel_khz
    rx["tx_tmds_khz"] = tmds_khz
    rx["hz_from_tx_pixel_clock_and_rx_totals"] = pixel_khz * 1000 / (2200 * 1125)
    return rx


def key(console, label, data, expected):
    console.record(f"\n[host] COM4 {label}\n".encode())
    console.port.write(data)
    response = console.expect(expected, timeout=12)
    if FAILURE.search(response):
        raise RuntimeError(f"firmware failure after {label}")
    console.capture(0.35)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("log", type=Path)
    parser.add_argument("--bind", type=IPv4Address, default="192.168.6.172")
    parser.add_argument("--peer", type=IPv4Address, default="192.168.6.249")
    parser.add_argument("--overlay", type=Path, help="accepted EL2 BL31 RAM overlay")
    parser.add_argument("--capture-device", default="USB2 Video")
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

    port = serial.Serial(baudrate=115200, bytesize=serial.EIGHTBITS, parity=serial.PARITY_NONE,
                         stopbits=serial.STOPBITS_ONE, timeout=0.08, write_timeout=3)
    port.port = "COM4"
    port.dtr = port.rts = False
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as listener, port, args.log.open("xb") as log:
        listener.bind((str(args.bind), 1069))
        listener.settimeout(18)
        console = Console(port, log)
        for path, data, _ in transfers:
            console.record(f"[host] {path.name} SHA256 {sha256(data).hexdigest()}\n".encode())

        port.write(b"\r")
        console.expect(PROMPT, timeout=8)
        console.capture(0.30)
        level = 2 if args.overlay else 1
        result = {"el": level, "uefi_sha256": sha256(image).hexdigest(), "rx_uboot": native_snapshot()}
        boot = boot_to(console, listener, transfers, args.peer, args.bind, level, FRONT_PAGE)
        console.capture(0.65)
        clocks = GOP_CLOCKS.search(boot)
        if clocks is None:
            raise RuntimeError("board did not report an active GOP, see COM4 log")

        result["rx_frontpage"] = check_receiver(clocks)
        frames = result["capture"] = {}
        for name, steps in (
            ("frontpage", ()),
            ("highlight", (("Down", b"\x1b[B", b"to the Device Manager"),
                           ("Down", b"\x1b[B", b"to the Boot Manager"))),
            ("boot-manager", (("Enter Boot Manager", b"\r", BOOT_MENU),)),
        ):
            for step in steps:
                key(console, *step)
            frames[name] = capture_screen(args.capture_device, args.log.with_suffix(f".{name}.png"))

        key(console, "Esc to FrontPage", b"\x1b", FRONT_PAGE)
        key(console, "Enter Boot Manager", b"\r", BOOT_MENU)
        key(console, "Enter UEFI Shell", b"\r", SHELL)
        handles = ANSI.sub(b"", shell_command(console, "dh -p GraphicsOutput"))
        if len(re.findall(rb"(?mi)^\s*[0-9a-f]+:.*GraphicsOutput", handles)) < 2:
            raise RuntimeError("expected hardware GOP and ConSplitter GOP handles")
        result["memmap"] = verify_memmap(shell_command(console, "memmap -sfo"), args.log.with_suffix(".memmap.csv"))
        gop = ANSI.sub(b"", shell_command(console, "dxecheck gop"))
        state = re.search(rb"HPLL=([0-9A-F]+) PHY=([0-9A-F]+) G0=([0-9A-F]+) fetch=([0-9A-F]+) VDP IRQ=([0-9A-F]+)", gop, re.I)
        if b"DXECHECK Success" not in gop or state is None:
            raise RuntimeError("GOP mode or Blt check failed")
        hpll, phy, active, fetch, irq = (int(value, 16) for value in state.groups())
        if not hpll & 8 or not phy & (1 << 20) or active != 0x07000000 or fetch & 0x101 or irq & 8:
            raise RuntimeError("GOP lock, active address or underflow check failed")
        result["display_state"] = dict(hpll=hpll, phy=phy, active=active, fetch=fetch, vdp_irq=irq)
        check_dxe(console, image[64:])
        return_to_uboot(console, "reset -c")
        result["reset"] = "fastboot#"

    args.log.with_suffix(".json").write_text(json.dumps(result, indent=2) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
