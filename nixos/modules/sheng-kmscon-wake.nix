# ---
# Module: Sheng KMSCON Power-Key Wake
# Description: Wakes minimal KMSCON display DPMS when the physical power key is pressed
# Scope: System
# Notes:
# - Only active when KMSCON is enabled without a graphical display manager (minimal profile).
# - Conflicts with sheng-offline-charging.target and never grabs pwrkey-event exclusively.
# ---

{ config, lib, pkgs, ... }:

let
  enabled = config.services.kmscon.enable && !config.services.displayManager.enable;
  wakeProgram = pkgs.writeScript "sheng-kmscon-wake" (
    builtins.replaceStrings
      [ "@python@" ]
      [ "${pkgs.python3}/bin/python3" ]
      (builtins.readFile ../scripts/sheng-kmscon-wake.py)
  );
in
{
  config = lib.mkIf enabled {
    boot.kernelModules = [ "uinput" ];

    systemd.services.sheng-kmscon-wake = {
      description = "Wake Sheng minimal KMSCON console on physical power key";
      wantedBy = [ "multi-user.target" ];
      after = [ "local-fs.target" ];
      conflicts = [
        "sheng-offline-charging.target"
        "display-manager.service"
        "shutdown.target"
      ];
      serviceConfig = {
        Type = "simple";
        ExecStart = "${wakeProgram}";
        Restart = "on-failure";
        RestartSec = 2;
      };
    };
  };
}
