# sheng 功放待机与指纹唤醒验证方案

只在后续单独授权的有人值守实验中操作设备。本文以 `nixos-sheng@15c3d7b` 和 `linux-sheng@125eb0c` 为基线。驱动匹配、Android 6.18.39 对照和候选来源见[硬件 PR 审计](sheng-open-prs-audit_zh.md#挂起相关的三个候选)。保持系统挂起禁令，两个候选分开验证。下列电池读数示例为合成数据。

## #48　测量播放后的整机静置功耗

### 2026-12-20 的六路定位

B 槽 Linux 7.3.0 的 `04-suspend-hw.txt:33–41,106–107,126–129,181,345–368` 可通过控制器物理地址、TLMM 线号和板级 DTS:1128–1251 交叉匹配。六颗均报告 35a42、修订 A1。当时中断计数均为零，不能由此判断播放、保护中断或睡眠时的电流。

| Linux 设备 | 控制器（sm8550.dtsi:1311、2206） | 声道前缀 | TLMM | 当次 Linux IRQ |
| --- | --- | --- | --- | --- |
| 1-0040 | i2c8 / 880000 | BLH | 8 | 217 |
| 1-0041 | i2c8 / 880000 | BLL | 17 | 218 |
| 1-0042 | i2c8 / 880000 | BRL | 85 | 238 |
| 5-0040 | i2c5 / a94000 | TRL | 98 | 239 |
| 5-0041 | i2c5 / a94000 | TLH | 99 | 240 |
| 5-0042 | i2c5 / a94000 | TLL | 119 | 241 |

脚本要求六组完整地址和前缀一一匹配，逐行保留 `amps.<前缀>.address`，离线核算也检查。旧 JSONL 缺少总线证据，须重采。IRQ 可动态分配，不作硬编码准入条件。总线编号变化时先用 `readlink -f /sys/bus/i2c/devices/*-004[012]`、设备树前缀和 `grep cs35l43 /proc/interrupts` 重建映射。不能把 `0-0042` 的 FSA4480 算作功放。

### 分开验证三个候选

以下均为独立的 [7.3 离线候选](patches/sheng-7.3-suspend-candidates-draft.md#离线复核)，每次从同一原版重新开始。A1、A2、A3 是补丁编号，后文 A1、B1 等文件名是实验轮次。

| 补丁 | 预期结果与否决条件 |
| --- | --- |
| [A1 布尔属性](patches/sheng-7.3-a1-cs35l43-vpbr.patch) | 六个 `cirrus,vpbr-enable = <1>` 改为空属性。`cs35l43.c:2423–2424,2379–2383` 仍按存在性设置 VPBR 保护位。对照启动后六条布尔告警应消失，六路均绑定，阈值、共享复位、正常播放和保护行为不变。不能据此推断省电。 |
| [A2 待机模式](patches/sheng-7.3-a2-cs35l43-standby.patch) | 与 PR #48 的内核提交 `024eda338` 的板级 DTS 逐字节相同，只增加六处属性。用于下文 B 组，保留基线上的布尔属性写法。与 A1 的上下文重叠，勿叠加。 |
| [A3 驱动清理](patches/sheng-7.3-a3-cs35l43-runtime-pm.patch) | 只修 `cs35l43.c:2792–2818,2821–2843` 的 PM 计数。standby 注册失败不再无对应 get 就 put，移除不再重复 disable。hibernate 保持原有配对，包括 get_sync 返回负值仍须 put 的路径。不改变正常播放期间的电源策略。 |

**A3 禁止实机解绑。** 宿主测试覆盖两种模式的组件注册失败、移除和 PM 恢复错误。`cs35l43.c:2745–2755,2786–2801` 的队列分配与共享 IRQ 申请失败还需单独处理。`939–948,1264–1271,1885–1934,2811–2831` 的邮箱、错误工作和 IRQ 可能在撤电或销毁锁后访问设备。晋级前需在隔离环境注入队列待执行、重新入队和 IRQ 并发，先停止本设备的事件源、同步本设备的处理函数、排空工作，再保证组件和 DSP 的最后访问早于撤电，最后释放队列和锁。不能关闭整条共享 IRQ，也不能以计数配平推断拆除安全。

**VA、VP 供电仍待确认。** `Documentation/devicetree/bindings/sound/cs35l43.txt:3–11` 要求两路 supply，六节点均未声明。`cs35l43.c:2669–2699` 的 bulk get/enable 可在 `drivers/regulator/core.c:2458` 回退 dummy，能读出芯片 ID 只说明当时有电。Android 仓库 `9e39dbffd` 的 `android/device/xiaomi/sheng/prebuilts/dtbo.img` 中第 47、48 项（从零计）均含六个 standby、VPBR 数值属性，也未给出 VA/VP phandle。预置覆盖层不证明实际选择或供电接线。

后续先查板图或已确认的电源树，将每颗 VA、VP 对应到真实供电和共享消费者，再用只读 `/sys/kernel/debug/regulator/regulator_summary` 比对播放前后及恢复后的引用数。确认后单独补齐六组 `VA-supply`、`VP-supply` 并复核电压、时序、探测延迟和音频恢复。当前三个候选均预计保留 12 条 dummy 告警。不要虚构固定电压、关闭必需供电检查或直接开关共享电源。

### 先确定变量

| 项目 | A | B |
| --- | --- | --- |
| 源码 | 固定显示接管修复的 `125eb0c` | 同一基线，仅移植内核 `024eda338` 的六行 DTS 属性 |
| `cirrus,low-pwr-mode-standby` | 六处均不存在 | 六处均存在 |
| 预期驱动路径 | 允许 3000 ms autosuspend，DSP 运行后可进入 hibernate | DSP 启动后发 PREVENT_HIBERNATE，跳过该 runtime PM 初始化 |

`sound/soc/codecs/cs35l43.c:977–979,1440–1499,2467,2792–2804,2834–2843` 按属性存在性选模式。**回退必须删除属性，写 `<0>` 仍选 B。** 不要直接换用旧 PR 内核，避免同时回退显示时钟。保持 boot 路径、内核配置、模块、DSP 固件、UCM、桌面、调度策略一致。若启用诊断模块，两边同时启用。保存两个候选的完整提交、DTB 摘要和对应系统身份，不能仅看 `uname -r`。

- 后续构建时，传统路径按配对的 `boot_b` 与 `linux` 管理，EFI 路径核对同一条目引用的 kernel、initrd、DTB 和系统闭包。预先验证已知良好配对与回程，勿改 Android A 槽、userdata 或共享 GPIO90。禁止带电拆机、串接电池表或强制拉低单颗功放复位。
- 本地操作，拔掉 USB、扩展坞及充电器，保持盖板打开、音频输出固定为内置扬声器。选择相近电量和环境温度，建议每组起始 SOC 相差不超过 3 个百分点、电池温度相差不超过 1 °C。确认无更新、下载、蓝牙音频、录音及后台播放。记录实际无线状态，勿在窗口内切换。
- 主比较用清醒、相同低亮度、同一静态画面。先确认测量窗口内不会自动熄屏或进入屏保。若不能稳定保持，单独做手动息屏组，将两端亮屏操作和耗时标准化。不要混合这两类结果。真实系统挂起另按[单阶段流程](sheng-suspend-audit_zh.md#逐档运行)验收，不计入静置窗口。

### 测点与一次性采样

板级 DTS:118–119 选择 Xiaomi PMIC-GLINK。`drivers/power/supply/qcom_battmgr.c:432–469,901–935,1432–1462,1638,1711–1717` 注册 `qcom-battmgr-bat`，通过 GLINK 读取属性。Xiaomi 分支已对 FG1 + FG2 电流取反，**不要再按双电芯乘二或除二**。按 `Documentation/power/power_supply_class.rst:49–53,139–142`，电流、电压、电量、温度单位分别为 µA、µV、µAh、0.1 °C。计数器可以为负，只用差值。先确认断电状态为 Discharging、电流符号一致、计数器随放电单调变化。GLINK 读取也有开销，避免持续轮询。

使用 [sheng-audio-standby-ab.sh](../scripts/sheng-audio-standby-ab.sh)（Bash、Python 3.9+）。`sample` 每次只读一次现场并向标准输出打印一行 JSON，操作者自行选择保存位置。脚本不播放、不改 mixer 或系统配置。优先在私有目录保存，样本含 boot ID。已有 JSONL 直接交给 `window` 或 `compare`，这两种模式不访问设备。旧记录缺少 `board` 时须重采。

离线复现用 `sample A start --root DIR`。快照须包含 `sys/`、`proc/`、`clocks`（采样当时的 CLOCK_BOOTTIME 与 CLOCK_MONOTONIC 秒数，以空格分隔），以及采集端在六个已核实的 DT 节点独立枚举属性后保存的 `standby.json`。A 组清单格式如下，B 组对应六项均为 `true`。无法确认时停止，禁止依据预期组别或残缺副本反填。根目录不能是链接，内部只接受指向快照内的相对链接，包括驱动和声卡的 DT 链接。

```json
{"BLH":false,"BLL":false,"BRL":false,"TRL":false,"TLH":false,"TLL":false}
```

`amps` 逐颗记录属性存在性、runtime 状态和累计暂停毫秒数。判定属性缺失时复核父目录，采样结束再比对六组设备、驱动和 DT 目录身份、前缀、地址与属性。两次检查间的瞬时变化仍可能漏检。B 显示 unsupported 或没有计时不能证明芯片实际耗电。

依据 `04-suspend-hw.txt:25–26`、板级 DTS:210–215 和 `nixos/hardware/audio/ucm2/Xiaomi/sheng/HiFi.conf:57–81,85–132`，扬声器用板载 PCM 0，耳机用 PCM 1。脚本核对 `proc/asound/cardN/id` 与 `sys/class/sound/cardN/id` 均为 `XiaomiPad6SPro`，其 `device/of_node` 必须指向同一 `sys/firmware/devicetree/base/sound`，并检查 `qcom,sm8550-sndcard` 与 `Xiaomi-Pad6SPro`。`board` 保存卡号和标识，`pcm` 保留各播放子流。缺板载 `pcm0p/sub0`、PCM 0 属于其他卡、跨启动卡号变化均停止。脚本会先输出现场再检查 PCM，失败时保留 XRUN 等信息。**任何命令非零退出都停止该轮，不要追加覆盖失败样本。**

从仓库根目录设置一次路径，以下示例按 A1 命名。每一行都须在对应阶段手动执行，不能连续粘贴运行。

```bash
umask 077
ab="$PWD/scripts/sheng-audio-standby-ab.sh"
logs=$(mktemp -d "$HOME/sheng-audio.XXXXXXXX")
```

### 每个候选的操作顺序

1. 冷启动，待热状态平稳。检查 `wpctl status`、`cat /proc/asound/pcm` 与 `grep -H . /proc/asound/card*/pcm*p/sub*/status`。先记录未主动播放的对照，标注启动音是否已启动 DSP。每段测量前后用同样方法确认 PCM 已关闭。
2. 在同一音频会话内确认输出设备及当前音量，使用已验证、音量较低的本地短语音文件，例如 `pw-play --volume=0.10 ./speaker-check.wav`。不要直接切 mixer、绕过保护或使用高电平扫频。记录左右声道、六个位置有无声音、爆音或异常发热。UCM 同时控制六路，双声道听感只能初筛，逐颗验收要有独立路由或固定位置近场测量。
3. 退出播放器，确认 PCM 关闭，等候至少 10 秒跨过驱动的 3 秒门槛。保持同一画面，手动记录起点。示例 `"$ab" sample A start > "$logs/A1.jsonl"`。用外部时钟计时，建议固定 15 分钟。窗口内不操作设备、不接线、不运行采样任务。终点手动运行 `"$ab" sample A end >> "$logs/A1.jsonl"`。两端时间由样本记录。要测未播放窗口，按相同时长在第 1 步之后单独取样并另命名。
4. 再播放同一文件一次。播放中执行 `"$ab" sample A playback >> "$logs/A1.jsonl"`，播放器退出、PCM 关闭后执行 `"$ab" sample A recovery >> "$logs/A1.jsonl"`。两行只验证 PCM 0 单独 RUNNING 再关闭，无法证明六路均出声。记录是否首播成功、首声截断、左右缺声、爆音。需要量化延迟时，用外部同一录像或录音记录触发与可听首声，固定音频文件的前导静音和测量距离。对照 `dmesg` 中本轮新增的 `cs35l43`、`MBOX_CMD_WAKEUP`、`PWRMGT_STS`、DSP 与 I²C 错误。不要清空内核日志。
5. 首次 A/B 都正常后，独立冷启动按 B、A 反向复核，形成 A1、B1、B2、A2 四份记录，末轮回到基线。替换命令中的版本（A 或 B）和文件名，人工逐轮确认。每次重新设置路径并将上一轮 JSONL 保存在可跨冷启动保留的私有位置，离线核算前放入同一目录。出现异常温升、异响、无声、复位、功放保护或读数异常立即中止，恢复原配对后核对六路。

### 计算与判定

先比较同一次启动的两个端点。核算假设放电时计数器递减。若平台实际方向相反，先通过稳定放电对照确认，再统一改方向并记录。勿对每段盲取绝对值来掩盖跳变。

```bash
"$ab" window A1.jsonl
"$ab" compare A1.jsonl B1.jsonl
"$ab" compare A1.jsonl B1.jsonl B2.jsonl A2.jsonl
```

每份文件只能有起止两行或完整四行。仅前两行计入功耗，后两行缺失时 `pcm_recovery=unobserved`。拒绝跨启动、时钟差超过 1 秒、充电、端点电流为零或变号、计数不降、SOC 上升或 PCM 状态不符。配对要求不同启动、起始 SOC 差 ≤3 个百分点、温差 ≤1 °C、时长差 ≤较短窗口的 5%。这是筛除明显干扰的实验约定。两端快照不能排除窗口内短时充电、后台播放等干扰。`B_minus_A` 按 B1−A1、B2−A2 输出，缺乏有效分辨率时相应差值为 `null`。

- 平均放电为 `3.6 × (起点 µAh − 终点 µAh) / 秒数` mA。若 900 秒减少 25 000 µAh，结果为 100 mA。`power_now` 如有则保留原始 µW。端点瞬时电流是有符号值，除以 1000 得 mA。瞬时功率幅值约为 `|current_now × voltage_now| / 10^9` mW，只有确认电压代表相同电池口径时才使用。两次瞬时值的均值不能代替积分，USB 表读的是外部输入。
- 若只有整数 SOC，可报告 `(起始百分数 − 结束百分数) × 3600 / 秒数` 个百分点/小时。单个百分点评价精度不足时只记“分辨率不足”，不以标称容量换算出小电流。计数器步长为 q µAh 时，单段预留两端合计 `2 × 3.6q / 秒数` mA 的保守量化误差。
- 同时保留 `B1−A1`、`B2−A2` 及各自温差。负值表示 B 的整机平均放电较小。仅当两对方向一致、差值超过配对量化误差及同版重复波动，且恢复、温度、声音均无退化，才有理由继续验证。若 B 仅改善首声而更耗电，单列取舍。无差异或干扰未控制时保持 A。静置斜率不证明系统睡眠驻留或六颗芯片各自的电流。

宿主机执行 `bash scripts/test-sheng-audio-standby-ab.sh`。合成数据覆盖 A/B、ABBA、负计数、缺计数降级、充电、时钟异常、温度偏差、功放缺失、属性混杂、错误输出与 XRUN。

## #49　给内核维护者的修复顺序

### 先固定真正的用户态接口

基于内核 PR #5 的 `drivers/input/misc/fpc1552.c` blob `a0719be389da6047163327b8c74c50371b6898e0`。本地缺少 `fdd45d29` 完整提交，行号按经哈希核对的归档补丁结果。[参考补丁](patches/fpc1553-wake-cleanup-draft.patch)以 `125eb0c` 为目标，携带原候选的 Kconfig、Makefile、板级节点及修订过的资源驱动。它是独立草案，不能叠加到已应用内核 PR #5 的树上。当前主线没有该驱动，单加 `CONFIG_INPUT_FPC1552=y` 会被 olddefconfig 丢弃。

`nixos/packages/xiaomi-sheng-fingerprint.nix:23–42` 固定 `xiaomi-sheng-fingerprint@76e7301163b0e708f609c9864b3e5833e9f57402`。`patches/libfprint/0001-libfprint-add-fpc1553.patch:33` 默认访问 `/sys/bus/platform/devices/fingerprint_fpc`。以下行号来自其 `backend/src/fpc_qtee_client.c`，另计本仓补丁。

| 真实调用顺序 | 内核约束 |
| --- | --- |
| 463–488 写 `device_prepare=enable/disable` | 上电、复位、退出和失败回滚须串行，返回真实错误 |
| 541–548、737–763 在采集前开启 `wakeup_enable`，退出时关闭 | 保留 enable/disable 写法，和标准 `power/wakeup` 共享策略，不能靠另一个布尔值决定 |
| 550–583 先写 `fingerdown_wait=enable`，再发 TEE 命令、等 IRQ、资格检查，结束写 disable | 现有客户端依赖写入成功。失指操作 591–634 也等待 IRQ，不能以该标志过滤所有 IRQ |
| 301–376 先读一字节，低电平才 poll，收到事件写 `irq=ack`，关 FD 后重新打开再读 | 短脉冲可能在下一次读取前已消失。读操作消费 pending，旧 ack 必须兼容，不能清除未读事件 |

本仓 `nixos/patches/xiaomi-sheng-fingerprint/0001-qualify-finger-before-immediate-capture.patch` 已改变采集资格判断。命令完成 IRQ 也可能是短脉冲，不能据此确认手指或解锁。不要把资源控制驱动扩展为生物识别判定器。

### 草案中的唤醒、事件与下电

- **资源所有权。** 原 268–332 行在 probe 失败时不会运行 remove。草案限制在 `xiaomi,sheng`，只对带 `wakeup-source` 的节点注册 `devm_pm_set_wake_irq`。若平台没有预设 capability，驱动用 `device_set_wakeup_capable(dev, true)` 创建可选能力，**默认不开启唤醒**，紧接着用 `devm_add_action_or_reset` 登记撤销。保留平台已有能力和策略。详见 `include/linux/pm_wakeup.h:224–260`、`drivers/base/power/wakeirq.c:84–133`。避免依赖不传播内部错误的 `devm_device_init_wakeup`，不叠加手工 IRQ wake 操作。
- **回收顺序。** 线程 IRQ 从 `IRQF_NO_AUTOEN` 开始，申请成功后才登记关闭电源的动作，最后登记 wake IRQ。probe 失败与解绑均由 devres 按已取得的资源逆序执行，先解绑 wake IRQ，再同步停用已准备的 IRQ、下电，随后释放线程 IRQ，最后只撤销本驱动创建的能力。下电动作必须早于释放 IRQ。
- **统一开关。** 删除私有 `wakeup_enabled`，`wakeup_enable` 和 `power/wakeup` 读同一 PM 状态。私有写入支持旧参数、幂等和错误传播。线程仅在 `device_may_wakeup` 为真时提交 2 秒事件。预先授权、传感器上电与物理 IRQ 是不同状态，仍需验证用户态异常退出后的唤醒策略。
- **保留单读者语义。** 线程累计 `irq_count`、置 pending 再通知。`irq` 先成功读 GPIO，再以 `atomic_xchg` 消费未读边沿。多个脉冲可合并，`ack` 不清 pending，其他写入报 `-EINVAL`。观察者只能读 `irq_count`。`fingerdown_wait` 保留参数及准备状态检查，未准备报 `-EHOSTDOWN`，取消无消费者的布尔存储，不过滤失指 IRQ。
- **串行化。** 同一 mutex 覆盖 prepare、reset、读 IRQ、兼容等待和清理。IRQ 线程不取该锁。旧会话同步禁用后清 pending，复位前重新开 IRQ 以保留新的短脉冲。复位与电平读取成功才提交 prepared，失败返回首错并回滚。仅在 regulator_disable 成功时清 powered，失败时保留电源引用供后续清理。软件 pending 清理不能保证控制器没有锁存的旧边沿。

### 离线复核

```bash
bash scripts/test-sheng-fpc1553-patch.sh "$KERNEL_REPO"
```

`KERNEL_REPO` 指向本地 linux-sheng 仓库。脚本对其工作区只做 `git apply --check --whitespace=error-all`，在 `125eb0c` 临时归档内实际应用并核对文件、反向试贴。随后用支持 GNU C11 的 `cc` 编译草案中的函数和单线程桩，检查 ack 后短脉冲、GPIO 读错、唤醒开关失败、重置、下电失败及恢复路径。桩不模拟内核并发、devres 或硬件时序。

本地工作区为 7.0 `bb2af7b1bcd70`，只确认补丁适用。另在临时目录使用发行版固定的 7.3 源码、`config.aarch64`、`ARCH=arm64 LLVM=1 HOSTCC=gcc` 执行 `olddefconfig`，确认 `CONFIG_INPUT_FPC1552=y`，编译 `drivers/input/misc/fpc1552.o` 和 `qcom/sm8550-xiaomi-sheng.dtb`。`fdtget` 确认 `/fingerprint_fpc` 的 interrupts 为 `40 1`、reset GPIO 为 41、IRQ GPIO 为 40，含 wakeup-source。手工 olddefconfig 提示已有 NETFILTER_NETLINK 的 m 值无效，结果为 y。`checkpatch.pl --no-tree --no-signoff` 无错误，有一项新增文件是否需维护者条目的提醒。正式内核提交前需评审 MAINTAINERS、专用 DT binding 和 `Documentation/ABI/testing/`，保留六个 sysfs 文件及权限。

### 合入条件与回退

| 检查 | 通过条件 |
| --- | --- |
| 源码与构建 | 固定目标 DTS、L9B、GPIO40 上升沿和 GPIO41 复位，检查生效的 `.config`、DTB、整核链接和新增 ABI 文档。仅在带驱动的候选恢复 Nix `require_config` |
| 初始化失败与解绑 | 在隔离的测试驱动或 KUnit 替身中分别模拟唤醒源分配失败、请求 IRQ 失败、绑定 wake IRQ 失败、正常移除。核对清理顺序、无重复解绑、平台原有能力未被撤销 |
| 事件 | 模拟短脉冲后先 ack 再读仍得 1，电平低时第二次得 0。确认高电平保持、多个边沿计数、错误输入、取消和重新 prepare 无陈旧事件 |
| 唤醒与电源 | 分别由标准和私有接口开关，双方读回一致。对比未准备、已准备、取消后 IRQ 与 wakeup_sources，确认停用时不额外保持系统唤醒。真实唤醒需单独值守验收 |
| 用户态 | 先验证无指、失指、取消、权限和服务退出，再用专用测试账户分别验收登记、正确和错误匹配、删除、锁屏。避免记录模板、原始生物信息及 TEE 数据 |

尚未验证整核链接、失败注入、真实并发、功耗或指纹功能。草案未接入 Nix 构建，无需刷写。实际候选异常时停止指纹服务与唤醒解锁实验，恢复不含该设备节点的原内核、DTB 和匹配 rootfs，保持原有登录方式。
