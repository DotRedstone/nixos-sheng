# sheng 功放待机与指纹唤醒验证方案

只在后续单独授权的有人值守实验中操作设备。本文以 `nixos-sheng@15c3d7b` 和 `linux-sheng@125eb0c` 为基线。驱动匹配、Android 6.18.39 对照和候选来源见[硬件 PR 审计](sheng-open-prs-audit_zh.md#挂起相关的三个候选)。保持系统挂起禁令，两个候选分开验证。下列电池读数示例为合成数据。

## #48　测量播放后的整机静置功耗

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

在本地 Bash 中定义下列函数。每次调用只采一份快照，输出一行 JSON。仅写本次自行指定的日志文件，建议在私有目录运行。需要 Python 3。采样前先用 `cat /sys/class/power_supply/qcom-battmgr-bat/uevent` 在本地确认节点，勿把原始设备信息提交到仓库。

```bash
umask 077
sheng_audio_snapshot() {
  python3 - "$1" <<'PY'
from pathlib import Path
import json, sys, time

def read(path):
    try:
        return path.read_text().strip()
    except FileNotFoundError:
        return None

bat = Path("/sys/class/power_supply/qcom-battmgr-bat")
if read(bat / "type") != "Battery" or read(bat / "status") != "Discharging":
    raise SystemExit("电池未确认处于放电状态")
amps = {}
for dev in sorted(Path("/sys/bus/i2c/devices").glob("*-004[012]")):
    node = dev / "of_node"
    if read(node / "compatible") != "cirrus,cs35l43\0":
        continue
    key = (read(node / "sound-name-prefix") or "").rstrip("\0")
    if not (dev / "driver").exists() or key in amps:
        raise SystemExit("功放未绑定或名称重复")
    amps[key] = [(node / "cirrus,low-pwr-mode-standby").exists(),
                 read(dev / "power/runtime_status"),
                 read(dev / "power/runtime_suspended_time")]
if set(amps) != {"TRL", "TLH", "TLL", "BLH", "BLL", "BRL"}:
    raise SystemExit("未识别完整六路功放")
row = dict(label=sys.argv[1], boot=read(Path("/proc/sys/kernel/random/boot_id")),
           amps=amps, t=time.clock_gettime(time.CLOCK_BOOTTIME), mono=time.monotonic())
for name in ("charge_counter", "current_now", "voltage_now", "temp", "capacity"):
    val = read(bat / name)
    row[name] = None if val is None else int(val)
print(json.dumps(row))
PY
}
```

确认六个数组第一项在 A 全为 false、B 全为 true。第二、三项分别是 runtime 状态和累计暂停毫秒数。B 显示 unsupported 或没有计时不能证明放大器实际耗电。未绑定、属性混杂、GLINK I/O 错误或电源切换应停止本轮。

### 每个候选的操作顺序

1. 冷启动，待热状态平稳。检查 `wpctl status`、`cat /proc/asound/pcm` 与 `grep -H . /proc/asound/card*/pcm*p/sub*/status`。先记录未主动播放的对照，标注启动音是否已启动 DSP。每段测量前后用同样方法确认 PCM 已关闭。
2. 在同一音频会话内确认输出设备及当前音量，使用已验证、音量较低的本地短语音文件，例如 `pw-play --volume=0.10 ./speaker-check.wav`。不要直接切 mixer、绕过保护或使用高电平扫频。记录左右声道、六个位置有无声音、爆音或异常发热。UCM 同时控制六路，双声道听感只能初筛，逐颗验收要有独立路由或固定位置近场测量。
3. 退出播放器，确认 PCM 关闭，等候至少 10 秒跨过驱动的 3 秒门槛。保持同一画面，手动记录起点。示例 `sheng_audio_snapshot A1-start > A1.jsonl`。用外部时钟计时，建议固定 15 分钟。窗口内不操作设备、不接线、不运行采样任务。终点手动运行 `sheng_audio_snapshot A1-end >> A1.jsonl`。两端时间由样本记录。要测未播放窗口，按相同时长在第 1 步之后单独取样并另命名。
4. 再播放同一文件一次。记录是否首播成功、首声截断、左右缺声、爆音。需要量化延迟时，用外部同一录像或录音记录触发与可听首声，固定音频文件的前导静音和测量距离。对照 `dmesg` 中本轮新增的 `cs35l43`、`MBOX_CMD_WAKEUP`、`PWRMGT_STS`、DSP 与 I²C 错误。不要清空内核日志。
5. 首次 A/B 都正常后，独立冷启动按 B、A 反向复核，形成 A1、B1、B2、A2 四份记录，末轮回到基线。每份有独立文件名，人工逐轮确认。出现异常温升、异响、无声、复位、功放保护或读数异常立即中止，恢复原配对后核对六路。

### 计算与判定

先比较同一次启动的两个端点。下式假设放电时计数器递减。若平台实际方向相反，先通过稳定放电对照确认，再统一改方向并记录。勿对每段盲取绝对值来掩盖跳变。

```bash
python3 - A1.jsonl <<'PY'
import json, sys
with open(sys.argv[1]) as f:
    a, b = [json.loads(line) for line in f if line.strip()]
dt = b["t"] - a["t"]
if (not a["boot"] or a["boot"] != b["boot"] or dt <= 0 or
        abs(dt - (b["mono"] - a["mono"])) > 1):
    raise SystemExit("时间无效、跨启动或疑似发生系统睡眠")
modes = {v[0] for row in (a,b) for v in row["amps"].values()}
if len(modes) != 1:
    raise SystemExit("功放配置不一致")
print("standby", modes.pop(), "seconds", round(dt, 1))
for row in (a,b):
    print(row["label"], "uA", row["current_now"], "uV", row["voltage_now"],
          "temp_x10", row["temp"], "SOC%", row["capacity"])
if None in (a["charge_counter"], b["charge_counter"]):
    raise SystemExit("缺少电量计数，不能计算平均电流")
dq = a["charge_counter"] - b["charge_counter"]
if dq <= 0:
    raise SystemExit("计数不动或方向异常，需核对量程与方向")
print("mean_discharge_mA", round(3.6*dq/dt, 2))
PY
```

- 若 900 秒减少 25 000 µAh，平均放电为 100 mA。端点瞬时电流是有符号值，除以 1000 得 mA。瞬时功率幅值约为 `|current_now × voltage_now| / 10^9` mW，只有确认电压代表相同电池口径时才使用。两次瞬时值的均值不能代替积分，USB 表读的是外部输入。
- 若只有整数 SOC，可报告 `(起始百分数 − 结束百分数) × 3600 / 秒数` 个百分点/小时。单个百分点评价精度不足时只记“分辨率不足”，不以标称容量换算出小电流。计数器步长为 q µAh 时，单段预留两端合计 `2 × 3.6q / 秒数` mA 的保守量化误差。
- 同时保留 `B1−A1`、`B2−A2` 及各自温差。负值表示 B 的整机平均放电较小。仅当两对方向一致、差值超过配对量化误差及同版重复波动，且恢复、温度、声音均无退化，才有理由继续验证。若 B 仅改善首声而更耗电，单列取舍。无差异或干扰未控制时保持 A。静置斜率不证明系统睡眠驻留或六颗芯片各自的电流。

## #49　给内核维护者的修复顺序

### 先固定真正的用户态接口

基于内核 PR #5 的 `drivers/input/misc/fpc1552.c` blob `a0719be389da6047163327b8c74c50371b6898e0`。本地缺少 `fdd45d29` 完整提交，行号按经哈希核对的归档补丁结果。先单独移植 Kconfig、Makefile、资源驱动和板级节点，保留 `125eb0c` 的显示修复。当前主线没有该驱动，单加 `CONFIG_INPUT_FPC1552=y` 会被 olddefconfig 丢弃。

`nixos/packages/xiaomi-sheng-fingerprint.nix:23–42` 固定 `xiaomi-sheng-fingerprint@76e7301163b0e708f609c9864b3e5833e9f57402`。`patches/libfprint/0001-libfprint-add-fpc1553.patch:33` 默认访问 `/sys/bus/platform/devices/fingerprint_fpc`。以下行号来自其 `backend/src/fpc_qtee_client.c`，另计本仓补丁。

| 真实调用顺序 | 内核约束 |
| --- | --- |
| 463–488 写 `device_prepare=enable/disable` | 上电、复位、退出和失败回滚须串行，返回真实错误 |
| 541–548、737–763 在采集前开启 `wakeup_enable`，退出时关闭 | 保留 enable/disable 写法，和标准 `power/wakeup` 共享策略，不能靠另一个布尔值决定 |
| 550–583 先写 `fingerdown_wait=enable`，再发 TEE 命令、等 IRQ、资格检查，结束写 disable | 现有客户端依赖写入成功。失指操作 591–634 也等待 IRQ，不能以该标志过滤所有 IRQ |
| 301–376 先读一字节，低电平才 poll，收到事件写 `irq=ack`，关 FD 后重新打开再读 | 短脉冲可能在下一次读取前已消失。读操作消费 pending，旧 ack 必须兼容，不能清除未读事件 |

本仓 `nixos/patches/xiaomi-sheng-fingerprint/0001-qualify-finger-before-immediate-capture.patch` 已改变采集资格判断。命令完成 IRQ 也可能是短脉冲，不能据此确认手指或解锁。不要把资源控制驱动扩展为生物识别判定器。

### 补丁一　按所有权回收唤醒资源

原 268–332 行在请求线程 IRQ 后执行 `device_init_wakeup(true)` 和 `dev_pm_set_wake_irq()`，只在 remove 清理。probe 失败不会调用 remove。`include/linux/pm_wakeup.h:234–260` 先设 capable 再启用唤醒源，后者可能失败。此版本 `devm_device_init_wakeup()` 未传播内部初始化错误。可在设备原本不具备唤醒能力时先登记回收动作，再显式检查返回值。

以下 helper 放在 probe 前。在原 `devm_add_action_or_reset(dev, fpc1552_power_off, fpc)` 成功之后，用第二段替换原 308–321 行。

```c
static void fpc1552_disable_wakeup(void *data)
{
	device_init_wakeup(data, false);
}
```

```c
if (!device_can_wakeup(dev)) {
	ret = devm_add_action_or_reset(dev, fpc1552_disable_wakeup, dev);
	if (ret)
		return ret;
	ret = device_init_wakeup(dev, true);
	if (ret)
		return dev_err_probe(dev, ret, "failed to enable wakeup\n");
}

ret = devm_request_threaded_irq(dev, fpc->irq, NULL,
				fpc1552_irq_thread,
				IRQF_TRIGGER_RISING | IRQF_ONESHOT,
				dev_name(dev), fpc);
if (ret)
	return dev_err_probe(dev, ret, "failed to request IRQ\n");

ret = devm_pm_set_wake_irq(dev, fpc->irq);
if (ret)
	return dev_err_probe(dev, ret, "failed to configure wake IRQ\n");
```

删除旧 `fpc1552_remove()` 及 342 行回调注册。按 `drivers/base/power/wakeirq.c:84–133`，devres 逆序先解除 wake IRQ，随后释放并同步线程 IRQ，再撤销本驱动创建的 wakeup，最后执行已有下电动作。平台预设的 capability 保持原样，避免清理别人的资源。不叠加手工 `enable_irq_wake()`、`IRQF_NO_SUSPEND` 或第二套清理。该步沿用候选默认策略，后续再单独改变默认值。

### 补丁二　统一唤醒策略，保留事件语义

- 删掉 35、279 行 `wakeup_enabled` 成员和初始化。104 行用 `device_may_wakeup(fpc->dev)` 决定是否提交 2000 ms 事件。172–201 行 show 读 `device_may_wakeup(dev)`，store 保留解析、相同值短路和 `device_set_wakeup_enable()` 错误返回，删除私有写回和两个多余局部变量。标准接口见 `drivers/base/power/sysfs.c:323–343`。两入口并发时最终以 PM 核心状态为准，写失败后读回，不能假定用户态会检查退出时的关闭错误。
- 后续独立评审默认关闭策略。板级声明 `wakeup-source` 才提供可选能力，区分 `device_can_wakeup` 和 `device_may_wakeup`。新建能力时可用 `device_set_wakeup_capable(dev, true)` 替代默认启用，继续保留回收动作。没有该属性时不注册 wake IRQ，普通 IRQ 仍可工作。不要在首次移植时同时改掉旧 ABI 或默认开启 GNOME 唤醒解锁。
- 98–110、139–161 行保留 `atomic64_inc(irq_count)`、先置 pending 再通知、`irq_show` 先成功读 GPIO 再 `atomic_xchg` 的顺序。明确 `irq` 表示“当前高电平或有一次未读边沿”，多个脉冲可合并。旧 `ack` 是兼容写入，接受该字符串但不丢弃 pending，非法值返回 `-EINVAL`。不得用 `cat irq` 做旁路观测，它会抢走客户端事件。旁观者只读 `irq_count`。若未来要多读者确认，新增带序号的独立接口并迁移客户端后再弃用旧接口。
- 231–248 行的 `fingerdown_wait` 目前只写不读。最低风险方案是保留写文件、参数校验及未准备时的 `-EHOSTDOWN`，删除无消费者的存储并明确为旧客户端兼容入口。不要凭名称控制电源或屏幕。另为 `hw_reset`、`device_prepare`、`irq`、`irq_count`、`wakeup_enable`、`fingerdown_wait` 编写 `Documentation/ABI/testing/` 说明，保留既有权限。补齐 DT binding 与真实型号说明前不要改节点名或只凭旧 compatible 宣称支持 FPC1020。

### 补丁三　串行化准备和下电

68–95、203–228 行的供电与复位分两次加锁，中间可被 disable 打断。将供电辅助函数改为调用者持锁的 `*_locked()`，增加 `lockdep_assert_held()`。由 prepare、显式 reset、兼容等待写入及 devres 下电入口各自取得同一 mutex，覆盖供电、复位、提交状态和错误回滚。不要在已持锁时再调用原有加锁函数。

- 上电成功才置 powered，复位和 IRQ 电平读成功才置 prepared。失败时优先返回原错误，另记下电失败。下电先撤销 prepared，再拉低 reset，只有 regulator_disable 成功才清 powered。失败后仍需允许后续清理电源引用。
- 在旧会话结束、阻止新 IRQ 并同步已运行线程后清 pending，保留累计计数。若引入 IRQ 屏蔽，必须成对管理启停，不能在持有 IRQ 线程也会等待的锁时调用同步禁用。不要只在 reset 后清 pending，以免抹掉新的边沿。唤醒授权、设备准备和物理 IRQ 为不同状态，分别验收。

### 合入条件与回退

| 检查 | 通过条件 |
| --- | --- |
| 源码与构建 | 固定目标 DTS、L9B、GPIO40 上升沿和 GPIO41 复位，检查生效的 `.config`、DTB、整核链接和新增 ABI 文档。仅在带驱动的候选恢复 Nix `require_config` |
| 初始化失败与解绑 | 在隔离的测试驱动或 KUnit 替身中分别模拟唤醒源分配失败、请求 IRQ 失败、绑定 wake IRQ 失败、正常移除。核对清理顺序、无重复解绑、平台原有能力未被撤销 |
| 事件 | 模拟短脉冲后先 ack 再读仍得 1，电平低时第二次得 0。确认高电平保持、多个边沿计数、错误输入、取消和重新 prepare 无陈旧事件 |
| 唤醒与电源 | 分别由标准和私有接口开关，双方读回一致。对比未准备、已准备、取消后 IRQ 与 wakeup_sources，确认停用时不额外保持系统唤醒。真实唤醒需单独值守验收 |
| 用户态 | 先验证无指、失指、取消、权限和服务退出，再用专用测试账户分别验收登记、正确和错误匹配、删除、锁屏。避免记录模板、原始生物信息及 TEE 数据 |

两段采样与计算示例已通过 Bash 语法检查和模拟 sysfs 测试，覆盖两种模式的 100 mA 算例及跨启动、计数异常、意外睡眠、混合配置、充电、缺少功放等拒绝路径。本次在临时目录按归档源码试编了补丁一和补丁二的唤醒状态改动，使用 `125eb0c` 对应源码、ARM64、LLVM 和外部模块方式生成 `fpc1552.o`。这只验证编译接口，未验证链接、失败注入、并发生命周期、功耗或指纹功能。未修改内核源码仓库。实际候选异常时停止指纹服务与唤醒解锁实验，恢复不含该设备节点的原内核、DTB 和匹配 rootfs，保持原有登录方式。
