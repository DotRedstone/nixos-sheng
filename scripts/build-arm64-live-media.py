#!/usr/bin/env python3
"""Build a GPT ARM64 Live disk image from a checked, paired EFI/ext4 bundle."""

import argparse
import ctypes
import gzip
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import struct
import subprocess
import sys
import tempfile
import uuid

MIB = 1024 * 1024
SECTOR = 512
BLOCK = 4096
ESP_TYPE = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B"
ROOT_TYPE = "0FC63DAF-8483-4772-8E79-3D69D8477DE4"
IMAGE_NAME = "arm64-live.img"
BUNDLE_SUMS = "sha256sums.txt"
TOOLS_ENV = {
    **{key: value for key, value in os.environ.items() if not key.startswith("MTOOLS")},
    "LC_ALL": "C",
    "TZ": "UTC",
    "SOURCE_DATE_EPOCH": "946684800",
    "MTOOLSRC": "/dev/null",
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def command(*args, cwd=None):
    result = subprocess.run(args, cwd=cwd, env=TOOLS_ENV, capture_output=True)
    if result.returncode:
        detail = (result.stderr + result.stdout).decode(errors="replace").strip()
        raise ValueError(f"{args[0]} failed: {detail}")
    return result.stdout


def sha256_file(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def read_bundle(bundle, names):
    for name in (*names, BUNDLE_SUMS):
        require((bundle / name).is_file(), f"{name}: expected a regular input file")

    expected = {}
    for line in (bundle / BUNDLE_SUMS).read_text(encoding="ascii").splitlines():
        match = re.fullmatch(r"([a-f0-9]{64}) [ *]([a-z0-9._-]+)", line)
        require(match is not None, "malformed input SHA-256 manifest")
        digest, name = match.groups()
        require(name in names and name not in expected, f"unexpected manifest entry: {name}")
        expected[name] = digest
    require(expected.keys() == set(names), "incomplete input SHA-256 manifest")

    for name, digest in expected.items():
        require(sha256_file(bundle / name) == digest, f"{name}: input SHA-256 mismatch")
    return expected


def check_efi(path):
    with path.open("rb") as stream:
        dos = stream.read(64)
        require(len(dos) == 64 and dos.startswith(b"MZ"), f"{path.name}: missing MZ header")
        offset, = struct.unpack_from("<I", dos, 60)
        require(offset >= 64, f"{path.name}: invalid PE header offset")
        stream.seek(offset)
        pe = stream.read(94)
    require(len(pe) == 94 and pe[:6] == b"PE\0\0\x64\xaa",
            f"{path.name}: expected AArch64 PE/COFF")
    sections, = struct.unpack_from("<H", pe, 6)
    optional_size, characteristics = struct.unpack_from("<HH", pe, 20)
    magic, = struct.unpack_from("<H", pe, 24)
    subsystem, = struct.unpack_from("<H", pe, 92)
    require(magic == 0x20B and subsystem == 10 and characteristics & 2
            and sections > 0 and optional_size >= 112
            and offset + 24 + optional_size + 40 * sections <= path.stat().st_size,
            f"{path.name}: expected a complete PE32+ EFI application header")


def check_boot_inputs(bundle, boot_names, partuuid):
    boot_manager, kernel, initrd, dtb = (bundle / name for name in boot_names)
    check_efi(boot_manager)
    check_efi(kernel)
    with gzip.open(initrd, "rb") as stream:
        require(stream.read(6) in (b"070701", b"070702"), "initrd: expected gzip newc cpio")
    command("gzip", "-t", initrd)
    entries = command("bsdtar", "-tf", initrd).splitlines()
    require(b"init" in entries or b"./init" in entries, "initrd: missing /init")

    with dtb.open("rb") as stream:
        header = stream.read(40)
    require(len(header) == 40, f"{dtb.name}: truncated FDT header")
    magic, size = struct.unpack_from(">II", header)
    require(magic == 0xd00dfeed and size == dtb.stat().st_size, f"{dtb.name}: invalid FDT size or magic")
    require(command("fdtget", "-t", "s", dtb, "/", "compatible").strip(),
            f"{dtb.name}: missing board compatible")
    octets = command("fdtget", "-t", "bx", dtb, "/chosen", "bootargs").split()
    bootargs = bytes(int(octet, 16) for octet in octets)
    require(re.fullmatch(rb"[ -~]{1,2047}\0", bootargs)
            and b"'" not in bootargs and b"\\" not in bootargs,
            f"{dtb.name}: expected one ASCII kernel command line")
    args = bootargs[:-1].decode("ascii")
    roots = [word for word in shlex.split(args) if word.startswith("root=")]
    require(roots == [f"root=PARTUUID={partuuid}"],
            f"{dtb.name}: expected exactly root=PARTUUID={partuuid} in /chosen/bootargs")
    return args


def check_rootfs(rootfs, payload, payload_hashes, scratch):
    require(command("blkid", "-p", "-o", "value", "-s", "TYPE", rootfs).strip() == b"ext4",
            "rootfs.img: expected ext4")
    superblock = command("dumpe2fs", "-h", rootfs)
    block_size = re.search(rb"^Block size:\s+([0-9]+)$", superblock, re.MULTILINE)
    block_count = re.search(rb"^Block count:\s+([0-9]+)$", superblock, re.MULTILINE)
    require(block_size and block_count and int(block_size[1]) == BLOCK
            and int(block_count[1]) * BLOCK == rootfs.stat().st_size,
            "rootfs.img: expected an exact 4 KiB ext4 filesystem image")
    command("e2fsck", "-fn", rootfs)

    # Match the payload embedded by the rootfs producer before grouping
    # individually valid files into a bootable set.
    for name, digest in payload_hashes.items():
        destination = scratch / name
        command("debugfs", "-R", f"dump {payload}/{name} {name}", rootfs, cwd=scratch)
        require(destination.is_file() and sha256_file(destination) == digest,
                f"rootfs.img: embedded {name} does not match the EFI payload")
        destination.unlink()


def aligned(value, alignment):
    return (value + alignment - 1) // alignment * alignment


def make_esp(scratch, bundle, boot_names, boot_args, esp_size, volume_id):
    boot_manager, kernel, initrd, dtb = boot_names
    files = {
        "EFI/BOOT/BOOTAA64.EFI": bundle / boot_manager,
        "EFI/LIVE/linux.efi": bundle / kernel,
        "EFI/LIVE/initrd": bundle / initrd,
        "EFI/LIVE/board.dtb": bundle / dtb,
        "loader/loader.conf": scratch / "loader.conf",
        "loader/entries/arm64-live.conf": scratch / "arm64-live.conf",
    }
    files["loader/loader.conf"].write_text(
        "default arm64-live.conf\ntimeout 0\neditor no\n", encoding="ascii"
    )
    files["loader/entries/arm64-live.conf"].write_text(
        "title ARM64 Live\narchitecture aa64\nlinux /EFI/LIVE/linux.efi\n"
        f"initrd /EFI/LIVE/initrd\ndevicetree /EFI/LIVE/board.dtb\noptions {boot_args}\n",
        encoding="ascii",
    )
    esp = scratch / "esp.img"
    with esp.open("xb") as stream:
        stream.truncate(esp_size)

    command("mkfs.fat", "--invariant", "-F", "32", "-S", str(SECTOR), "-n", "LIVE_EFI",
            "-i", volume_id, "-h", str(MIB // SECTOR), esp)
    command("mmd", "-i", esp, "::/EFI", "::/EFI/BOOT", "::/EFI/LIVE", "::/loader", "::/loader/entries")
    for dest, path in files.items():
        command("mcopy", "-i", esp, path, f"::/{dest}")
    command("fsck.fat", "-vn", esp)
    return esp, files


def copy_partition(image, path, offset):
    command("dd", f"if={path}", f"of={image}", f"bs={BLOCK}", f"seek={offset // BLOCK}",
            "iflag=fullblock", "conv=notrunc,sparse", "status=none")


def verify_disk(image, disk_uuid, partitions, esp_files, input_hashes):
    verification = command("sgdisk", "--verify", image)
    require(b"No problems found." in verification, "final image: GPT verification failed")
    table = json.loads(command("sfdisk", "--json", image))["partitiontable"]
    require(table["label"] == "gpt" and table["sectorsize"] == SECTOR
            and uuid.UUID(table["id"]) == disk_uuid and len(table["partitions"]) == 2,
            "final image: incorrect disk geometry or identity")
    for actual, expected in zip(table["partitions"], partitions, strict=True):
        start, size, kind, partuuid, name = expected
        require((actual["start"], actual["size"], actual["type"], uuid.UUID(actual["uuid"]), actual["name"])
                == (start // SECTOR, size // SECTOR, kind, partuuid, name),
                "final image: partition geometry or identity mismatch")

    esp = f"{image.name}@@{partitions[0][0]}"
    for destination, source in esp_files.items():
        digest = input_hashes[source.name] if destination.startswith("EFI/") else sha256_file(source)
        with subprocess.Popen(
            ["mtype", "-i", esp, f"::/{destination}"], cwd=image.parent, env=TOOLS_ENV, stdout=subprocess.PIPE
        ) as process:
            actual = hashlib.file_digest(process.stdout, "sha256").hexdigest()
            require(process.wait() == 0 and actual == digest, f"final image: FAT readback mismatch for {destination}")

    root_offset, root_size, *_ = partitions[1]
    digest = hashlib.sha256()
    with image.open("rb") as stream:
        stream.seek(root_offset)
        remaining = root_size
        while remaining:
            chunk = stream.read(min(remaining, MIB))
            require(chunk, "final image: truncated root partition")
            digest.update(chunk)
            remaining -= len(chunk)
    require(digest.hexdigest() == input_hashes["rootfs.img"], "final image: rootfs readback mismatch")


def publish_directory(staged, output):
    # Linux renameat2 keeps the three output files atomic and also protects
    # against another writer creating the target after the initial check.
    rename = getattr(ctypes.CDLL(None, use_errno=True), "renameat2", None)
    require(rename is not None, "atomic publication requires Linux renameat2")
    rename.argtypes = [ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_uint]
    at_fdcwd, rename_noreplace = -100, 1
    if rename(at_fdcwd, os.fsencode(staged), at_fdcwd, os.fsencode(output), rename_noreplace) != 0:
        error = ctypes.get_errno()
        raise OSError(error, os.strerror(error), output)


def build(args):
    output = args.output.absolute()
    require(not os.path.lexists(output), f"output already exists: {output}")
    # Normalize the parent only, so a dangling output symlink is never followed.
    output = output.parent.resolve(strict=True) / output.name
    bundle = args.bundle.resolve(strict=True)
    require(re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._+-]{0,127}", args.source_revision),
            "source revision must be a nonempty token of up to 128 characters")
    require(re.fullmatch(r"/(?:[a-zA-Z0-9_-]+/)*[a-zA-Z0-9_-]+", args.embedded_payload),
            "embedded payload must be an absolute path without spaces or dot components")
    require(re.fullmatch(r"[a-z0-9][a-z0-9_-]*\.dtb", args.dtb_name), "invalid DTB input name")
    require(args.root_partuuid.int != 0, "root PARTUUID cannot be nil")
    require(re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]{0,35}", args.root_name),
            "invalid GPT root partition name")

    boot_names = ("bootaa64.efi", "linux.efi", "initrd", args.dtb_name)
    names = (*boot_names, "rootfs.img")
    rootfs = bundle / "rootfs.img"
    input_hashes = read_bundle(bundle, names)
    boot_args = check_boot_inputs(bundle, boot_names, args.root_partuuid)
    boot_size = sum((bundle / name).stat().st_size for name in boot_names)
    esp_size = max(64 * MIB, aligned(boot_size + 16 * MIB, MIB))
    root_offset = MIB + esp_size
    root_size = rootfs.stat().st_size
    minimum = aligned(root_offset + root_size, MIB) + MIB
    image_size = minimum if args.size_mib is None else args.size_mib * MIB
    require(image_size >= minimum, f"image too small: need at least {minimum // MIB} MiB")

    disk_uuid = uuid.uuid5(args.root_partuuid, "arm64-live-disk-v1")
    esp_uuid = uuid.uuid5(args.root_partuuid, "arm64-live-esp-v1")
    partitions = [
        (MIB, esp_size, ESP_TYPE, esp_uuid, "EFI System"),
        (root_offset, root_size, ROOT_TYPE, args.root_partuuid, args.root_name),
    ]
    with tempfile.TemporaryDirectory(prefix=".arm64-live-", dir=output.parent) as tmp:
        scratch = Path(tmp)
        staged = scratch / "output"
        staged.mkdir()
        check_rootfs(rootfs, args.embedded_payload,
                     {name: input_hashes[name] for name in boot_names[1:]}, scratch)
        esp, files = make_esp(scratch, bundle, boot_names, boot_args, esp_size, esp_uuid.hex[:8])
        image = staged / IMAGE_NAME
        with image.open("xb") as stream:
            stream.truncate(image_size)
        command(
            "sgdisk", "--clear", "--set-alignment=1", f"--disk-guid={disk_uuid}",
            *(
                option
                for number, (start, size, kind, partuuid, name) in enumerate(partitions, 1)
                for option in (
                    f"--new={number}:{start // SECTOR}:{(start + size) // SECTOR - 1}",
                    f"--typecode={number}:{kind}",
                    f"--partition-guid={number}:{partuuid}",
                    f"--change-name={number}:{name}",
                )
            ),
            image,
        )
        copy_partition(image, esp, MIB)
        copy_partition(image, rootfs, root_offset)
        verify_disk(image, disk_uuid, partitions, files, input_hashes)

        revision = staged / "source-revision.txt"
        revision.write_text(args.source_revision + "\n", encoding="ascii")
        (staged / BUNDLE_SUMS).write_text(
            "".join(f"{sha256_file(path)}  {path.name}\n" for path in (image, revision)),
            encoding="ascii",
        )
        publish_directory(staged, output)
    print(f"{output / IMAGE_NAME} ({image_size // MIB} MiB, root PARTUUID={args.root_partuuid})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bundle", type=Path, required=True,
                        help="directory with bootaa64.efi, linux.efi, initrd, DTB, rootfs.img and sha256sums.txt")
    parser.add_argument("--output", type=Path, required=True, help="new directory for image and manifests")
    parser.add_argument("--source-revision", required=True)
    parser.add_argument("--root-partuuid", type=uuid.UUID, required=True)
    parser.add_argument("--embedded-payload", required=True, help="path inside ext4 containing the kernel, DTB and initrd")
    parser.add_argument("--dtb-name", default="board.dtb")
    parser.add_argument("--root-name", default="live-root", help="GPT root partition label")
    parser.add_argument("--size-mib", type=int, help="size of the whole image in MiB")
    args = parser.parse_args()
    try:
        build(args)
    except (ValueError, OSError, EOFError) as error:
        parser.exit(1, f"build-arm64-live-media: {error}\n")


if __name__ == "__main__":
    main()
