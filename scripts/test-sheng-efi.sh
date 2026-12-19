#!/usr/bin/env bash
# 合成 ESP、Nix store 与系统 profile，保持真实文件操作和 flock。
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
# shellcheck source=nixos/scripts/sheng-efi-generations.sh
source "$repo/nixos/scripts/sheng-efi-generations.sh"
# shellcheck source=nixos/scripts/sheng-efi.sh
source "$repo/nixos/scripts/sheng-efi.sh"

optional_helper=$repo/nixos/scripts/sheng-efi-optional.py
stage_helper=$repo/nixos/scripts/sheng-efi-stage.py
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
stat() {
  if [[ $1 == -f && -f $fixture/space ]]; then
    cat "$fixture/space"
  else
    command stat "$@"
  fi
}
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
  if [[ $1 == standalone ]]; then
    # 使用独立 CLI 的真实入口，仅替换固定 store 路径和宿主机检测。
    export -f id findmnt blkid
    ln -sfnT -- "$stage_helper" "$fixture/sheng-efi-stage.py"
    sed -e "s|^  nix_store=/nix/store$|  nix_store=$nix_store|" \
        -e "s|^  state=/var/lib/sheng-efi$|  state=$state|" \
      "$repo/nixos/scripts/sheng-efi-generations.sh" > "$fixture/standalone"
    exec bash "$fixture/standalone" "$esp" "$profiles"
  fi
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

# 社区文件由维护者核对后显式纳入基线。
write_manifest "$esp" > "$esp/manifest.sha256"
run sync-generations
bash -- "$0" fixture-action "$fixture" "" standalone
assert_default nixos-sheng-generation-1.conf
assert_manifest
if grep -qE 'random-seed|ANDROID\.ENV' "$esp/manifest.sha256"; then
  efi_error 'The EFI manifest covered the random seed or Android ROM profile.'
fi

# 旧安装器与当前同步器的半成品都只允许在锁内、创建本轮暂存之前回收。
legacy=$esp/.sheng-efi-stage-7.1.8-0123456789abcdef-4123456
recent=$esp/.sheng-efi-stage.A2b3C4d5
make_source "$legacy" 7.1.8-0123456789abcdef "$owner_kernel"
mkdir -p "$recent/generations"
cp "$entries/nixos-sheng-generation-1.conf" "$recent/generations/"
cp "$esp/manifest.sha256" "$fixture/intact"
run status > "$fixture/status"
grep -Fxq 'ESP staging: orphans=2 skipped=0' "$fixture/status"
[[ -d $legacy && -d $recent ]]
reject 1 install "$legacy"
[[ -d $legacy ]]
(
  exec 7>>"$state/install.lock"
  flock -x 7
  reject 1 sync-generations
  grep -Fq 'Legacy EFI installer is active' "$fixture/rejected.log"
  [[ -d $legacy && -d $recent ]]
)
(
  exec 7>>"$esp/.sheng-efi-generations.lock"
  flock -x 7
  # shellcheck disable=SC2329 # 仅拦截下方 run 调用的 lock_esp。
  flock() {
    touch "$fixture/lock-attempt"
    command flock "$@"
  }
  run sync-generations 7>&- > "$fixture/cleanup.log" &
  waiter=$!
  for _ in {1..500}; do
    [[ ! -f $fixture/lock-attempt ]] || break
    sleep 0.01
  done
  [[ -f $fixture/lock-attempt && -d $legacy && -d $recent ]]
  kill -0 "$waiter"
  exec 7>&-
  wait "$waiter"
)
[[ ! -e $legacy && ! -e $recent ]]
cmp "$fixture/intact" "$esp/manifest.sha256"
assert_default nixos-sheng-generation-1.conf
assert_manifest

# 即使名称合法也不能穿越链接、清掉未知文件，或移除社区 BLS 仍引用的目录。
ln -s "$esp/EFI/NixOS" "$legacy"
mkdir -p "$recent/esp"
touch "$recent/actual.sha256"
ln -s "$esp/EFI" "$recent/esp/EFI"
mkdir "$esp/.sheng-efi-stage-not-ours" "$esp/.sheng-efi-stage.abcdefghx" "$esp/.sheng-efi-stage.abcdefgh"
touch "$esp/.sheng-efi-stage.abcdefgh/keep" "$esp/.sheng-efi-stage.abcdefgh/entry.conf"
touch "$esp/.sheng-efi-stage.12345678"
mkdir "$esp/.sheng-efi-stage.Qwerty12"
live=$esp/.sheng-efi-stage-7.1.8-0123456789abcdef-$$
mkdir "$live"
printf 'efi /.sheng-efi-stage.Qwerty12/manager.efi\n' > "$entries/community.conf"
touch "$esp/.sheng-efi-stage.Qwerty12/manager.efi"
write_manifest "$esp" > "$esp/manifest.sha256"
bash -- "$0" fixture-action "$fixture" "" standalone
run status > "$fixture/status"
grep -Fxq 'ESP staging: orphans=0 skipped=6' "$fixture/status"
[[ -d $live ]]
[[ -L $legacy && -L $recent/esp/EFI && -f $recent/actual.sha256 ]]
[[ -d $esp/.sheng-efi-stage-not-ours && -d $esp/.sheng-efi-stage.abcdefghx ]]
[[ -f $esp/.sheng-efi-stage.abcdefgh/keep && -f $esp/.sheng-efi-stage.abcdefgh/entry.conf ]]
[[ -f $esp/.sheng-efi-stage.12345678 && -f $esp/.sheng-efi-stage.Qwerty12/manager.efi ]]
assert_manifest
mkdir "$fixture/preserved"
command mv -- "$esp"/.sheng-efi-stage* "$entries/community.conf" "$fixture/preserved/"
cmp "$fixture/intact" <(write_manifest "$esp")
cp "$fixture/intact" "$esp/manifest.sha256"

# 余量按可分配块计算，安装拒绝应发生在复制、备份或切换默认项之前。
printf '0 4096\n' > "$fixture/space"
run status > "$fixture/status" 2> "$fixture/warnings"
grep -Eq '^ESP space: available_bytes=0 budget_bytes=[1-9][0-9]*$' "$fixture/status"
grep -Fq 'low ESP space' "$fixture/warnings"
mkdir "$recent"
reject 1 install "$new_esp"
grep -Fq 'Insufficient ESP space' "$fixture/rejected.log"
[[ ! -e $recent && ! -e $state/previous && ! -e $entries/$new_entry ]]
budget=$(awk -F 'budget_bytes=' '/^ESP space:/ {print $2}' "$fixture/rejected.log")
[[ $budget =~ ^[1-9][0-9]*$ && $((budget % 4096)) == 0 ]]
printf '%s 4096\n' "$((budget / 4096))" > "$fixture/space"
cp -a "$new_esp" "$fixture/larger"
truncate -s 8193 "$fixture/larger/EFI/NixOS/sheng-7.3.0-next/initrd"
write_manifest "$fixture/larger" > "$fixture/larger/manifest.sha256"
reject 1 install "$fixture/larger"
grep -Fq "budget_bytes=$((budget + 8192))" "$fixture/rejected.log"
grep -Fq 'Insufficient ESP space' "$fixture/rejected.log"
cmp "$fixture/intact" "$esp/manifest.sha256"
assert_default nixos-sheng-generation-1.conf
assert_manifest
rm -- "$fixture/space"

# 使用无 BLS 的图形应用与带 BLS 的 Android 垫片。也可以传入 Nix 的实际输出。
ui_package=$fixture/ui
shim_package=$fixture/shim
ui=EFI/sheng/sheng-boot-ui.efi
shim=EFI/sheng/android-a.efi
bls=loader/entries/sheng-android-a.conf
mkdir -p "$esp/SHENG"
printf 'test profile\n' > "$esp/SHENG/ANDROID.ENV"
printf 'sheng_next=android-a\n' > "$esp/SHENG/NEXT.ENV"
make_application() {
  local root=$1 path=$2
  mkdir -p "$root/EFI/sheng"
  # 合成 PE 签名、AA64、PE32+ 及 EFI_APPLICATION 字段，不执行该文件。
  python3 - "$root/$path" <<'PY'
from pathlib import Path
import struct, sys
data = bytearray(512)
data[:2] = b"MZ"
struct.pack_into("<I", data, 60, 128)
struct.pack_into("<4sH", data, 128, b"PE\0\0", 0xaa64)
struct.pack_into("<H", data, 152, 0x20b)
struct.pack_into("<H", data, 220, 10)
Path(sys.argv[1]).write_bytes(data)
PY
}
if [[ -n ${SHENG_TEST_EFI_DIR:-} ]]; then
  cp -rL "$SHENG_TEST_EFI_DIR/sheng-boot-ui" "$ui_package"
  cp -rL "$SHENG_TEST_EFI_DIR/sheng-android-a" "$shim_package"
  chmod -R u+w "$ui_package" "$shim_package"
else
  make_application "$ui_package" "$ui"
  make_application "$shim_package" "$shim"
  mkdir -p "$shim_package/loader/entries"
  printf 'title Android A\narchitecture aa64\nefi /%s\n' "$shim" > "$shim_package/$bls"
  (cd "$ui_package"; sha256sum "$ui" > manifest.sha256)
  (cd "$shim_package"; sha256sum "$shim" "$bls" > manifest.sha256)
fi

protect_optional() {
  cmp "$manager" "$old_manager"
  cmp "$loader_conf" "$fixture/original.conf"
  cmp "$esp/SHENG/ANDROID.ENV" <(printf 'test profile\n')
  cmp "$esp/SHENG/NEXT.ENV" <(printf 'sheng_next=android-a\n')
  assert_manifest
}
cp "$loader_conf" "$fixture/original.conf"
# 服务与独立 CLI 都必须在锁内拒绝未完成的事务。
reject_sync() {
  local digest
  digest=$(sha256sum "$loader_conf" "$esp/manifest.sha256")
  reject 1 standalone
  reject 1 sync-generations
  [[ $(sha256sum "$loader_conf" "$esp/manifest.sha256") == "$digest" ]]
}
mkdir -p "$state"
select_profile 2
mv "$esp/manifest.sha256" "$fixture/trusted"
reject 1 sync-generations
reject 1 standalone
[[ ! -e $esp/manifest.sha256 ]]
mv "$fixture/trusted" "$esp/manifest.sha256"
printf 'unapproved\n' > "$entries/extra.conf"
reject_sync
rm "$entries/extra.conf"
touch "$state/installing"
reject_sync
rm "$state/installing"
select_profile 1
reject 1 rollback-optional
reject 1 install-optional "$new_esp"
cp -r "$shim_package" "$fixture/bad"
bad=$fixture/bad
sed -i '/loader/d' "$bad/manifest.sha256"
reject 1 install-optional "$bad"
printf 'efi /EFI/BOOT/BOOTAA64.EFI\n' >> "$bad/$bls"
write_manifest "$bad" > "$bad/manifest.sha256"
reject 1 install-optional "$bad"
cp "$shim_package/$bls" "$bad/$bls"
ln -s "$old_manager" "$bad/EFI/sheng/link.efi"
reject 1 install-optional "$bad"
unlink "$bad/EFI/sheng/link.efi"
printf 'MZ' > "$bad/$shim"
write_manifest "$bad" > "$bad/manifest.sha256"
reject 1 install-optional "$bad"
[[ ! -e $state/optional-pending && ! -e $esp/$shim ]]
protect_optional

run install-optional "$ui_package"
cmp "$esp/$ui" "$ui_package/$ui"
select_profile 2
for protected in "$esp/$ui" "$manager" "$esp/EFI/NixOS/sheng-7.3.0-first/linux" \
                 "$entries/nixos-sheng-7.3.0-first.conf" "$loader_conf"; do
  cp "$protected" "$fixture/protected"
  printf 'drift\n' >> "$protected"
  reject 1 sync-generations
  reject_sync
  reject 1 install-optional "$shim_package"
  cp "$fixture/protected" "$protected"
done
select_profile 1
protect_optional
sed -i '/sheng-boot-ui.efi/d' "$esp/manifest.sha256"
reject 1 status
reject 1 install-optional "$shim_package"
write_manifest "$esp" > "$esp/manifest.sha256"
printf 'new version' >> "$ui_package/$ui"
reject 1 install-optional "$ui_package"
(cd "$ui_package"; sha256sum "$ui" > manifest.sha256)
cp "$esp/$ui" "$fixture/first.efi"
run install-optional "$ui_package"
run install-optional "$ui_package"
printf 'external change' >> "$esp/$ui"
write_manifest "$esp" > "$esp/manifest.sha256"
reject 1 rollback-optional
cp "$ui_package/$ui" "$esp/$ui"
write_manifest "$esp" > "$esp/manifest.sha256"
run rollback-optional
cmp "$esp/$ui" "$fixture/first.efi"
run remove-optional sheng-boot-ui.efi
[[ ! -e $esp/$ui ]]
run rollback-optional
cmp "$esp/$ui" "$fixture/first.efi"
protect_optional

# 应用已落盘但条目尚未发布。不得让其他命令将中间状态记为成功。
failure_target=$esp/$bls reject 89 install-optional "$shim_package"
[[ -f $esp/$shim && ! -e $esp/$bls ]]
reject_sync
for action in status sync-generations mark-successful rollback; do
  reject 1 "$action"
done
reject 1 install "$new_esp"
reject 1 install-optional "$ui_package"
rm "$esp/manifest.sha256"
printf 'unexpected change' >> "$esp/$ui"
reject 1 rollback-optional
cp "$fixture/first.efi" "$esp/$ui"
failure_target=$esp/manifest.sha256 reject 89 rollback-optional
run rollback-optional
[[ ! -e $esp/$shim && ! -e $esp/$bls ]]
protect_optional

run install-optional "$shim_package"
run status > "$fixture/optional-status"
grep -Fq sheng-android-a.conf "$fixture/optional-status"
grep -Fq sheng-boot-ui.efi "$fixture/optional-status"
reject 1 remove-optional android-a.efi
reject 1 remove-optional ../BOOT/BOOTAA64.EFI
reject 1 remove-optional nixos-sheng-generation-1.conf
printf 'default sheng-android-a.conf\n' > "$loader_conf"
write_manifest "$esp" > "$esp/manifest.sha256"
reject 1 remove-optional sheng-android-a.conf
cp "$fixture/original.conf" "$loader_conf"
printf 'efi\t/EFI/sheng/ANDROID-A.efi\n' > "$entries/community.conf"
write_manifest "$esp" > "$esp/manifest.sha256"
run remove-optional sheng-android-a.conf
[[ ! -e $esp/$bls && -s $esp/$shim ]]
run rollback-optional
cmp "$esp/$bls" "$shim_package/$bls"
rm -- "$entries/community.conf"
write_manifest "$esp" > "$esp/manifest.sha256"
run remove-optional sheng-android-a.conf
[[ ! -e $esp/$bls && ! -e $esp/$shim ]]
run rollback-optional
cmp "$esp/$shim" "$shim_package/$shim"
protect_optional

for number in {3..55}; do
  make_generation "$number" "$owner_kernel"
done
ln -s -- "$nix_store/absent" "$profiles/system-56-link"
make_generation 57 "$other_kernel"
select_profile 2
rm -- "$profiles/system-1-link"
failure_target=$loader_conf reject 89 sync-generations
assert_default nixos-sheng-generation-1.conf
printf 'drift' >> "$manager"
reject_sync
cp "$old_manager" "$manager"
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
rm "$esp/manifest.sha256"
bash -- "$0" fixture-action "$fixture" "" standalone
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

printf 'type2\n' > "$new_esp/loader/entries.srel"
write_manifest "$new_esp" > "$new_esp/manifest.sha256"
reject 1 install "$new_esp"
printf 'type1\n' > "$new_esp/loader/entries.srel"
write_manifest "$new_esp" > "$new_esp/manifest.sha256"

# 首次安装在载荷目录发布之后、条目发布之前中断。重试时复用相同内容。
failure_target=$entries/$new_entry reject 89 install "$new_esp"
assert_default nixos-sheng-generation-2.conf
[[ -d $esp/EFI/NixOS/sheng-7.3.0-next && ! -e $entries/$new_entry ]]
reject 1 status
reject 1 sync-generations
reject 1 install-optional "$ui_package"
cp -a -- "$new_esp" "$fixture/changed"
printf 'changed manager\n' > "$fixture/changed/EFI/BOOT/BOOTAA64.EFI"
write_manifest "$fixture/changed" > "$fixture/changed/manifest.sha256"
reject 1 install "$fixture/changed"
# 上次 boot manager 已替换但默认项仍旧。再试时必须保留最初的备份。
failure_target=$loader_conf reject 89 install "$new_esp"
cmp -- "$manager" "$new_manager"
cmp -- "$state/previous/previous-BOOTAA64.EFI" "$old_manager"
select_profile 3
reject_sync
printf 'drift' >> "$esp/$ui"
reject 1 install "$new_esp"
reject 1 rollback
cp "$fixture/first.efi" "$esp/$ui"
select_profile 2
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
reject_sync
printf 'drift' >> "$esp/$ui"
reject 1 rollback
cp "$fixture/first.efi" "$esp/$ui"
assert_default nixos-sheng-generation-2.conf
reject 1 status
reject 1 install "$new_esp"
reject 1 remove-optional sheng-boot-ui.efi
run rollback
assert_default nixos-sheng-generation-55.conf
[[ $(field linux "$entries/nixos-sheng-generation-55.conf") == /EFI/NixOS/sheng-7.3.0-first/linux ]]
[[ -f $entries/$new_entry && ! -f $entries/nixos-sheng-generation-2.conf ]]
cmp -- "$manager" "$old_manager"
assert_manifest

# 系统载荷回退与应用回退使用不同快照。
cmp "$esp/$ui" "$fixture/first.efi"
cmp "$esp/$shim" "$shim_package/$shim"
previous=$(readlink "$state/previous")
run install-optional "$ui_package"
run rollback-optional
cmp "$esp/$ui" "$fixture/first.efi"
[[ $(readlink "$state/previous") == "$previous" ]]
assert_default nixos-sheng-generation-55.conf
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
grep -Fxq 'configured-default=nixos-sheng-generation-55.conf' "$state/last-boot-success"
[[ ! -e $state/pending-version ]]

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
