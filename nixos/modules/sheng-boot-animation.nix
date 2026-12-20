# ---
# Module: Sheng Boot Presentation
# Description: Keep boot logs on the diagnostic VT and hand the native animation to the display manager
# Scope: System
# ---
{ config, lib, pkgs, ... }:
let
  painter = "${pkgs.sheng-fb-painter}/bin/sheng-fb-painter";
  control = "/run/sheng-boot-ui";
  hasDisplayManager = config.services.displayManager.enable;
in
{
  # VT1 belongs to the display manager, VT2 to the boot UI. The kernel can
  # append loglevel=6, so quiet alone is insufficient: kernel logs use VT3.
  # VT2 must also be mapped so fbcon activates DRM scanout before the native
  # painter writes fb0; otherwise U-Boot EFI boots leave the panel black.
  mobile.boot.defaultConsole = "tty3";
  boot.kernelParams = [ "quiet" "fbcon=vc:2-6" ];

  # Keep the full stage-1 bootlog and journal; this only changes presentation.
  systemd.settings.Manager.ShowStatus = false;
  # autovt@ 是模板别名，单独屏蔽 getty/kmsconvt 实例仍能从别名启动同一 VT。
  # 只屏蔽保留的实例，让 logind 在其他 VT 上继续使用各配置的模板。
  systemd.services."autovt@tty1".enable = false;
  systemd.services."autovt@tty2".enable = false;
  systemd.services."getty@tty1".enable = false;
  systemd.services."kmsconvt@tty1".enable = false;
  systemd.services."getty@tty2".enable = false;
  systemd.services."kmsconvt@tty2".enable = false;

  # Keep the stage-1 animation alive across stage-2 startup on minimal systems
  # until logind and user sessions are ready, avoiding a multi-second black VT3.
  systemd.services.sheng-minimal-boot-console = lib.mkIf (!hasDisplayManager) {
    description = "Hand off Sheng boot animation to minimal KMSCON console";
    wantedBy = [ "multi-user.target" ];
    after = [ "systemd-user-sessions.service" "systemd-logind.service" ];
    before = [ "getty.target" ];
    conflicts = [ "shutdown.target" "emergency.target" "rescue.target" "sheng-offline-charging.target" "sheng-offline-charging.service" ];
    unitConfig.ConditionPathExists = [ "!${control}.disabled" ];
    serviceConfig = {
      Type = "oneshot";
      RemainAfterExit = true;
      ExecStart = pkgs.writeShellScript "sheng-minimal-boot-console" ''
        if ! { IFS= read -r sheng_boot_mode < ${control}.mode && [ "$sheng_boot_mode" = charger ]; } 2>/dev/null; then
          # Pre-warm kmscon on tty3 (--no-switchvt + TTYReset) in parallel with
          # the 200ms fade-out so tty3 is cleared and ready before VT_ACTIVATE(3).
          ${pkgs.systemd}/bin/systemctl start --no-block autovt@tty3.service || true
          ${painter} --fade-console ${control} || true
        fi
      '';
    };
  };

  systemd.services.sheng-boot-splash = {
    description = "Sheng rounded boot animation";
    wantedBy = lib.optional hasDisplayManager "graphical.target";
    before = [ "display-manager.service" ];
    after = [ "local-fs.target" ];
    conflicts = [ "shutdown.target" "emergency.target" "rescue.target" "sheng-offline-charging.target" ];
    onFailure = [ "sheng-boot-details.service" ];
    unitConfig = {
      ConditionPathExists = [ "${control}.normal" "!${control}.disabled" "!${control}.done" ];
      ConditionKernelCommandLine = "!sheng.boot-ui=0";
    };
    serviceConfig = {
      Type = "simple";
      # Preload stage-2 assets while stage 1 still paints, then retire its
      # process and mappings. Preserve graphics mode and the last frame.
      ExecStart = "${painter} --animate-handoff ${pkgs.sheng-boot-animation} start ${control}";
      # Type=simple alone would allow GDM to stop us before the child had
      # acquired its writer lock. Complete startup only after its first paint.
      ExecStartPost = pkgs.writeShellScript "sheng-boot-splash-ready" ''
        for attempt in $(${pkgs.coreutils}/bin/seq 1 50); do
          test "$(cat ${control}.ready 2>/dev/null)" = "$MAINPID" && exit 0
          test -e ${control}.disabled && exit 1
          ${pkgs.coreutils}/bin/sleep 0.1
        done
        exit 1
      '';
      ExecStop = "${painter} --stop ${control}";
      TimeoutStartSec = 10;
      TimeoutStopSec = 5;
      StandardOutput = "journal";
      StandardError = "journal";
      Restart = "no";
    };
  };

  systemd.services.display-manager = lib.mkIf hasDisplayManager {
    preStart = lib.mkBefore ''
      # Do not replay the boot UI when a later system switch restarts units.
      ${pkgs.coreutils}/bin/touch ${control}.done
      # Acknowledge the writer's exit before the compositor acquires scanout.
      ${painter} --stop ${control} || true
    '';
    onFailure = [ "sheng-boot-details.service" ];
  };
  systemd.services.sheng-boot-details = {
    description = "Show Sheng boot diagnostics";
    wantedBy = [ "emergency.target" "rescue.target" ];
    unitConfig.DefaultDependencies = false;
    serviceConfig = {
      Type = "oneshot";
      ExecStart = "${painter} --details ${control}";
    };
  };
  environment.systemPackages = [
    (pkgs.writeShellScriptBin "sheng-boot-details" ''
      exec ${painter} --details ${control}
    '')
  ];
}
