# Sheng 7.3.0 Outcome-Aware DAMOS 实验

基于已实机验收 EFI 显示时钟接管的内核
`125eb0c0bfb52e1ce3e15c1b8c976031fba09501`，以及成功构建该内核的
分发仓 `ff1b69d250e9e5b679affdc6868493e956675e48`。
当前实验内核固定为 `eea4cb24aa600393960e2755b5cc81c6373879cf`。前一轮 7.1.8 的
[实机实验记录](https://github.com/DotRedstone/nixos-sheng/blob/exp/damon-outcome/docs/damon-outcome-experiment.md)
保持独立；其 EFI 路径黑屏，不作为本次显示基线。

## 移植

- 0002 的 __GFP_THISNODE 已由 7.3 实现，不重复应用。
- 0003–0007：保留 7.3 的 region probe 布局、trace 接口、移动求和访问
  频率判定、core/ops filter 以及原生失败配额计费；新增反馈槽与 PAGEOUT/LRU
  分类反馈。
- 0008/0011：在 7.3 weighted probe merge 路径中加入 outcome/qsplit
  合并约束，保留原有访问频率和区域大小约束、原生 split 返回值、
  probe 更新及已有额外区域收敛逻辑。补齐所有 17 个 outcome KUnit。
- config 启用完整 DAMON 实验栈，STAT 默认不启动，M0、KUnit 不进入实机镜像。
  不改变硬件驱动、DTS、设备固件、默认系统回收策略。
- 内核构建使用 `LOCALVERSION=-damon`，modDirVersion 为
  `7.3.0-damon`；独立模块目录避免覆盖正常内核 `/lib/modules/7.3.0`。

## 验证

- ARM64 QEMU KUnit：54/54 PASS（damon 48、damon-operations 5、
  damon-sysfs 1），全部 17 项 outcome 联合测试通过。
- ARM64 Clang 21.1.8：基于当前实机配置，feedback=y/n 两种配置
  `mm/damon/` 各 11 个编译单元无告警或错误。
- 本地内核 release 为 `7.3.0-damon`。
- [完整 ARM64 CI 48301946181](https://github.com/DotRedstone/nixos-sheng/actions/runs/48301946181)
  成功，boot 和匹配模块下载后 SHA256 校验通过：

  | 文件 | 字节数 | SHA256 |
  | --- | ---: | --- |
  | `boot_sheng_nixos.img` | 57,683,968 | `8f7d7071faf102aebc1213ae418b6e8ae14a3a4cbf457ea09e069012a7c675fa` |
  | `sheng-linux-7.3.0-damon-modules.tar.gz` | 219,815,107 | `ad6ffca941a785d6ccb788dc16cebaffadc5552520098e5242da194ddea26033` |

- 从 boot 镜像提取的 7.3 DTB，与实机正常 7.3.0 EFI DTB 的 SHA256
  **完全相同**（`7c0b1fe2dc8479a20af3bcc04834b9c16e80b7459cb4d8d383ba8d19a05839eb`）。
  对照实机 `/proc/config.gz`，新镜像仅新增/启用 DAMON 相关配置及
  依赖 `PAGE_IDLE_FLAG`，其它 Kconfig 项相同。
- 上述验证不证明实机显示、zram 端到端回收或性能。

## 设备实验边界

保留原 7.3.0 EFI 默认项和模块树。在 ESP 新建独立实验入口，
只在确认镜像、DTB、initrd、模块包摘要后写入新目录；模块安装到
`/lib/modules/7.3.0-damon`。不刷 boot_b、boot_a、linux 镜像、
userdata，不替换 EFI 管理器。EFI 运行时变量只读，使用手动菜单选择；
临时延长菜单等待时间，实验启动后恢复原 `loader.conf`。

本轮先验收实际屏幕、启动项、uname、配置、匹配 zram 模块及
设备状态。若显示仍黑屏，终止该轮并返回原启动项，不将黑屏归因于
DAMON。在设备状态确认后，按独立 memcg、tracefs、保留现有 zram
的协议执行 P1/P4，先做一组烟雾试验，再交错至少三个种子。
