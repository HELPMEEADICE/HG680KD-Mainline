#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent

set -euo pipefail
if (( $# != 2 )); then
    echo "usage: $0 BUILD_ROOT OUTPUT_DIR" >&2
    exit 2
fi

inputs=$(cd -- "$(dirname -- "$0")" && pwd -P)
root=$(realpath -- "$1")
source="$root/source/linux-7.3.6"
cross="$root/source/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-"
export PATH="${cross%/*}:$root/host-tools/bin:$PATH"
mkdir -p -- "$2"
output=$(realpath -- "$2")
build=$(mktemp -d "$output/linux.XXXXXXXX")
mkdir -p "$build/root/bin" "$build/root/dev" "$build/root/proc" "$build/root/sys" "$build/root/tmp"
install -m 755 "$inputs/init" "$build/root/init"
install -m 755 "$root/out/busybox-arm64-all-2g-hdmi/busybox" "$build/root/bin/busybox"
for applet in sh cat dd dmesg echo ls mount reboot sha256sum sleep uname; do
    ln -s busybox "$build/root/bin/$applet"
done
printf 'nod /dev/console 0600 0 0 c 5 1\nnod /dev/null 0666 0 0 c 1 3\n' >"$build/devices.list"
"$root/out/musl-arm64/bin/musl-gcc" -static -Os -Wall -Wextra -Werror \
    "$inputs/runtime.c" -o "$build/root/bin/woa-runtime"
"$root/out/musl-arm64/bin/musl-gcc" -static -Os -Wall -Wextra -Werror \
    "$inputs/diagnostics.c" -o "$build/root/bin/woa-diag"

# Use a private source copy for the Runtime-map diagnostic; retain the input tree.
cp -a --reflink=auto "$source" "$build/source"
python3 - "$build/source" <<'PY'
import sys
from pathlib import Path

root = Path(sys.argv[1])

def replace_once(path, old, new):
    source = path.read_text()
    if source.count(old) != 1:
        raise SystemExit(f"unexpected source layout in {path}")
    path.write_text(source.replace(old, new, 1))

needle = '\t\tret = efi_create_mapping(&efi_mm, md);'
replace_once(root / 'drivers/firmware/efi/arm-runtime.c', needle,
             '\t\tpr_info("WOA1: RTMAP type=%u PA=%pa VA=%#llx pages=%llu\\n",\n'
             '\t\t\tmd->type, &phys, md->virt_addr, md->num_pages);\n' + needle)

# The generic SBSA driver uses a 32-byte FIFO and writes half a FIFO in the IRQ
# handler without checking TXFF. HG680KD's PL011 uses a 16-byte FIFO.
uart = root / 'drivers/tty/serial/amba-pl011.c'
replace_once(uart, '#include <linux/module.h>\n', '#include <linux/module.h>\n#include <linux/dmi.h>\n')
needle = '\tr = platform_get_resource(pdev, IORESOURCE_MEM, 0);\n'
replace_once(uart, needle,
             needle + '\tif (r && r->start == 0xf8b00000 && dmi_match(DMI_PRODUCT_NAME, "HG680KD")) {\n'
             '\t\tuap->fifosize = 16;\n'
             '\t\tdev_info(&pdev->dev, "WOA1: using 16-byte PL011 FIFO\\n");\n'
             '\t}\n')
PY

make_args=(-C "$build/source" O="$build/obj" ARCH=arm64 CROSS_COMPILE="$cross")
make "${make_args[@]}" KCONFIG_ALLCONFIG="$inputs/linux.config" allnoconfig
"$build/source/scripts/config" --file "$build/obj/.config" \
    --set-str INITRAMFS_SOURCE "$build/root $build/devices.list" --set-str LOCALVERSION -hg680kd-woa1
make "${make_args[@]}" olddefconfig
for option in ARM64_VA_BITS_39 EFI EFI_STUB EFI_TEST ACPI PCI ARM_GIC_V3 USB_XHCI_PLATFORM USB_HID USB_STORAGE; do
    if ! grep -qx "CONFIG_$option=y" "$build/obj/.config"; then
        echo "unsatisfied required option CONFIG_$option" >&2
        exit 1
    fi
done
for option in MMC MTD NVMEM DEVMEM; do
    if grep -Eq "^CONFIG_$option=[ym]$" "$build/obj/.config"; then
        echo "unsafe enabled option CONFIG_$option" >&2
        exit 1
    fi
done
if ! make "${make_args[@]}" -j"${JOBS:-24}" Image >"$output/linux-build.log" 2>&1; then
    tail -80 "$output/linux-build.log"
    exit 1
fi
install -m 644 "$build/obj/arch/arm64/boot/Image" "$output/woa1-linux.efi"
install -m 644 "$build/obj/.config" "$output/linux.config"
cd "$output"
sha256sum woa1-linux.efi linux.config > LINUX-SHA256SUMS
cat LINUX-SHA256SUMS
