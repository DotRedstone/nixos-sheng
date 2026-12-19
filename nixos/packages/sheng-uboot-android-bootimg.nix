# ---
# Module: Sheng U-Boot Android Boot Image
# Description: Packages the audited Sheng U-Boot EFI candidate as an Android v0 boot image
# Scope: Package
# Notes:
# - Experimental only: validate a backed-up boot_b; fastboot boot and boot_a are not valid on Sheng.
# - This package does not modify the stable Mobile NixOS boot image.
# ---
{
  autoFastboot ? false,
  androidDirectProbe ? false,
  bootUiPreview ? false,
  unixnuFdSha256 ? null,
  unixnuInitrdSha256 ? null,
  unixnuInitrdSize ? 0,
  # Keep the raw form as a separate ABL-entry experiment.  The normal
  # candidate stays gzip, matching the known-good Mobile NixOS boot image.
  rawPayload ? false,
  # Use the upstream Qualcomm U-Boot legacy Android layout verbatim for a
  # separate ABL-entry test: high base addresses and no ramdisk.
  upstreamAndroidLayout ? false,
  buildPackages,
  buildUBoot,
  dtc,
  lib,
  runCommand,
  shengUbootSrc,
}:
assert !bootUiPreview || androidDirectProbe;
assert unixnuFdSha256 == null || (bootUiPreview && builtins.match "[0-9a-f]{64}" unixnuFdSha256 != null);
assert builtins.isInt unixnuInitrdSize;
assert if unixnuInitrdSha256 == null then unixnuInitrdSize == 0 else
  bootUiPreview && unixnuFdSha256 != null &&
  builtins.match "[0-9a-f]{64}" unixnuInitrdSha256 != null &&
  unixnuInitrdSize >= 32 * 1024 * 1024 && unixnuInitrdSize <= 208 * 1024 * 1024 &&
  builtins.bitAnd unixnuInitrdSize 511 == 0;
let
  unixnu = unixnuFdSha256 != null;
  previewEnv = if unixnu then ./sheng-uboot-unixnu.env else ./sheng-uboot-ui-preview.env;
  firmware = (buildUBoot {
    pname = if bootUiPreview then "sheng-uboot-ui-preview-firmware" else if androidDirectProbe then
      "sheng-uboot-android-direct-probe-firmware" else if autoFastboot then
      if upstreamAndroidLayout then "sheng-uboot-upstream-fastboot-probe-firmware" else
      if rawPayload then "sheng-uboot-raw-fastboot-probe-firmware" else "sheng-uboot-fastboot-probe-firmware"
    else
      "sheng-uboot-android-bootimg-firmware";
    version = "2026.10-rc5";
    src = shengUbootSrc;
    defconfig = "qcom_defconfig";
    extraPatches = [
      ../patches/u-boot/sheng-baseline/common/0001-acm-stop-cancelled-rx.patch
      ../patches/u-boot/sheng-baseline/common/0002-acm-nonblocking-console.patch
      ../patches/u-boot/sheng-baseline/common/0003-button-kbd-events.patch
      ../patches/u-boot/sheng-baseline/common/0004-spmi-single-byte.patch
      ../patches/u-boot/sheng-baseline/common/0005-pmic-gpio-input-state.patch
      ../patches/u-boot/sheng-baseline/common/0006-simplefb-optional-properties.patch
      ../patches/u-boot/sheng-baseline/common/0007-button-kbd-navigation-repeat.patch
      ../patches/u-boot/sheng-baseline/common/0008-geni-se-enable-ahb-clocks-before-probe.patch
      ../patches/u-boot/sheng-baseline/common/0009-spi-qcom-geni-fifo-driver.patch
      ../patches/u-boot/sheng-baseline/sm8550/0001-pm8550b-repeater.patch
      ../patches/u-boot/sheng-baseline/sm8550/0002-snps-repeater-lifecycle.patch
      ../patches/u-boot/sheng-baseline/sm8550/0003-sm8550-unipro-clock.patch
      ../patches/u-boot/sheng-baseline/sm8550/0004-usb-cfg-noc-clock.patch
      ../patches/u-boot/sheng-baseline/sm8550/0005-unipro-divider.patch
      ../patches/u-boot/sheng-baseline/sm8550/0006-sm8550-qup1-se4-clock-pinctrl.patch
      ../patches/u-boot/sheng-baseline/sheng/0001-sheng-boot-dts.patch
      ../patches/u-boot/sheng-baseline/sheng/0002-usb2-pipe-clock.patch
      ../patches/u-boot/sheng-baseline/sheng/0003-sheng-abl-framebuffer.patch
      ../patches/u-boot/sheng-baseline/sheng/0004-efi-abl-boot-reason.patch
      ../patches/u-boot/sheng-baseline/sheng/0005-charger-hide-efi-menu.patch
      ../patches/u-boot/sheng-baseline/sheng/0009-efi-esp-linux-boot-only.patch
      ../patches/u-boot/sheng-baseline/sheng/0010-efi-oneshot-target.patch
      ../patches/u-boot/sheng-baseline/sheng/0011-sheng-spi4-touch-probe.patch
      ../patches/u-boot/sheng-baseline/sheng/0012-sheng-nt36532e-efi-touch.patch
    ] ++ lib.optionals androidDirectProbe [
      ../patches/u-boot/sheng-baseline/sheng/0013-sheng-verified-esp.patch
      ../patches/u-boot/sheng-baseline/sheng/0006-charger-bypass-direct-menu.patch
      ../patches/u-boot/sheng-baseline/sheng/0007-abl-boot-reason-embedded-dt.patch
      ../patches/u-boot/sheng-baseline/sheng/0008-charger-exclude-hard-reset.patch
    ];
    filesToInstall = if androidDirectProbe then [
      "u-boot.bin"
      "u-boot-nodtb.bin"
      "dts/dt.dtb"
      ".config"
    ] else [
      "u-boot-nodtb.bin"
      "u-boot.dtb"
      ".config"
    ];
    configurePhase = ''
      runHook preConfigure

      make qcom_defconfig
      scripts/kconfig/merge_config.sh -m .config board/qualcomm/qcom-phone.config
      cp ${./sheng-uboot.env} board/qualcomm/sheng.env
      ${lib.optionalString androidDirectProbe ''
        cp ${./sheng-uboot-esp.h} include/sheng-uboot-esp.h
        cp ${./sheng-uboot-esp.c} cmd/sheng_esp.c
        echo 'obj-y += sheng_esp.o' >> cmd/Makefile
        ${lib.optionalString unixnu ''
        # 仅绑定版包含交接命令。Nix 只接收核准摘要与长度。
        printf '#define SHENG_UNIXNU_FD_SHA256 "%s"\n' '${unixnuFdSha256}' > cmd/sheng_handoff.c
        printf '#define SHENG_INITRD_SHA256 "%s"\n' '${if unixnuInitrdSha256 == null then "" else unixnuInitrdSha256}' >> cmd/sheng_handoff.c
        printf '#define SHENG_INITRD_SIZE %sUL\n' '${toString unixnuInitrdSize}' >> cmd/sheng_handoff.c
        cat ${./sheng-uboot-handoff.c} >> cmd/sheng_handoff.c
        echo 'obj-y += sheng_handoff.o' >> cmd/Makefile
        ''}
        ${if bootUiPreview then ''
          # 每个变量仅保留一个定义；其余命令沿用直启候选的环境。
          awk '
            FNR == NR {
              if (/^[[:alnum:]_]+=/) override[substr($0, 1, index($0, "=") - 1)] = 1
              next
            }
            /^[^ \t]/ { skip = substr($0, 1, index($0, "=") - 1) in override }
            !skip
          ' ${previewEnv} ${./sheng-uboot-android-direct.env} > board/qualcomm/sheng-android-direct.env
          cat ${previewEnv} >> board/qualcomm/sheng-android-direct.env
        '' else "cp ${./sheng-uboot-android-direct.env} board/qualcomm/sheng-android-direct.env"}
      ''}
      ${lib.optionalString autoFastboot ''
        cat > board/qualcomm/sheng-ram-fastboot.env <<'ENV'
        # Deliberately do not scan storage: this is a no-display RAM-boot probe.
        bootdelay=0
        stdout=serial
        stderr=serial
        fastboot=fastboot -l $fastboot_addr_r usb 0
        bootcmd=run fastboot
        ENV
      ''}
      cat >> .config <<'CONFIG'
      CONFIG_DEFAULT_DEVICE_TREE="qcom/sm8550-xiaomi-sheng"
      # The ARM64 header subtracts Snapdragon's 0x80000000 RAM base.
      CONFIG_TEXT_BASE=0x80000000
      CONFIG_PHY_QCOM_PM8550B_EUSB2=y
      # [UEFI Core & Boot Manager]
      CONFIG_EFI_LOADER=y
      CONFIG_EFI_BINARY_EXEC=y
      CONFIG_EFI_BOOTMGR=y
      CONFIG_CMD_BOOTEFI=y
      CONFIG_CMD_BOOTEFI_BINARY=y
      CONFIG_CMD_BOOTEFI_BOOTMGR=y
      CONFIG_CMD_NVEDIT_EFI=y
      CONFIG_CMD_EFIDEBUG=y
      CONFIG_CMD_EFICONFIG=y
      # [UEFI Persistent Variable Store (linux-boot ESP /ubootefi.var)]
      CONFIG_EFI_VARIABLE_FILE_STORE=y
      # CONFIG_EFI_VARIABLE_NO_STORE is not set
      # CONFIG_EFI_RT_VOLATILE_STORE is not set
      CONFIG_EFI_VAR_BUF_SIZE=131072
      # [UEFI Protocols for Graphical Frontends & Kernel Handoff]
      CONFIG_EFI_DT_FIXUP=y
      CONFIG_EFI_LOAD_FILE2_INITRD=y
      CONFIG_EFI_RNG_PROTOCOL=y
      CONFIG_EFI_DEVICE_PATH_TO_TEXT=y
      CONFIG_EFI_DEVICE_PATH_UTIL=y
      CONFIG_EFI_LOADER_HII=y
      CONFIG_EFI_UNICODE_COLLATION_PROTOCOL2=y
      CONFIG_EFI_UNICODE_CAPITALIZATION=y
      # [UEFI GOP Display & Physical Key Input]
      CONFIG_VIDEO=y
      CONFIG_VIDEO_SIMPLE=y
      CONFIG_VIDEO_BPP32=y
      CONFIG_VIDEO_ANSI=y
      CONFIG_BUTTON_KEYBOARD=y
      CONFIG_CONSOLE_MUX=y
      # [Partition & FAT ESP Support]
      CONFIG_EFI_PARTITION=y
      CONFIG_PARTITION_UUIDS=y
      CONFIG_PARTITION_TYPE_GUID=y
      CONFIG_CMD_PART=y
      ${lib.optionalString androidDirectProbe ''
      CONFIG_CMD_ABOOTIMG=y
      CONFIG_CMD_ADTIMG=y
      CONFIG_CMD_EXPORTENV=y
      CONFIG_CMD_IMPORTENV=y
      CONFIG_CMD_BUTTON=y
      CONFIG_CMD_MEMORY=y
      ${lib.optionalString unixnu ''
      CONFIG_CMD_ENV_EXISTS=y
      CONFIG_CMD_HASH=y
      CONFIG_HASH_VERIFY=y
      ''}
      CONFIG_CMD_ITEST=y
      CONFIG_OF_LIBFDT_OVERLAY=y
      CONFIG_OF_EMBED=y
      # ABL passes over 1 KiB of bootargs; allow the test shell to retain them.
      CONFIG_SYS_CBSIZE=4096
      CONFIG_SYS_MAXARGS=128
      ''}
      CONFIG_CMD_FAT=y
      CONFIG_FS_FAT=y
      CONFIG_FAT_WRITE=y
      CONFIG_FAT_RENAME=y
      CONFIG_FS_FAT_HANDLE_SECTOR_SIZE_MISMATCH=y
      CONFIG_CMD_PMIC=y
      CONFIG_NO_FB_CLEAR=y
      # [Touch Stage 1 & 2: GENI SPI4, NT36532E FW Loader & EFI AbsolutePointer]
      CONFIG_SPI=y
      CONFIG_DM_SPI=y
      CONFIG_SPI_QCOM_GENI=y
      CONFIG_CMD_SPI=y
      CONFIG_CMD_SHENG_TOUCH_PROBE=y
      CONFIG_SHENG_NT36532E_TOUCH=y
      CONFIG_EFI_SHENG_ABSOLUTE_POINTER=y
      # 继承的 ABL 帧缓冲会在关机充电启动时短暂显示 U-Boot 标志。
      # CONFIG_VIDEO_LOGO is not set
      # This firmware only reads its EFI payload; Android slot writes stay with ABL.
      # CONFIG_EFI_HAVE_RUNTIME_RESET is not set
      # CONFIG_EFI_RUNTIME_UPDATE_CAPSULE is not set
      # CONFIG_EFI_CAPSULE_ON_DISK is not set
      # CONFIG_EFI_CAPSULE_FIRMWARE_RAW is not set
      # CONFIG_FASTBOOT_FLASH is not set
      CONFIG_ENV_DEFAULT_ENV_TEXT_FILE="${if androidDirectProbe then "board/qualcomm/sheng-android-direct.env" else if autoFastboot then "board/qualcomm/sheng-ram-fastboot.env" else "board/qualcomm/sheng.env"}"
      ${lib.optionalString autoFastboot ''
      # The USB probe must never expose a partition-writing fastboot command.
      # CONFIG_FASTBOOT_FLASH is not set
      ''}
      CONFIG
      make olddefconfig

      runHook postConfigure
    '';
    extraMeta = {
      description = if androidDirectProbe then
        "Experimental Sheng U-Boot direct Android A-slot RAM-boot probe" else if autoFastboot then
        "Experimental Sheng U-Boot USB fastboot RAM-boot probe" else
        "Experimental Sheng U-Boot EFI firmware for an Android v0 RAM-boot candidate";
      homepage = "https://source.denx.de/u-boot/u-boot";
      license = lib.licenses.gpl2Plus;
      platforms = [ "aarch64-linux" ];
    };
  }).overrideAttrs (old: {
    nativeBuildInputs = old.nativeBuildInputs ++ [ buildPackages.xxd ];
    postPatch = (old.postPatch or "") + ''
      test -s dts/upstream/src/arm64/qcom/sm8550-xiaomi-sheng.dts
      tail -n 1 dts/upstream/src/arm64/qcom/sm8550-xiaomi-sheng.dts | grep -Fqx '};'
      grep -Fq 'case GCC_UFS_PHY_UNIPRO_CORE_CLK:' drivers/clk/qcom/clock-sm8550.c
      grep -Fq 'GCC_CFG_NOC_USB3_PRIM_AXI_CLK' drivers/clk/qcom/clock-sm8550.c
      grep -Fq 'clk_bcr_update(priv->base + 0x77098)' drivers/clk/qcom/clock-sm8550.c
      test -s drivers/phy/qcom/phy-pm8550b-eusb2.c
      grep -Fq 'generic_phy_init(&qcom_snps_eusb2->repeater)' drivers/phy/qcom/phy-qcom-snps-eusb2.c
      grep -Fq 'qcom,pm8550b-eusb2-repeater' drivers/phy/qcom/phy-pm8550b-eusb2.c
      grep -Fq 'strcmp((const char *)part_info->name, "linux-boot")' lib/efi_loader/efi_disk.c
      grep -Fq 'diskobj->media.read_only = 1;' lib/efi_loader/efi_disk.c
      grep -Fq 'void efi_platform_consume_oneshot_target(void);' include/efi_loader.h
      grep -Fq 'efi_platform_consume_oneshot_target' lib/efi_loader/efi_helper.c
      grep -Fq 'ShengOneShotTarget' arch/arm/mach-snapdragon/board.c
      grep -Fq 'GCC_QUPV3_WRAP1_S4_CLK' drivers/clk/qcom/clock-sm8550.c
      grep -Fq '"qup1_se4"' drivers/pinctrl/qcom/pinctrl-sm8550.c
      test -s drivers/spi/spi-geni-qcom.c
      test -s cmd/sheng_touch_probe.c
    '';
  });
  firmwareImage = if androidDirectProbe then "${firmware}/u-boot.bin" else "${firmware}/u-boot-nodtb.bin";
  firmwareDtb = if androidDirectProbe then "${firmware}/dt.dtb" else "${firmware}/u-boot.dtb";
  payload = runCommand "sheng-uboot-android-bootimg-${if rawPayload then "raw" else "gzip"}-payload" {
    nativeBuildInputs = [ buildPackages.gzip ];
  } ''
    mkdir -p "$out"
    ${if rawPayload then
      "cp ${firmwareImage} \"$out/u-boot.bin\""
    else
      "gzip -n -c ${firmwareImage} > \"$out/u-boot.gz\""}
    printf 'unused' | gzip -n > "$out/ramdisk.gz"
  '';
in
runCommand (if bootUiPreview then "sheng-u-boot-ui-preview-preflight.img" else if androidDirectProbe then
  "sheng-u-boot-android-direct-probe.img" else if autoFastboot then
  if upstreamAndroidLayout then "sheng-u-boot-upstream-fastboot-probe.img" else
  if rawPayload then "sheng-u-boot-raw-fastboot-probe.img" else "sheng-u-boot-fastboot-probe.img"
else
  "sheng-u-boot-experimental-boot_b.img") {
  nativeBuildInputs = [
    buildPackages.android-tools
    buildPackages.binutils
    buildPackages.gzip
    buildPackages.python3
    dtc
  ];
  passthru = {
    inherit firmware payload;
    flashPartition = "boot_b";
    maximumBytes = 201326592;
    mode = if androidDirectProbe then "android-direct-probe" else if autoFastboot then
      if upstreamAndroidLayout then "upstream-fastboot-probe" else
      if rawPayload then "raw-fastboot-probe" else "fastboot-probe"
    else
      "efi";
  };
} ''
  test -s ${firmwareImage}
  test -s ${firmwareDtb}
  grep -Fx 'CONFIG_DEFAULT_DEVICE_TREE="qcom/sm8550-xiaomi-sheng"' ${firmware}/.config
  grep -Fx 'CONFIG_TEXT_BASE=0x80000000' ${firmware}/.config
  grep -Fx 'CONFIG_PHY_QCOM_PM8550B_EUSB2=y' ${firmware}/.config
  grep -Fx 'CONFIG_FS_FAT_HANDLE_SECTOR_SIZE_MISMATCH=y' ${firmware}/.config
  grep -Fx 'CONFIG_NO_FB_CLEAR=y' ${firmware}/.config
  ${lib.optionalString androidDirectProbe ''
    grep -Fx 'CONFIG_CMD_ABOOTIMG=y' ${firmware}/.config
    grep -Fx 'CONFIG_CMD_ADTIMG=y' ${firmware}/.config
    grep -Fx 'CONFIG_CMD_EXPORTENV=y' ${firmware}/.config
    grep -Fx 'CONFIG_CMD_IMPORTENV=y' ${firmware}/.config
    grep -Fx 'CONFIG_CMD_BUTTON=y' ${firmware}/.config
    grep -Fx 'CONFIG_CMD_MEMORY=y' ${firmware}/.config
    grep -Fx 'CONFIG_CMD_ITEST=y' ${firmware}/.config
    grep -Fx 'CONFIG_OF_LIBFDT_OVERLAY=y' ${firmware}/.config
    grep -Fx 'CONFIG_OF_EMBED=y' ${firmware}/.config
    grep -Fx 'CONFIG_SYS_CBSIZE=4096' ${firmware}/.config
    grep -Fx 'CONFIG_SYS_MAXARGS=128' ${firmware}/.config
    grep -Fx 'CONFIG_ENV_DEFAULT_ENV_TEXT_FILE="board/qualcomm/sheng-android-direct.env"' ${firmware}/.config
    strings ${firmwareImage} | grep -Fq '/SHENG/ANDROID.ENV'
    strings ${firmwareImage} | grep -Fq 'android_profile_version'
    strings ${firmwareImage} | grep -Fq 'preboot=setenv android_esp_dev; setenv sheng_oneshot_target; setenv sheng_next;'
    strings ${firmwareImage} | grep -Fq 'scsi scan && sheng_esp select'
    ${if unixnu then ''
      grep -Fx 'CONFIG_CMD_ENV_EXISTS=y' ${firmware}/.config
      strings ${firmwareImage} | grep -Fq '${unixnuFdSha256}'
      strings ${firmwareImage} | grep -Fq 'boot_unixnu_uefi=run android_console_quiet;'
      strings ${firmwareImage} | grep -Fq '/EFI/sheng/sheng-boot-ui.efi'
      strings ${firmwareImage} | grep -Fq 'sheng_handoff prepare'
      grep -Fx 'CONFIG_SUPPORT_RAW_INITRD=y' ${firmware}/.config
      grep -Fx 'CONFIG_SYS_BOOT_RAMDISK_HIGH=y' ${firmware}/.config
      strings ${firmwareImage} | grep -Fq 'sheng_handoff initrd'
      strings ${firmwareImage} | grep -Fq 'booti 0xa8000000 ''${unixnu_ramdisk} 0xb4000000'
      ${lib.optionalString (unixnuInitrdSha256 != null) ''
        strings ${firmwareImage} | grep -Fq '${unixnuInitrdSha256}'
        strings ${firmwareImage} | grep -Fq '/SHENG/UNIXNU-INITRD.img'
      ''}
      strings ${firmwareImage} | grep -Fq 'unixnu_fdt=if sheng_handoff diagnose;'
      strings ${firmwareImage} | grep -Fq '/SHENG/UNIXNU-UEFI.bin 0x3000c0'
    '' else ''
      strings ${firmwareImage} | grep -Fq 'sheng_consume_next=if test -n "''${scriptaddr}" && sheng_esp pending'
      strings ${firmwareImage} | grep -Fq 'sheng_stage_android_next=if test -n "''${scriptaddr}"'
    ''}
    strings ${firmwareImage} | grep -Fq '/SHENG/NEXT.ENV 0x100'
    strings ${firmwareImage} | grep -Fq '/SHENG/NEXT.ENV 0'
    strings ${firmwareImage} | grep -Fq 'sheng_next}" = touch-probe'
    strings ${firmwareImage} | grep -Fq 'sheng_touch_probe --auto-log'
    strings ${firmwareImage} | grep -Fq '/SHENG/TOUCH.TXT'
    strings ${firmwareImage} | grep -Fq 'sheng_next}" = touch-fw'
    strings ${firmwareImage} | grep -Fq 'sheng_touch_probe --fw-test --save'
    strings ${firmwareImage} | grep -Fq '/SHENG/TOUCHFW.TXT'
    strings ${firmwareImage} | grep -Fq '/SHENG/NVTFW.BIN'
    ! strings ${firmwareImage} | grep -Fq 'sheng_oneshot_target}" = shell'
    ! strings ${firmwareImage} | grep -Fq 'androidboot.boot_devices=soc/1d84000.ufshc'
  ''}
  ${lib.optionalString (!autoFastboot) ''
    strings ${firmwareImage} | grep -Fq 'boot_linux=${if bootUiPreview then "run android_console_quiet; run sheng_loader_quiet;" else "setenv sheng_oneshot_target;"}'
    strings ${firmwareImage} | grep -Fq 'boot_linux_fallback=${if androidDirectProbe then "if run sheng_load_legacy; then" else "for bootdev in 0 1 2 3 4 5 6 7; do"}'
    strings ${firmwareImage} | grep -Fq 'efi_handle_oneshot=if test "''${sheng_charger_boot}" = 1; then setenv sheng_oneshot_target; exit; fi;'
    strings ${firmwareImage} | grep -Fq 'if bootefi bootmgr; then run efi_handle_oneshot;'
  ''}
  grep -Fx '# CONFIG_VIDEO_LOGO is not set' ${firmware}/.config
  grep -Fx '# CONFIG_EFI_RUNTIME_UPDATE_CAPSULE is not set' ${firmware}/.config
  grep -Fx '# CONFIG_EFI_CAPSULE_ON_DISK is not set' ${firmware}/.config
  grep -Fx '# CONFIG_EFI_HAVE_RUNTIME_RESET is not set' ${firmware}/.config
  grep -Fx '# CONFIG_FASTBOOT_FLASH is not set' ${firmware}/.config
  strings ${firmwareImage} | grep -Fq 'qcom,pm8550b-eusb2-repeater'
  test "$(fdtget -t s ${firmwareDtb} /soc@0/usb@a600000 dr_mode)" = 'peripheral'
  fdtget ${firmwareDtb} /soc@0/usb@a600000 qcom,select-utmi-as-pipe-clk >/dev/null
  test "$(fdtget -t s ${firmwareDtb} /chosen/framebuffer@b8000000 format)" = 'a8r8g8b8'
  ${lib.optionalString autoFastboot ''
    grep -Fx 'CONFIG_ENV_DEFAULT_ENV_TEXT_FILE="board/qualcomm/sheng-ram-fastboot.env"' ${firmware}/.config
    grep -Fx '# CONFIG_FASTBOOT_FLASH is not set' ${firmware}/.config
    strings ${firmwareImage} | grep -Fqx 'bootcmd=run fastboot'
  ''}
  grep -Fx 'CONFIG_EFI_LOADER=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_BINARY_EXEC=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_BOOTMGR=y' ${firmware}/.config
  grep -Fx 'CONFIG_CMD_BOOTEFI=y' ${firmware}/.config
  grep -Fx 'CONFIG_CMD_BOOTEFI_BINARY=y' ${firmware}/.config
  grep -Fx 'CONFIG_CMD_BOOTEFI_BOOTMGR=y' ${firmware}/.config
  grep -Fx 'CONFIG_CMD_NVEDIT_EFI=y' ${firmware}/.config
  grep -Fx 'CONFIG_CMD_EFIDEBUG=y' ${firmware}/.config
  grep -Fx 'CONFIG_CMD_EFICONFIG=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_VARIABLE_FILE_STORE=y' ${firmware}/.config
  grep -Fx '# CONFIG_EFI_VARIABLE_NO_STORE is not set' ${firmware}/.config
  grep -Fx '# CONFIG_EFI_RT_VOLATILE_STORE is not set' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_VAR_BUF_SIZE=131072' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_DT_FIXUP=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_LOAD_FILE2_INITRD=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_RNG_PROTOCOL=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_DEVICE_PATH_TO_TEXT=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_DEVICE_PATH_UTIL=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_LOADER_HII=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_UNICODE_COLLATION_PROTOCOL2=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_UNICODE_CAPITALIZATION=y' ${firmware}/.config
  grep -Fx 'CONFIG_VIDEO=y' ${firmware}/.config
  grep -Fx 'CONFIG_VIDEO_SIMPLE=y' ${firmware}/.config
  grep -Fx 'CONFIG_VIDEO_BPP32=y' ${firmware}/.config
  grep -Fx 'CONFIG_VIDEO_ANSI=y' ${firmware}/.config
  grep -Fx 'CONFIG_BUTTON_KEYBOARD=y' ${firmware}/.config
  grep -Fx 'CONFIG_CONSOLE_MUX=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_PARTITION=y' ${firmware}/.config
  grep -Fx 'CONFIG_PARTITION_UUIDS=y' ${firmware}/.config
  grep -Fx 'CONFIG_PARTITION_TYPE_GUID=y' ${firmware}/.config
  grep -Fx 'CONFIG_UFS_QCOM=y' ${firmware}/.config
  grep -Fx 'CONFIG_CMD_SCSI=y' ${firmware}/.config
  grep -Fx 'CONFIG_FS_FAT=y' ${firmware}/.config
  grep -Fx 'CONFIG_FAT_WRITE=y' ${firmware}/.config
  grep -Fx 'CONFIG_FAT_RENAME=y' ${firmware}/.config
  grep -Fx 'CONFIG_SPI=y' ${firmware}/.config
  grep -Fx 'CONFIG_DM_SPI=y' ${firmware}/.config
  grep -Fx 'CONFIG_SPI_QCOM_GENI=y' ${firmware}/.config
  grep -Fx 'CONFIG_CMD_SPI=y' ${firmware}/.config
  grep -Fx 'CONFIG_CMD_SHENG_TOUCH_PROBE=y' ${firmware}/.config
  grep -Fx 'CONFIG_SHENG_NT36532E_TOUCH=y' ${firmware}/.config
  grep -Fx 'CONFIG_EFI_SHENG_ABSOLUTE_POINTER=y' ${firmware}/.config
  strings ${firmwareImage} | grep -Fq 'sheng_touch_probe'
  test "$(fdtget -t s ${firmwareDtb} /soc@0/dma-controller@a00000 status)" = 'okay'
  test "$(fdtget -t s ${firmwareDtb} /soc@0/geniqup@ac0000 status)" = 'okay'
  test "$(fdtget -t s ${firmwareDtb} /soc@0/geniqup@ac0000/spi@a90000 status)" = 'okay'
  test "$(fdtget -t s ${firmwareDtb} /soc@0/geniqup@ac0000/spi@a90000/touchscreen@0 compatible)" = 'novatek,NVT-ts-spi'
  test "$(fdtget -t s ${firmwareDtb} /aliases spi4)" = '/soc@0/geniqup@ac0000/spi@a90000'
  test "$(fdtget -t s ${firmwareDtb} / model)" = 'Xiaomi Pad 6S Pro 12.4'
  fdtget -t s ${firmwareDtb} / compatible | grep -Fqx 'xiaomi,sheng qcom,sm8550'

  kernel_image="$TMPDIR/kernel-with-dtb"
  cat ${payload}/u-boot.${if rawPayload then "bin" else "gz"} ${firmwareDtb} > "$kernel_image"
  mkbootimg \
    --header_version 0 \
    --kernel "$kernel_image" \
    --cmdline "" \
    ${if upstreamAndroidLayout then "--base 0x80000000" else ''
    --ramdisk ${payload}/ramdisk.gz \
    --base 0x00000000 \
    --kernel_offset 0x00008000 \
    --ramdisk_offset 0x01000000 \
    --second_offset 0x00000000 \
    --tags_offset 0x01e00000''} \
    --pagesize 4096 \
    -o "$out"

  size=$(stat -c %s "$out")
  test "$size" -le 201326592 || {
    echo "Android boot image is $size bytes; limit is 201326592" >&2
    exit 1
  }

  python3 - "$out" ${firmwareImage} ${firmwareDtb} ${payload}/u-boot.${if rawPayload then "bin" else "gz"} ${if upstreamAndroidLayout then "/dev/null" else "${payload}/ramdisk.gz"} <<'PY'
import pathlib
import struct
import sys
import zlib

image, nodtb_path, dtb_path, payload_path, ramdisk_path = map(pathlib.Path, sys.argv[1:])
data = image.read_bytes()
assert data[:8] == b"ANDROID!", "missing Android boot magic"
(
    kernel_size,
    kernel_addr,
    ramdisk_size,
    ramdisk_addr,
    second_size,
    second_addr,
    tags_addr,
    page_size,
    dt_size,
    unused,
) = struct.unpack_from("<10I", data, 8)
assert page_size == 4096, page_size
upstream_android_layout = ${if upstreamAndroidLayout then "True" else "False"}
assert kernel_addr == (0x80008000 if upstream_android_layout else 0x8000), hex(kernel_addr)
assert ramdisk_addr == (0x0 if upstream_android_layout else 0x01000000), hex(ramdisk_addr)
assert second_size == 0, second_size
assert second_addr == 0, hex(second_addr)
assert tags_addr == (0x80000100 if upstream_android_layout else 0x01E00000), hex(tags_addr)
assert dt_size == 0, dt_size
assert unused == 0, unused
align = lambda value: (value + page_size - 1) // page_size * page_size
kernel_start = page_size
kernel = data[kernel_start : kernel_start + kernel_size]
expected_payload = payload_path.read_bytes()
expected_dtb = dtb_path.read_bytes()
payload_is_raw = ${if rawPayload then "True" else "False"}
if payload_is_raw:
    assert expected_payload == nodtb_path.read_bytes()
    assert expected_payload[0x38:0x3c] == b"ARMd", "U-Boot is missing the ARM64 Image header"
    assert kernel == expected_payload + expected_dtb, "kernel payload is not raw U-Boot followed by its DTB"
else:
    assert kernel == expected_payload + expected_dtb, "kernel payload is not gzip U-Boot followed by its DTB"
    decompressor = zlib.decompressobj(wbits=16 + zlib.MAX_WBITS)
    assert decompressor.decompress(kernel) + decompressor.flush() == nodtb_path.read_bytes()
    assert decompressor.eof, "U-Boot gzip stream did not terminate"
    assert decompressor.unused_data == expected_dtb, "U-Boot DTB is not the trailing payload"
assert expected_dtb[:4] == b"\xd0\x0d\xfe\xed", "invalid flattened DTB magic"
ramdisk_start = align(kernel_start + kernel_size)
expected_ramdisk = ramdisk_path.read_bytes()
if upstream_android_layout:
    assert ramdisk_size == 0, ramdisk_size
    assert len(data) == ramdisk_start, "unexpected Android boot image tail"
else:
    assert data[ramdisk_start : ramdisk_start + ramdisk_size] == expected_ramdisk
    assert len(data) == align(ramdisk_start + ramdisk_size), "unexpected Android boot image tail"
PY
''
