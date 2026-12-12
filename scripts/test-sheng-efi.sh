#!/usr/bin/env bash
# 合成 ESP、Nix store 与系统 profile，保持真实文件操作和 flock。
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
# shellcheck source=nixos/scripts/sheng-efi-generations.sh
source "$repo/nixos/scripts/sheng-efi-generations.sh"
# shellcheck source=nixos/scripts/sheng-efi.sh
source "$repo/nixos/scripts/sheng-efi.sh"

fixture=$(mktemp -d)
trap 'rm -rf -- "$fixture"' EXIT
esp=$fixture/esp
state=$fixture/state
profiles=$fixture/profiles
current_system=$fixture/current-system
nix_store=$fixture/store
owner_kernel=$nix_store/00-linux-7.3.0
other_kernel=$nix_store/11-linux-7.3.0
entries=$esp/loader/entries
loader_conf=$esp/loader/loader.conf
old_esp=$fixture/old
new_esp=$fixture/new
new_entry=nixos-sheng-7.3.0-next.conf
old_manager=$old_esp/EFI/BOOT/BOOTAA64.EFI
new_manager=$new_esp/EFI/BOOT/BOOTAA64.EFI
manager=$esp/EFI/BOOT/BOOTAA64.EFI
failure_target=
pause_target=

id() { echo 0; }
findmnt() { echo '/dev/synthetic vfat'; }
blkid() { echo linux-boot; }
uname() { echo 7.3.0; }
mv() {
  if [[ ${*: -1} == "$failure_target" && -n $failure_target ]]; then
    echo "Injected mv failure: $failure_target" >&2
    return 89
  fi
  if [[ ${*: -1} == "$pause_target" && -n $pause_target ]]; then
    touch -- "$fixture/writer-paused"
    read -r < "$fixture/resume-writer"
  fi
  command mv "$@"
}

run() (
  # 在独立 Bash 中运行命令。调用者检查退出码时仍保留 errexit。
  set -euo pipefail
  trap - EXIT
  main "$@"
)
reject() {
  local expected=$1 rc=0
  shift
  bash -- "$0" fixture-action "$fixture" "$failure_target" "$@" > "$fixture/rejected.log" 2>&1 || rc=$?
  if [[ $rc != "$expected" ]]; then
    cat "$fixture/rejected.log" >&2
    efi_error "Expected exit $expected, got $rc: $*"
  fi
}

make_source() {
  local root=$1 version=$2 identity=$3 payload="EFI/NixOS/sheng-$2"
  mkdir -p -- "$root/$payload" "$root/loader/entries" "$root/EFI/BOOT"
  printf 'linux\n' > "$root/$payload/linux"
  printf 'initrd %s\n' "$version" > "$root/$payload/initrd"
  printf 'device tree\n' > "$root/$payload/sm8550-xiaomi-sheng.dtb"
  printf '%s\n' "$identity" > "$root/$payload/kernel.store-path"
  printf 'boot manager %s\n' "$version" > "$root/EFI/BOOT/BOOTAA64.EFI"
  printf 'type1\n' > "$root/loader/entries.srel"
  printf 'default nixos-sheng-%s.conf\neditor no\n' "$version" > "$root/loader/loader.conf"
  cat > "$root/loader/entries/nixos-sheng-$version.conf" <<ENTRY
title NixOS Sheng $version
version $version
options console=tty0
linux /$payload/linux
initrd /$payload/initrd
devicetree /$payload/sm8550-xiaomi-sheng.dtb
ENTRY
  write_manifest "$root" > "$root/manifest.sha256"
}

make_generation() {
  local number=$1 kernel=$2 target="$nix_store/$1-nixos-system-fixture"
  mkdir -p -- "$target"
  install -m 0755 /dev/null "$target/init"
  ln -s -- "$kernel/Image" "$target/kernel"
  ln -s -- "$target" "$profiles/system-$number-link"
}

select_profile() {
  ln -sfnT -- "system-$1-link" "$profiles/system"
}

assert_default() {
  [[ $(field default "$loader_conf") == "$1" && -f $entries/$1 ]]
}
assert_manifest() {
  cmp -- "$esp/manifest.sha256" <(write_manifest "$esp")
  (cd "$esp" && sha256sum --quiet --strict -c manifest.sha256)
  [[ $(<"$esp/ANDR/ANDROID.ENV") == 'Android profile' ]]
  [[ $(<"$esp/EFI/Community/BOOTAA64.EFI") == 'Community binary' ]]
  [[ $(<"$entries/nixos-sheng-generation-community.conf") == 'Community entry' ]]
}

if [[ ${1:-} == fixture-action ]]; then
  # 重新绑定到父进程的目录，避免在 if/|| 语境里禁用被测代码的 errexit。
  rmdir -- "$fixture"
  trap - EXIT
  fixture=$2
  esp=$fixture/esp
  state=$fixture/state
  profiles=$fixture/profiles
  current_system=$fixture/current-system
  nix_store=$fixture/store
  failure_target=$3
  shift 3
  main "$@"
  exit
fi

mkdir -p -- "$profiles" "$owner_kernel" "$other_kernel"
touch -- "$owner_kernel/Image" "$other_kernel/Image"
make_generation 1 "$owner_kernel"
make_generation 2 "$owner_kernel"
select_profile 1
ln -s -- "$profiles/system" "$current_system"
make_source "$old_esp" 7.3.0-first "$owner_kernel"
make_source "$new_esp" 7.3.0-next "$owner_kernel"
cp -a -- "$old_esp" "$esp"
mkdir -p -- "$esp/ANDR" "$esp/EFI/Community"
printf 'Android profile\n' > "$esp/ANDR/ANDROID.ENV"
printf 'Community binary\n' > "$esp/EFI/Community/BOOTAA64.EFI"
printf 'Community entry\n' > "$entries/nixos-sheng-generation-community.conf"
printf 'random seed\n' > "$esp/loader/random-seed"

run sync-generations
assert_default nixos-sheng-generation-1.conf
assert_manifest
if grep -qE 'random-seed|ANDROID\.ENV' "$esp/manifest.sha256"; then
  efi_error 'The EFI manifest covered the random seed or Android ROM profile.'
fi

for number in {3..55}; do
  make_generation "$number" "$owner_kernel"
done
ln -s -- "$nix_store/absent" "$profiles/system-56-link"
make_generation 57 "$other_kernel"
select_profile 2
rm -- "$profiles/system-1-link"
failure_target=$loader_conf reject 89 sync-generations
assert_default nixos-sheng-generation-1.conf
run sync-generations
assert_default nixos-sheng-generation-2.conf
[[ ! -e $entries/nixos-sheng-generation-1.conf ]]
[[ ! -e $entries/nixos-sheng-generation-56.conf ]]
[[ ! -e $entries/nixos-sheng-generation-57.conf ]]
[[ $(find "$entries" -name 'nixos-sheng-generation-[0-9]*.conf' | wc -l) -eq 54 ]]
assert_manifest
select_profile 3
failure_target=$esp/manifest.sha256 reject 89 sync-generations
assert_default nixos-sheng-generation-3.conf
reject 1 status
select_profile 2
run sync-generations
assert_default nixos-sheng-generation-2.conf
assert_manifest

# 同版本号的不同内核闭包无法成为 EFI 默认世代。
select_profile 57
reject 1 sync-generations
assert_default nixos-sheng-generation-2.conf
assert_manifest
cp -a -- "$new_esp" "$fixture/unlisted"
sed -i '/kernel.store-path/d' "$fixture/unlisted/manifest.sha256"
reject 1 install "$fixture/unlisted"
reject 1 install "$new_esp"
assert_default nixos-sheng-generation-2.conf
assert_manifest
select_profile 2

# 首次安装在载荷目录发布之后、条目发布之前中断。重试时复用相同内容。
failure_target=$entries/$new_entry reject 89 install "$new_esp"
assert_default nixos-sheng-generation-2.conf
[[ -d $esp/EFI/NixOS/sheng-7.3.0-next && ! -e $entries/$new_entry ]]
reject 1 status
reject 1 sync-generations
cp -a -- "$new_esp" "$fixture/changed"
printf 'changed manager\n' > "$fixture/changed/EFI/BOOT/BOOTAA64.EFI"
write_manifest "$fixture/changed" > "$fixture/changed/manifest.sha256"
reject 1 install "$fixture/changed"
# 上次 boot manager 已替换但默认项仍旧。再试时必须保留最初的备份。
failure_target=$loader_conf reject 89 install "$new_esp"
cmp -- "$manager" "$new_manager"
cmp -- "$state/previous/previous-BOOTAA64.EFI" "$old_manager"
assert_default nixos-sheng-generation-2.conf
failure_target=$entries/nixos-sheng-generation-2.conf reject 89 install "$new_esp"
assert_default "$new_entry"
run install "$new_esp"
assert_default nixos-sheng-generation-2.conf
[[ $(field linux "$entries/nixos-sheng-generation-2.conf") == /EFI/NixOS/sheng-7.3.0-next/linux ]]
assert_manifest
run install "$new_esp"
cmp -- "$state/previous/previous-BOOTAA64.EFI" "$old_manager"
run status > /dev/null

# 跨内核回退拒绝写入。同内核回退重建已清理的默认世代引用。
select_profile 57
reject 1 rollback
cmp -- "$manager" "$new_manager"
assert_manifest
select_profile 55
rm -- "$profiles/system-2-link"
failure_target=$loader_conf reject 89 rollback
assert_default nixos-sheng-generation-2.conf
reject 1 status
reject 1 install "$new_esp"
run rollback
assert_default nixos-sheng-generation-55.conf
[[ $(field linux "$entries/nixos-sheng-generation-55.conf") == /EFI/NixOS/sheng-7.3.0-first/linux ]]
[[ -f $entries/$new_entry && ! -f $entries/nixos-sheng-generation-2.conf ]]
cmp -- "$manager" "$old_manager"
assert_manifest

# 安装持锁时，异步同步、状态查询及健康标记都必须等待。
mkfifo -- "$fixture/resume-writer"
pause_target=$manager run install "$new_esp" > "$fixture/install.log" &
install_pid=$!
for _ in {1..500}; do
  [[ ! -e $fixture/writer-paused ]] || break
  kill -0 "$install_pid"
  sleep 0.01
done
[[ -e $fixture/writer-paused ]]
if flock -n "$esp/.sheng-efi-generations.lock" true; then
  efi_error 'Installer did not hold the shared ESP lock.'
fi
run sync-generations > "$fixture/sync.log" &
sync_pid=$!
run status > "$fixture/status.log" &
status_pid=$!
run mark-successful > "$fixture/marked.log" &
mark_pid=$!
printf 'continue\n' > "$fixture/resume-writer"
wait "$install_pid"
wait "$sync_pid"
wait "$status_pid"
wait "$mark_pid"
assert_default nixos-sheng-generation-55.conf
[[ $(field linux "$entries/nixos-sheng-generation-55.conf") == /EFI/NixOS/sheng-7.3.0-next/linux ]]
assert_manifest
[[ -s $state/last-boot-success && ! -e $state/pending-version ]]

# 旧版平铺配置可能指向已删除的世代，并且只有 ESP 侧 manager 备份。
command mv -- "$state" "$fixture/new-format-state"
mkdir -- "$state"
printf 'default nixos-sheng-generation-2.conf\n' > "$state/previous-loader.conf"
printf 'nixos-sheng-7.3.0-first.conf\n' > "$state/previous-payload-entry"
run rollback
assert_default nixos-sheng-generation-55.conf
cmp -- "$manager" "$old_manager"
assert_manifest

# 空 ESP 首次安装没有可回退载荷，也可重试初始化。
command mv -- "$state" "$fixture/legacy-state"
command mv -- "$esp" "$fixture/installed-esp"
mkdir -- "$esp"
failure_target=$entries/$new_entry reject 89 install "$new_esp"
run install "$new_esp"
assert_default nixos-sheng-generation-55.conf
reject 1 rollback
cmp -- "$esp/manifest.sha256" <(write_manifest "$esp")
echo 'Sheng EFI generation, install and rollback fixtures passed.'
