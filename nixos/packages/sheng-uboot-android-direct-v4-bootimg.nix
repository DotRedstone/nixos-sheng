# ---
# Module: Sheng U-Boot Android v4 probe image
# Description: Packages the direct Android probe for persistent boot_b testing
# Scope: Package
# Notes:
# - Experimental: the device must have a backed-up boot_b and a valid dtbo_b.
# ---
{
  bootUiPreview ? false,
  unixnuFdSha256 ? null,
  unixnuInitrdSha256 ? null,
  unixnuInitrdSize ? 0,
  buildPackages,
  directProbe,
  runCommand,
}:
assert bootUiPreview || (unixnuFdSha256 == null && unixnuInitrdSha256 == null && unixnuInitrdSize == 0);
let
  probe = if bootUiPreview then directProbe.override {
    inherit bootUiPreview unixnuFdSha256 unixnuInitrdSha256 unixnuInitrdSize;
  } else directProbe;
  firmware = probe.passthru.firmware;
in
runCommand (if bootUiPreview then "sheng-u-boot-ui-preview-boot_b.img" else "sheng-u-boot-android-direct-v4-probe.img") {
  nativeBuildInputs = [ buildPackages.android-tools buildPackages.binutils buildPackages.python3 ];
  passthru = {
    inherit firmware;
    flashPartition = "boot_b";
    maximumBytes = 201326592;
    mode = if bootUiPreview then "boot-ui-preview" else "android-direct-v4-probe";
  };
} ''
  # Reuse the direct-probe derivation's full .config, DTB, and string assertions.
  test -s ${probe}
  test -s ${firmware}/u-boot.bin
  strings ${firmware}/u-boot.bin | grep -Fqx 'bootcmd=${if unixnuFdSha256 != null then "run sheng_boot_entry" else if bootUiPreview then "run sheng_boot_entry; run boot_linux" else "run menucmd; run boot_linux; reset"}'
  ${if bootUiPreview then ''
    strings ${firmware}/u-boot.bin | grep -Fq '/EFI/sheng/sheng-boot-ui.efi'
  '' else ""}# 沿用独立 sheng-u-boot e569053 已通过 B 槽冷启动的封装参数。
  # 仅是已验证设备的 ABL 兼容性配置，不代表 Android ROM 或补丁状态。
  mkbootimg \
    --header_version 4 \
    --kernel ${firmware}/u-boot.bin \
    --ramdisk /dev/null \
    --os_version 17.0.0 \
    --os_patch_level 2026-11 \
    --pagesize 4096 \
    -o "$out"

  python3 - "$out" ${firmware}/u-boot.bin <<'PY'
import pathlib
import struct
import sys

image = pathlib.Path(sys.argv[1]).read_bytes()
firmware = pathlib.Path(sys.argv[2]).read_bytes()
assert image[:8] == b"ANDROID!"
kernel_size, ramdisk_size, os_version, header_size = struct.unpack_from("<4I", image, 8)
header_version = struct.unpack_from("<I", image, 40)[0]
assert header_version == 4
assert header_size == 1584, header_size
assert os_version == 0x220001AB, hex(os_version)
assert kernel_size == len(firmware)
assert ramdisk_size == 0
assert image[4096 : 4096 + kernel_size] == firmware
assert len(image) <= 201326592
PY
''
