# ---
# Module: Sheng Suspend Diagnostics
# Description: 为单独的诊断内核启用分阶段挂起测试。
# Scope: Host
# ---
# Notes:
# - 仅在独立诊断配置的额外模块列表中导入，保持发行内核配置不变。

{ ... }:
{
  mobile.kernel.structuredConfig = [
    (helpers: {
      PM_DEBUG = helpers.yes;
      # Kconfig 根据 PM_SLEEP 和 PM_DEBUG 推导此项，由配置校验器核对。
      PM_SLEEP_DEBUG = helpers.yes;
    })
  ];
}
