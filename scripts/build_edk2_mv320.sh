#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
set -eo pipefail

if (( $# != 2 )); then
    echo "Usage: $0 EDK2_CHECKOUT ARTIFACT_DIRECTORY" >&2
    exit 2
fi

root=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
edk2=$(cd -- "$1" && pwd -P)
mkdir -p -- "$2"
output=$(cd -- "$2" && pwd -P)
revision=fbe0805b2091393406952e84724188f8c1941837
if [[ $(git -C "$edk2" rev-parse HEAD) != "$revision" ]]; then
    echo "Expected EDK II edk2-stable202502 ($revision)" >&2
    exit 1
fi
: "${GCC5_AARCH64_PREFIX:=aarch64-linux-gnu-}"
: "${JOBS:=12}"
export GCC5_AARCH64_PREFIX
export SOURCE_DATE_EPOCH=1764547200
# Apply board-specific setup colors and USB storage policy outside the pinned checkout.
overlay=$(mktemp -d)
trap 'rm -rf -- "$overlay"' EXIT
cp -R -- "$edk2/MdeModulePkg/Library/CustomizedDisplayLib" "$overlay/Hg680kdDisplayLib"
cp -- "$root/edk2/Hg680kdPkg/Include/SetupColors.h" "$overlay/Hg680kdDisplayLib/Colors.h"
usb_mass="$overlay/Hg680kdUsbMassStorageDxe"
cp -R -- "$edk2/MdeModulePkg/Bus/Usb/UsbMassStorageDxe" "$usb_mass"
sed -i 's/\r$//' "$usb_mass/UsbMassImpl.c" "$usb_mass/UsbMassBoot.c"
patch --batch --fuzz=0 -d "$usb_mass" -p1 < "$root/edk2/Hg680kdPkg/UsbMassStorageReadOnly.patch"
export PACKAGES_PATH="$root/edk2:$overlay"

if [[ $(uname -s) == MSYS* ]]; then
    # Cross tools are Windows executables when using the Arm GNU package.
    export HG680KD_NATIVE_GCC_PREFIX="$GCC5_AARCH64_PREFIX"
    mkdir -p "$edk2/Build/Hg680kd/msys-tools"
    GCC5_AARCH64_PREFIX="$edk2/Build/Hg680kd/msys-tools/aarch64-none-elf-"
    for tool in gcc gcc-ar objcopy; do
        install -m 755 "$root/scripts/edk2_msys_tool.sh" "${GCC5_AARCH64_PREFIX}$tool"
    done
fi

cd -- "$edk2"
{
    printf 'Source: %s\nBuild host: %s\n' "$edk2" "$(uname -n)"
    git log -1 --format='EDK II: %H %s'
    git submodule status
    "${GCC5_AARCH64_PREFIX}gcc" --version
    gcc --version
    python3 --version
    make --version
} > "$output/build-environment.txt"

setup_edk2() {
    source ./edksetup.sh
}

options=()
platform_build=Build/Hg680kd
image=hg680kd-edk2-shell.uImage
if [[ ${HG680KD_AMI_UI:-FALSE} == TRUE ]]; then
    options+=(-D HG680KD_WOA_ROUND1=TRUE -D HG680KD_LINUX_EFISTUB=TRUE -D HG680KD_AMI_UI=TRUE)
    platform_build=Build/Hg680kdAmiUi
    image=hg680kd-edk2-ami-fullscreen.uImage
    # ConSplitter exposes only modes supported by both HDMI and COM4.
    terminal="$overlay/Hg680kdTerminalDxe"
    cp -R -- "$edk2/MdeModulePkg/Universal/Console/TerminalDxe" "$terminal"
    sed -i 's/\r$//' "$terminal/Terminal.c" "$terminal/TerminalConOut.c" "$terminal/Terminal.h" "$terminal/TerminalDxe.inf"
    patch --batch --fuzz=0 -d "$terminal" -p1 < "$root/edk2/Hg680kdPkg/TerminalSetupMode.patch"
elif [[ ${HG680KD_LINUX_EFISTUB:-FALSE} == TRUE ]]; then
    options+=(-D HG680KD_WOA_ROUND1=TRUE -D HG680KD_LINUX_EFISTUB=TRUE)
    platform_build=Build/Hg680kdLinux
    image=hg680kd-edk2-linux.uImage
elif [[ ${HG680KD_WOA_ROUND1:-FALSE} == TRUE ]]; then
    options+=(-D HG680KD_WOA_ROUND1=TRUE)
    platform_build=Build/Hg680kdWoaRound1
fi
{
    make -C BaseTools -j "$JOBS"
    setup_edk2
    build -p Hg680kdPkg/Hg680kd.dsc -a AARCH64 -t GCC5 -b DEBUG -n "$JOBS" "${options[@]}"
} 2>&1 | tee "$output/build.log"
fv="$platform_build/DEBUG_GCC5/FV"
fd="$fv/HG680KD.fd"
cp -- "$fd" "$output/HG680KD.fd"
cp -- "$fv/BOOT.Fv.map" "$output/BOOT.Fv.map"
python3 "$root/scripts/pack_edk2_mv320.py" "$fd" "$output" --name "$image"
