#!/usr/bin/env bash
set -euo pipefail

packer="${1:-build-arm64-live-media}"
fixture_output="${2:-}"
test_dir="$(mktemp -d)"
trap 'rm -rf "$test_dir"' EXIT
cd "$test_dir"
mkdir -p bundle tree/boot/live-payload cpio-tree
root_uuid=9a962c60-6d4f-4174-bb48-3c00c18bc5dd
source_revision=synthetic-fixture

# Minimal PE headers and a dummy init are enough to exercise packaging.
# No file in this fixture is intended to boot.
python3 - <<'PY'
from pathlib import Path
import struct

pe = bytearray(1024)
pe[:2] = b"MZ"
struct.pack_into("<I", pe, 60, 128)
struct.pack_into("<4sHH12xHH", pe, 128, b"PE\0\0", 0xaa64, 1, 240, 0x202)
struct.pack_into("<H", pe, 152, 0x20b)
struct.pack_into("<H", pe, 220, 10)
Path("bundle/bootaa64.efi").write_bytes(pe)
pe[-1] = 1
Path("bundle/linux.efi").write_bytes(pe)
PY
printf '#!/bin/sh\nexit 1\n' > cpio-tree/init
chmod +x cpio-tree/init
(cd cpio-tree && printf 'init\n' | cpio --quiet -o -H newc | gzip -n) > bundle/initrd
cat > board.dts <<DTS
/dts-v1/;
/ {
  compatible = "example,live-test";
  chosen { bootargs = "root=PARTUUID=$root_uuid rootwait"; };
};
DTS
dtc -I dts -O dtb -o bundle/board.dtb board.dts
cp bundle/{linux.efi,initrd,board.dtb} tree/boot/live-payload/
truncate -s 32M bundle/rootfs.img
mkfs.ext4 -q -F -b 4096 -d tree bundle/rootfs.img

write_manifest() {
  (cd bundle && sha256sum bootaa64.efi linux.efi initrd board.dtb rootfs.img > sha256sums.txt)
}

build() {
  "$packer" --bundle bundle --output "$1" --source-revision "$source_revision" \
    --root-partuuid "$root_uuid" --embedded-payload /boot/live-payload "${@:2}"
}

rejects() {
  local message="$1" output="$2"
  shift 2
  if build "$output" "$@" > rejected.log 2>&1; then
    echo "unexpected build success for: $message" >&2
    exit 1
  fi
  grep -F "$message" rejected.log
  if [[ "$output" != existing* ]]; then
    test ! -e "$output"
  fi
}

write_manifest
build valid
# DOS last-write timestamps have two-second resolution.
sleep 2
build repeat
cmp valid/arm64-live.img repeat/arm64-live.img
cmp valid/sha256sums.txt repeat/sha256sums.txt
(cd valid && sha256sum --strict --check sha256sums.txt)
[[ "$(cat valid/source-revision.txt)" == "$source_revision" ]]
if [[ -n "$fixture_output" ]]; then
  build "$fixture_output"
fi

python3 - "$root_uuid" <<'PY'
import json
from pathlib import Path
import subprocess
import sys

image = Path("valid/arm64-live.img")
table = json.loads(subprocess.check_output(["sfdisk", "--json", image]))["partitiontable"]
esp, root = table["partitions"]
sector = table["sectorsize"]
assert table["label"] == "gpt" and sector == 512
assert esp["start"] * sector == 1024 * 1024
assert root["start"] == esp["start"] + esp["size"]
assert all((p["start"] * sector) % (1024 * 1024) == 0 for p in (esp, root))
assert root["name"] == "live-root" and root["uuid"].lower() == sys.argv[1]
assert root["size"] * sector == Path("bundle/rootfs.img").stat().st_size
with image.open("rb") as file:
    file.seek(root["start"] * sector)
    Path("readback.ext4").write_bytes(file.read(root["size"] * sector))
PY
sgdisk --verify valid/arm64-live.img | grep -F 'No problems found.'
mtype -i 'valid/arm64-live.img@@1048576' ::/EFI/BOOT/BOOTAA64.EFI | cmp - bundle/bootaa64.efi
mtype -i 'valid/arm64-live.img@@1048576' ::/EFI/LIVE/BOARD.DTB | cmp - bundle/board.dtb
mtype -i 'valid/arm64-live.img@@1048576' ::/loader/entries/arm64-live.conf \
  | grep -Fx "options root=PARTUUID=$root_uuid rootwait"
cmp readback.ext4 bundle/rootfs.img
e2fsck -fn readback.ext4
dumpe2fs -h readback.ext4 2>/dev/null | grep -E '^Block size:[[:space:]]+4096$'
rejects 'image too small' undersized --size-mib 90

mkdir existing
printf sentinel > existing/untouched
printf sentinel > existing.img
mkfifo existing-fifo
ln -s missing-target existing-symlink
rejects 'output already exists' existing
rejects 'output already exists' existing.img
rejects 'output already exists' existing-fifo
rejects 'output already exists' existing-symlink
[[ "$(cat existing/untouched)" == sentinel ]]
[[ "$(cat existing.img)" == sentinel ]]
[[ -p existing-fifo && -L existing-symlink && ! -e missing-target ]]

echo '../bad' >> bundle/sha256sums.txt
rejects 'malformed input SHA-256 manifest' bad-manifest
write_manifest
cp bundle/bootaa64.efi good-efi
printf '\x64\x86' | dd of=bundle/bootaa64.efi bs=1 seek=132 conv=notrunc status=none
rejects 'input SHA-256 mismatch' hash-mismatch
write_manifest
rejects 'expected AArch64 PE/COFF' wrong-arch
mv good-efi bundle/bootaa64.efi

cp bundle/board.dtb good-dtb
fdtput -t s bundle/board.dtb /chosen bootargs 'root=PARTLABEL=linux-live rootwait'
write_manifest
rejects 'expected exactly root=PARTUUID' wrong-partlabel
fdtput -t s bundle/board.dtb /chosen bootargs "root=PARTUUID=$root_uuid root=PARTLABEL=linux-live"
write_manifest
rejects 'expected exactly root=PARTUUID' duplicate-root
fdtput -t s bundle/board.dtb /chosen bootargs "ignored=\"value root=PARTUUID=$root_uuid end\""
write_manifest
rejects 'expected exactly root=PARTUUID' quoted-root
mv good-dtb bundle/board.dtb

cp bundle/initrd good-initrd
printf 'bad gzip' > bundle/initrd
write_manifest
rejects 'Not a gzipped file' bad-initrd
printf '#!/bin/sh\nexit 2\n' > cpio-tree/init
(cd cpio-tree && printf 'init\n' | cpio --quiet -o -H newc | gzip -n) > bundle/initrd
write_manifest
rejects 'embedded initrd does not match' mixed-bundle
mv good-initrd bundle/initrd

truncate -s 31M bundle/rootfs.img
write_manifest
rejects 'expected an exact 4 KiB ext4' truncated-root
