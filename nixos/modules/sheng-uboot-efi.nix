# ---
# Module: Sheng U-Boot EFI Update
# Description: Installs validated EFI payloads and mirrors NixOS generations onto the dedicated linux-boot ESP.
# Scope: System
# Notes:
# - 普通 nixos-rebuild 只更新世代条目，不覆盖 EFI 内核或 stage-1。
# - 新载荷通过校验后才切换默认项；旧载荷仍留在 ESP 供回退。
# ---
{ config, lib, pkgs, ... }:

let
  cfg = config.services.sheng-uboot-efi;
  runtimeInputs = with pkgs; [ coreutils diffutils findutils gawk util-linux python3 ];
  generations = ../scripts/sheng-efi-generations.sh;
  shengEfiGenerations = pkgs.writeShellApplication {
    name = "sheng-efi-generations";
    inherit runtimeInputs;
    extraShellCheckFlags = [ "-x" ];
    text = ''
      # shellcheck source=${generations}
      source ${generations}
      stage_helper=${../scripts/sheng-efi-stage.py}
      state=${lib.escapeShellArg cfg.statePath}
      standalone_generations "$@"
    '';
  };
  shengEfi = pkgs.writeShellApplication {
    name = "sheng-efi";
    inherit runtimeInputs;
    extraShellCheckFlags = [ "-x" ];
    text = ''
      # shellcheck source=${generations}
      source ${generations}
      # shellcheck source=${../scripts/sheng-efi.sh}
      source ${../scripts/sheng-efi.sh}
      stage_helper=${../scripts/sheng-efi-stage.py}
      optional_helper=${../scripts/sheng-efi-optional.py}
      esp=${lib.escapeShellArg cfg.espPath}
      state=${lib.escapeShellArg cfg.statePath}
      profiles=/nix/var/nix/profiles
      nix_store=/nix/store
      current_system=/run/current-system
      main "$@"
    '';
  };
in
{
  options.services.sheng-uboot-efi = {
    enable = lib.mkEnableOption "the managed U-Boot EFI payload update path";
    espPath = lib.mkOption {
      type = lib.types.str;
      default = "/boot";
      description = "Mounted dedicated linux-boot EFI system partition.";
    };
    statePath = lib.mkOption {
      type = lib.types.str;
      default = "/var/lib/sheng-efi";
      description = "Persistent state containing the previous EFI loader configuration.";
    };
  };

  config = lib.mkIf cfg.enable {
    environment.systemPackages = [ shengEfi shengEfiGenerations ];

    systemd.tmpfiles.rules = [
      "d ${cfg.statePath} 0700 root root -"
    ];

    systemd.services.sheng-efi-sync-generations = {
      description = "Mirror Sheng NixOS generations into the EFI boot menu";
      after = [ "local-fs.target" ];
      wantedBy = [ "multi-user.target" ];
      serviceConfig = {
        Type = "oneshot";
        ExecStart = "${shengEfi}/bin/sheng-efi sync-generations";
      };
    };

    systemd.paths.sheng-efi-sync-generations = {
      wantedBy = [ "multi-user.target" ];
      pathConfig.PathChanged = "/nix/var/nix/profiles";
    };

    systemd.services.sheng-efi-mark-successful = {
      description = "Record a successful Sheng U-Boot EFI boot";
      after = [ "local-fs.target" "multi-user.target" ];
      wants = [ "local-fs.target" ];
      wantedBy = [ "multi-user.target" ];
      unitConfig.ConditionPathIsMountPoint = cfg.espPath;
      unitConfig.ConditionPathExists = "/sys/firmware/efi";
      serviceConfig = {
        Type = "oneshot";
        ExecStart = "${shengEfi}/bin/sheng-efi mark-successful";
      };
    };
  };
}
