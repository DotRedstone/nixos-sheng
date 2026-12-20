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

### 分开验证四个候选

以下均为独立的 [7.3 离线候选](patches/sheng-7.3-suspend-candidates-draft.md#离线复核)，每次从同一原版重新开始。A1 至 A4 是补丁编号，后文 A1、B1 等文件名是实验轮次。

| 补丁 | 预期结果与否决条件 |
| --- | --- |
| [A1 布尔属性](patches/sheng-7.3-a1-cs35l43-vpbr.patch) | 六个 `cirrus,vpbr-enable = <1>` 改为空属性。`cs35l43.c:2423–2424,2379–2383` 仍按存在性设置 VPBR 保护位。对照启动后六条布尔告警应消失，六路均绑定，阈值、共享复位、正常播放和保护行为不变。不能据此推断省电。 |
| [A2 待机模式](patches/sheng-7.3-a2-cs35l43-standby.patch) | 保留 PR #48 内核提交 `024eda338` 的六处待机属性，移到各自 `sound-name-prefix` 后以避开 A1 的上下文。单独应用时 VPBR 仍为数值。下文功耗比较 B 组只加 A2。 |
| [A3 驱动清理](patches/sheng-7.3-a3-cs35l43-runtime-pm.patch) | 只修 `cs35l43.c:2792–2818,2821–2843` 的 PM 计数。standby 注册失败不再无对应 get 就 put，移除不再重复 disable。hibernate 保持原有配对，包括 get_sync 返回负值仍须 put 的路径。不改变正常播放期间的电源策略。 |
| [A4 拆除顺序](patches/sheng-7.3-a4-cs35l43-teardown-order.patch) | 在 `cs35l43.c:2745–2818,2821–2832` 检查两次队列分配和 DSP 初始化，先初始化 DSP 再申请共享线程 IRQ。申请失败保留原错，不再注册组件，也不释放未取得的 IRQ。独立验证时仍有原版 standby 的 PM 计数问题，两者合用须先 A3 后 A4。 |

**A4 的总线拆除顺序。** 在 `cs35l43.c:939–948,1010–1035,1355–1499,1530–1576,2192–2203` 可追到错误恢复、DAPM 上电和 runtime resume 对寄存器的写入。组件注册失败和总线移除均在 `hb_lock` 下等待在途写者并设置不可逆的 `stopping`。后续上电、解屏蔽、PLAY 和通用组件对三组 mask 的写入被拦截，允许下电事件。释放锁后依次同步停用错误恢复、邮箱和 DSP 启动工作，最终屏蔽本芯片三组事件，再用 `devm_free_irq(dev, irq, cs35l43)` 撤下本实例。此时 IRQ 线程的末次投递也会被拒绝。保持两条队列到组件注销结束，随后清理 DSP、队列和锁，最后请求撤电。不关闭共享 IRQ 线。

**声卡先解绑。** `sound/soc/soc-core.c:1425–1439,1944–1980` 允许声卡断开时 I²C 设备仍在。首次注册前暂时禁用三项工作，组件绑定后才启用。组件 remove 独立停用这三项，再由新增的 `wm_adsp_sync_controls` 同步取消仍排队或在途的默认系数控件工作，覆盖 `wm_adsp.c:540–650` 在固件加载期间派发的工作。此时组件仍指向声卡，ALSA 持有的私有数据保留到总线最终移除。重绑时为缓存控件重新排队，再恢复组件对应的工作。总线停机和声卡解绑分别持有停用计数。这个辅助函数要求调用者排除固件加载和并发绑定，只供使用默认控件回调的 CS35L43 调用。

**DSP 停机。** 普通 PRE_PMD 保留预加载策略。组件解绑则无条件完成最终检查。启动工作同步后，仅对 running 的 DSP 调用 stop，再对 booted 或仍有算法区域的 DSP 调用 power_down。普通停播已处理的实例不会重复停机。清除 preload、组件指针并配对 `wm_adsp2_component_remove` 清理 debugfs。依据为 `wm_adsp.c:1038–1066,1113–1175` 和 `drivers/firmware/cirrus/cs_dsp.c:2854–2885,2980–3007,3096–3109`。错误恢复取得 PM 引用失败时停止 reset，最终清理遇到恢复失败仍须回收软件资源。

[宿主机回归](../scripts/test-sheng-7.3-amp.c) 抽取实际 reset、DAPM、恢复、probe、remove 和 WM 控件同步函数。用 pthread 在解屏蔽写入中暂停，另测停机后重入 POST_PMU、恢复失败、mask 写失败、分配和 IRQ 失败。验证预加载未播放、普通停播、恢复后移除、控件迟到、声卡先解绑再绑定及 bulk disable 失败。锁、固件、队列、ALSA 和 PM 使用替身，不能证明真实设备静默。mask 写或恢复失败可能留下活动的中断线，bulk disable 失败可能回滚部分供电，I²C 移除不传递错误。检查告警并停止测试，不据软件计数认定电源状态。

**禁止实机强制解绑。** 先在隔离环境用带内核内存和锁检查的构建验证处理函数在途、组件注销与 DSP 启动交错、共享线上其他设备仍可工作。再做 A3 与 A3+A4 的配对冷启动，保持 A2 状态相同。先确认六路驱动、IRQ、低音量首播与再播，检查停播、正常关机和下一次启动。IRQ 风暴、屏蔽写失败、资源警告、声道异常或关机卡住均停止并回退完整配对。正常启动不能证明已走到 remove，拆除路径须有独立证据。

**VA、VP 供电仍待确认。** `Documentation/devicetree/bindings/sound/cs35l43.txt:3–11` 要求两路 supply，六节点均未声明。`cs35l43.c:2669–2699` 的 bulk get/enable 可在 `drivers/regulator/core.c:2458` 回退 dummy，能读出芯片 ID 只说明当时有电。Android 仓库 `9e39dbffd` 的 `android/device/xiaomi/sheng/prebuilts/dtbo.img` 中第 47、48 项（从零计）均含六个 standby、VPBR 数值属性，也未给出 VA/VP phandle。预置覆盖层不证明实际选择或供电接线。

后续先查板图或已确认的电源树，将每颗 VA、VP 对应到真实供电和共享消费者，再用只读 `/sys/kernel/debug/regulator/regulator_summary` 比对播放前后及恢复后的引用数。确认后单独补齐六组 `VA-supply`、`VP-supply` 并复核电压、时序、探测延迟和音频恢复。当前四个候选均预计保留 12 条 dummy 告警。不要虚构固定电压、关闭必需供电检查或直接开关共享电源。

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
| 541–548、737–763 在采集前开启 `wakeup_enable`，退出时关闭 | 保留显式策略接口，配套客户端取消采集前后的两次策略写入 |
| 550–583 先写 `fingerdown_wait=enable`，再发 TEE 命令、等 IRQ、资格检查，结束写 disable | 现有客户端依赖写入成功。失指操作 591–634 也等待 IRQ，不能以该标志过滤所有 IRQ |
| 301–376 先读一字节，低电平才 poll，收到事件写 `irq=ack`，关 FD 后重新打开再读 | 短脉冲可能在下一次读取前已消失。读操作消费 pending，旧 ack 必须兼容，不能清除未读事件 |

本仓 `nixos/patches/xiaomi-sheng-fingerprint/0001-qualify-finger-before-immediate-capture.patch` 已改变采集资格判断。命令完成 IRQ 也可能是短脉冲，不能据此确认手指或解锁。不要把资源控制驱动扩展为生物识别判定器。

### 草案中的唤醒、事件与下电

- **资源所有权。** 原 268–332 行在 probe 失败时不会运行 remove。草案限制在 `xiaomi,sheng`，只对带 `wakeup-source` 的节点注册 `devm_pm_set_wake_irq`。若平台没有预设 capability，驱动用 `device_set_wakeup_capable(dev, true)` 创建可选能力，**默认不开启唤醒**，紧接着用 `devm_add_action_or_reset` 登记撤销。保留平台已有能力和策略。详见 `include/linux/pm_wakeup.h:224–260`、`drivers/base/power/wakeirq.c:84–133`。避免依赖不传播内部错误的 `devm_device_init_wakeup`，不叠加手工 IRQ wake 操作。
- **回收顺序。** 线程 IRQ 从 `IRQF_NO_AUTOEN` 开始，申请成功后才登记关闭电源的动作，最后登记 wake IRQ。probe 失败与解绑均由 devres 按已取得的资源逆序执行，先解绑 wake IRQ，再同步停用已准备的 IRQ、下电，随后释放线程 IRQ，最后只撤销本驱动创建的能力。下电动作必须早于释放 IRQ。
- **标准写入的撤销。** 原版 `device_init_wakeup(false)` 先 detach 再撤属性，标准 enable 可在间隙重新挂接。草案另加仅显式调用的 PM 核心接口 `device_revoke_wakeup`。私有组已移除，IRQ 已同步释放，在能力仍有效时先由 `wakeup_sysfs_remove` 撤下标准属性并等待在途写入，最后 disable、注销唤醒源并清能力。见 `drivers/base/power/{sysfs.c:331–344,784–786,wakeup.c:305–345,429–487}`、`fs/sysfs/group.c` 的 `sysfs_unmerge_group`。前提是设备绑定串行，调用者独占能力且已排除其他内核写者。不能从该组回调内调用，也不改变平台已有授权或其他设备的通用撤销逻辑。
- **统一开关。** 删除私有 `wakeup_enabled`，`wakeup_enable` 和 `power/wakeup` 读同一 PM 状态。私有写入支持旧参数、幂等和错误传播。线程仅在 `device_may_wakeup` 为真时提交 2 秒事件。预先授权、传感器上电与物理 IRQ 是不同状态，仍需验证用户态异常退出后的唤醒策略。
- **保留单读者语义。** 线程累计 `irq_count`、置 pending 再通知。`irq` 先成功读 GPIO，再以 `atomic_xchg` 消费未读边沿。多个脉冲可合并，`ack` 不清 pending，其他写入报 `-EINVAL`。观察者只能读 `irq_count`。移除无内核消费者的 `fingerdown_wait`，不以指尖状态过滤 IRQ。
- **串行化。** 同一 mutex 覆盖 prepare、reset、读 IRQ 和清理。IRQ 线程不取该锁。旧会话同步禁用后清 pending，复位前重新开 IRQ 以保留新的短脉冲。复位与电平读取成功才提交 prepared，失败返回首错并回滚。软件 pending 清理不能保证控制器没有锁存的旧边沿。
- **供电状态未知。** `drivers/regulator/core.c:3115–3130,3272–3307` 允许本级失败保留引用，也允许本级计数已减而父级失败。记录首次 disable 错误，同一实例拒绝新的上电和重复 disable，最终清理输出 VDD 错误。仍可能有未释放引用或 regulator put 告警。停止实验，核查 L9B、BOB1 和消费者计数，按已验证的冷启动回程恢复并复核，不能靠解绑再绑定掩盖未确认状态。

**内核与客户端必须配套。** 旧客户端首次写 `fingerdown_wait` 遇到 `ENOENT` 就会在发送命令前退出。在实验包的 `patches` 列表中，紧接现有 0001、0002 追加[客户端草案](patches/fpc1553-client-drop-wait-draft.patch)。它移除旧属性写入，配合驱动新增的 `device_prepare` 读回检查。新驱动的五个私有属性为 `device_prepare`、`hw_reset`、`irq`、`irq_count`、`wakeup_enable`。未改默认包，不应单独部署任一端。

**客户端会话。** 由系统管理唤醒策略。采集成功、取消或清理失败时均不写唤醒开关。准备成功才缓存节点，命令前检查本地状态及驱动读回，未准备、复位失败和退出后均拒绝等待，驱动的 `irq` 在未准备时返回 `-EHOSTDOWN`。prepare、reset 和 unprepare 由单个所有者串行执行，读回不能跨越并发外部复位保证原子性。

按下、普通失指和湿指失指都检查取消。一次等待或带等待的完整采集仅建立一个 `CLOCK_MONOTONIC` 截止时间，覆盖重新布防、IRQ、资格、区域检查和采集重试。负超时允许持续等待，零超时立即到期。IRQ 轮询每段最多 100 ms，资格为零等情况退避最多 20 ms，按剩余预算缩短。取消返回 `-ECANCELED`，超时返回 `-ETIMEDOUT`。仍已准备时请求深睡，保留首错，成功路径传播清理错误。不能打断已经进入 TEE 的同步调用，清理耗时另计。

### 离线复核

```bash
bash scripts/test-sheng-fpc1553-patch.sh "$KERNEL_REPO" "$CLIENT_REPO"
```

第二个参数默认取内核仓库同级的 `xiaomi-sheng-fingerprint`。需要本地客户端提交 `76e7301163b0e708f609c9864b3e5833e9f57402` 及[交叉编译依赖](patches/sheng-7.3-suspend-candidates-draft.md#离线复核)。外部工作区只读，客户端在临时归档依序应用三份补丁，确认不再引用旧属性，将 `backend/src/fpc_qtee_client.c` 编译为宿主机对象，再撤回最后一份并比对源码。未构建完整 libfprint、连接 TEE 或运行采集。

外部仓库只读取固定提交的 Git 对象，允许直接传入两个 Git 对象库所在的仓库目录（如 `.git`），不检查工作区当前分支。脚本在锁定的 Nix store 源码临时副本中试贴、核对原候选的 DTS、Kconfig、Makefile，使用发行配置执行 olddefconfig。确认 `CONFIG_INPUT_FPC1552=y`、AArch64 `drivers/input/misc/fpc1552.o`、`drivers/base/power/wakeup.o` 和 DTB 中的 GPIO40 上升沿、GPIO41 复位及 wakeup-source，逆向还原后逐文件比对。新增驱动仍须评审 MAINTAINERS、专用 DT binding 和 `Documentation/ABI/testing/`。

[驱动与 PM 测试](../scripts/test-sheng-fpc1553.c) 抽取标准 wakeup_store、挂接和撤销、托管 wake IRQ 与驱动函数，模拟 kernfs 排空及 devres 逆序释放。pthread 在标准写通过能力检查后暂停，验证失败回滚、解绑、重新绑定和重复授权。另测 GPIO 错误、短脉冲、两种下电失败及平台已有授权。[客户端配对测试](../scripts/test-sheng-fpc1553-client.h) 将客户端实际等待和退出路径接到同一驱动桩，检查持续零资格时首次与后续查询取消、有限时限、EINTR、预授权、采集中修改策略、重复采集及清理失败。两者均开启 ASan/UBSan，时钟、文件访问、TEE、供电和内核调度使用替身。

### 合入条件与回退

| 检查 | 通过条件 |
| --- | --- |
| 源码与构建 | 固定目标 DTS、L9B、GPIO40 上升沿和 GPIO41 复位，检查生效的 `.config`、DTB、整核链接和新增 ABI 文档。仅在带驱动的候选恢复 Nix `require_config` |
| 初始化失败与解绑 | 在隔离的测试驱动或 KUnit 替身中分别模拟唤醒源分配失败、请求 IRQ 失败、绑定 wake IRQ 失败、正常移除。核对清理顺序、无重复解绑、平台原有能力未被撤销 |
| 事件 | 模拟短脉冲后先 ack 再读仍得 1，电平低时第二次得 0。确认高电平保持、多个边沿计数、错误输入、取消和重新 prepare 无陈旧事件 |
| 唤醒与电源 | 分别由标准和私有接口开关，双方读回一致。对比未准备、已准备、取消后 IRQ 与 wakeup_sources，确认停用时不额外保持系统唤醒。真实唤醒需单独值守验收 |
| 用户态 | 先验证无指、失指、取消、权限和服务退出，再用专用测试账户分别验收登记、正确和错误匹配、删除、锁屏。避免记录模板、原始生物信息及 TEE 数据 |

尚未验证整核链接、内核内故障注入、真实并发、功耗或指纹功能。草案未接入 Nix 构建，无需刷写。实际候选异常时停止指纹服务与唤醒解锁实验，恢复不含该设备节点的原内核、DTB 和匹配 rootfs，保持原有登录方式。
