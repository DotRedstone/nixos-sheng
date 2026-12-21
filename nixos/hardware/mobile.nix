# ---
# Module: Mobile NixOS Base
# Description: Mobile NixOS specific hacks and stage-1 settings
# Scope: System
# ---

{ config, lib, pkgs, liveImage, rootPartition, stage2Only ? false, ... }:

let
  rootFilesystemUUID =
    if liveImage then "8fe20c31-5c24-4cef-a8eb-fbdcd6c98ffa"
    else "ee8d3593-59b1-480e-a3b6-4fefb17ee7d8";
  headlessStage1Source = pkgs.writeText "sheng-headless-stage1.rb" (
    (builtins.readFile ../patches/stage-1-headless-no-gui.rb)
    + "\n"
    + (builtins.readFile ../patches/stage-1-early-charge-guard.rb)
    + "\n"
    + (builtins.readFile ../patches/stage-1-headless-generation-menu.rb)
    + "\n"
    + (builtins.readFile ../patches/stage-1-boot-animation.rb)
  );
  headlessStage1Task = pkgs.runCommand "sheng-headless-stage1-task" { } ''
    mkdir -p $out
    cat ${pkgs.sheng-fb-painter}/share/sheng/menu-font.rb \
      ${headlessStage1Source} > $out/zz-sheng-headless-stage1.rb
  '';
  udevTolerantTask = pkgs.writeTextDir "zz-sheng-udev-tolerant.rb" (
    builtins.readFile ../patches/stage-1-udev-trigger-tolerant.rb
  );
  rootFsckTask = pkgs.writeTextDir "zz-sheng-root-fsck.rb" (
    builtins.readFile ../patches/stage-1-root-fsck.rb
  );
  stage1Firmware = pkgs.runCommand "sheng-stage1-firmware" { } ''
    mkdir -p $out/lib/firmware
    cp -r ${pkgs.sheng-firmware}/lib/firmware/qcom $out/lib/firmware/
  '';
  rootfsFirmware = pkgs.buildEnv {
    name = "sheng-rootfs-firmware";
    paths = [
      pkgs.sheng-stage2-firmware
      pkgs.sheng-touch-firmware
      pkgs.wireless-regdb
    ];
    pathsToLink = [ "/lib/firmware" ];
    ignoreCollisions = false;
  };
  closureInfo = pkgs.buildPackages.closureInfo {
    rootPaths = config.system.build.toplevel;
  };
  kernelModulesTree = pkgs.runCommand "sheng-kernel-modules-tree" {
    nativeBuildInputs = [
      pkgs.buildPackages.kmod
    ];
  } ''
    mkdir -p $out/lib
    cp -r ${config.mobile.boot.stage-1.kernel.package}/lib/modules $out/lib/
    chmod -R u+w $out/lib/modules

    version="$(basename "$out"/lib/modules/*)"
    depmod -b "$out" "$version"
  '';
  udevadmWrapper = pkgs.writeShellScript "udevadm-trigger-wrapper" ''
    out=$(${config.systemd.package}/bin/udevadm trigger "$@" 2>&1)
    ret=$?
    
    if [ $ret -ne 0 ]; then
      filtered=$(echo "$out" | grep -v 'qcom-battmgr' | grep -v 'Resource temporarily unavailable' || true)
      if [ -n "$filtered" ]; then
        echo "$filtered" >&2
        exit $ret
      fi
      exit 0
    fi
  '';
in
{
  mobile.enable = true;

  mobile.generatedFilesystems.rootfs = lib.mkForce {
    name = if liveImage then "sheng-live" else "nixos-sheng-rootfs";
    filesystem = "ext4";
    label = rootPartition;
    ext4.partitionID = rootFilesystemUUID;
    location = if liveImage then "/sheng-live.img" else "/rootfs.img";
    extraPadding = (if liveImage then 256 else 1024) * 1024 * 1024;

    # 使用 e2fsprogs 生成带元数据校验和的 ext4，并在 fakeroot 中
    # 保留 Nix 系统属主；容量预估在 mkfs 前重新按 4 KiB 对齐。
    nativeBuildInputs = [ pkgs.buildPackages.fakeroot ];
    buildPhases.copyPhase = lib.mkForce ''
      bash ${../../scripts/sheng-rootfs-image.sh} create \
        "$img" "$blockSize" "${toString config.users.groups.nixbld.gid}" \
        ${lib.escapeShellArg rootFilesystemUUID} ${lib.escapeShellArg rootPartition}
    '';

    # 新建镜像应当无错；不得依赖自动修复掩盖打包缺陷。
    buildPhases.checkPhase = lib.mkForce ''
      e2fsck -fn "$img"
    '';

    # Keep this aligned with Mobile NixOS' default rootfs.nix populate logic.
    populateCommands = ''
      mkdir -p ./nix/store
      echo "Copying system closure..."

      err=0
      while IFS= read -r path; do
        echo "  Copying $path"
        if test -e "$path"; then
          cp -prf "$path" ./nix/store
        else
          2>&1 printf "ERROR: path %q does not exist...\n" "$path"
          (( ++err ))
        fi
      done < "${closureInfo}/store-paths"

      if (( err > 0 )); then
        2>&1 printf "... Bailing out, %d errors.\n" "$err"
        exit 2
      fi

      echo "Done copying system closure..."
      cp -v ${closureInfo}/registration ./nix-path-registration

      echo "Creating system profile..."
      mkdir -p ./nix/var/nix/profiles
      ln -s ${config.system.build.toplevel} ./nix/var/nix/profiles/system-1-link
      ln -s system-1-link ./nix/var/nix/profiles/system

      echo "Injecting sheng rootfs firmware into /lib/firmware..."
      mkdir -p ./lib/firmware
      # Mobile NixOS' custom rootfs population does not copy the NixOS
      # firmware aggregate automatically. Merge the device-specific packages
      # first, then materialize them once so read-only store directories cannot
      # block a later package from adding files to the same subtree.
      cp -rL ${rootfsFirmware}/lib/firmware/. ./lib/firmware/

      echo "Injecting kernel modules into /lib/modules..."
      if [ -d ${kernelModulesTree}/lib/modules ]; then
        mkdir -p ./lib/modules
        cp -r ${kernelModulesTree}/lib/modules/* ./lib/modules/
      else
        echo "WARNING: sheng kernel modules tree has no lib/modules directory"
      fi
    '' + lib.optionalString liveImage ''
      mkdir -p ./boot/sheng-live
      cp ${config.system.build.shengLiveEfi}/* ./boot/sheng-live/
    '';

    additionalCommands = ''
      bash ${../../scripts/sheng-rootfs-image.sh} geometry "$img"
      echo ":: Adding hydra-build-products"
      (PS4=" $ "; set -x
      mkdir -p $out_path/nix-support
      cat <<EOF > $out_path/nix-support/hydra-build-products
      file rootfs $img
      EOF
      )
    '';
  };

  fileSystems."/" = lib.mkForce {
    device = "/dev/disk/by-partlabel/${rootPartition}";
    fsType = "ext4";
    neededForBoot = true;
    autoResize = true;
    options = [
      "noatime"
      "data=ordered"
      "barrier=1"
      "errors=remount-ro"
    ];
  };

  # Mobile NixOS stage-1 already checks the offline filesystem and expands it
  # to the existing linux partition. Do not run cloud-image partition growth
  # or a second online ext4 resize after switch-root on this Android GPT.
  boot.growPartition = lib.mkForce false;
  systemd.units."systemd-growfs-root.service".enable = false;

  mobile.boot.stage-1 = {
    compression = "gzip";
    crashToBootloader = false;

    # Start the native boot animation immediately after the kernel hands off
    # /dev/fb0, ahead of bootlogd's 0.5s wait and mruby's early task loop.
    earlyInitScripts = lib.mkBefore ''
      (
        export LD_LIBRARY_PATH="${config.mobile.outputs.extraUtils}/lib"
        export PATH="${config.mobile.outputs.extraUtils}/bin"
        mkdir -p /dev /proc /sys /run
        mount -t devtmpfs devtmpfs /dev 2>/dev/null || true
        mount -t proc proc /proc 2>/dev/null || true
        mount -t sysfs sysfs /sys 2>/dev/null || true
        if ! grep -q ' /run ' /proc/mounts 2>/dev/null; then
          mount -t tmpfs -o nosuid,nodev,strictatime,mode=755,size=25% tmpfs /run 2>/dev/null || true
        fi
        if [ -d /sys/firmware/efi ] && ! grep -q ' /sys/firmware/efi/efivars ' /proc/mounts 2>/dev/null; then
          mkdir -p /sys/firmware/efi/efivars
          mount -t efivarfs efivarfs /sys/firmware/efi/efivars 2>/dev/null || true
        fi
        cmdline=""
        [ -r /proc/cmdline ] && cmdline=" $(cat /proc/cmdline 2>/dev/null) "
        case "$cmdline" in
          *" sheng.boot-ui=0 "*) exit 0 ;;
        esac
        efireason=""
        efipath="/sys/firmware/efi/efivars/ShengBootReason-f14997e2-2327-432f-9f1c-115399fbe7a7"
        if [ -r "$efipath" ]; then
          efireason="$(dd if="$efipath" bs=1 skip=4 count=128 2>/dev/null | tr -d '\0')"
        fi
        bootcfg=""
        [ -r /proc/bootconfig ] && bootcfg="$(cat /proc/bootconfig 2>/dev/null)"
        sources="$cmdline $efireason $bootcfg"
        force_normal=0
        case "$sources" in
          *androidboot.force_normal_boot=1*|*androidboot.force_normal_boot=\"1\"*) force_normal=1 ;;
        esac
        charger=0
        power_key=0
        case "$sources" in
          *androidboot.mode=charger*|*androidboot.mode=\"charger\"*) charger=1 ;;
        esac
        for token in $sources; do
          case "$token" in
            bootinfo.pureason=*)
              raw="''${token#bootinfo.pureason=}"
              raw="''${raw#\"}"
              raw="''${raw%\"}"
              case "$raw" in
                0x[0-9a-fA-F]*|0X[0-9a-fA-F]*|[0-9]*)
                  val=$((raw & 0xff))
                  [ $((val & 0x80)) -ne 0 ] && power_key=1
                  [ $((val & 0x10)) -ne 0 ] && [ $((val & 0x80)) -eq 0 ] && charger=1
                  ;;
              esac
              ;;
          esac
        done
        if [ "$charger" -eq 0 ] || [ "$force_normal" -eq 1 ] || [ "$power_key" -eq 1 ]; then
          if [ -x "${config.mobile.outputs.extraUtils}/bin/sheng-fb-painter" ] && [ -d /etc/sheng-boot-animation ]; then
            printf 'normal\n' > /run/sheng-boot-ui.normal 2>/dev/null || true
            "${config.mobile.outputs.extraUtils}/bin/sheng-fb-painter" --animate /etc/sheng-boot-animation prepare /run/sheng-boot-ui >/dev/null 2>&1 &
          fi
        fi
      ) || true
    '';

    bootConfig = {
      # Keep normal boot output concise while retaining filesystem progress,
      # warnings, and errors. Kernel and systemd logs remain available later.
      log.level = "INFO";
      boot.fail.shell = true;
      gui.enable = false;
      splash.disabled = true;
      sheng_boot_animation.enable = true;
      sheng_generation_menu = {
        enable = true;
        timeout = 3;
      };
      sheng_early_charge_guard = {
        enable = true;
        critical_capacity = 2;
        boot_capacity = 5;
        # Charger-mode boots hand off to the low-power userspace target. This
        # timeout only guards an explicitly requested normal boot.
        max_wait_seconds = 30;
      };
    };

    gui.enable = false;

    tasks = [
      headlessStage1Task
      rootFsckTask
      udevTolerantTask
    ];

    contents = [
      { object = pkgs.sheng-boot-animation; symlink = "/etc/sheng-boot-animation"; }
    ];

    extraUtils = [
      pkgs.kbd
      pkgs.sheng-fb-painter
    ];

    shell.shellOnFail = true;

    kernel.modules = [ ];
    kernel.additionalModules = [ ];
    # Keep large device firmware in rootfs. Stage-1 only needs Qualcomm boot
    # firmware; including the full package makes boot.img exceed boot_b.
    firmware = [ stage1Firmware ];
  };

  mobile.boot.stage-1.fail.reboot = false;

  mobile.adbd.enable = lib.mkDefault true;

  mobile.beautification.silentBoot = lib.mkForce false;

  boot.kernel.enable = lib.mkIf stage2Only (lib.mkForce false);
  boot.bootspec.enable = lib.mkIf stage2Only (lib.mkForce false);
  hardware.deviceTree.enable = lib.mkIf stage2Only (lib.mkForce false);
  system.modulesTree = lib.mkForce (
    lib.optional (!stage2Only) kernelModulesTree
  );
  system.systemBuilderCommands = lib.mkIf stage2Only (lib.mkAfter ''
    # Stage-2 rebuilds reuse the kernel and modules already installed by the
    # flashable rootfs instead of adding the kernel build to their closure.
    ln -sfn /lib/modules "$out/kernel-modules"
    ln -sfn ${config.hardware.firmware}/lib/firmware "$out/firmware"
  '');
  environment.etc = lib.mkIf stage2Only {
    "modules-load.d/sheng-stage2.conf".text =
      lib.concatStringsSep "\n" config.boot.kernelModules + "\n";
  };

  documentation.enable = false;

  # Wrap udevadm trigger in stage-2 to prevent qcom-battmgr from polluting the journal with fatal errors
  systemd.services.systemd-udev-trigger.serviceConfig.ExecStart = lib.mkForce [
    ""
    "${udevadmWrapper} --type=subsystems --action=add"
    "${udevadmWrapper} --type=devices --action=add"
  ];
}
