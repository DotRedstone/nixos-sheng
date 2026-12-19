# shellcheck shell=bash
# stage-2 init 在 systemd 启动前用受限 PATH 运行此脚本。
if ! { IFS= read -r sheng_boot_mode < @control@.mode && [ "$sheng_boot_mode" = charger ]; } 2>/dev/null; then
  @painter@ --stop @control@ || true
  @painter@ --details @control@ || true
fi
