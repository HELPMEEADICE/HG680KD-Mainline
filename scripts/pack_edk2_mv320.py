"""Wrap the fixed-address HG680KD EDK II FD for the vendor AArch64 bootm."""

import argparse
from binascii import crc32
from hashlib import sha256
from pathlib import Path
import struct

from pack_arm64 import IH_ARCH_ARM64, IH_COMP_NONE, IH_OS_LINUX, IH_TYPE_KERNEL
from pack_arm64 import LEGACY_MAGIC, TIMESTAMP

FD_BASE = 0x02000000
FD_SIZE = 0x00400000
LOAD_ADDRESS = FD_BASE - 64
IMAGE_NAME = "hg680kd-edk2-shell.uImage"


def pack(fd):
    if len(fd) != FD_SIZE or fd[0x28:0x2C] != b"_FVH":
        raise ValueError("unexpected HG680KD firmware volume or FD length")
    if struct.unpack_from("<Q", fd, 0x20)[0] != len(fd):
        raise ValueError("firmware volume does not span the FD")
    branch = struct.unpack_from("<I", fd)[0]
    if branch >> 26 != 0x05 or not 0 < (branch & 0x03FFFFFF) * 4 < len(fd):
        raise ValueError("the FD does not start with a forward AArch64 SEC branch")

    header = bytearray(struct.pack(
        ">7I4B32s", LEGACY_MAGIC, 0, TIMESTAMP, len(fd), FD_BASE, FD_BASE,
        crc32(fd), IH_OS_LINUX, IH_ARCH_ARM64, IH_TYPE_KERNEL, IH_COMP_NONE,
        b"EDK II HG680KD RAM Shell",
    ))
    struct.pack_into(">I", header, 4, crc32(header))
    return bytes(header) + fd


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fd", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--name", default=IMAGE_NAME)
    args = parser.parse_args()

    fd = args.fd.read_bytes()
    image = pack(fd)
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / args.name).write_bytes(image)
    digest = sha256(image).hexdigest()
    (args.output / "SHA256SUMS").write_text(
        f"{digest}  {args.name}\n{sha256(fd).hexdigest()}  HG680KD.fd\n",
        encoding="ascii",
    )
    print(f"{digest}  {args.name} ({len(image)} bytes, "
          f"CRC32={crc32(image):08x}, TFTP address={LOAD_ADDRESS:#010x})")


if __name__ == "__main__":
    main()
