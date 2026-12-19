#!/usr/bin/env bash
# 提取和发布使用相同的文件清单，禁止按附件提供的路径读取宿主文件。
set -euo pipefail

die() { echo "Boot artifact: $*" >&2; exit 1; }
[[ $# == 2 && $2 =~ ^[0-9a-f]{40}$ ]] || die "usage: $0 ARTIFACT_DIR COMMIT_SHA"
version=$(sed -n 's/^[[:space:]]*version = "\([^"]*\)";/\1/p' \
  "$(dirname "$0")/../nixos/hardware/xiaomi-sheng/kernel/default.nix")
[[ $version =~ ^[A-Za-z0-9._+-]+$ ]] || die "invalid source kernel version"

cd -- "$1"
files=(boot.sha256 boot_sheng_nixos.img kernel.store-path "sheng-linux-$version-modules.tar.gz" source-revision)
for file in "${files[@]}" sha256sums.txt; do
  [[ -f $file && -s $file && ! -L $file ]] || die "missing or invalid $file"
done
printf '%s\n' "$2" | cmp -s - source-revision || die "source revision mismatch"
kernel=$(cat kernel.store-path)
[[ $kernel =~ ^/nix/store/[0-9a-z]{32}-linux-([A-Za-z0-9._+-]+)$ && ${BASH_REMATCH[1]} == "$version" ]] ||
  die "kernel identity mismatch"
sha256sum boot_sheng_nixos.img | cmp -s - boot.sha256 || die "boot checksum mismatch"
sha256sum -- "${files[@]}" | LC_ALL=C sort | cmp -s - <(LC_ALL=C sort sha256sums.txt) ||
  die "checksum manifest mismatch"
printf '%s\n' "$kernel"
