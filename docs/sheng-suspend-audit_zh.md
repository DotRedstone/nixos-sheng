# sheng 的 Linux 7.3 挂起与黑屏排查

**保留当前睡眠禁令。** 禁止短按电源键挂起的 `4733d16` 和关闭四个睡眠入口的 `73947da` 都使用 7.0.0。`nixos/configuration.nix:88–104` 记录约 40 秒失联，[盖板记录](hall-sensor-rotation_zh.md)提及 ADSP/CDSP 超时崩溃。现有材料没有固定 7.3 上同一次挂起的入口、首个错误、返回及唤醒 IRQ，不能确认故障延续或归因于特定驱动。`PM: suspend exit`、网络重连、触摸后亮屏各自只能证明一部分恢复。

优先级按检查的区分能力和故障影响排列。**首轮用本地控制台、无 USB 线、盖板打开、停止播放、保留平常的无线状态，逐档检查 s2idle。** 若只发生黑屏而本地任务继续，直接查显示链路。

| 首次出现的现象 | 优先检查 | 能改变判断的证据 |
| --- | --- | --- |
| `freezer` 未到等待点 | P1 用户任务、可冻结工作队列、GLINK/FastRPC | `tasks refusing to freeze`、`wq_busy` 和首个阻塞栈。先排除前置同步和 PM notifier |
| `devices` 开始失败或返回后黑屏 | P1 DRM prepare/complete、DWC3 gadget、无线 TX/WoW | 回调首错、耗时和物理屏幕。此档未执行 PCIe noirq 和 ath12k late 断电 |
| `devices` 通过，`platform` 新增长延迟或无线消失 | P1 PCIe → MHI → QRTR → QMI，兼查其他 late/noirq 设备 | 按时间先查 RC、再查 MHI 和 IPCR，最后查固件重启等待。核对 `failed_resume*` |
| 插线或 SSC 活动才出现且伴随 DSP 报错 | P1 ADSP 的 PDR、GLINK、USB 角色，P2 传感器与音频 | 是否先有 fatal/SSR、ACK 超时或唤醒事件，再有设备 PM 错误 |
| 仅真实睡眠失败、立即返回或耗电高 | P1 唤醒路由、PSCI、RPMh | 先判定是否真的进入目标状态。所有 `pm_test` 均不覆盖最终驻留和真实唤醒 |

## 版本和证据范围

- 本仓库 `15c3d7b`，`nixos/flake.nix:21` 和 `nixos/flake.lock:107–117` 固定 `linux-sheng@125eb0c0bfb52e1ce3e15c1b8c976031fba09501`。以下未加前缀的内核文件均按该 Git 对象读取，未采用另一个检出分支的文件。`nixos/hardware/xiaomi-sheng/default.nix:68` 选择 `arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dts`（下称板级 DTS），同目录 `sm8550.dtsi` 为 SoC 基线。
- `nixos/hardware/xiaomi-sheng/kernel/default.nix:18–24,81–117` 指定 7.3.0、配置输入与空补丁列表。`config.aarch64` 头部仍为 7.1.8，以下选项是构建输入，需再核对生效的 `build/.config` 和实机 `/proc/config.gz`。
- Android 对照为 `android_kernel_xiaomi_sheng@9e39dbffd0a7500b3b99436349899893ef3332d8`。`sources/k618/ws/common/Makefile:2–4` 和 `validation/installed-r2.config:3` 对应 6.18.39。下文 Android 内核路径相对 `sources/k618/`，`V/` 代表 `vendor/qcom/opensource/`。设备目录为 Android 仓库的 `android/device/xiaomi/sheng/`。按 `configs/modules/source-kernel/vendor.load:31–44,62,87–100,193–207,237–240` 核对厂商路径，同名通用驱动的存在不能证明加载。未核验运行中的 Android DTBO、固件或设备状态。

### 启动时的 autovt 告警

2026-12-20 的 `04-suspend-hw.txt:316` 在启动约 6.7 秒记录 `autovt@tty1.service` 的 `File exists`。当时系统仍在启动，单看这条记录无法确定运行的 profile，也没有挂起入口。锁定的 Nixpkgs 中 `services/ttys/getty.nix:153–170` 与 `kmscon.nix:190–201` 提供模板别名。minimal 抑制 getty 模板，由 kmsconvt 提供 autovt，getty.target 同时 Wants 别名和具体实例。GNOME 关闭 kmscon，由 getty 提供别名，display-manager 与 autovt@tty1 冲突。

`nixos/modules/sheng-boot-animation.nix` 原来只屏蔽 tty1、tty2 上的具体服务，别名仍可经模板解析到同名实例。现在同时屏蔽这两个 autovt 实例，保留 tty3 控制台及其他 VT。运行 `scripts/test-sheng-console-vt.sh` 求值三个配置，核对历史内核派生、掩码、模板和启用单元的显式排序图。测试按目标 system-units 派生的清单，在临时目录以锁定 Nixpkgs 的宿主机 systemd 260.1 单元和目标控制台相关 Nix 单元、drop-in、别名重建事务。需要本地缓存相应 systemd 和同版 dbus.socket。先在 minimal 旧布局复现冲突，再验证 getty、图形或多用户目标、rescue 和 emergency。正向检查要求 verify 无 warning 及以上输出、无排序环，另有错误选项和排序环反例。被屏蔽的弱依赖可出现调试信息。

只有独立测试事务显式 Wants tty3 和 logind。冷启动事务没有这个额外请求。串口由 getty 生成器通过受控 credential 生成，宿主机 PID 1 环境不可读的提示单列。以上均未启动目标系统，不能证明内核控制台枚举、logind 按需创建实例或实际登录成功。

原掩码修复只需更新配套 rootfs 或系统世代。冷启动检查 `journalctl -b -g 'autovt|kmsconvt|getty|ordering cycle'`、`systemctl show -p LoadState autovt@tty{1,2,3}.service`，期望前两者 masked，第三个 loaded，无加载冲突。minimal 分开验收 tty3 诊断文字、首次登录提示、切走切回后登录。GNOME 核对图形登录和 VT 切回。串口分别核对启动输出和登录提示。异常时退回上一完整系统世代。

## 分阶段取证

### 先补齐诊断能力

`config.aarch64:589–601,631–632,8930–8931` 开启 SUSPEND、PM_SLEEP、PM_AUTOSLEEP、PSCI cpuidle、debugfs，关闭 HIBERNATION 和 PM_DEBUG。`kernel/power/Kconfig:230–263`、`kernel/power/main.c:323–385,1095–1098` 表明原配置预计没有 `pm_test`，挂载 debugfs 也不能补出该节点。Android `validation/installed-r2.config:624–648` 则启用 PM_DEBUG、PM_SLEEP_DEBUG 和 PM_USERSPACE_AUTOSLEEP。

使用[独立诊断模块](../nixos/hardware/xiaomi-sheng/kernel/suspend-debug.nix)。正常构建没有导入它。Kconfig 由 PM_DEBUG 和 PM_SLEEP 推导隐藏项 PM_SLEEP_DEBUG，模块同时声明两项以便 Mobile NixOS 校验。保留 systemd 的睡眠禁令，不开启磁盘休眠、启动自测或 DPM watchdog。

在仓库根目录使用 Bash，从已有 minimal 配置派生一对诊断镜像。下列命令只求值，`--impure` 用于读取本地模块路径。检查 `stable` 与 `debug` 不同，两个镜像的构建依赖都含 `debug`。

```bash
pair=$(nix eval --offline --no-write-lock-file --impure --json \
  ./nixos#nixosConfigurations.sheng-minimal --apply '
  base: let
    diag = (base.eval.extendModules {
      modules = [ ./nixos/hardware/xiaomi-sheng/kernel/suspend-debug.nix ];
    }).config;
    kernel = c: c.mobile.boot.stage-1.kernel.package;
  in {
    stable = (kernel base.config).drvPath;
    debug = (kernel diag).drvPath;
    boot = diag.mobile.outputs.android.android-bootimg.drvPath;
    rootfs = diag.mobile.outputs.generatedFilesystems.rootfs.drvPath;
  }')
jq . <<<"$pair"
nix-store -qR "$(jq -er .boot <<<"$pair")" | grep -Fx -- "$(jq -er .debug <<<"$pair")"
nix-store -qR "$(jq -er .rootfs <<<"$pair")" | grep -Fx -- "$(jq -er .debug <<<"$pair")"
```

仅在有构建条件且已核对以上输出后，在同一 shell 使用这两个推导。默认的 `mobileAndroidBootimg` 和 `mobileRootfsImage` 仍是常规镜像。

```bash
mkdir -p out
nix build --offline --no-write-lock-file -o out/pm-boot "$(jq -er .boot <<<"$pair")^*"
nix build --offline --no-write-lock-file -o out/pm-rootfs "$(jq -er .rootfs <<<"$pair")^*"
```

验证最终配置两项均为 `y`，`PM_TEST_SUSPEND` 和会触发 panic 的 `DPM_WATCHDOG` 均未启用。核对相同 revision、内核 store 路径和镜像内模块，仅凭 `uname -r` 无法区分两个 7.3.0。传统路径按配对的 `boot_b` 与 `linux` 管理，先备份并验证已知良好镜像和槽位，回退时同时恢复原配对。EFI 路径遵循[对应指南](uboot-dualboot-rc_zh.md)，避免混用诊断与常规载荷。禁止刷 `userdata`。未选择诊断模块时无需刷写。离线验证结果见[硬件 PR 审计](sheng-open-prs-audit_zh.md#挂起诊断配置)。

### 逐档运行

以下为后续有人值守的设备操作。保存工作，确认电量和强制重启恢复手段。直接写电源 sysfs 会绕过 logind、抑制器、桌面锁屏和 systemd sleep hooks。**只允许本地交互控制台值守。必须先排除其他 PM、RTC 写入者（含服务、定时唤醒和并发 root 会话）。** 每档手动输入 `SHENG` 确认。TTY 与 SSH 环境检查不能证明操作者在场。不能保证独占时只用 `--collect`。测试路径先核对 root、完整 DT 标识并取得非阻塞锁，再采集前置日志，持锁至恢复和后置采集结束。

```bash
uname -r
zgrep -E 'CONFIG_(PM_DEBUG|PM_SLEEP_DEBUG|DPM_WATCHDOG|PM_TEST_SUSPEND|SUSPEND)=' /proc/config.gz
cat /sys/power/state /sys/power/mem_sleep
sudo bash scripts/sheng-suspend-diag.sh --collect
```

默认仅采集，除日志目录外不写系统状态。检查输出 `before/status` 中各 RTC 的 `name`、驱动链接、`device/power/wakeup` 和 `wakealarm`。EFI 可改变编号，因此没有默认 RTC。显式指定 `rtc-pm8xxx`、DT 兼容 `qcom,pmk8350-rtc` 且无 `qcom,no-alarm` 的空闲设备，要求唤醒已开启、`before/interrupts` 可见 `pm8xxx_rtc_alarm`。该名称只能证明已注册中断，实际唤醒能力须另验。确认 debugfs 已挂载，`/sys/kernel/debug/wakeup_sources` 可读。测试还需 `/sys/power/pm_test` 选中 `[none]`，`autosleep` 若存在须为 `off`。`--trace` 需要可写的 `/sys/kernel/tracing/instances`，只在本次新建的实例中采集电源事件。若不具备 tracefs，可省略该选项，但会缺少回调时间线。

**每次只选一行，确认日志、显示及输入全部正常才继续。** 表中以 `rtc0` 为例。`s2idle` 使用 `freeze`，不改 `mem_sleep`。仅在 `mem_sleep` 明列 `deep` 时才能测试该路径，使用 `mem` 并临时选择 `deep`。换模式须从第一档重新建立对照。

| 顺序 | 单次命令 | 新覆盖的路径 |
| --- | --- | --- |
| 1 | `sudo bash scripts/sheng-suspend-diag.sh --test freezer --rtc rtc0 --trace` | PM notifier、进程和可冻结内核任务 |
| 2 | `sudo bash scripts/sheng-suspend-diag.sh --test devices --rtc rtc0 --trace` | prepare、普通 suspend 及回滚恢复、complete |
| 3 | `sudo bash scripts/sheng-suspend-diag.sh --test platform --rtc rtc0 --trace` | late、noirq、平台准备与逆序恢复 |
| 4 | `sudo bash scripts/sheng-suspend-diag.sh --test processors --mode deep --rtc rtc0 --trace` | 停次级 CPU，再启用 |
| 5 | `sudo bash scripts/sheng-suspend-diag.sh --test core --mode deep --rtc rtc0 --trace` | 关本地 IRQ、syscore，跳过 `suspend_ops->enter` |

`kernel/power/suspend.c:337–362,381–394,427–472,521–546,581–586,613–617` 与 Android `ws/common/kernel/power/suspend.c:451–477,544,601,630` 均在 s2idle 拒绝后两档。内核到达测试点后默认等 5 秒再返回，pending wakeup 可缩短等待。脚本只接受 1–10 秒的 `suspend.pm_test_delay`，拒绝 `none`。无 `pm_test`、不支持所选模式、已有闹钟或回读不符时均不写 `state`。

使用 RTC 自身的 `since_epoch` 加 30 秒。写 `state` 前复查 RTC 身份、IRQ、wakeup、autosleep、测试时长、绝对闹钟和余量（须大于 delay 加 5 秒）、所需的 deep 和测试档位。30 秒只覆盖预期等待，慢回调可能耗尽余量。`drivers/rtc/sysfs.c:124–212` 对已有闹钟可返回 `-EBUSY`。脚本不预清闹钟，退出或可捕获中断时仅清理匹配的闹钟，恢复所改的模式和测试级别。`flock` 只约束本脚本。sysfs 缺少跨属性原子事务，其他 root 进程仍可在最后一次回读后将 `pm_test` 改回 `none`，导致真实睡眠。**RTC 仅是后备唤醒源，无法解除驱动死锁、冻结的 IRQ 或固件卡死。** SIGKILL、掉电和硬挂可能无法清理；恢复控制后先核对 `pm_test`、`mem_sleep`、`wakealarm` 和独立 trace 实例，按 `result` 原值恢复本次改动。禁止清除来历不明的闹钟。无自动重试、无人值守任务或真实挂起回退路径。

### 判断结果

`/var/tmp/sheng-suspend.XXXXXXXX/` 为私有目录。`before/` 和 `after/` 保存当时完整的 dmesg 环形缓冲、wakeup_sources、interrupts、PM 统计和设备状态。`result` 记录测试条件和返回情况。按日志目录执行以下检查：

```bash
diff -u before/failures after/failures
diff -u before/wakeup_sources after/wakeup_sources
diff -u before/interrupts after/interrupts
diff -u before/dmesg after/dmesg | grep '^+'
grep -E 'suspend_resume|device_pm_callback_(start|end)|wakeup_source_' trace
```

- 仅比较同一 boot ID、同一测试窗口。先找本轮 `PM: suspend entry`、`suspend debug: Waiting`、`PM: suspend exit`，再对齐 trace 的设备名、阶段、返回码及时间差。并行 PM 的相邻两行可能属于不同设备。无等待标记、首错或异常长回调都应停止升级，保留原始文件。控制台停显本身符合 `console_suspend_all()` 的行为。
- `kernel/power/main.c:428–440,490–535`、`drivers/base/power/main.c:881–939,1027–1089,1203–1268,1371–1376` 显示 resume 错误独立计数，`state` 写成功也可能恢复失败。脚本要求成功数恰加一且各失败计数有效、不变。清理和计数正常才从完整前缀提取 `dmesg.new`，检查同一模式的单组顺序标记、显式 pending、常见回调错误与写入耗时下限（允许 20 ms 读数偏差）。日志滚动或缺证据按失败处理。慢回调可能掩盖提前返回，debug 消息也可能关闭，退出码 0 不能证明等满、RTC 唤醒或设备已恢复。仍须逐项人工核对。`last_failed_*` 可保留上轮值，`pm_wakeup_irq` 可能无数据。检查唤醒源增量与 IRQ 对应关系，单个累计值不能定因。
- 返回后核实实屏背光、触控、`ip link`、`iw dev`、`/sys/class/typec`、USB role、远程核状态、传感器数值变化与低音量播放。日志可能含网络和设备标识，留在本地，摘录须脱敏。硬挂时可能仅留下前置快照；[已有 ramoops 验证](sheng-7.3-upstream-audit.md)未证明重启后留存可靠。

## 六条链路的源码对照

### P1 无线与 PCIe，重点看 devices 到 platform 的变化

板级 DTS:1403–1427 为 PCIe0、PERST GPIO94、WAKE GPIO96、`17cb:1107`。`config.aarch64:2792–2797` 和 `nixos/hardware/hardware.nix:49–78` 组合为模块化、禁止 modalias 抢跑、服务显式加载一次。以下 `ath12k/` 相对 `drivers/net/wireless/ath/`。

1. `ath12k/wifi7/Makefile:2`、`wifi7/pci.c:21–36,134–153,188–202`、`wifi7/hw.c:449–501,1208–1209` 将 WCN7850 hw2.0 绑定到 `ath12k_wifi7`，支持 suspend。`ath12k/pci.c:1756–1808` 接入普通及 late/early 回调。`core.c:105–159` 仅在 radio、ah 存在且硬件状态为 OFF 时走断电路径。`mac.c:12659–12693`、`core.h:612` 的数据和管理 TX 排空各可等 5 秒。普通 suspend 先完成 `restart_completed`，避免别的设备失败、跳过 late 时在回滚中空等。不要把这个已有保护重复打补丁。
2. `core.c:165–219`、`pci.c:1439–1485`、`mhi.c:427–446,482–514` 在 late 停 IRQ、按初始化状态保留 MHI 设备断电，early 重置 completion 并同步启动，等 mission mode 后 QRTR 才能准备 IPCR。`wifi7/mhi.c:73–133` 的初始 2000 ms 会被 `mhi.c:16,486` 改为 90000 ms。`drivers/bus/mhi/host/pm.c:1296–1317` 优先采用单独的 ready timeout。先查 `failed to start mhi`，再查 `net/qrtr/mhi.c:165–216` 的 `failed to prepare for autoqueue transfer`。
3. `ath12k/qmi.c:4009–4046` 收到重复 FW_READY 才走对应的 recovery 分支，投递 restart_work；`core.c:1656–1657` 完成通知。`qmi.h:14` 有单事务 10 秒预算，`core.h:62` 和 `core.c:210–215` 的 `timeout while waiting for restart complete` 是另一个 20 秒等待。early 上电失败后普通 resume 仍可能继续等待，末条超时可能是次生错误。
4. 若实际启用 WoWLAN，另查 `ath12k/wow.c:52–76,86–99,861–936,951–970` 的 HTC、wake ACK（各次 3 秒）和 MHI M3/M0。`mhi.c:453–458,476–479,516–524` 报错后 void 包装丢失返回值，`pci.c:1119–1135` 仍返回 0。需要检查 `failed to set mhi state` 和 `Did not enter M3 state`，不能仅依据 PM 计数排除。仅在命中该分支后，考虑让 HIF 传递错误并配套恢复已关闭的 IRQ、撤销 WoW 设置，不能只改返回值。

**7.x 回归边界。** 本地 `v7.1` 对比 `125eb0c`，上述 core 四阶段函数段、ath12k 的 `mhi.c` 和 `wow.c` 相同。`net/qrtr/mhi.c:199–211` 新增回填下行缓冲后的 `qrtr_endpoint_hello()`。更有区分力的变化在 `drivers/pci/controller/dwc/pcie-designware-host.c:1225–1338`，过去按 ASPM L1 位跳过 L2，现在调用 `drivers/pci/controller/pci-host-common.c:269–326` 检查下游 D3hot 和 D3cold PME，决定能否停链及是否保留供电。`pcie-qcom.c:1453–1469,2340–2448` 处理 PERST、pwrctrl、PHY 和 ICC，未停链时还区分 s2idle 与 S2RAM 的 CPU 路径投票。若首错为 RC noirq、L2 或 link 恢复，先核对此分支和电源状态，再查客户端。`Timeout waiting for L2 entry` 可继续执行，须结合恢复结果判断。

本仓库 `53baa94` 记录的 7.3 风险是卸载时 QMI mode-off 和重载后 WMI 超时。避免用热卸载做挂起钩子。离线差异不足以确认新增的 suspend 回归。Android `V/wlan/platform/cnss2/pci.c:4576–4601,4802–4814` 先挂 host driver 再挂总线，前者错误统一映射为 `-EAGAIN`。`V/wlan/qcacld-3.0/core/hdd/src/wlan_hdd_driver_ops.c:1392–1404` 的 RX pending 可返回 `-EBUSY`。kiwi_v2 的拒绝原因不能直接套用到 ath12k。

### P1 ADSP/CDSP 与 PMIC-GLINK，先找超时发生的上下文

- 板级 DTS:53,118–125,1754–1764 删除 MPSS，选择 Xiaomi PMIC 和两组 DSP 固件。`sm8550.dtsi:3248–3262,6155–6169` 分别使用 LPASS/CDSP IPCC。`drivers/remoteproc/qcom_q6v5_pas.c:280–347,404–425,1566–1606` 和 `qcom_q6v5.c:132–166,189–196,237–245` 的 5 秒 start/stop 等待属于启动、停止或恢复，PAS 未注册每次系统挂起都停启 DSP 的回调。`qcom_sysmon.c:370–407,524–526,600–602` 的 5 秒 subsystem event 是 SSR 通知。先找 `watchdog received`、`fatal error received` 和 remoteproc recovery，再判断超时与挂起是否同窗。
- `drivers/soc/qcom/pmic_glink.c:220–241,283–285,344–349,392–409` 依赖 ADSP 端点和 `msm/adsp/charger_pd`；CDSP 单独异常不能解释该服务消失。`pmic_glink_send():121–149` 持有 `state_lock`，5 秒预算只约束 `-EAGAIN` 重试。`drivers/rpmsg/qcom_glink_native.c:342–387,1449–1466,1539–1557` 的阻塞发送在 TX 空间不足时每次等 10 秒后重新检查，可能继续等待；intent 也有独立 10 秒等待。若对端不消费，PDR 更新会等同一把锁。需要阻塞任务栈或 trace 佐证，不能把各超时常数相加解释 40 秒。
- `drivers/power/supply/qcom_battmgr.c:354–358,1619–1638` 等 ACK 1 秒。`drivers/usb/typec/ucsi/ucsi_glink.c:100–108,169–177,313–328,350–357,491–498` 读写各等 5 秒，PDR 更新 `pd_running` 后排工作注册或注销 UCSI，未直接绑定通用 UCSI 的系统睡眠回调。`drivers/soc/qcom/pmic_glink_altmode.c:162–170` 另等 5 秒。优先查 PDR → Type-C port → role 的顺序。`kernel/power/process.c:26–101` 默认冻结预算 20 秒，若栈指向上述发送者，先定位具体客户端，避免用高频电池轮询复现。
- `nixos/configuration.nix:106` 启用了 MiPPS 模块，但 `nixos/modules/xiaomi-mipps-auth.nix:421–439` 用 `ConditionPathExistsGlob` 检查 `xiaomi/request_vdm_cmd`。固定内核有 Xiaomi 电池属性映射，缺此认证接口，预期跳过。用 `systemctl show xiaomi-mipps-auth -p ConditionResult -p ActiveState` 验证。单独禁用模块还会影响同模块的 USB 角色恢复，不能作为首选。

Android `soc/drivers/remoteproc/qcom_q6v5_pas.c:940,1370,2075` 也分启动和停止；`soc/drivers/soc/qcom/qti_pmic_glink.c:176–197,246–285` 走厂商 PDR 和 rpmsg，`soc/drivers/power/supply/qti_battery_charger.c:64,788–789,4797–4881` 有 1 秒 ACK 与 VDM 属性，`soc/drivers/usb/typec/ucsi/ucsi_qti_glink.c:40,379–391,453–454` 有独立同步写 ACK。`soc/drivers/rpmsg/qcom_glink_native.c:1618–1625,2597–2615` 实现 noirq 标志和显式 `pm_system_wakeup()`，需核对具体绑定，不能推定所有 SMEM 边都使用。7.3 `drivers/rpmsg/qcom_glink_smem.c:314–317` 与 `drivers/mailbox/qcom-ipcc.c:328–330` 的 `IRQF_NO_SUSPEND` 也不能单独证明系统可被唤醒。

### P1 显示、触控和背光，区分黑屏与内核停顿

- 板级 DTS:72–90,1328–1386,1770–1786,1814–1826 的双 DSI 面板持有低有效 GPIO133、VDDIO 和正负偏压（GPIO30/31）。SPI4 触控只有 GPIO25 IRQ 和 `panel` 引用。TDDI 共用复位影响，DTS 没有第二个 GPIO133 或独立的同名供电消费者。不要给 SPI 另加 reset 或由用户态拉 GPIO。
- `drivers/gpu/drm/msm/disp/dpu1/dpu_kms.c:1474–1480` 将 `prepare/complete` 指向 `msm/msm_kms.c:342–362` 的 modeset helper，普通 PM 使用 runtime force；`msm/dsi/dsi.c:205`、`msm/msm_mdss.c:447–466` 另管主机和域。`drivers/gpu/drm/panel/panel-novatek-nt36532e.c:321–379,498–502` 设 `prepare_prev_first`，结合 `drm_bridge.c:179–189`、`bridge/panel.c:151–186,302`、`drm_panel.c:154–174,209–229,265–281,315–340`，关闭时先灭背光，再 DCS display-off、50 ms、sleep-in、120 ms，follower 挂起后才断言 reset、撤电，随后 DSI host/PHY 收尾。恢复时先起主机，再上电、复位和初始化面板，通知 follower，enable 时开背光。核对 `msm/dsi/dsi_manager.c:279–319,335–384` 和 `dsi_host.c:1209–1213,1459–1466` 的 video 70 ms、DMA 200 ms 等待。`drivers/clk/qcom/dispcc-sm8550.c:1776–1822` 的 EFI 接管修复只改 probe。
- **黑屏可以绕过 PM 失败计数。** `drivers/gpu/drm/drm_modeset_helper.c:237–260` 在原子恢复失败时打印 `Failed to resume` 并返回错误，`msm_kms_pm_complete()` 的返回类型为 void，`drivers/base/power/main.c:1346–1348` 固定给 complete 的结束事件记 0。必须同时查 DRM 日志和实屏。
- `drivers/input/touchscreen/nt36532e/nt36xxx.c:1364–1367,1525–1533,1688–1746,1757–1842,1860–1881` 的 follower 在 unprepare 前 flush 工作队列、关 IRQ、释放触点。局部 `0x11` 缓冲未实际发送。prepared 异步下载固件，失败仍开 IRQ、标记 awake。系统 PM 只改标志与 completion。若重现触控失效，先核对 `download firmware failed`、reset 状态和 IRQ 增量，再考虑仅在下载及状态校验成功后置 awake。不能盲补 SPI 命令或把触摸唤醒当作既有能力。
- 板级 DTS:1112–1121,1283–1292 的两颗 KTZ8866 共用 GPIO128。`drivers/video/backlight/ktz8866.c:59–105,147–170` 由 A 驱动 B，启用 `BL_CORE_SUSPENDRESUME`；双路 regmap 写错误未上报，软件 `led_on` 可与硬件不符。若本地任务继续、DPU 恢复而无光，先记录两路写结果，再决定是否修复缓存更新和出错重写。亮度文件不能代替实际发光检查。对照预先只做 DPMS 熄屏和保持亮屏两次同档测试，避免混入 GDM 重绘问题。

Android `V/display-drivers/msm/sde/sde_kms.c:4945–5117,5157–5174` 有 splash、LP1/LP2 和原子状态恢复；`dsi/dsi_panel.c:396,1023` 调用 `sheng_ktz8866.c:78–102,145–161` 的亮度映射和寄存器回读。`sheng-ports/touch/p81/nt36532/nt36xxx.c:5444,5751–5794,6017–6042` 使用面板通知、手势选择和条件式 IRQ wake，不能把该时序直接移植到 7.3 原生输入。

### P1 USB，区分调试通道断开和整机无响应

板级 DTS:1498–1501,2012–2027 给 eUSB2 repeater 供电并连接 HS PHY。`sm8550.dtsi:4611–4678` 有 PDC 14/15/17、LPM quirks 和 `usb-role-switch`，该节点未声明 `wakeup-source`。`drivers/usb/typec/ucsi/ucsi.c:1376,1969` 通过 role switch 进入 `drivers/usb/dwc3/drd.c:450–473`，`core.c:290–301` 把角色变更交给可冻结队列。`nixos/modules/xiaomi-mipps-auth.nix:442–472` 还会在开机和 partner add 时恢复 device 角色。先记录当前协商结果，测试期间不插拔、不强制切换。

- `dwc3-qcom.c:338–398,718–719,748–781` 先挂 core 再关平台时钟和 ICC，恢复顺序相反。`HS-PHY not in L2` 在这里仅记录错误。Host 唤醒 IRQ 还要求 `device_may_wakeup()`。`core.c:2561–2576,2626–2642` 与 `gadget.c:4993–5019` 显示活动 gadget 可主动软断开，失败时可返回 `-EAGAIN`。恢复端调用 `dwc3_gadget_resume()` 时未检查返回值。若只有 ADB 消失，核对本地日志、UDC 是否重新 configured 及 `adbd.service`，不要据此判死。
- `drivers/phy/phy-snps-eusb2.c:455–474,506–514` 经 `phy_init` 调用 `qualcomm/phy-qcom-eusb2-repeater.c:141–192,195–234`。后者轮询 `RPTR_OK` 的间隔和超时参数是 **10 µs、5 µs**，并且轮询失败直接返回，未平衡本次 regulator enable。重入 host 时强制 19.2 MHz，device 模式清除强制位。若同时命中 `initialization timed-out` 和 `repeater init failed`，核对 `dwc3/core.c:827–843,1383,2516–2539` 的重初始化。最小内核候选是按器件稳定时间校正轮询窗口，并在失败时对称释放本次投票，禁止吞掉错误。该微秒级窗口本身不能解释 40 秒。
- Android `soc/drivers/usb/dwc3/dwc3-msm-core.c:7846–7907` 在普通路径会因未进 LPM 返回 `-EBUSY`，另有 host 强制掉电路径。`soc/drivers/usb/repeater/repeater-qti-pmic-eusb2.c:344–350,428–455` 最多读 5 次，每次未就绪等待 10–20 µs，最终记录状态后返回 0。以无连接、仅充电、稳定数据线、最后空闲 OTG 分开对照，不接存储设备做断电测试。

### P2 六颗 CS35L43、音频流和 SSC

板级 DTS:236–237,1124–1251 在 I²C5/8 各放三颗 `0x40–0x42`，共用 GPIO90。`nixos/hardware/hardware.nix:196–213` 加载音频模块，`nixos/configuration.nix:209–237` 安装 UCM2，`nixos/hardware/audio/ucm2/Xiaomi/sheng/HiFi.conf:57–80` 成组开关六路 AMP。UCM 关闭播放路由不保证 DSP 已休眠。

`sound/soc/codecs/cs35l43-i2c.c:103` 接 `cs35l43-tables.c:541–543` 的 runtime PM。`cs35l43.c:1355–1398,1440–1499,2467,2792–2804,2838–2843` 使用 3 秒 autosuspend，在 DSP 运行时处理 hibernate 和唤醒邮箱。当前六节点未设 `cirrus,low-pwr-mode-standby`。[PR #48 对应审计](sheng-7.3-upstream-audit.md)的 standby 方案会跳过这套 runtime PM，且 `cs35l43.c:977–979` 在 DSP 启动后发送 `PREVENT_HIBERNATE`。若播放后才出现 `MBOX_CMD_WAKEUP` 或 `PWRMGT_STS` 错误，比较冷启动未播放与播放停止、PCM 已关闭且超过 3 秒后的同档结果。单独验证六路声音、爆音、温度、电流与恢复延迟再决定是否采用。Android `sheng-ports/cs35l43/cs35l43.c:1553–1619,2618,2634,2966,3012` 同样解析该属性，另处理 ignore-suspend widgets。代码支持该属性不能证明运行 DT 选中它。

`nixos/hardware/xiaomi-sheng/sensors/default.nix:65–79,210–257` 以 `adsprpcd sensorspd` 启动静态 PD，udev 用 fastrpc-adsp 触发代理。`ssccli` 的六次就绪检查只在服务启动时运行。`nixos/vendor/libssc/src/libssc-client.c:248,371–400,466–485` 通过 QRTR 查找 SSC 并使用 QMI，不能以空 IIO sysfs 判断故障。`drivers/misc/fastrpc.c:1320–1348` 区分内核调用 10 秒等待和用户调用可中断等待。Android 设备目录 `proprietary-files.txt:1176,1319,1832–1882` 包含 sscrpcd、libssc 与传感器 HAL。先退出占用传感器的应用，对照无订阅和有订阅的同档结果，检查 `systemctl show adsprpcd-sensorspd iio-sensor-proxy -p ActiveState -p NRestarts` 与 `ssccli --sensor light --timeout 1`。禁止为此停整个 ADSP 或扩大启动重试次数。

### 驻留与唤醒，真实睡眠独有的风险

- `kernel/power/main.c:799–829` 将 `mem` 映射到所选 `mem_sleep`，`freeze` 直接选择 s2idle。`kernel/power/suspend.c:91–158,195–237,445–469` 在 noirq 后分流。`drivers/firmware/psci/psci.c:530–557,582–592` 探测 `SYSTEM_SUSPEND`，仅在返回值不同于 `PSCI_RET_NOT_SUPPORTED` 时注册平台操作。CPU 支持 PSCI 不保证有 `deep`。Android `ws/common/drivers/firmware/psci/psci.c:542–559,584–594` 也探测此功能，但设备目录 `rootdir/bin/init.kernel.post_boot.sh:166–169` 对 Kalama 分发到 `init.kernel.post_boot-kalama.sh:241–242`，明确写 `s2idle` 并解除 qcom_lpm 的 sleep_disabled。不能以 Android 待机表现推断 deep 可用。
- `sm8550.dtsi:401–446,844–898,5880–5894` 描述 PSCI CPU/cluster idle 和 apps RSC。`drivers/cpuidle/cpuidle-psci.c:64–119,267–271` 表明 s2idle 也能走域空闲。`drivers/soc/qcom/rpmh-rsc.c:943–953,1117–1141` 按硬件 solver 和 PM domain 选择通知路径；genpd PRE_OFF 遇 AMC 忙或 flush 失败可否决掉电。`rpmh.c:25,243,307–308,416–425` 的同步事务可等 10 秒。区分无法进入低功耗与 PM 回调超时，检查 ICC/RPMh 首错和可用的 SoC 睡眠计数差值。Android `soc/drivers/soc/qcom/sys_pm_vx.c:683–749` 按调试开关检查实际驻留，`rpmh-rsc.c:1900–1903` 的 poweroff/restore noirq 对应休眠，不能按普通 suspend 解释。
- 板级 DTS:92–115,1714–1722,1866–1871 启用电源键、音量和低有效霍尔 GPIO171。`pmk8550.dtsi:34–39`、`drivers/input/misc/pm8941-pwrkey.c:223–244,406–410,445–469` 默认允许电源键唤醒。`drivers/input/keyboard/gpio_keys.c:945–970,1007–1019,1050–1058` 依据设备策略开 wake IRQ。`drivers/pinctrl/qcom/pinctrl-sm8550.c:1725` 将 171 映射到 PDC 120，见 `sm8550.dtsi:4701–4710,4790`、`drivers/irqchip/qcom-pdc.c:270–309`。120 是硬件映射号，不能直接当作 `pm_wakeup_irq` 的 Linux IRQ。`sensors/default.nix:234–240,268–343` 隐藏用户态开关并控制熄屏，`HandleLidSwitch=ignore` 不屏蔽 IRQ。Android `sheng-ports/hall/sheng_hall.c:58–71,165–194` 用专用 wake IRQ、500 ms 事件和恢复重读，`soc/drivers/input/misc/pm8941-pwrkey.c:353–361,525` 也启用按键唤醒。
- `pmk8550.dtsi:48–53`、板级 DTS:1735–1742 为 RTC 配置 alarm IRQ 和 offset。`config.aarch64:6410,6494,6511` 还支持 EFI RTC。`drivers/rtc/rtc-pm8xxx.c:616–659` 在 alarm IRQ 存在时注册 wake IRQ。闹钟写入及回读只能证明接口接受请求。后续真实验收需单独授权，先在有人值守下验证 RTC 短时唤醒，再分开验证电源键、开盖和驻留功耗，不能用 pm_test 自动返回代替。

## 最小变更和回退

**目前没有证据支持直接放开 systemd 睡眠或永久禁用外设。** 原有 logind、GNOME 和 KMSCON 的亮灭屏策略保持不变。以下只在命中相应证据后单独做 A/B，均未应用。

1. 若无线路径首错，优先用同一内核和 stage-2 的一次性启动参数 `systemd.mask=sheng-wifi-modules.service` 做冷启动对照。已有 blacklist 阻止自动匹配，须以 `lsmod` 和 PCI 驱动绑定确认确实未加载。此法同时略过服务中的辅助模块，只能初筛整条链路。更窄的 NixOS 实验可在 `nixos/hardware/hardware.nix:66–78` 暂时跳过最后的加载与接口等待，保留前置模块。以下为仅供诊断的服务脚本差异。

   ```diff
   +      if [ "''${SHENG_SKIP_WIFI:-0}" = 1 ]; then
   +        exit 0
   +      fi
          ${pkgs.kmod}/bin/modprobe ath12k_wifi7
   ```

   仅在对照配置设置 `systemd.services.sheng-wifi-modules.environment.SHENG_SKIP_WIFI = "1";`。该实验会使 Wi-Fi 不可用，须有本地控制台。比较相同模式、阶段及 RTC 条件下的首错和计数；无驱动仍失败则优先查 RC、共享供电或其他设备。移除启动参数或恢复原 stage-2 后冷启动，验证无线和蓝牙。不要在运行时卸载模块。

2. 仅当真实测试证明 deep 失败而 s2idle 可靠，才考虑在私有候选配置使用 `systemd.sleep.settings.Sleep.SuspendState = "freeze";`，保持 `AllowSuspend = "no"` 直到设备验收独立通过。该选择约束 systemd 后续发出的请求，不能解决两种模式共享的设备 PM 错误；移除该行即可回退。只改 systemd 或服务使用 stage-2 回退或重建 `mobileRootfsImage` 更新 `linux`，不改 `boot_b`。
3. 若证据指向内核，按前文命中的单一分支在 `linux-sheng` 独立修复。先验证同阶段首错消失，再验证真实唤醒及全部外设；任一异常恢复原成对镜像及原睡眠策略。禁止为消除日志延长全局超时、关闭所有 wakeup source 或合并多个未验证的硬件改动。

宿主机可执行 `bash -n scripts/sheng-suspend-diag.sh`、`bash -n scripts/test-sheng-suspend-diag.sh` 和 `bash scripts/test-sheng-suspend-diag.sh`。自检替换所有 PM 写入、日志和设备路径，不访问真机。它验证参数、保护条件、五档选择、失败返回和清理逻辑，无法验证实际唤醒。
