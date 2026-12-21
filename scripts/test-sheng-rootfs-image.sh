#!/usr/bin/env bash
# Regression fixture: image generation, raw inode ownership, extent and wrapper.
set -euo pipefail
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
helper="$repo/scripts/sheng-rootfs-image.sh"
work=$(mktemp -d)
trap 'chmod -R u+w "$work/tree" 2>/dev/null || :; rm -rf -- "$work"' EXIT
uuid=ffffffff-ffff-4fff-8fff-ffffffffffff
tree="$work/tree"
source_dir="$work/source"
image="$source_dir/rootfs.img"

mkdir -p "$source_dir" "$tree/nix/store/fixture/lib" "$tree/nix/var/nix/profiles"
echo fixture > "$tree/nix/store/fixture/lib/plugin.so"
ln -s /nix/store/fixture "$tree/nix/var/nix/profiles/system-1-link"
ln -s system-1-link "$tree/nix/var/nix/profiles/system"
ln -s /nix/store/nonexistent "$tree/nix/store/fixture/lib/absolute-link"
touch "$tree/nix-path-registration"
chmod 0444 "$tree/nix/store/fixture/lib/plugin.so"
chmod 0555 "$tree/nix/store/fixture" "$tree/nix/store/fixture/lib"
# 刻意模拟 Mobile NixOS 容量预估产生的非整块长度。
truncate -s 33554463 "$image"
(cd "$tree"; bash "$helper" create "$image" 4096 30000 "$uuid")
[[ $(stat -c '%s' "$image") == 33558528 ]]
e2fsck -fn "$image"
[[ $(LC_ALL=C dumpe2fs -h "$image" 2>/dev/null | awk '/^Filesystem volume name:/ {print $NF}') == linux ]]

assert_inode_owner() {
  local output
  output=$(LC_ALL=C debugfs -R "stat $1" "${3:-$image}" 2>/dev/null)
  [[ $(awk '/^User:/ { print $2 ":" $4 }' <<< "$output") == "$2" ]]
}
for path in / /nix /nix/store/fixture /nix/store/fixture/lib \
    /nix/store/fixture/lib/plugin.so /nix/store/fixture/lib/absolute-link \
    /nix/var/nix /nix/var/nix/profiles /nix/var/nix/profiles/system-1-link \
    /nix/var/nix/profiles/system /nix-path-registration; do
  assert_inode_owner "$path" 0:0
done
assert_inode_owner /nix/store 0:30000
[[ $(debugfs -R 'stat /nix/store/fixture/lib/plugin.so' "$image" 2>/dev/null | awk '/^Inode:/ { print $6 }') == 0444 ]]
[[ $(debugfs -R 'stat /nix/store' "$image" 2>/dev/null | awk '/^Inode:/ { print $6 }') == 01775 ]]

# Live shares the same geometry and ownership pipeline with a separate label.
live_image="$work/live.img"
live_uuid=8fe20c31-5c24-4cef-a8eb-fbdcd6c98ffa
truncate -s 33554463 "$live_image"
(cd "$tree"; bash "$helper" create "$live_image" 4096 30000 "$live_uuid" linux-live)
bash "$helper" geometry "$live_image"
e2fsck -fn "$live_image"
[[ $(LC_ALL=C dumpe2fs -h "$live_image" 2>/dev/null | awk '/^Filesystem volume name:/ {print $NF}') == linux-live ]]
[[ $(LC_ALL=C dumpe2fs -h "$live_image" 2>/dev/null | awk '/^Filesystem UUID:/ {print $NF}') == "$live_uuid" ]]
assert_inode_owner /nix/store 0:30000 "$live_image"
assert_inode_owner /nix/store/fixture/lib/plugin.so 0:0 "$live_image"

# 模拟 CI 的挂载树，验证完整递归检查包含普通文件与符号链接。
# 位置参数由 fakeroot 内部的 Bash 展开。
# shellcheck disable=SC2016
fakeroot -- bash -eu -c '
  chown -hR 0:0 "$1"
  chown 0:30000 "$1/nix/store"
  chmod 1775 "$1/nix/store"
  bash "$2" ownership "$1"
  chmod 0755 "$1/nix/store"
  if bash "$2" ownership "$1"; then
    echo "ownership check accepted bad store mode" >&2; exit 1
  fi
  chmod 1775 "$1/nix/store"
  mv "$1/nix" "$1/real-nix"
  ln -s real-nix "$1/nix"
  if bash "$2" ownership "$1"; then
    echo "ownership check accepted linked nix tree" >&2; exit 1
  fi
  rm "$1/nix"
  mv "$1/real-nix" "$1/nix"
  chown 1000:100 "$1/nix/store/fixture/lib/plugin.so"
  if bash "$2" ownership "$1"; then
    echo "ownership check accepted bad file" >&2; exit 1
  fi
  chown 0:0 "$1/nix/store/fixture/lib/plugin.so"
  chown -h 1000:100 "$1/nix/var/nix/profiles/system-1-link"
  if bash "$2" ownership "$1"; then
    echo "ownership check accepted bad symlink" >&2; exit 1
  fi
' sh "$tree" "$helper"

# 包装器无需真实 NixOS 闭包：仅替换 nix build 命令的出链动作。
mkdir "$work/bin"
printf '#!%s\n' "$(command -v bash)" > "$work/bin/nix"
cat >> "$work/bin/nix" <<'MOCK'
set -eu
while (( $# )); do
  if [[ $1 == --out-link ]]; then
    ln -sfn "$FIXTURE_SOURCE" "$2"
    exit 0
  fi
  shift
done
exit 1
MOCK
chmod +x "$work/bin/nix"
export PATH="$work/bin:$PATH" FIXTURE_SOURCE="$source_dir" FILESYSTEM_UUID="$uuid"
run_wrapper() {
  OUT_DIR="$work/$1" IMAGE_SIZE="$2" bash "$repo/build-nixos-rootfs.sh"
}
check_wrapper_output() {
  local output
  output=$(find "$work/$1" -maxdepth 1 -type f -name '*.img' -print -quit)
  [[ $(stat -c '%s' "$output") == "$2" ]]
  bash "$helper" geometry "$output"
  e2fsck -fn "$output"
  assert_inode_owner /nix/store 0:30000 "$output"
  assert_inode_owner /nix/store/fixture/lib/plugin.so 0:0 "$output"
  assert_inode_owner /nix/var/nix/profiles/system-1-link 0:0 "$output"
}
run_wrapper auto auto
check_wrapper_output auto 33558528
run_wrapper grow 50331649
check_wrapper_output grow 50335744
run_wrapper shrink 24M
check_wrapper_output shrink 25165824

# 拒绝破坏性缩容，不留下看起来可刷写的半成品。
if run_wrapper too-small 4096; then
  echo "wrapper accepted impossible shrink" >&2; exit 1
fi
[[ -z $(find "$work/too-small" -maxdepth 1 -type f -print -quit) ]]
truncate -s +4096 "$image"
if bash "$helper" geometry "$image"; then
  echo "geometry accepted a trailing whole block" >&2; exit 1
fi
truncate -s -4096 "$image"
truncate -s +31 "$image"
if run_wrapper bad-tail auto; then
  echo "wrapper accepted trailing partial block" >&2; exit 1
fi
[[ -z $(find "$work/bad-tail" -maxdepth 1 -type f -print -quit) ]]
echo "RootFS packaging regression tests passed"
