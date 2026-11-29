"""Exercise HDMI CEC and board IR on the HG680KD diskless Linux 7.3.6 image."""

import argparse
import json
import os
from pathlib import Path
import re
import time

from hdmi_drm_ram import CONNECTOR, EFI_RELEASE, MODETEST, enumerate_kms, scanout, test_image
from jpgd_ram_test import LogConsole, checked, stage
from media_regression_ram import BUSYBOX
from mpv_v4l2_drm_ram import serial_port, start_ram
from vdec_ffmpeg_ram import shell
from vdp_ram_test import count_irq
from venc_ram_test import verify_boot

RELEASE = b"7.3.6-hg680kd-arm64-cec-ir"
TOOLS = "/tmp/cec-ir-tools"
LOADER = f"{TOOLS}/lib/ld-musl-aarch64.so.1 --library-path {TOOLS}/usr/lib"
CEC = f"{LOADER} {TOOLS}/usr/bin/cec-ctl -d /dev/cec0"
IR = f"{LOADER} {TOOLS}/usr/bin/ir-keytable -s rc0"
BB = "/tmp/busybox.static"
IRQ = "grep -E 'GICv3 +(79|120|179|181) ' /proc/interrupts"
CEC_STATUS = "/sys/kernel/debug/cec/cec0/status"


def cec_snapshot(console):
    return checked(console, f"cat {CEC_STATUS}; {IRQ}; /tmp/drm-vblank-measure --cec")


def edid_address(edid):
    for start in range(128, len(edid), 128):
        extension = edid[start:start + 128]
        if extension[0] != 2:
            continue
        offset = 4
        end = min(extension[2], 127)
        while offset < end:
            tag, length = extension[offset] >> 5, extension[offset] & 31
            block_end = offset + 1 + length
            if block_end > end:
                break
            data = extension[offset + 1:block_end]
            if tag == 3 and data[:3] == bytes.fromhex("030c00") and len(data) >= 5:
                address = data[3:5].hex()
                return ".".join(address)
            offset = block_end
    return "f.f.f.f"


def test_cec(console, directory):
    status = checked(console, f"{CEC}; cat {CONNECTOR}/status")
    address = re.search(rb"Physical Address\s*:\s*([0-9a-f.]+)", status, re.I)
    expected = edid_address((directory / "edid.bin").read_bytes())
    if not address or address[1] == b"f.f.f.f" or address[1].decode() != expected:
        raise RuntimeError(f"CEC physical address did not match the HDMI VSDB: {status!r}")
    address = address[1].decode()
    playback = checked(console, f"{CEC} --playback")
    if b"Playback Device" not in playback:
        raise RuntimeError(f"CEC playback address was not claimed: {playback!r}")

    snapshots = []
    results = {}
    messages = (("image-view-on", "--to 0 --image-view-on"),
                ("active-source", f"--to 15 --active-source phys-addr={address}"),
                ("give-device-vendor-id", "--to 0 --give-device-vendor-id"),
                ("give-osd-name", "--to 0 --give-osd-name"))
    before = cec_snapshot(console)
    for name, options in messages:
        rc, data = shell(console, f"{CEC} --verbose {options}", 12)
        snapshot = cec_snapshot(console)
        snapshots.append(data + snapshot)
        report = re.findall(rb"(?m)^\s*(?:Tx|Rx), [^\r\n]+", data)
        results[name] = {"exit": rc, "status": [line.decode().strip() for line in report]}

    topology = checked(console, f"{CEC} --show-topology", 40)
    after = cec_snapshot(console)
    time.sleep(3)
    idle = cec_snapshot(console)
    (directory / "cec.txt").write_bytes(status + playback + before + b"".join(snapshots) +
                                       topology + after + idle)
    counts = count_irq(before + after + idle, 179)
    pending = int(re.search(rb"aon_irq_pending=(0x[0-9a-f]+)", idle, re.I)[1], 16)
    mask = int(re.search(rb"aon_irq_enable=(0x[0-9a-f]+)", idle, re.I)[1], 16)
    if (len(counts) != 3 or counts[1] <= counts[0] or counts[1] != counts[2] or
            b"timeouts: 0" not in idle or pending & mask & 0x3ff0):
        raise RuntimeError("CEC IRQ did not complete and settle cleanly")
    if any(not result["status"] for result in results.values()):
        raise RuntimeError(f"CEC transmit commands did not report a bus status: {results}")
    return {"physical_address": address, "irq_counts": counts, "messages": results}


def test_ir(console, directory, seconds):
    raw = checked(console, "ls -l /sys/class/rc/rc0; ls -l /dev/lirc0; "
                  "cat /sys/class/rc/rc0/protocols; "
                  f"{IR}; {IR} -r; {LOADER} {TOOLS}/usr/bin/ir-ctl -d /dev/lirc0 --features")
    event = re.search(rb"/dev/input/event\d+", raw)
    if not event or not all(item in raw for item in
                            (b"[nec]", b"rc-fiberhome-hg680kd", b"KEY_UP", b"KEY_POWER")):
        raise RuntimeError(f"IR inventory or built-in keymap missing: {raw!r}")
    try:
        changed = checked(console, f"{IR} -k 0x1114=KEY_DOWN && {IR} -r")
        if not re.search(rb"0x0*1114\s*=\s*KEY_DOWN\b", changed):
            raise RuntimeError("ir-keytable remap did not take effect")
    finally:
        restored = checked(console, f"{IR} -k 0x1114=KEY_UP && {IR} -r")
    if not re.search(rb"0x0*1114\s*=\s*KEY_UP\b", restored):
        raise RuntimeError("ir-keytable did not restore KEY_UP")

    before = checked(console, IRQ)
    captures = []
    for name, command in (("raw pulses", f"{LOADER} {TOOLS}/usr/bin/ir-ctl -d /dev/lirc0 -r"),
                          ("decoded scancodes", f"{IR} -t"),
                          ("input events", f"{LOADER} {TOOLS}/usr/bin/evtest {event[0].decode()}")):
        console.record(f"[host] IR capture: {name}, {seconds} seconds\n".encode())
        rc, capture = shell(console, f"{BB} timeout {seconds} {command}", seconds + 10)
        if rc not in (0, 124, 143):
            raise RuntimeError(f"IR {name} capture failed: {capture!r}")
        captures.append(capture)
    after = checked(console, f"{IRQ}; /tmp/drm-vblank-measure --ir")
    (directory / "ir.txt").write_bytes(raw + changed + restored + before + b"".join(captures) + after)
    return {"device": event[0].decode(), "keymap_reload": True, "irq_counts": count_irq(before + after, 79),
            "pulses": len(re.findall(rb"(?m)^pulse \d+", captures[0])),
            "input_events": len(re.findall(rb"(?m)^Event: .*\(EV_KEY\)", captures[2]))}


def test_hpd(console, directory):
    probe = f"cat {CONNECTOR}/status; {CEC}; {IRQ}; /tmp/drm-vblank-measure --cec"
    before = checked(console, probe)
    low = checked(console, "chmod 755 /tmp/hpd-override && "
                  f"(/tmp/hpd-override >/tmp/hpd-override.txt & job=$!; sleep 1; {probe}; "
                  "wait $job && cat /tmp/hpd-override.txt)", 20)
    time.sleep(0.5)
    checked(console, f"{MODETEST} -a -c")
    after = checked(console, probe)
    (directory / "hpd-override.txt").write_bytes(before + low + after)
    counts = count_irq(before + low + after, 179)
    hpd_counts = count_irq(before + low + after, 120)
    expected = edid_address((directory / "edid.bin").read_bytes()).encode()
    if (not re.search(rb"(?m)^disconnected\r*$", low) or b"f.f.f.f" not in low or
            not re.search(rb"(?m)^connected\r*$", after) or expected not in after or
            len(counts) != 3 or not counts[0] < counts[1] < counts[2] or
            len(hpd_counts) != 3 or len(set(hpd_counts)) != 1):
        raise RuntimeError("HPD override did not invalidate and restore CEC address on INTID 179")
    return {"aon_irq_counts": counts, "intid120_counts": hpd_counts,
            "physical_address": [expected.decode(), "f.f.f.f", expected.decode()]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--host", default="192.168.6.172")
    parser.add_argument("--peer", default="192.168.6.249")
    parser.add_argument("--http-port", type=int, default=8088)
    parser.add_argument("--bl31", type=Path, default=Path(os.environ["TEMP"]) /
                        "hg680kd-el2-stock-atf-256k.bin")
    parser.add_argument("--running-ram", action="store_true")
    parser.add_argument("--efi-stub", action="store_true", help="test a running Linux EFI Stub boot")
    parser.add_argument("--hpd-override", action="store_true",
                        help="briefly force HPD low via the staged AON override tool")
    parser.add_argument("--ir-seconds", type=int, default=4)
    args = parser.parse_args()
    args.directory = args.directory.resolve()
    if args.ir_seconds < 1:
        parser.error("--ir-seconds must be positive")
    if args.efi_stub and not args.running_ram:
        parser.error("--efi-stub requires --running-ram")

    report = {"sha256": test_image(args.directory, args.efi_stub)["sha256"]}
    with serial_port() as port, (args.directory / "cec-ir-com4.txt").open("ab") as log:
        console = LogConsole(port, log)
        if args.running_ram:
            verify_boot(console, EFI_RELEASE if args.efi_stub else RELEASE)
        else:
            start_ram(console, args, RELEASE)
        stage(console, args, args.directory, ("cec-ir-tools.tar.gz", "modetest", "drm-vblank-measure"))
        stage(console, args, BUSYBOX, ("busybox.static",))
        stage(console, args, args.directory.parent / "arm64-7.3.6-usb-full",
              ("ld-musl-aarch64.so.1", "libdrm.so.2", "libudev.so.1"))
        checked(console, f"chmod 755 {BB} /tmp/modetest /tmp/drm-vblank-measure && "
                f"chmod 755 /tmp/ld-musl-aarch64.so.1 && {BB} mkdir -p {TOOLS} && "
                f"{BB} tar -xzf /tmp/cec-ir-tools.tar.gz -C {TOOLS}")
        enumerate_kms(console, args.directory)
        scanout(console)
        failures = {}
        tests = [("cec", test_cec, ()), ("ir", test_ir, (args.ir_seconds,))]
        if args.hpd_override:
            stage(console, args, args.directory, ("hpd-override",))
            tests.append(("hpd", test_hpd, ()))
        for name, test, extra in tests:
            try:
                report[name] = test(console, args.directory, *extra)
            except RuntimeError as error:
                failures[name] = str(error)
        scanout(console)
        if failures:
            report["failures"] = failures
        (args.directory / "cec-ir-acceptance.json").write_text(json.dumps(report, indent=2) + "\n")
        if failures:
            raise RuntimeError(f"CEC/IR acceptance failures: {failures}")


if __name__ == "__main__":
    main()
