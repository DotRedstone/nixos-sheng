#!/usr/bin/env bash

# ---
# Module: Sheng EFI Generations
# Description: Mirrors installed NixOS system profiles into systemd-boot entries on the dedicated ESP
# Scope: Script
# ---

efi_error() {
  echo "$*" >&2
  exit 1
}

field() {
  awk -v key="$1" '$1 == key { print $2; exit }' "$2"
}

generation_entry() {
  [[ $1 =~ ^nixos-sheng-generation-[0-9]+\.conf$ ]]
}

lock_esp() {
  local source lock=$esp/.sheng-efi-generations.lock
  [[ $(id -u) == 0 ]] || efi_error 'Run as root.'
  [[ ! -L $esp ]] || efi_error 'Refusing a symbolic link as ESP.'
  # 先触发 /boot 自动挂载，再选择 autofs 下的 FAT 层。
  ls -1 "$esp" >/dev/null
  source=$(findmnt -rn -o SOURCE,FSTYPE --mountpoint "$esp" | awk '$2 == "vfat" { print $1; exit }')
  [[ -n $source && $(blkid -s PARTLABEL -o value "$source") == linux-boot ]] ||
    efi_error "$esp is not the linux-boot FAT ESP."

  # 旧版独立世代同步脚本也持有此锁。文件名和 inode 必须保持稳定。
  [[ ! -L $lock && ( ! -e $lock || -f $lock ) ]] || efi_error 'Invalid ESP lock.'
  exec 9>>"$lock"
  flock -x 9
  # 早期安装器仅持有状态目录下的锁，不能把它尚在写入的目录当成孤儿。
  if [[ -e $state/install.lock || -L $state/install.lock ]]; then
    [[ -f $state/install.lock && ! -L $state/install.lock ]] || efi_error 'Invalid legacy EFI lock.'
    exec 8<"$state/install.lock"
    flock -xn 8 || efi_error 'Legacy EFI installer is active. Retry later.'
  fi
  entries=$esp/loader/entries
  loader_conf=$esp/loader/loader.conf
}

backup_directory() {
  if [[ -L $state/previous || -e $state/previous ]]; then
    [[ -d $state/previous ]] || efi_error 'Missing previous EFI snapshot.'
    printf '%s\n' "$state/previous"
  else
    # 兼容已安装系统的平铺备份。
    printf '%s\n' "$state"
  fi
}

verify_esp_manifest() (
  local temp
  [[ -s $esp/manifest.sha256 ]] || efi_error 'Missing ESP manifest. Restore a verified baseline before continuing.'
  temp=$(mktemp -d)
  trap 'rm -rf -- "$temp"' EXIT
  write_manifest "$esp" | LC_ALL=C sort > "$temp/actual"
  LC_ALL=C sort -- "$esp/manifest.sha256" > "$temp/expected"
  cmp -- "$temp/actual" "$temp/expected"
)

require_settled() {
  local backup
  backup=$(backup_directory)
  [[ ! -e $backup/installing && ! -e $state/installing && ! -e $state/rollback-in-progress ]] ||
    efi_error 'An EFI update is incomplete. Retry install or rollback before continuing.'
}

resolve_base() {
  local default_entry=$1 selected_linux base
  [[ $default_entry =~ ^nixos-sheng-[A-Za-z0-9._-]+\.conf$ && -f $entries/$default_entry ]] ||
    efi_error 'No valid Sheng EFI default entry.'
  if ! generation_entry "$default_entry"; then
    printf '%s\n' "$default_entry"
    return
  fi
  selected_linux=$(field linux "$entries/$default_entry")
  [[ $selected_linux =~ ^/EFI/NixOS/sheng-([A-Za-z0-9._-]+)/linux$ ]] ||
    efi_error 'The default Sheng generation has no versioned kernel path.'
  base="nixos-sheng-${BASH_REMATCH[1]}.conf"
  if [[ ! -f $entries/$base ]] || generation_entry "$base"; then
    efi_error 'Cannot identify the immutable Sheng EFI payload.'
  fi
  printf '%s\n' "$base"
}

read_payload() {
  local entry_file=$1 root=$2 version payload path kernel_identity
  version=${entry_file##*/nixos-sheng-}
  version=${version%.conf}
  [[ $version =~ ^[A-Za-z0-9._-]+$ ]] || efi_error 'Invalid Sheng payload version.'
  payload="/EFI/NixOS/sheng-$version"
  linux_path=$(field linux "$entry_file")
  initrd_path=$(field initrd "$entry_file")
  dtb_path=$(field devicetree "$entry_file")
  [[ $linux_path == "$payload/linux" &&
     $initrd_path == "$payload/initrd" &&
     $dtb_path == "$payload/sm8550-xiaomi-sheng.dtb" ]] ||
    efi_error 'The base EFI entry does not point to a Sheng payload.'
  for path in "$linux_path" "$initrd_path" "$dtb_path"; do
    [[ -s $root$path ]] || efi_error "Missing EFI payload: $path"
  done
  kernel_identity=$root$payload/kernel.store-path
  expected_kernel=
  expected_version=
  if [[ -e $kernel_identity ]]; then
    expected_kernel=$(<"$kernel_identity")
    [[ ${expected_kernel%/*} == "$nix_store" && ${expected_kernel##*/} == *-linux-* ]] ||
      efi_error 'Invalid EFI payload kernel identity.'
  else
    # 旧载荷没有闭包标识，仅允许使用同版本内核。
    expected_version=${version%%-*}
    [[ $expected_version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] ||
      efi_error 'Invalid legacy EFI payload kernel version.'
  fi
}

inspect_staging() {
  python3 -I "$stage_helper" "$esp" "$1"
}

start_staging() {
  staging=$(mktemp -d "$esp/.sheng-efi-stage.XXXXXXXX")
  trap 'rm -rf -- "$staging"' EXIT
}

check_selected_profile() {
  [[ $(readlink -- "$profiles/system") == "$default_profile" &&
     $(readlink -e -- "$profiles/$default_profile") == "$default_target" ]] ||
    efi_error 'The default system profile changed during EFI generation sync. Retry the command.'
}

prepare_generations() {
  local base=$1 options profile number target profile_kernel entry
  options=$(awk '$1 == "options" { sub(/^[[:space:]]*options[[:space:]]+/, ""); print; exit }' "$base")
  mkdir -- "$staging/generations"
  default_profile=$(readlink -- "$profiles/system") ||
    efi_error 'The default system profile is missing.'
  [[ $default_profile =~ ^system-([0-9]+)-link$ ]] ||
    efi_error 'The default system profile is not a numbered generation.'
  selected="nixos-sheng-generation-${BASH_REMATCH[1]}.conf"
  default_target=

  for profile in "$profiles"/system-*-link; do
    [[ -L $profile ]] || continue
    number=${profile##*/system-}
    number=${number%-link}
    [[ $number =~ ^[0-9]+$ ]] || continue
    target=$(readlink -e -- "$profile") || continue
    [[ ${target%/*} == "$nix_store" && ${target##*/} == *-nixos-system-* && -x $target/init ]] || continue
    profile_kernel=$(readlink -e -- "$target/kernel") || continue
    if [[ -n $expected_kernel ]]; then
      [[ ${profile_kernel%/*} == "$expected_kernel" ]] || continue
    else
      [[ ${profile_kernel%/*} == "$nix_store/"*-linux-"$expected_version" ]] || continue
    fi
    entry="nixos-sheng-generation-$number.conf"
    cat > "$staging/generations/$entry" <<ENTRY
title NixOS Generation $number
version $number
sort-key nixos-sheng-generation
architecture aa64
options $options mobile-nixos.generation=$profile
linux $linux_path
initrd $initrd_path
devicetree $dtb_path
ENTRY
    if [[ $entry == "$selected" ]]; then
      default_target=$target
    fi
  done
  [[ -n $default_target ]] || efi_error 'The default system generation is not bootable.'
  check_selected_profile
}

write_default() {
  awk -v selected="$2" '
    $1 == "default" { if (!found++) print "default " selected; next }
    { print }
    END { if (!found) print "default " selected }
  ' "$1" > "$3"
}

write_manifest() {
  (
    cd "$1"
    find EFI loader -type f ! -path 'loader/random-seed' ! -name '*.new' -print0 |
      LC_ALL=C sort -z | xargs -0 sha256sum
  )
}

publish_generations() {
  local config=$1 file
  write_default "$config" "$selected" "$staging/default.conf"
  for file in "$staging/generations/"*.conf; do
    if ! cmp -s -- "$file" "$entries/${file##*/}"; then
      install -m 0644 -- "$file" "$staging/entry.conf"
      mv -T -- "$staging/entry.conf" "$entries/${file##*/}"
    fi
  done

  sync -f "$esp"
  check_selected_profile
  mv -T -- "$staging/default.conf" "$loader_conf"
  sync -f "$esp"

  # 默认项切换落盘后，才清理旧的数字世代。固定载荷和社区条目保留。
  for file in "$entries"/nixos-sheng-generation-*.conf; do
    [[ -f $file ]] || continue
    generation_entry "${file##*/}" || continue
    [[ -f $staging/generations/${file##*/} ]] || rm -- "$file"
  done

  write_manifest "$esp" > "$staging/manifest.sha256"
  if [[ -n ${2:-} ]]; then
    protected_files < "$staging/manifest.sha256" | cmp -- "$2" -
  fi
  mv -T -- "$staging/manifest.sha256" "$esp/manifest.sha256"
  sync -f "$esp"
  echo "Synced NixOS generations; default is $selected."
}

# 同步只拥有数字世代和 loader.conf。中断时从已校验的配置重新生成，
# 不把可能只发布了一半的菜单当作下一次同步的输入。
protected_files() {
  LC_ALL=C awk '
    $2 == "loader/loader.conf" && NF == 2 {next}
    $2 ~ /^loader\/entries\/nixos-sheng-generation-[0-9]+\.conf$/ && NF == 2 {next}
    {print}
  ' | LC_ALL=C sort
}

sync_generations() {
  local base pending=$state/generations-pending
  require_settled
  [[ ! -e $state/optional-pending ]] ||
    efi_error 'Run sheng-efi rollback-optional before syncing generations.'
  if [[ -d $pending ]]; then
    base=$(<"$pending/base")
    [[ $base =~ ^nixos-sheng-[A-Za-z0-9._-]+\.conf$ ]] || efi_error 'Invalid sync snapshot.'
    write_manifest "$esp" | protected_files | cmp -- "$pending/protected" -
  else
    verify_esp_manifest
    base=$(resolve_base "$(field default "$loader_conf")")
  fi
  read_payload "$entries/$base" "$esp"
  inspect_staging clean
  start_staging
  prepare_generations "$entries/$base"
  commit_generations "$base"
}

commit_generations() {
  local base=$1 pending=$state/generations-pending transaction
  if [[ ! -d $pending ]]; then
    install -d -m 0700 -- "$state"
    transaction=$(mktemp -d "$state/generations.XXXXXXXX")
    printf '%s\n' "$base" > "$transaction/base"
    install -m 0600 -- "$loader_conf" "$transaction/loader.conf"
    protected_files < "$esp/manifest.sha256" > "$transaction/protected"
    sync -f "$state"
    mv -T -- "$transaction" "$pending"
    sync -f "$state"
  fi
  publish_generations "$pending/loader.conf" "$pending/protected"
  # 先移走事务指针，清理中断也不会留下残缺的活动快照。
  transaction=$(mktemp -d "$state/finished.XXXXXXXX")
  mv -T -- "$pending" "$transaction"
  sync -f "$state"
  rm -rf -- "$transaction"
}

standalone_generations() {
  esp=${1:?ESP path required}
  profiles=${2:-/nix/var/nix/profiles}
  nix_store=/nix/store
  lock_esp
  sync_generations
}

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then
  set -euo pipefail
  stage_helper=$(dirname -- "${BASH_SOURCE[0]}")/sheng-efi-stage.py
  state=/var/lib/sheng-efi
  standalone_generations "$@"
fi
