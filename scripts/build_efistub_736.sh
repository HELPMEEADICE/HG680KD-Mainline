#!/usr/bin/env bash
set -euo pipefail

root=${HG680KD_BUILD_ROOT:-"$HOME/hg680kd-mainline"}
project=$(cd -- "$(dirname -- "$0")/.." && pwd)
seed="$root/out/arm64-7.3.6-cec-ir/clean.MydCuUeX"
initramfs="$root/out/release-arm64-7.3.6-aiao/initramfs.cpio"
work="$root/out/arm64-7.3.6-efistub"
cross="$root/source/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-"
dtb=hi3798mv320-fiberhome-hg680kd-arm64.dtb
export PATH="${cross%/*}:$root/host-tools/bin:$PATH" LC_ALL=C SOURCE_DATE_EPOCH=1764547200
export KBUILD_BUILD_TIMESTAMP='2025-12-01 00:00:00 UTC'
export KBUILD_BUILD_USER=hg680kd KBUILD_BUILD_HOST=build KBUILD_BUILD_VERSION=1

exec 9>"$root/.build-lock"
flock 9
mkdir -p "$work"
build=$(mktemp -d "$work/clean.XXXXXXXX")
linux="$build/source"
out="$build/build"
release="$build/release"
mkdir "$out" "$release"
printf 'EFI Stub release directory: %s\n' "$release"
exec 3>&2
trap 'tail -80 "$release/build.log" >&3' ERR
{
    test -z "$(find "$out" -mindepth 1 -print -quit)"
    printf 'Empty kernel output directory: %s\n' "$out"
    test "$("${cross}gcc" -dumpfullversion)" = 14.2.0
    "${cross}gcc" --version
    printf '%s  %s\n' \
        34a3224bba3830022ba16093a60b90145d9913a22b34e2f9d64e679173804ca6 "$seed/release/boot.img" \
        1436edc4f2812b91e40543068d8ed0c438942bf897e5318e76c08953ac4dbb54 "$seed/build/.config" \
        5648ec6c7afdb59f41497c79f6156619b6728b191b3e153cdf50c7dc6f054677 "$seed/release/cec-ir.dtb" \
        9fdac261df51a48e37d600c9c8587a94b25d1cb37fdebb1f3c2e37c5c353a4e5 "$initramfs" | sha256sum -c -
    cp -a --reflink=auto "$seed/source" "$linux"
    patch --batch --fuzz=0 -d "$linux" -p1 < "$project/patches/0023-drm-hi3798mv320-efi-gop-handoff.patch"

    cp "$seed/build/.config" "$out/.config"
    "$linux/scripts/config" --file "$out/.config" \
        --enable EFI --enable EFI_STUB --enable EFI_GENERIC_STUB --enable EFI_ARMSTUB_DTB_LOADER \
        --enable DMI --enable SYSFB_SIMPLEFB --enable DRM_SIMPLEDRM \
        --disable CMDLINE_FORCE --enable CMDLINE_FROM_BOOTLOADER \
        --disable ACPI --disable MODULES --disable MMC --disable MTD --disable USB_STORAGE --disable USB_UAS \
        --set-str LOCALVERSION '-hg680kd-arm64-efistub'
    kernel=(make -C "$linux" O="$out" ARCH=arm64 CROSS_COMPILE="$cross")
    "${kernel[@]}" olddefconfig
    for symbol in EFI EFI_STUB EFI_GENERIC_STUB EFI_ARMSTUB_DTB_LOADER DMI SYSFB_SIMPLEFB \
        DRM_SIMPLEDRM FRAMEBUFFER_CONSOLE CMDLINE_FROM_BOOTLOADER BLK_DEV_INITRD KVM WERROR \
        DRM_HI3798MV320_VDP DRM_LIMA CEC_CORE CEC_NOTIFIER RC_CORE LIRC IR_NEC_DECODER \
        IR_HI3798MV320 INPUT_EVDEV SND_HI3798MV320_AIAO VIDEO_HI3798MV320_VDEC \
        VIDEO_HI3798MV320_JPGD VIDEO_HI3798MV320_VENC; do
        grep -qx "CONFIG_$symbol=y" "$out/.config"
    done
    if grep -qE '^CONFIG_(CMDLINE_FORCE|ACPI|MODULES|MMC|MTD|USB_STORAGE|USB_UAS)=[ym]$' "$out/.config"; then
        exit 1
    fi
    "$linux/scripts/diffconfig" "$seed/build/.config" "$out/.config" | tee "$release/kernel-config.diff"
    "${kernel[@]}" -j"${JOBS:-32}" Image scripts_dtc
    grep -qx '7.3.6-hg680kd-arm64-efistub' "$out/include/config/kernel.release"

    "$out/scripts/dtc/dtc" -I dts -O dtb -o "$release/$dtb" "$seed/build/hdmi-drm.pp.dts"
    cmp "$seed/release/cec-ir.dtb" "$release/$dtb"
    cp "$out/.config" "$release/kernel.config"
    cp "$out/arch/arm64/boot/Image" "$release/Image.efi"
    "${cross}objdump" -f -p "$release/Image.efi" > "$release/Image.efi.pe.txt"
    grep -q 'file format pei-aarch64' "$release/Image.efi.pe.txt"
    grep -q '(EFI application)' "$release/Image.efi.pe.txt"
} >"$release/build.log" 2>&1
trap - ERR
if grep -iEn '(^|[[:space:]])warning[: (]' "$release/build.log"; then
    exit 1
fi
cd "$release"
sha256sum Image.efi "$dtb" kernel.config > SHA256SUMS
sha256sum -c SHA256SUMS
