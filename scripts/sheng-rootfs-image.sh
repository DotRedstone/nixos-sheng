#!/usr/bin/env bash
# ---
# Module: Sheng RootFS Image
# Description: Creates and checks raw ext4 rootfs images and their mounted ownership.
# Scope: Script
# ---
set -euo pipefail

die() {
  echo "ERROR: $*" >&2
  exit 1
}

align_4k() {
  echo "$(( ($1 + 4095) / 4096 * 4096 ))"
}

# 输出有效文件系统块数；拒绝不完整或不是 4 KiB ext4 的镜像。
fs_blocks() {
  local geometry blocks block_size
  geometry=$(LC_ALL=C dumpe2fs -h "$1" 2>/dev/null | awk -F: '
    /^Block count:/ { count = $2 }
    /^Block size:/ { size = $2 }
    END { printf "%.0f %.0f\n", count + 0, size + 0 }
  ')
  read -r blocks block_size <<< "$geometry"
  [[ $blocks =~ ^[1-9][0-9]*$ && $block_size == 4096 ]] ||
    die "invalid ext4 geometry: $1 ($geometry)"
  echo "$blocks"
}

check_geometry() {
  local image=$1 bytes blocks
  bytes=$(stat -c %s -- "$image")
  blocks=$(fs_blocks "$image")
  (( bytes % 4096 == 0 && bytes == blocks * 4096 )) ||
    die "image length $bytes does not match ext4 extent $(( blocks * 4096 )): $image"
  echo "RootFS geometry OK: $bytes bytes ($blocks blocks)"
}

create_image() {
  local image=$1 block_size=$2 store_gid=$3 uuid=$4 label=${5:-linux}
  [[ $block_size == 4096 ]] || die "unsupported rootfs block size: $block_size"
  [[ -d nix/store && ! -L nix/store ]] || die "missing staging nix/store"

  # Mobile NixOS 的容量估算加入百分比开销后可能不是整块。
  truncate -s "$(align_4k "$(stat -c %s -- "$image")")" "$image"

  # mkfs.ext4 -d 读取源树的 inode 属主。fakeroot 将 chown 和 mkfs 放在
  # 同一个会话中，避免把宿主构建用户写入镜像，也不需要真实 root 权限。
  # 使用 e2fsprogs 自带的假时间，避免叠加两套 LD_PRELOAD。
  # 位置参数由 fakeroot 内部的 Bash 展开。
  # shellcheck disable=SC2016
  fakeroot -- bash -eu -c '
    chown -hR 0:0 .
    chown 0:"$2" nix/store
    chmod 1775 nix/store
    E2FSPROGS_FAKE_TIME=1 exec mkfs.ext4 -F -b 4096 -e remount-ro -m 0 \
      -O metadata_csum,64bit,dir_index,extent,flex_bg,huge_file,extra_isize,dir_nlink \
      -E root_owner=0:0,lazy_itable_init=0,lazy_journal_init=0 \
      -L "$4" -U "$3" -d . "$1"
  ' sh "$image" "$store_gid" "$uuid" "$label"
  check_geometry "$image"
}

resize_image() (
  local image=$1 requested=$2 probe target current
  [[ $requested =~ ^[0-9]+([KkMGTPEZY](B|iB)?)?$ ]] ||
    die "IMAGE_SIZE must be an absolute byte size or GNU size suffix: $requested"
  probe=$(mktemp)
  trap 'rm -f -- "$probe"' EXIT
  truncate -s "$requested" "$probe"
  target=$(align_4k "$(stat -c %s -- "$probe")")
  (( target > 0 )) || die "IMAGE_SIZE must be positive"
  check_geometry "$image"
  current=$(stat -c %s -- "$image")
  (( target != current )) || exit 0

  e2fsck -fn "$image"
  # 缩容必须先缩文件系统，再调整文件大小；不能先截断有效数据。
  if (( target > current )); then
    truncate -s "$target" "$image"
  else
    e2fsck -fy "$image"
  fi
  resize2fs "$image" "$(( target / 4096 ))"
  truncate -s "$target" "$image"
  check_geometry "$image"
)

check_ownership() {
  local root=$1 store_gid=${2:-30000} path expected actual bad
  # find -P 不跟随起始路径的符号链接，必须先确认递归检查的根。
  [[ -d $root/nix && ! -L $root/nix ]] || die "invalid rootfs Nix directory"
  for path in / /nix /nix/store /nix/var/nix /nix/var/nix/profiles \
      /nix/var/nix/profiles/system-1-link /nix/var/nix/profiles/system \
      /nix-path-registration; do
    expected=0:0
    [[ $path != /nix/store ]] || expected="0:$store_gid"
    actual=$(stat -c '%u:%g' -- "$root$path") ||
      die "missing rootfs path: $path"
    [[ $actual == "$expected" ]] ||
      die "invalid owner $actual for $path (expected $expected)"
  done
  [[ -d $root/nix/store && ! -L $root/nix/store ]] ||
    die "invalid rootfs store directory"
  [[ $(stat -c %a -- "$root/nix/store") == 1775 ]] || die "invalid rootfs store mode"
  [[ -n $(find "$root/nix/store" -mindepth 1 -maxdepth 1 -print -quit) ]] ||
    die "empty rootfs store"
  # 不跟随符号链接（包括 profile 和 store 中的绝对链接）。
  bad=$(find -P "$root/nix" -xdev ! -path "$root/nix/store" \
    \( ! -uid 0 -o ! -gid 0 \) -printf '%U:%G %p\n' -quit)
  [[ -z $bad ]] || die "invalid Nix tree owner: $bad"
  echo "RootFS Nix ownership OK (root:root, store root:$store_gid)"
}

case "${1:-}" in
  create) [[ $# == 5 || $# == 6 ]] || die "create IMAGE BLOCK_SIZE STORE_GID UUID [LABEL]"; shift; create_image "$@" ;;
  geometry) [[ $# == 2 ]] || die "geometry IMAGE"; check_geometry "$2" ;;
  resize) [[ $# == 3 ]] || die "resize IMAGE SIZE"; resize_image "$2" "$3" ;;
  ownership) [[ $# == 2 || $# == 3 ]] || die "ownership MOUNTED_ROOT [STORE_GID]"; shift; check_ownership "$@" ;;
  *) die "usage: $0 {create|geometry|resize|ownership} ..." ;;
esac
