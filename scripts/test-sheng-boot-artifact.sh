#!/usr/bin/env bash
# 使用 kernel.yml 实际生成的相对路径清单，不调用 GitHub 服务。
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
verify=$repo/scripts/sheng-verify-boot-artifact.sh
version=$(sed -n 's/^[[:space:]]*version = "\([^"]*\)";/\1/p' "$repo/nixos/hardware/xiaomi-sheng/kernel/default.nix")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
printf -v sha '%040d' 1
printf -v kernel '/nix/store/%032d-linux-%s' 2 "$version"
modules="sheng-linux-$version-modules.tar.gz"
printf '%s\n' "$sha" > source-revision
printf '%s\n' "$kernel" > kernel.store-path
echo boot > boot_sheng_nixos.img
echo modules > "$modules"
sha256sum boot_sheng_nixos.img > boot.sha256
sha256sum -- * > sha256sums.txt
[[ $(bash "$verify" . "$sha") == "$kernel" ]]

reject() {
  if bash "$verify" . "$1"; then
    echo "Boot verifier accepted $2" >&2
    exit 1
  fi
}
reject "${sha%?}2" 'a different commit'
echo corrupt >> "$modules"
reject "$sha" 'changed modules'
echo modules > "$modules"
echo corrupt >> boot_sheng_nixos.img
reject "$sha" 'a changed boot image'
echo boot > boot_sheng_nixos.img
cat boot.sha256 >> sha256sums.txt
reject "$sha" 'a duplicated manifest record'
