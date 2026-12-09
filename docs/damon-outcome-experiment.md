# Sheng 7.1.8 Outcome-Aware DAMOS 实验

仅用于实验分支 `exp/damon-outcome`。目标是验证单节点 ARM64 上
`DAMOS_PAGEOUT + zram + MEMCG` 的可用性与开销；不改变默认系统的回收策略，
也不据此宣称生产可用。

## 内核来源与移植边界

| 项目 | 固定版本 |
| --- | --- |
| Sheng 7.1.8 基线 | `c4b27e2cec1371e166f443877812639d4d0d33da` |
| 实验内核 | [`a8d55f4d5e2f26a3d7f495d97349095894b2fb68`](https://github.com/DotRedstone/linux-sheng/commit/a8d55f4d5e2f26a3d7f495d97349095894b2fb68) |
| Outcome 参考实现（Linux 7.2.8） | `2f49989658e7551347c88d7441a321c363628109` |
| 实验补丁 | `0002–0008 + 0011`，不重复应用 0009/0010 |

内核修改均位于 `mm/damon/`、`include/linux/damon.h` 和 DAMON tracepoint
定义；不涉及设备驱动、DTS、固件或引导协议。

| 补丁 | 适配 |
| --- | --- |
| 0002 | 直接应用，保留迁移节点分配语义 |
| 0003 | 调整反馈函数位置、区域合并和分裂上下文；7.1.8 无 probe_hits |
| 0004 | 直接应用；防止直方图最小分数错误降至 0 |
| 0005 | 调整聚合阶段 age reset 上下文 |
| 0006 | 多槽位、分类反馈、sysfs 开关；补入 7.2.8 的失败配额计费、剩余配额判满和 apply 快合并 |
| 0007 | 直接应用至已适配的 0006；PAGEOUT/LRU 及 swap 耗尽反馈 |
| 0008 | 适配 M3 的聚合合并路径，补入单次 age 计数与收敛规则 |
| 0011 | 直接应用至已适配的 0008；补齐 7.1.8 split 返回值和槽初始化，保留全部联合测试 |

7.1.8 已有 core filters 参与 quota histogram，保留过滤检查。原始
`damon_pa_pageout()` 接口可承载 0007 的 ops-filter passed/applied 统计；
不需要将整个 7.2.8 DAMON 或 probes 子系统移植过来。

config 启用内建 DAMON、PADDR、VADDR、SYSFS、RECLAIM、LRU_SORT、STAT 和
feedback/histogram/backoff。STAT 默认不启动；M0 和 KUnit 不进入设备镜像。
原 MEMCG、SWAP、TRACING、FTRACE 及 ZRAM/ZSMALLOC 模块（zstd）保持不变。
虽然配置编译 NUMA 支持，但实机是否只暴露 node0 必须回读确认。

## 已有验证

- ARM64 GCC 15.2.0，设备 config 派生的 KUnit 配置：`olddefconfig` 成功，
  feedback=y/n 分别强制重编 `mm/damon/` 11 个编译单元，均无告警和错误。
- ARM64 QEMU virt 独立 KUnit 配置：damon 45/45、damon-operations 5/5、
  damon-sysfs 1/1。17 个 outcome 用例全部通过。
- 实际设备 config（KUnit=n），Clang 21.1.8 + ARM64 binutils 的独立
  `mm/damon/` 编译：11 个编译单元，无告警和错误。
- 使用同一 ARM64 设备配置以 Kbuild 编译结构尺寸探针：feedback=n/y
  的 `damon_region` 分别为 56/120 B，四槽数组为 64 B
  （单槽 16 B），`damos` 为 408/432 B；10,000 个 region 的
  对象净增约 625 KiB，不含 slab 页开销。
- 以上不证明真实 folio 回收、zram 性能、模块 ABI 或 Sheng 启动成功。

## 构建与刷机

在 ARM64 Nix 构建环境中运行：

```sh
nix build ./nixos#mobileAndroidBootimg -o out/mobile-bootimg
nix build ./nixos#nixosConfigurations.sheng.config.boot.kernelPackages.kernel \
  -o out/kernel-package
```

也可在实验分支运行 `Build Sheng Kernel` workflow，保持
`skip_release=true`。其 artifact 包含 boot 镜像、匹配模块包及 SHA256 清单。
本次 [ARM64 CI run 48282014178](https://github.com/DotRedstone/nixos-sheng/actions/runs/48282014178)
以分发仓 `a061d6ebecbb520102fd1d574dd2e3bb4010b3ef` 构建，
boot、匹配模块打包及上传均成功，release 跳过。下载并本地校验了：

| 文件 | 字节数 | SHA256 |
| --- | ---: | --- |
| `boot_sheng_nixos.img` | 57,384,960 | `5140bf36cada21c23f481384a78d94a5010f14fd9eccf2bd9105cd0d90c5ae47` |
| `sheng-linux-7.1.8-modules.tar.gz` | 214,581,565 | `dee01eaf0e68dfa4383f99b2f935d30c5cdab76464d89099df952f64098484bc` |

镜像具有 Android boot magic，成功提取内嵌 kernel config 与 stage-1
initrd；DAMON 全功能、MEMCG、TRACING、ZRAM 模块及 STAT 默认禁用
均已回读。模块 tar 中存在 zram、zsmalloc、nt36532e_ts；
zram 的 vermagic 为 `7.1.8 SMP preempt mod_unload aarch64`。
尚未刷机或在物理设备上加载模块。

检查镜像大小不超过 `boot_b` 的 192 MiB，校验 SHA256，并将当前可启动
7.1.8 镜像及其配套模块留作回滚；不要用不同版本的 boot 作盲目替代。

DAMON 为内建代码，但 PADDR/VADDR 会选择 PAGE_IDLE_FLAG；设备仍有多个
模块（包括 zram）。即使两个内核的 release 相同且 MODVERSIONS 未启用，
旧模块成功加载也不能证明二进制 ABI 兼容。正式实机对比应使用新内核的匹配
模块及相同的 stage-2 用户空间；不能安全切换模块时，另行构建匹配
`mobileRootfsImage` 作为独立测试环境。未经备份和确认，不覆盖现有 linux
分区。当前 boot-only 首轮仅限启动与内建接口验收；模块不匹配时停止性能试验。

进入 fastboot 后核对设备、现有活动 slot 和 Linux slot；保证 slot a 上有
可用 Android，且现有 Linux 仍使用 slot b。保存旧 boot_b 镜像之后仅执行：

```sh
fastboot getvar product
fastboot getvar current-slot
fastboot getvar partition-size:boot_b
fastboot flash boot_b out/mobile-bootimg
fastboot --set-active=b
fastboot reboot
```

本次不擦除 dtbo_b、不写 boot_a、linux、userdata 或其它分区。
回滚在 fastboot 下使用已验证的旧 boot_b 镜像、配套旧模块和原配置；
若 Linux 无法启动，可切回确认可启动的 Android slot a。

## 首轮只读验收

```sh
uname -a
zcat /proc/config.gz | grep -E 'CONFIG_(DAMON|ZRAM|ZSMALLOC|MEMCG|SWAP|TRACING|FTRACE)'
cat /sys/devices/system/node/online
cat /proc/swaps
cat /proc/meminfo | grep -E 'MemAvailable|SwapTotal|SwapFree'
cat /sys/block/zram0/comp_algorithm /sys/block/zram0/mm_stat
cat /sys/fs/cgroup/cgroup.controllers
cat /sys/kernel/mm/damon/admin/kdamonds/nr_kdamonds
sudo sh -c 'for f in /sys/module/core/parameters/outcome_*; do printf "%s=" "$f"; cat "$f"; done'
sudo dmesg | grep -Ei 'damon|zram|unknown symbol|version magic|BUG:|WARNING:|Oops'
```

确认没有启用 DAMON_RECLAIM、DAMON_LRU_SORT、DAMON_STAT 或其它活动
kdamond，没有模块异常、系统 OOM 或启动回归；检查触摸、显示、Wi-Fi、
USB-C 等基本设备能力。验收后才进入主动回收试验。

## PAGEOUT 对照试验

参考 `damon-outcome-lab/workloads/src/pageout_zram_helper.c` 与
`scripts/run_damon_pageout_zram.sh`。在目标设备用 ARM64 编译辅助器
（在 lab 根目录执行 `make -C workloads bin/pageout_zram_helper`），
不要使用 x86_64 二进制。

原脚本面向专用 QEMU guest，会重设 zram0、清空 DAMON/tracefs 控制面、
创建根 cgroup 并在 P3 填满 swap。**严禁直接在有桌面工作负载、正在使用
zram0 或运行其它 DAMON 实例的系统上调用。** 首轮先使用专用测试启动环境，
保证无人占用 zram0、无其他 swap、没有重要后台任务，确认退出可恢复；
若复用现有系统，则必须先改造脚本，使用独立测试 cgroup、tracefs 实例、
专用 swap 设备或保留原 zram 配置，并只操作自己创建的实例。ARM64
必须使用实际页大小及 RAM 区间；检查采样是否有效，不能默认沿用 QEMU
的极低区域数或按 NUMA 节点跨空洞推导全部物理 RAM。

初始参数可沿用实验协议：sample=5 ms、aggregation/apply=100 ms、
quota=8 MiB/500 ms（P1/P4）、fail charge=1/1024、48×250 ms 采样。
固定 zstd、页大小、zram 容量、配额、memcg 过滤、区域数、种子、充电和
温度状态。若实际覆盖率不足，先记录校准结果，再冻结参数；不要按 arm
分别调节。先进行 P1/P4 小规模烟雾试验，再运行下表配对实验。

| Arm | per-scheme outcome_feedback | spatial_mode | qsplit_stride_slices |
| --- | --- | --- | --- |
| 原始策略对照 | N | 0 | 4 |
| M1/M2 + qsplit | Y | 0 | 4 |
| 全栈 | Y | 2 | 4 |
| qsplit 步进敏感性（可选） | Y | 2 | 1 或 16 |

同一内核上的对照共享 7.2.8 配额计费/合并依赖；不是未修改的 7.1.8
内核对照。spatial=0 不关闭 qsplit，调整 stride 不是精确移除 qsplit
的消融。若需要后者，使用单独冻结的 0008 内核。N/Y 为
`schemes/0/quotas/outcome_feedback`，其余参数通过
`/sys/module/core/parameters/outcome_*` 写入并回读；每轮新建 scheme
以免遗留反馈状态。首先使用默认 M1/M2 参数。

- P1：目标后台 memcg 冷匿名页回收，前台冷热工作集作为干扰；
  确认后台置换、前台 swap 与延迟。
- P4：混合布局与相同 memcg 过滤；观察 M3 的分裂和合并行为。
- P2：mlock/不可驱逐页辨识；P3：swap 满与释放后的恢复。后两项仅在
  专用测试环境确认隔离与资源余量后执行，不作为桌面首测。

每个种子轮换 arm 顺序（先 3 个种子做功能门控，稳定后至少 12 个配对
种子），每轮清除测试负载、重新创建 scheme、回到同一 zram 初态。
同时记录：tried/applied/ops_filter_passed、quota exceeds、kdamond CPU、
region 数与 outcome trace、后台/前台 memcg RSS 和 swap、zram
orig/compr/mem_used、pswpin/out、memory PSI、前台延迟 p50/p95/p99，
以及温度和运行结束状态。trace 开销单独评估，采样模式在所有 arm 保持一致。

正确性门槛：非零目标回收、反馈和配额回读符合 arm、trace 不丢失、
无 OOM/BUG/卡死、前台未被错误回收，退出后 DAMON 与测试资源清理。
若减少 tried 或 CPU 但实际目标回收明显下降，不能将其解读为优化。
没有达到门槛或未采集到有效目标的轮次报告为失败/无效，不混入性能统计。

## Sheng 实机首轮：2026-12-09

设备已采用 U-Boot/EFI、systemd-boot 和 7.3.0 stage-2，故不刷
`boot_b`。从上述 CI boot 镜像提取 ARM64 EFI-stub Image、独立 Sheng
DTB 和配套 initrd，在 ESP 新建实验项，另行安装 7.1.8 模块目录并执行
`depmod -a 7.1.8`。EFI 变量只读，使用手动选择实验项；原默认项保持
不变，进入试验后恢复原 3 秒倒计时。

7.1.8 进入 stage-2、systemd running、无失败 unit，实际 `/proc/config.gz`
与已校验镜像配置一致。zram 成功使用匹配模块，zstd，3,803,132 KiB swap；
节点 `0`，三个内建 DAMON 策略均未运行。**EFI 启动路径下物理屏幕黑屏**，
尽管 DRM DSI connected、背光节点和 framebuffer 存在；仅以 ADB 无头
方式完成本轮，不认定显示验收通过。

### 协议与首轮结果

使用源实验辅助器 ARM64 编译结果及安全改造的脚本副本：保持
系统 zram0 配置，限定 P1/P4，用独立 memcg（1 GiB memory.max）和
tracefs instance，只在无其它 kdamond 时启动。保留 21 个 System RAM
不连续区间、初始 135 regions、min/max 128/512，5 ms sample、100 ms
aggregation/apply、配额 8 MiB/500 ms、fail charge 1/1024、12 s 窗口；
退出恢复反馈参数，不重置系统 swap。两场景各顺序执行同一 seed 101
的对照、spatial=0 反馈和完整栈（stride=4）。

| 场景 | Arm | tried GiB | applied MiB | kdamond CPU ms | 前台 swap KiB | M3 split trace |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| P1 | N | 115.12 | 64.20 | 3030 | 0 | 0 |
| P1 | Y spatial=0 | 28.70 | 64.19 | 2180 | 0 | 0 |
| P1 | Y spatial=2 | 26.53 | 64.20 | 2170 | 0 | 8 |
| P4 | N | 112.72 | 64.07 | 2630 | 0 | 0 |
| P4 | Y spatial=0 | 25.44 | 64.09 | 1540 | 0 | 0 |
| P4 | Y spatial=2 | 24.33 | 64.08 | 1470 | 0 | 17 |

完整栈相对对照 P1 tried/CPU 降低 76.95%/28.38%，P4 降低
78.41%/44.11%。applied 基本不变，前台 swap 始终为 0；P1 前台 p99
分别为 1170/1161/1157 µs，major fault 均为 0，操作速率小幅下降。
六轮都有结束标记，trace overrun/drop 均为 0，M3 分裂事件实际出现。
无内存 PSI stall、无 OOM/BUG，退出后 kdamond=0、zram 已用 0、
测试 cgroup 与 tracefs 实例均清理。tried 是累计尝试量，可能重复覆盖
同一物理区间，不能解读为唯一物理页数。

该结果仅是单种子、固定顺序、带 trace 的首轮功能及效果信号，
不代表统计显著性、总体应用性能或生产验收；需交错多种子和无 trace
复测。原始日志、执行脚本副本与摘要保存在本地 ignored 输出目录
`out/damon-outcome/latest-device-run/` 和 `out/damon-outcome/target-harness/`。

本轮结束重启返回 7.3.0，stage-2 profile 一致，systemd running。
`boot_b` 哈希和 `loader.conf` 与起始快照一致，现有启动项未被覆盖；
实际返回的旧 7.3.0 EFI entry 与首轮起始 entry 不同，不能声称精确
启动载荷相同。实验 EFI 项及 7.1.8 独立模块目录保留，便于继续复测。
