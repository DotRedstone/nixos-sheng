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

## 2026-12-09 实机结果

已通过独立 EFI 菜单启动 `7.3.0-damon`，用户目视确认显示正常。
`systemd` 为 running、0 个失败 unit，实际 kernel config 与 CI 镜像
完全一致，zram 使用 `/lib/modules/7.3.0-damon` 的匹配模块，
zstd、3,804,668 KiB swap、node0、内建 DAMON 默认策略均未启动。
没有把 7.1.8 的显示问题带入本次试验。

带 trace 的 P1/P4 full 首轮均完成，applied 约 64 MiB；
观察到 M3 split 3/13 次、backoff skip 8881/11343 次，
trace overrun/drop 均为 0，前台 swap 均为 0。

随后执行 **18/18** 次无 trace 小样本矩阵（P1/P4 × 三组 × 三个种子）。
seed 101/103/107 的 arm 次序轮换为 N/Y0/Y2、Y0/Y2/N、Y2/N/Y0，
P1/P4 顺序交错；每轮 12 s、配额 8 MiB/500 ms、fail charge
1/1024、5 ms sample、100 ms aggregation/apply、stride=4。复用
原 zram0、专属 memcg 和实际不连续 System RAM 区间；
未在测量窗口开启 tracefs。所有轮次有结束标记，目标回收
不少于 60 MiB、前台 swap 始终为 0，P1 major fault 均为 0。

### 三种子组内中位数

| 场景 | Arm | tried GiB | applied MiB | kdamond CPU ms | P1 前台 p99 µs |
| --- | --- | ---: | ---: | ---: | ---: |
| P1 | N | 115.67 | 64.19 | 2930 | 728 |
| P1 | Y spatial=0 | 32.29 | 64.19 | 2980 | 728 |
| P1 | Y spatial=2 | 32.93 | 64.20 | 2820 | 720 |
| P4 | N | 104.66 | 64.07 | 3070 | — |
| P4 | Y spatial=0 | 38.14 | 64.08 | 2460 | — |
| P4 | Y spatial=2 | 41.12 | 64.07 | 2430 | — |

### 相对于同 seed 的 N 对照，逐配对百分比变化的中位数（范围）

| 场景 | Arm | tried | kdamond CPU | applied |
| --- | --- | ---: | ---: | ---: |
| P1 | Y spatial=0 | −72.50% (−74.28~−69.48%) | +1.71% (−23.95~+4.45%) | −0.006% |
| P1 | Y spatial=2 | −71.53% (−72.22~−65.53%) | −5.82% (−21.45~+8.87%) | +0.006% |
| P4 | Y spatial=0 | −59.24% (−63.56~−58.91%) | −20.39% (−22.46~−19.54%) | +0.012% |
| P4 | Y spatial=2 | −61.39% (−73.31~−48.61%) | −19.09% (−25.08~−14.74%) | +0.006% |

完整栈 P1 前台 p99/吞吐的配对中位变化分别为 −1.37%/−0.12%。
P1/P4 的尝试量在每个配对均明显减少；actual applied 几乎不变。
P4 CPU 收益在三个种子一致，P1 CPU 有明显波动，M3 相对仅反馈组也
未呈现一致收益。**本轮支持功能正常及减少无效扫描的效果，不支持
“全部场景 CPU 必然下降”或 M3 独立显著收益。** 后续需要扩大配对
种子、记录温度与 CPU 频率并复测。7.1.8 首轮使用 trace，不能与本轮
无 trace 数据直接作跨内核性能比较。

退出后 kdamond=0、反馈参数恢复默认、系统 zram used=0、测试 cgroup
与 tracefs instance 清理；内存 PSI 无 stall、无 OOM/BUG、系统 running。
原 `boot_b` 及正常 7.3.0 zram 模块哈希未变，原 `loader.conf` 完整
恢复。设备仍运行显示已验收的实验内核，下一次正常重启默认回原
7.3.0。原始日志、脚本副本及配对摘要保存在实验工作区的 ignored
`out/damon-outcome/latest-73-run/` 与 `out/damon-outcome/target-harness-73/`。
