# shellcheck shell=bash disable=SC2154
# 由 sheng-uboot-efi.nix 配置路径并加载世代同步函数后调用 main。

usage() {
  cat >&2 <<'USAGE'
Usage:
  sheng-efi status
  sheng-efi install /path/to/sheng-uboot-efi-esp/esp
  sheng-efi rollback
  sheng-efi install-optional /path/to/efi-package
  sheng-efi remove-optional sheng-<name>.conf|<application>.efi
  sheng-efi rollback-optional
  sheng-efi sync-generations
USAGE
  exit 2
}

backup_directory() {
  if [[ -L $state/previous ]]; then
    printf '%s\n' "$state/previous"
  else
    # 兼容已安装系统的平铺备份。
    printf '%s\n' "$state"
  fi
}

status() {
  local backup base
  backup=$(backup_directory)
  echo "ESP: $(findmnt -n -o SOURCE,FSTYPE --target "$esp")"
  echo "Default: $(field default "$loader_conf")"
  if [[ -s $backup/previous-loader.conf ]]; then
    echo "Previous default: $(field default "$backup/previous-loader.conf")"
  fi
  if [[ -f $state/last-boot-success ]]; then
    echo "Last boot marked successful:"
    cat "$state/last-boot-success"
  fi
  if [[ -f $state/rollback-in-progress ]]; then
    efi_error 'The previous EFI rollback was interrupted. Retry sheng-efi rollback.'
  fi
  if [[ -f $backup/installing ]]; then
    efi_error "The installation of $(<"$backup/installing") was interrupted. Retry install or rollback."
  fi
  base=$(resolve_base "$(field default "$loader_conf")")
  read_payload "$entries/$base" "$esp"
  # 完整比对也能发现清单中遗漏的应用。保留原有逐文件校验输出。
  verify_esp_manifest
  (cd "$esp" && sha256sum --strict -c manifest.sha256)
  echo "Entries:"
  find "$entries" -maxdepth 1 -type f -name 'nixos-sheng-*.conf' -printf '  %f\n' | sort
  echo "Optional applications and entries:"
  if [[ -d $esp/EFI/sheng ]]; then
    find "$esp/EFI/sheng" -maxdepth 1 -type f -name '*.efi' -printf '  %f\n' | sort
  fi
  find "$entries" -maxdepth 1 -type f -name 'sheng-*.conf' -printf '  %f\n' | sort
}

verify_esp_manifest() (
  local temp
  temp=$(mktemp -d)
  trap 'rm -rf -- "$temp"' EXIT
  write_manifest "$esp" | LC_ALL=C sort > "$temp/actual"
  LC_ALL=C sort -- "$esp/manifest.sha256" > "$temp/expected"
  cmp -- "$temp/actual" "$temp/expected"
)

update_optional() {
  local operation=$1 base rel expected
  require_settled
  base=$(resolve_base "$(field default "$loader_conf")")
  read_payload "$entries/$base" "$esp"
  start_staging
  install -d -m 0700 -- "$state"
  write_manifest "$esp" > "$staging/actual.sha256"
  python3 -I "$optional_helper" "$esp" "$state" "$staging" "$@"
  [[ -s $staging/plan ]] || return 0

  # 快照与系统载荷快照相互独立。清单落盘前失败时保留恢复记录。
  sync -f "$state"
  sync -f "$esp"
  while read -r expected rel; do
    if [[ $expected == remove ]]; then
      rm -f -- "$esp/$rel"
    else
      install -d -m 0755 -- "$esp/${rel%/*}"
      mv -T -- "$staging/${rel##*/}" "$esp/$rel"
      printf '%s  %s\n' "$expected" "$esp/$rel" | sha256sum --strict -c -
    fi
    sync -f "$esp"
  done < "$staging/plan"
  write_manifest "$esp" > "$staging/manifest.sha256"
  mv -T -- "$staging/manifest.sha256" "$esp/manifest.sha256"
  sync -f "$esp"
  if [[ $operation == rollback-optional ]]; then
    rm -- "$state/optional-pending"
  else
    mv -T -- "$state/optional-pending" "$state/optional-previous"
  fi
  sync -f "$state"
  echo "Completed $operation."
}

snapshot_previous() {
  local entry=$1 snapshot previous_snapshot base
  snapshot=$(mktemp -d "$state/previous.XXXXXXXX")
  if [[ -f $loader_conf ]]; then
    base=$(resolve_base "$(field default "$loader_conf")")
    (read_payload "$entries/$base" "$esp")
    # 世代条目可能被下一次同步删除，回退快照应指向固定载荷。
    write_default "$loader_conf" "$base" "$snapshot/previous-loader.conf"
    install -m 0600 -- "$esp/EFI/BOOT/BOOTAA64.EFI" "$snapshot/previous-BOOTAA64.EFI"
    [[ -s $snapshot/previous-BOOTAA64.EFI ]] || efi_error 'Cannot back up an empty EFI boot manager.'
    cmp -- "$esp/EFI/BOOT/BOOTAA64.EFI" "$snapshot/previous-BOOTAA64.EFI"
  fi
  install -m 0600 -- "$staging/actual.sha256" "$snapshot/install-manifest.sha256"
  printf '%s\n' "$entry" > "$snapshot/installing"
  previous_snapshot=$(readlink -- "$state/previous" || true)
  ln -sfnT -- "${snapshot##*/}" "$state/previous.new"
  sync -f "$state"
  mv -T -- "$state/previous.new" "$state/previous"
  sync -f "$state"
  # 新快照已生效后，才删除旧指针引用的快照。
  if [[ $previous_snapshot =~ ^previous\.[A-Za-z0-9]{8}$ ]]; then
    rm -rf -- "${state:?}/$previous_snapshot"
  fi
}

require_matching_kernel() {
  local current_kernel
  if [[ -n $expected_kernel ]]; then
    current_kernel=$(readlink -e -- "$current_system/kernel") ||
      efi_error 'The current system kernel is unavailable.'
    [[ ${current_kernel%/*} == "$expected_kernel" ]] ||
      efi_error 'EFI payload kernel does not match the current system closure.'
  fi
  [[ -z $expected_version || $(uname -r) == "$expected_version" ]] ||
    efi_error 'EFI payload kernel release does not match the running kernel.'
}

install_payload() {
  local source entry version payload required backup config
  local -a source_entries
  source=$(readlink -e -- "$1")
  [[ -d $source && $source != "$(readlink -e -- "$esp")" ]] ||
    efi_error 'Install source must be a separate ESP directory.'
  [[ -z $(find "$source" -type l -print -quit) ]] ||
    efi_error 'EFI payload must not contain symbolic links.'

  mapfile -t source_entries < <(find "$source/loader/entries" -maxdepth 1 -type f -name 'nixos-sheng-*.conf' -printf '%f\n')
  [[ ${#source_entries[@]} -eq 1 ]] || efi_error 'EFI payload must have exactly one Sheng entry.'
  entry=${source_entries[0]}
  [[ $entry =~ ^nixos-sheng-([A-Za-z0-9._-]+)\.conf$ ]] ||
    efi_error 'Invalid Sheng EFI payload entry name.'
  version=${BASH_REMATCH[1]}
  [[ ! -e $state/rollback-in-progress ]] ||
    efi_error 'Retry the interrupted sheng-efi rollback before installing another payload.'
  backup=$(backup_directory)
  if [[ -f $backup/installing && $(<"$backup/installing") != "$entry" ]]; then
    efi_error 'Another EFI installation was interrupted. Retry that install or roll it back first.'
  fi

  start_staging
  payload="EFI/NixOS/sheng-$version"
  mkdir -p -- "$staging/esp/$payload" "$staging/esp/loader/entries" "$staging/esp/EFI/BOOT"
  for required in "$payload"/{linux,initrd,sm8550-xiaomi-sheng.dtb,kernel.store-path} \
    "loader/entries/$entry" loader/entries.srel loader/loader.conf EFI/BOOT/BOOTAA64.EFI; do
    [[ -s $source/$required ]] || efi_error "EFI payload is missing $required."
    install -m 0644 -- "$source/$required" "$staging/esp/$required"
  done
  # 校验暂存的预期文件集合和内容，清单缺项也应拒绝。
  write_manifest "$staging/esp" | LC_ALL=C sort > "$staging/actual.sha256"
  LC_ALL=C sort -- "$source/manifest.sha256" > "$staging/supplied.sha256"
  cmp -- "$staging/actual.sha256" "$staging/supplied.sha256"
  if [[ -f $backup/installing ]]; then
    cmp -- "$staging/actual.sha256" "$backup/install-manifest.sha256"
  fi
  config=$staging/esp/loader/loader.conf
  [[ $(field default "$config") == "$entry" ]] ||
    efi_error 'EFI payload default does not select its Sheng entry.'
  read_payload "$staging/esp/loader/entries/$entry" "$staging/esp"
  expected_version=${version%%-*}
  require_matching_kernel
  prepare_generations "$staging/esp/loader/entries/$entry"

  if [[ -e $esp/$payload ]]; then
    for required in linux initrd sm8550-xiaomi-sheng.dtb kernel.store-path; do
      cmp -- "$staging/esp/$payload/$required" "$esp/$payload/$required"
    done
  fi
  if [[ -e $entries/$entry ]]; then
    cmp -- "$staging/esp/loader/entries/$entry" "$entries/$entry"
  fi

  if [[ ! -f $backup/installing ]]; then
    if [[ -f $loader_conf && $(resolve_base "$(field default "$loader_conf")") == "$entry" ]]; then
      # 重装已激活的同一载荷只修复世代和清单，保留原有回退快照。
      (read_payload "$entries/$entry" "$esp")
      cmp -- "$staging/esp/EFI/BOOT/BOOTAA64.EFI" "$esp/EFI/BOOT/BOOTAA64.EFI"
      publish_generations "$loader_conf"
      return
    fi
    install -d -m 0700 -- "$state"
    snapshot_previous "$entry"
    backup=$(backup_directory)
  fi

  install -d -m 0755 -- "$entries" "$esp/EFI/BOOT" "$esp/EFI/NixOS"
  if [[ ! -e $esp/$payload ]]; then
    mv -T -- "$staging/esp/$payload" "$esp/$payload"
  fi
  if [[ ! -e $entries/$entry ]]; then
    mv -T -- "$staging/esp/loader/entries/$entry" "$entries/$entry"
  fi
  if [[ -f $backup/previous-loader.conf ]]; then
    install -m 0644 -- "$backup/previous-loader.conf" "$staging/loader.previous"
    mv -T -- "$staging/loader.previous" "$loader_conf.previous"
    install -m 0644 -- "$backup/previous-BOOTAA64.EFI" "$staging/manager.previous"
    mv -T -- "$staging/manager.previous" "$esp/EFI/BOOT/BOOTAA64.EFI.previous"
  fi

  mv -T -- "$staging/esp/loader/entries.srel" "$esp/loader/entries.srel"
  activate_payload "$config" "$entry" "$staging/esp/EFI/BOOT/BOOTAA64.EFI"
  printf '%s\n' "$version" > "$state/pending-version"
  rm -- "$backup/installing"
  sync -f "$state"
  echo "Installed and selected EFI payload: $version"
}

activate_payload() {
  local config=$1 base=$2 manager=$3
  # 切到固定条目后，才允许同名世代条目改为引用另一套载荷。
  write_default "$config" "$base" "$staging/base.conf"
  check_selected_profile
  sync -f "$esp"
  mv -T -- "$manager" "$esp/EFI/BOOT/BOOTAA64.EFI"
  mv -T -- "$staging/base.conf" "$loader_conf"
  sync -f "$esp"
  publish_generations "$loader_conf"
}

rollback() {
  local backup previous_loader previous_manager base
  backup=$(backup_directory)
  previous_loader=$backup/previous-loader.conf
  previous_manager=$backup/previous-BOOTAA64.EFI
  [[ -s $previous_loader ]] || efi_error 'No previous EFI loader configuration has been recorded.'
  if [[ $backup == "$state" && ! -s $previous_manager ]]; then
    previous_manager=$esp/EFI/BOOT/BOOTAA64.EFI.previous
  fi
  [[ -s $previous_manager ]] || efi_error 'No previous EFI boot manager has been recorded.'

  if [[ $backup == "$state" && -s $state/previous-payload-entry ]]; then
    base=$(resolve_base "$(<"$state/previous-payload-entry")")
  else
    base=$(resolve_base "$(field default "$previous_loader")")
  fi
  read_payload "$entries/$base" "$esp"
  require_matching_kernel

  start_staging
  prepare_generations "$entries/$base"
  install -m 0644 -- "$previous_manager" "$staging/manager.efi"
  cmp -- "$previous_manager" "$staging/manager.efi"
  touch -- "$state/rollback-in-progress"
  sync -f "$state"
  activate_payload "$previous_loader" "$base" "$staging/manager.efi"
  rm -f -- "$state/pending-version" "$backup/installing" "$state/rollback-in-progress"
  sync -f "$state"
  echo "Restored the previous EFI boot manager and payload."
}

require_settled() {
  local backup
  backup=$(backup_directory)
  [[ ! -f $backup/installing && ! -f $state/rollback-in-progress ]] ||
    efi_error 'An EFI update is incomplete. Retry install or rollback before continuing.'
}

mark_successful() {
  require_settled
  install -d -m 0700 -- "$state"
  {
    date --iso-8601=seconds
    field default "$loader_conf"
  } > "$state/last-boot-success"
  rm -f -- "$state/pending-version"
}

main() {
  case "${1:-}" in
    install | install-optional | remove-optional) [[ $# -eq 2 ]] || usage ;;
    status | rollback | rollback-optional | sync-generations | mark-successful) [[ $# -eq 1 ]] || usage ;;
    *) usage ;;
  esac
  lock_esp
  [[ $1 == rollback-optional || ! -e $state/optional-pending ]] ||
    efi_error 'Optional EFI update interrupted. Run sheng-efi rollback-optional first.'
  case "$1" in
    install-optional | remove-optional | rollback-optional) update_optional "$@" ;;
    install) install_payload "$2" ;;
    status) status ;;
    rollback) rollback ;;
    sync-generations) require_settled; sync_generations ;;
    mark-successful) mark_successful ;;
  esac
}
