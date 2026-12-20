#!/usr/bin/env bash
# 宿主回归只用临时目录、合成镜像和替身传输。真机测试单独维护。
set -euo pipefail
usage() { echo "Usage: $0 [--quick]"; }
quick=false
case "$#:${1:-}" in
  0:) ;;
  1:--quick) quick=true ;;
  1:--help|1:-h) usage; exit 0 ;;
  *) usage >&2; exit 2 ;;
esac

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
export PYTHONDONTWRITEBYTECODE=1
unset PYTHONOPTIMIZE
shopt -s nullglob

# 只求值锁定版本的宿主依赖，未缓存时不触发下载或构建。
if command -v nix >/dev/null && nix eval --offline --no-write-lock-file --impure --raw --expr '
  let
    flake = builtins.getFlake ("git+file://" + toString ./. + "?dir=nixos");
    p = import flake.inputs.nixpkgs {};
  in builtins.concatStringsSep "\n" (map toString (with p; [
    ruby mruby perl fakeroot e2fsprogs (python3.withPackages (ps: [ps.pillow]))
    inter (callPackage ./nixos/packages/sheng-fb-painter.nix {})
    (callPackage ./nixos/packages/sheng-boot-animation.nix {})
  ]))' > "$work/deps" && mapfile -t deps < "$work/deps" && (( ${#deps[@]} == 9 )); then
  for path in "${deps[@]:0:6}"; do
    if [[ -d $path/bin ]]; then PATH="$PATH:$path/bin"; fi
  done
  pillow_python=${deps[5]}/bin/python3
  font=${deps[6]}/share/fonts/truetype/Inter.ttc
  painter=${deps[7]}/bin/sheng-fb-painter
  metrics=${deps[7]}/share/sheng/menu-font.rb
  assets=${deps[8]}
fi

# 宿主 Python 缺少绘图依赖时，仅复用同一 Python 版本且签名可验的缓存。
if command -v nix >/dev/null && command -v python3 >/dev/null &&
    ! python3 -c 'import PIL.ImageFont, fontTools.ttLib' 2>/dev/null; then
  abi=$(python3 -c 'import sys; print("python%d.%d" % sys.version_info[:2])')
  for pkg in pillow fonttools; do
    for path in /nix/store/*-"$abi-$pkg"-*/lib/"$abi"/site-packages; do
      if nix store verify --offline --sigs-needed 1 "${path%/lib/*}" >/dev/null 2>&1; then
        export PYTHONPATH="${PYTHONPATH:+$PYTHONPATH:}$path"
        break
      fi
    done
  done
fi
python=python3
if ! python3 -c 'import PIL.ImageFont' 2>/dev/null && [[ -x ${pillow_python:-} ]]; then
  python=$pillow_python
fi
if [[ ! -f ${font:-} ]] && command -v fc-match >/dev/null; then
  font=$(fc-match -f '%{file}' Inter) || font=
  [[ ${font##*/} == Inter.ttc ]] || font=
fi
export SHENG_CHARGING_FONT=${SHENG_CHARGING_FONT:-${font:-}}
assets=${SHENG_BOOT_ANIMATION:-${assets:-}}
painter=${SHENG_FB_PAINTER:-${painter:-}}
metrics=${SHENG_MENU_FONT:-${metrics:-}}
passed=0 failed=0 skipped=0 excluded=0
if [[ ! -x $painter && -z ${SHENG_FB_PAINTER:-} && -f $SHENG_CHARGING_FONT ]] &&
    command -v cc >/dev/null && "$python" -c 'import PIL.ImageFont, fontTools.ttLib' 2>/dev/null; then
  painter=$work/sheng-fb-painter
  metrics=$work/menu-font.rb
  if ! "$python" nixos/packages/build-menu-font.py "$SHENG_CHARGING_FONT" "$work/menu-font.h" "$metrics" ||
      ! cc -O2 -std=c11 -Wall -Wextra -Werror -I"$work" nixos/packages/sheng-fb-painter.c -o "$painter"; then
    echo "FAIL sheng-fb-painter" >&2
    failed=1
    painter=
  fi
fi

skip() {
  echo "SKIP $test_file ($*)"
  skipped=$((skipped + 1))
}
run_check() {
  local name=$1 start=$SECONDS rc
  shift
  echo "RUN  $name"
  if "$@" > "$work/log" 2>&1; then
    case $name in
      scripts/test-sheng-uboot-ui-entry.py*|scripts/test-unixnu-uboot.py|scripts/test-sheng-console-vt.sh|'nix flake check')
        sed 's/^/  /' "$work/log" ;;
    esac
    echo "PASS $name ($((SECONDS - start))s)"
    passed=$((passed + 1))
  else
    rc=$?
    cat "$work/log" >&2
    echo "FAIL $name (exit $rc)" >&2
    failed=$((failed + 1))
  fi
}

guard=nixos/patches/stage-1-early-charge-guard.rb
menu=nixos/patches/stage-1-headless-generation-menu.rb
charging=nixos/scripts/sheng-offline-charging.py
for test_file in scripts/test-* nixos/tests/test-*; do
  [[ -f $test_file ]] || continue
  args=() needs=()
  case ${test_file##*/} in
    test-camss-runtime-pm.sh|test-sensor-startup.sh)
      echo "EXCLUDE $test_file (device only)"
      excluded=$((excluded + 1))
      continue ;;
    test-sheng-*.c|test-sheng-*.h)
      echo "EXCLUDE $test_file (compiled by parent harness)"
      excluded=$((excluded + 1))
      continue ;;
    test-sheng-fpc1553-patch.sh)
      if [[ -z ${SHENG_FPC_KERNEL_REPO:-} ]]; then
        echo "EXCLUDE $test_file (optional SHENG_FPC_KERNEL_REPO)"
        excluded=$((excluded + 1))
        continue
      fi
      args=("$SHENG_FPC_KERNEL_REPO" ${SHENG_FPC_CLIENT_REPO:+"$SHENG_FPC_CLIENT_REPO"})
      ;;
    test-sheng-live-pr63.sh)
      if [[ ${SHENG_AUDIT_PR63:-0} != 1 ]]; then
        echo "EXCLUDE $test_file (optional PR #63 snapshot audit)"
        excluded=$((excluded + 1))
        continue
      fi
      ;;
    test-unixnu-root-layout.py)
      if [[ -z ${SHENG_UNIXNU_UFS:-} ]]; then
        echo "EXCLUDE $test_file (optional SHENG_UNIXNU_UFS)"
        excluded=$((excluded + 1))
        continue
      fi
      args=("$SHENG_UNIXNU_UFS")
      needs=(c++)
      ;;
    test-unixnu-uboot.py)
      if $quick; then echo "DEFER $test_file (full)"; continue; fi
      if [[ -z ${SHENG_UNIXNU_SANDBOX:-} ]]; then
        echo "EXCLUDE $test_file (optional SHENG_UNIXNU_SANDBOX)"
        excluded=$((excluded + 1))
        continue
      fi
      args=("${SHENG_UNIXNU_PROBE_IMG:?}" "$SHENG_UNIXNU_SANDBOX" "${SHENG_UNIXNU_SHIM:?}"
            --direct "${SHENG_UBOOT_DIRECT_IMG:?}" --payload-firmware "${SHENG_UNIXNU_PAYLOAD_IMG:?}")
      ;;
    test-sheng-uboot-ui-entry.py)
      # 候选分支才提供此脚本。两种路由都需要完整的 sandbox64 构建目录。
      if $quick; then
        echo "DEFER $test_file (full mode: DirectV4 + Preview)"
        continue
      fi
      sandbox=${SHENG_UBOOT_SANDBOX:-${SANDBOX64:-out/sandbox64}/u-boot}
      command -v python3 >/dev/null || { skip 'missing: Python >= 3.11'; continue; }
      if ! sandbox=$(python3 -B "$test_file" --check-sandbox "$sandbox" 2>&1); then
        skip "$sandbox"
        continue
      fi
      echo "sandbox64: $sandbox"

      for mode in DirectV4 Preview; do
        args=()
        if [[ $mode == DirectV4 ]]; then
          image=${SHENG_UBOOT_DIRECT_IMG:-}
          attr=shengUbootAndroidDirectV4ProbeBootimg
          args=(--direct)
        else
          image=${SHENG_UBOOT_PREVIEW_IMG:-}
          attr=shengUbootUiPreviewBootimg
        fi
        if [[ -z $image ]]; then
          command -v nix >/dev/null || { skip "$mode needs nix or a matching image"; continue; }
          if ! image=$(nix build --offline "./nixos#$attr" --no-write-lock-file \
              --option builders "" --no-link --print-out-paths); then
            echo "FAIL $mode image build" >&2
            failed=$((failed + 1))
            continue
          fi
        fi
        [[ -f $image && -s $image ]] || { skip "$mode image missing: $image"; continue; }
        echo "$mode image: $image"
        run_check "$test_file ($mode)" python3 -B "$test_file" "${args[@]}" "$image" "$sandbox"
      done
      continue ;;
    test-boot-animation.py)
      [[ -x $painter ]] || { skip 'SHENG_FB_PAINTER or cc + Pillow + fontTools + Inter.ttc'; continue; }
      [[ -d $assets ]] || { skip 'SHENG_BOOT_ANIMATION (directory with .sfb assets)'; continue; }
      args=("$painter" "$assets") ;;
    test-boot-mode-handoff.py)
      needs=(ruby)
      args=("$guard" nixos/scripts/sheng-offline-charging-generator.sh "$charging" "$menu"
        nixos/scripts/sheng-minimal-boot-console.sh) ;;
    test-offline-charging.py)
      "$python" -c 'import PIL.ImageFont' 2>/dev/null || { skip 'Python 3 + Pillow'; continue; }
      [[ -f $SHENG_CHARGING_FONT ]] || { skip 'SHENG_CHARGING_FONT (Inter.ttc)'; continue; }
      [[ -x $painter ]] || { skip 'SHENG_FB_PAINTER or cc + fontTools'; continue; }
      args=("$charging" "$painter") ;;
    test-sheng-boot-artifact.sh) needs=(cmp sha256sum) ;;
    test-sheng-console-vt.sh) needs=(nix jq "${SYSTEMD_ANALYZE:-systemd-analyze}") ;;
    test-sheng-suspend-diag.sh) needs=(flock) ;;
    test-sheng-device-preflight.py) needs=(bash cmp sha256sum xargs) ;;
    test-sheng-unixnu-preflight.py) needs=(dtc fdtget mformat mmd mcopy mtype mdel fsck.fat sha256sum) ;;
    test-sheng-efi.sh) needs=(python3 flock sha256sum) ;;
    test-sheng-release.py) needs=(bash git awk) ;;
    test-sheng-reboot-bootloader-marker.pl) args=(nixos/scripts/sheng-reboot-bootloader.pl) ;;
    test-sheng-rootfs-image.sh)
      needs=(fakeroot mkfs.ext4 debugfs e2fsck dumpe2fs resize2fs tune2fs) ;;
    test-stage1-boot-animation.rb) args=(nixos/patches/stage-1-boot-animation.rb "$guard") ;;
    test-stage1-early-charge-guard.rb) args=("$guard") ;;
    test-stage1-generation-menu-renderer.rb)
      [[ -f $metrics && -d $assets ]] || { skip 'SHENG_MENU_FONT and SHENG_BOOT_ANIMATION'; continue; }
      args=("$menu" "$work/menu.fbops" "$metrics" "$assets") ;;
    test-stage1-udev-tolerant.rb) args=(nixos/patches/stage-1-udev-trigger-tolerant.rb) ;;
  esac
  case $test_file in
    *.sh) interpreter=bash ;;
    scripts/test-offline-charging.py) interpreter=$python ;;
    *.py) interpreter=python3 ;;
    *.pl) interpreter=perl ;;
    *-udev-tolerant.rb|*-generation-menu-renderer.rb) interpreter=mruby ;;
    *.rb) interpreter=ruby ;;
    *) skip 'unknown interpreter'; continue ;;
  esac
  missing=()
  for tool in "$interpreter" "${needs[@]}"; do
    command -v "$tool" >/dev/null || missing+=("$tool")
  done
  if (( ${#missing[@]} )); then skip "missing: ${missing[*]}"; continue; fi
  run_check "$test_file" "$interpreter" "$test_file" "${args[@]}"
done
if ! $quick; then
  test_file='nix flake check'
  if command -v nix >/dev/null; then
    run_check "$test_file" nix flake check --offline ./nixos --no-write-lock-file --option builders ""
  else
    skip 'missing: nix'
  fi
fi
echo "PASS=$passed FAIL=$failed SKIP=$skipped EXCLUDE=$excluded (${SECONDS}s)"
(( failed == 0 )) || exit 1
(( skipped == 0 && passed > 0 )) || exit 3
