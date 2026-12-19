#!/usr/bin/env bash

# ---
# Module: Sheng EFI Artifact Verification
# Description: Verifies that downloaded boot and ESP artifacts belong to one reviewed commit
# Scope: Script
# ---
set -euo pipefail

usage() {
  echo "Usage: $0 BOOT_ARTIFACT_DIR ESP_ARTIFACT_DIR EXPECTED_COMMIT_SHA" >&2
  exit 2
}

die() {
  echo "EFI artifact verification failed: $*" >&2
  exit 1
}

[[ $# == 3 ]] || usage
boot_dir=$1
esp_dir=$2
expected_sha=$3
[[ $expected_sha =~ ^[0-9a-f]{40}$ ]] || die "expected commit must be a 40-character lowercase SHA"

boot_name=sheng-u-boot-android-direct-v4-boot_b.img
boot_img="$boot_dir/$boot_name"
boot_sum="$boot_img.sha256"
boot_revision="$boot_img.source-revision"
esp="$esp_dir/sheng-uboot-efi-esp/esp"
esp_manifest="$esp/manifest.sha256"
esp_sum="$esp_dir/sheng-uboot-efi-esp.manifest.sha256"
esp_revision="$esp_dir/sheng-uboot-efi-esp.source-revision"

for path in "$boot_img" "$boot_sum" "$boot_revision" "$esp_manifest" "$esp_sum" "$esp_revision"; do
  [[ -f $path && -s $path && ! -L $path ]] || die "missing, empty, or symbolic-link file: $path"
done
[[ ! -L $esp_dir/sheng-uboot-efi-esp && ! -L $esp ]] || die "ESP tree must not be a symbolic link"
# 固定 CI 树不包含已安装 ESP 上的随机种子、可选应用或设备配置。
unexpected=$(find "$esp" ! -type f ! -type d -print -quit)
[[ -z $unexpected ]] || die "ESP tree contains a link or special file"
unexpected=$(find "$esp" -mindepth 1 -maxdepth 1 \
  ! -name EFI ! -name loader ! -name manifest.sha256 -print -quit)
[[ -z $unexpected ]] || die "unexpected top-level ESP content"

for revision in "$boot_revision" "$esp_revision"; do
  printf '%s\n' "$expected_sha" | cmp -s - "$revision" ||
    die "boot and ESP source revisions must both equal $expected_sha"
done

# 比较完整字节，连同文件名、换行和记录数量一起检查。
recorded_boot_hash=$(sha256sum < "$boot_img")
recorded_boot_hash=${recorded_boot_hash%% *}
printf '%s  %s\n' "$recorded_boot_hash" "$boot_name" | cmp -s - "$boot_sum" ||
  die "boot image SHA-256 mismatch"

recorded_manifest_hash=$(sha256sum < "$esp_manifest")
recorded_manifest_hash=${recorded_manifest_hash%% *}
manifest_name=sheng-uboot-efi-esp/esp/manifest.sha256
if ! printf '%s  %s\n' "$recorded_manifest_hash" "$manifest_name" | cmp -s - "$esp_sum" &&
   ! printf '%s  out/%s\n' "$recorded_manifest_hash" "$manifest_name" | cmp -s - "$esp_sum"; then
  die "ESP manifest SHA-256 mismatch"
fi

# 从实际文件树重建清单，拒绝漏项、重复项和指向树外的路径。
(
  cd "$esp" || exit 1
  find EFI loader -type f -print0 | xargs -0 -r sha256sum -- | LC_ALL=C sort |
    cmp -s - <(LC_ALL=C sort manifest.sha256)
) || die "ESP payload SHA-256 mismatch"

shopt -s nullglob dotglob
entries=("$esp"/loader/entries/*)
[[ ${#entries[@]} == 1 && -f ${entries[0]} ]] || die "expected one immutable Sheng EFI entry"
entry=${entries[0]##*/}
[[ $entry =~ ^nixos-sheng-([A-Za-z0-9._+-]+)-[0-9a-f]{16}\.conf$ ]] || die "invalid EFI payload ID"
kernel_version=${BASH_REMATCH[1]}
version=${entry#nixos-sheng-}
version=${version%.conf}
payload="EFI/NixOS/sheng-$version"
printf 'type1\n' | cmp -s - "$esp/loader/entries.srel" || die "expected type1 entries.srel"

# 只接受构建器生成的指令。即使其中一行正确，重复字段仍可能改变启动目标。
awk -v entry="$entry" '
  NF == 0 || /^[[:space:]]*#/ { next }
  !/^[[:space:]]*(default|timeout|console-mode|editor)[[:space:]]/ || ++seen[$1] != 1 { exit 1 }
  $1 == "default" && (NF != 2 || $2 != entry) { exit 1 }
  END { if (seen["default"] != 1) exit 1 }
' "$esp/loader/loader.conf" || die "invalid or ambiguous ESP default"
awk -v base="/$payload/" -v version="$version" '
  BEGIN {
    expected["linux"] = base "linux"
    expected["initrd"] = base "initrd"
    expected["devicetree"] = base "sm8550-xiaomi-sheng.dtb"
  }
  NF == 0 || /^[[:space:]]*#/ { next }
  ++seen[$1] != 1 || NF < 2 { exit 1 }
  $1 in expected { if (NF != 2 || $2 != expected[$1]) exit 1; next }
  $1 == "version" && NF == 2 && $2 == version { next }
  $1 == "architecture" && NF == 2 && $2 == "aa64" { next }
  $1 !~ /^(title|sort-key|options)$/ { exit 1 }
  END { for (key in expected) if (seen[key] != 1) exit 1 }
' "${entries[0]}" || die "invalid or ambiguous EFI entry"
for path in EFI/BOOT/BOOTAA64.EFI loader/entries.srel "$payload"/{linux,initrd,sm8550-xiaomi-sheng.dtb,kernel.store-path}; do
  [[ -f $esp/$path && -s $esp/$path ]] || die "missing EFI payload file: $path"
done
kernel_path=$(cat "$esp/$payload/kernel.store-path")
[[ $kernel_path =~ ^/nix/store/[a-z0-9]{32}-linux-([A-Za-z0-9._+-]+)$ && ${BASH_REMATCH[1]} == "$kernel_version" ]] ||
  die "invalid kernel closure identity"

printf 'Commit: %s\nBoot SHA-256: %s\nESP manifest SHA-256: %s\nKernel: %s\nEntry: %s\n' \
  "$expected_sha" "$recorded_boot_hash" "$recorded_manifest_hash" "$kernel_path" "$entry"
