# sheng Linux 7.3 挂起与恢复候选补丁

基线为 `linux-sheng@125eb0c0bfb52e1ce3e15c1b8c976031fba09501`。所有行号均指该提交应用补丁前的源码。以 Nix 实际选择的只读源码复核，不能用其他分支的工作目录替代。**先看同次挂起的首个异常，一次只测一个补丁。** W、G、D 是错误处理候选，L1、U1 只增加动态调试信息。功放的三个独立候选见[六路定位与功耗手册](../sheng-audio-fingerprint-next_zh.md)。这些文件均未接入默认构建。

## 2026-12-20 B 槽证据

`01-system-storage.txt:2,14–26,59–61,165` 显示 Linux 7.3.0 正在启动，根分区为 ext4，另有 VFAT `linux-boot` 和 zram swap。这里只讨论 suspend-to-idle 和 suspend-to-RAM。以下行号来自同批 `04-suspend-hw.txt`，没有同一次进入、失败和退出挂起的记录。

| 行号 | 观察 | 对选补丁的限制 |
| --- | --- | --- |
| 2–17、87 | `freeze mem`、`s2idle [deep]`，全局 wakeup_count 为 15，PMIC RTC 注册 IRQ 159 | 只表明可选模式及中断注册，无法证明成功进入 deep 或 RTC 能救回卡死 |
| 233–259、304、315 | 约 0.17–0.35 秒出现五条 0x180，0.947 秒 charger_pd 报 UP，6.116 秒 ADSP 报 up | 先查 L1。启动时出现过服务 UP，未见 DOWN 或 SSR 卡栈，暂不选 G1、G2 |
| 131–153、338–344、370–379 | PCIe Gen2 ×2，17cb:1107 由 `ath12k_wifi7_pci` 探测，WCN7850 hw2.0、16 MSI、mhi0 上电，接口改名 `wlp1s0` | 同时加载 `ath12k_wifi7`、`ath12k`、`qrtr_mhi`、`mhi` 和 `mhi_pci_generic`，不能仅凭 lsmod 判定双驱动争用。mhi0 唤醒计数为零，未见恢复超时 |
| 161、247、266–267、275、369 | 第一次 DSI PHY 尚未就绪，随后两路 DSI 绑定、fb0 和触控输入注册 | 尚无恢复期 DCS、REK 首错。保持面板和触控顺序 |
| 316、345–368 | tty1 别名冲突和六颗功放的启动告警 | 分别验证[终端修复](../sheng-suspend-audit_zh.md#启动时的-autovt-告警)与功放属性，不并入挂起实验 |

### L1　区分同步链接的拒绝分支

[同步链接诊断补丁](sheng-7.3-l1-sync-link-debug.patch) 保留所有返回值和原始报错。板级 DTS `arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dts:118–159,1073–1104,1294–1307,2012–2018` 将 connector@0 的 HS、SS、SBU 分别接到 `a600000.usb`、PS5169（`3-0028`）和 FSA4480（`0-0042`）。日志中前者失败一次，后两者各两次。

`include/linux/device.h:444–459`、`drivers/base/core.c:1720–1725,2218–2221,2243–2247` 表明父设备替子节点建的代理链接为 INFERRED | SYNC_STATE_ONLY。0x180 不含 CYCLE 或 PM_RUNTIME，不能据此推断缺失运行时电源依赖。先前的 Fixed dependency cycle 是另一个步骤。不要删除 endpoint、关闭 fw_devlink 或吞掉错误。

在独立诊断启动项给两边都加 `dyndbg="func device_link_add +p"`。B 在 `core.c:843–859` 持锁记录拒绝原因。若同一 supplier 前紧邻 `consumer status 2`，消费者已绑定，sync_state 链接已过建立窗口。3 为正在解绑，另查撤销时序。`supplier PM not initialized` 指向供应者注册时序。无对应新行时先确认 dynamic debug 生效，再查其他 NULL 出口。检查 /sys/class/typec、USB 角色、正反插与充电稳定性。只在清醒且独立的功能验证中插拔，不能边挂起边切角色。

### U1　核对 UCSI 事件和实际唤醒

[UCSI 电源通知诊断补丁](sheng-7.3-u1-ucsi-psy-debug.patch) 只在已有通知前读取缓存的 CHANGE、连接、方向和供电模式，不增加 GLINK 请求。两边的独立启动项均使用 `dyndbg="func ucsi_port_psy_changed +p"`。`drivers/usb/typec/ucsi/psy.c:321–335,349–354` 拼接设备名和连接器编号，`pmic_glink.ucsi.01` 对应实例 .0 的 1 号端口。`ucsi.c:1228–1255,1472–1533` 多个状态变化可触发通知。`drivers/power/supply/power_supply_core.c:117–122,151–160,1806` 在 changed_work 处理完之前保持唤醒，允许合并事件。注册时的初始更新也可绕过 U1。

第 9 行的 `ucsi-source-psy-pmic_glink.ucsi.01` 依次为 active_count 4、event_count 5、wakeup_count 0，active_since 和 prevent_suspend_time 均为 0。对应电池和 USB 的前三项分别为 5/7/0、5/5/0。单个快照不能给出挂起阻塞者。比较同一次测试前后增量，将 `UCSI change`、`wakeup_source_activate/deactivate` 与 PM 回调、pending wake 和 `pm_wakeup_irq` 对时。通知迅速释放且没有 pending 时保留原行为。持续跨越挂起窗口才查 changed_work、外部供电回调和 GLINK 等待栈。禁止为了计数归零而禁用 UCSI 唤醒或跳过充电通知。

## 按首错选修复

| 现场证据 | 首选实验 | 预期与反证 |
| --- | --- | --- |
| `devices` 正常，`platform` 首先出现 HIF 上电失败，普通恢复又等约 20 秒 | W1 | 去掉第二段空等，仍报告首错。若 HIF 已成功，改查 FW_READY |
| MHI POWER_ON 报错后 INIT 残留，后一次初始化遇到非法状态 | W2 | 核对本次取得的资源是否释放。PCIe RC 本身未恢复时停止 |
| `charger_pd` 已 DOWN，仍有电池或 UCSI 请求进入发送 | G1 | 断开期间同步拒绝新请求。已在途的发送另查 |
| ADSP 重启，移除栈卡在 `cancel_work_sync`，RX 工作等待 TX 空间 | G2 | 先中止发送再排空工作。无移除事件时不适用 |
| 机器仍运行，DCS 关屏报错，恢复出现 `Skipping enable of already enabled panel` | D1 | 允许成功重新初始化后的背光使能。原子恢复本身失败时另查 |
| 实屏正常，下载固件或 REK 检查失败后仍收到触控 IRQ | D2 | 无效固件不开放 IRQ，错误可见。不能据此认定系统已挂起 |

## 1　ath12k_wifi7 与 WCN7850 的 PCIe、MHI 和固件重启

以下无线文件相对 `drivers/net/wireless/ath/ath12k/`。`wifi7/pci.c:134–153` 识别芯片，`wifi7/hw.c:449–463,491–501,526` 选 WCN7850 单 pdev、支持挂起和 ASPM。`pci.c:1756–1808` 的四个系统 PM 回调进入共享 core。`core.c:105–119,131–159,165–180` 要求 radio 存在且硬件为 OFF，先排空 TX，late 才关 IRQ 和断电。`mhi.c:427–446,502–514` 保留 MHI 子设备并在唤回时同步等待 mission mode，QRTR 的 IPCR 依赖这一顺序。不要改成异步上电或卸载模块。

### W1　保留 early 的上电错误，避免普通 resume 二次等待

`core.c:148–159` 已提前 complete，覆盖其他设备失败导致跳过 late/early 的回滚。真正的缺口在 `184–219`，early 先 reinit，再调用 HIF，失败后普通 resume 仍可能等待 `core.h:62` 的 `20 * HZ`。重复 FW_READY 才会从 `qmi.c:4028–4046` 投递重启工作，`core.c:1656–1657` 发完成通知。`drivers/base/power/main.c:1014–1032,1085–1091,1226–1268` 记录 early 错误并继续恢复，两个阶段之间有异步同步点。

将错误存在每个 `ath12k_base`，每轮普通 suspend 清零，保留原有状态判断。只在原本将阻塞等待的路径返回同一 errno，避免伪造固件已就绪。early 和普通 resume 可各记一次失败，须按设备和阶段去重。

[W1 独立补丁](sheng-7.3-w1-ath12k-resume-error.patch)

**判定。** 在隔离的 HIF 替身上让 early 上电返回 `-EIO`，普通 resume 应立即返回原错，不再新增 `timeout while waiting for restart complete`。对照上电成功但故意缺失 FW_READY，仍应等到原 20 秒超时。若跳过 late，原先的预完成仍应生效。`mhi.c:16,486` 将控制器 timeout 设为 90000 ms，但 `drivers/bus/mhi/host/pm.c:1184–1192,1296–1317` 另有 SYS_ERR 复位及优先使用 ready_timeout_ms 的等待。W1 不缩短这些首段等待，也不恢复网络。若首错为 RC 链路，转查 `drivers/pci/controller/dwc/pcie-qcom.c:2340–2448`。

### W2　回收启动失败留下的 MHI 与 PCIe 状态

`pci.c:1439–1485` 先清 INIT_DONE，禁用 ASPM、开启 MSI，再启动 MHI。失败时直接返回，之后普通 power_down 又会被 INIT_DONE 拦住。`mhi.c:317–331,362–370,419–439,469–499` 仅在操作成功时更新位，INIT 成功而 POWER_ON 失败会留下 INIT。下次 INIT 要求该位为零。仅在本次 INIT 已经成功的分支做 DEINIT，保留首错。PCIe 层调用现有 `pci.c:725–748,900–917,939–947` 的反向操作。

[W2 独立补丁](sheng-7.3-w2-ath12k-mhi-unwind.patch)

**判定。** 分开注入 INIT 失败与 POWER_ON 失败，前者不得额外释放上下文，后者应释放一次，INIT 和 POWER_ON 位均清零，不再报 `failed to set mhi state INIT`。成功路径 MSI 及 ASPM 恢复时点不变。`drivers/bus/mhi/host/pm.c:1223–1227,1270–1285,1312–1315` 在同步等待失败时已有 power_down，不能再做一次。`drivers/bus/mhi/host/init.c:1191–1207` 会释放 DMA 上下文。**仅在确认无并发 recovery、设备已停止 DMA、PCI 配置空间可读时评估 W2**。它还影响 `core.c:812,1746` 的冷启动和重置调用。需覆盖 RDDM、IRQ 平衡与后续正常启动，不能把超时后释放资源当成无线恢复成功。

## 2　ADSP、charger_pd 与 PMIC-GLINK

`drivers/soc/qcom/pmic_glink.c:236–243,246–285,344–349,392–409` 将 ADSP 端点和 `msm/adsp/charger_pd` 服务关联。`drivers/remoteproc/qcom_q6v5_pas.c:280–347,404–425,1566–1606` 的启动和停止等待不能直接计入每轮挂起。先核对 remoteproc fatal、watchdog、子系统重启（SSR）和 PDR 通知是否同窗。

### G1　服务已下线时拒绝仍持有端点的新请求

`pmic_glink.c:213–234` 已按 PDR 与端点发布 client_state，但 `121–149` 的发送路径只看端点。旧工作可在服务 DOWN、端点尚在时进入 `rpmsg_send`。在既有 state_lock 内使用同一有效状态，避免裸取端点后解锁与 remove 竞争。无 PDR 的端点在 `255–262` 由 probe 设置 UP。

[G1 独立补丁](sheng-7.3-g1-pmic-glink-state.patch)

**判定。** 模拟端点存在且服务为 DOWN，发送应返回 `-ECONNRESET`，底层发送次数为零。`drivers/power/supply/qcom_battmgr.c:354–358,1619–1628` 与 `drivers/usb/typec/ucsi/ucsi_glink.c:100–108,169–177,313–328,350–357` 应跳过本次 ACK 等待，重新 UP 后恢复电池读数、Type-C port 和角色。测试初次 probe 早于 UP、重复通知、端点先消失及无 PDR 的路径。若客户端提前发送后不再初始化，撤回 G1。已持锁卡在发送中的任务会阻塞 PDR 更新，G1 对此无效。

### G2　GLINK 移除先打断 TX，再等待 RX 工作退出

`drivers/rpmsg/qcom_glink_smem.c:370–379` 先禁 IRQ 再调用 native_remove。`drivers/rpmsg/qcom_glink_native.c:1947–1968` 先同步取消 RX 工作，之后才置 abort_tx。可构造闭环，`1794–1812` 的 CLOSE 经 `1710–1729` 到 `539–552`，发送 CLOSE_ACK 在 `342–395` 等 FIFO；对端已停时，每个 10 秒等待后还会重新检查。移除方等工作退出，工作等移除方发出中止。另一路 `1398–1409` 注销端点也可能等待持有 PMIC state_lock 的发送者。

将取消工作移到 TX 和 intent 唤醒之后，保留在注销子设备之前。将 abort 纳入无锁等待谓词，重新取得 tx_lock 后再查一次，覆盖中止和空间同时到达的竞态。中止时复用原 `-EIO` 语义，不在自旋锁内调用同步取消。

[G2 独立补丁](sheng-7.3-g2-glink-tx-abort.patch)

**判定。** 用内存 FIFO 替身构造 TX 满、RX 正发送 CLOSE_ACK、并发移除。中止应唤醒发送者，移除不再等下一个 10 秒周期。同步注入空间变为可用时，abort 已持锁发布后不得再写 FIFO。无移除时，正常收发、非阻塞 `-EAGAIN`、intent 请求及其他 GLINK 通道须无回归。该改动影响所有 native 边，需查锁依赖、通道引用和撤销次序，优先在隔离环境验证。

**边界。** `pmic_glink.c:18,133–146` 的 5 秒只限制返回 `-EAGAIN` 的重试。无 SSR、对端保持 UP 却停止消费时，G1/G2 都不能给单次发送设上限。`qcom_glink_native.c:1436–1468,1490–1517,1522–1547,1560–1566` 显示 trysend 缺 intent 会返回 `-EBUSY` 且不会主动申请。不能直接替换为 trysend，也不能在分片已发送时盲目重发整包。此时保留等待栈、通道与 intent 证据，另审端到端超时和部分发送的处置。

## 3　NT36532E、双 DSI 与触控 follower

`drivers/gpu/drm/msm/disp/dpu1/dpu_kms.c:1474–1480` 与 `drivers/gpu/drm/msm/msm_kms.c:342–362` 在 prepare/complete 做 modeset 挂起恢复。`drivers/gpu/drm/bridge/panel.c:113–148,151–186,302` 继承 `drivers/gpu/drm/panel/panel-novatek-nt36532e.c:498` 的 prepare_prev_first。正常次序为先灭背光、发 DCS、通知触控下线、复位撤电，最后关闭 DSI 主机与 PHY。恢复时先启主机，面板上电、复位、初始化后再通知触控，随后允许背光。触控下载是异步的，亮屏不保证触控已就绪。主从 DSI 处理见 `drivers/gpu/drm/msm/dsi/dsi_manager.c:278–319,335–384`，不反转 bridge 顺序，不让 SPI 另占 GPIO133。

### D1　消除关屏失败留下的 enabled 状态，拦截未准备好的亮屏

`drivers/gpu/drm/drm_panel.c:327–340` 先关背光，再调用 disable。负返回会跳过清除 enabled，而独立的 unprepare 仍可在 `209–226` 复位、断电并清除 prepared。即使下轮 prepare 成功，`251–268` 也会因 enabled 仍为真跳过开背光。反过来，`154–174` 的 prepare 失败没有向 bridge 返回错误，后续 enable 也缺少准备状态校验。

仅对该面板的完整撤电流程，将 DCS 失败记录为告警并完成软件 disable。`include/drm/drm_mipi_dsi.h:307–310` 在 accum_err 非零时跳过延时，改为保留 50/120 ms 的物理等待。`drivers/gpu/drm/drm_mipi_dsi.c:1651–1667,1701–1717` 仍保留首错，display-off 失败时不会强发 sleep-in。增加 enable 回调，初始化失败时阻止开背光。

[D1 独立补丁](sheng-7.3-d1-nt36532e-panel.patch)

**判定。** 分别让关屏和 sleep-in 返回超时，确认原错误仍可见，完整撤电后 enabled、prepared 均为假。下轮初始化成功应重新开背光并有实际画面。反向测试使 `panel-novatek-nt36532e.c:333–353` 初始化失败，保持背光关闭。需先确认 `372–379` 的复位和 regulator_bulk_disable 实际成功，原驱动未检查两者的返回值。若没有完整 unprepare、遇到自刷新或屏幕仍工作，不能把 DCS 失败降级。`drivers/gpu/drm/msm/dsi/dsi_host.c:1209–1215,1459–1468` 的 video 70 ms 日志与 DMA 200 ms 错误应分开看。若首错是 `Failed to resume`，转查 `drivers/gpu/drm/drm_modeset_helper.c:237–260`，D1 无法修复原子提交失败。

### D2　触控固件和 REK 均通过后才打开 IRQ

`drivers/input/touchscreen/nt36532e/nt36xxx.c:1688–1712,1811–1842` 在 unprepare 前排空工作并关中断，prepared 后排入 resume_work。`1757–1807` 在下载失败或忽略 `605–638` 的 REK 失败后仍开 IRQ 和置 awake。失败分支保持原来的关闭状态，退出前释放锁。记录入口是否请求了唤醒保持，避免 `1860–1875` 改变标志导致退出时使用不同条件。该快照不提供跨设备 PM 同步。

[D2 独立补丁](sheng-7.3-d2-nt36532e-touch.patch)

**判定。** 分别模拟下载失败、下载成功但 REK 不到位、两者成功。前两项不得执行 IRQ enable、置 awake 或发送后续 doze 命令，第三项应只开一次 IRQ，验证触摸和手写笔。`1293–1297` 的工作函数不向系统 PM 传播返回值，必须看驱动错误及 IRQ 增量。失败后本次可能完全没有触控，须有独立本地控制方式。此改动只限制错误扩散，不增加重试、不补发未经验证的 `0x11`，也不解决卡在 flush_workqueue 的底层 SPI 传输。

## 离线复核

在本仓根目录运行以下检查。需要已缓存的 flake 输入、Bash、Python 3.9+、Git、GNU make、GCC、Clang/LLD/LLVM、内核宿主构建工具、readelf 和 fdtget。使用相同版本的 LLVM 工具组，检查脚本默认使用 6 个编译任务。若只核对一项，前两条命令已足够。

```bash
src=$(nix eval --offline --no-write-lock-file --raw ./nixos#nixosConfigurations.sheng-minimal.config.mobile.boot.stage-1.kernel.package.src)
git -C "$src" apply --check --whitespace=error-all "$PWD/docs/patches/sheng-7.3-w1-ath12k-resume-error.patch"
bash scripts/test-sheng-7.3-candidates.sh
```

[复核脚本](../../scripts/test-sheng-7.3-candidates.sh) 对 11 份补丁分别检查。写入限于临时副本，构建输出使用单独的 O 目录。每份反向应用后逐文件 cmp，禁止前一个改动进入下一个实验。用本仓 config.aarch64、`ARCH=arm64 LLVM=1 HOSTCC=gcc olddefconfig`、Clang 21.1.8 得到以下结果。

| 检查项 | 通过范围 |
| --- | --- |
| 原版、A1、A2 | Kbuild DTC 三份 DTB，fdtget 核对六路 compatible、reg、前缀、IRQ 线号与极性、VPBR 数据长度及 standby 存在性 |
| A3、D1、D2 | cs35l43、cs35l43-i2c、cs35l43-tables、panel-novatek-nt36532e、nt36xxx 的 AArch64 对象 |
| L1、U1、G1、G2 | drivers/base/core、ucsi/psy、pmic_glink、qcom_glink_native 的 AArch64 对象 |
| W1、W2 | ath12k/core 或 ath12k/mhi 和 pci，各自加编 wifi7/pci。W1 改动共享结构，交付时须重建全部相关模块 |
| [宿主机原函数测试](../../scripts/test-sheng-7.3-pm.c) | A3 双模式 remove 引用计数，W1 上电失败、跳过 early、缺失或收到完成事件，W2 INIT 和 POWER_ON 分别失败及成功，G1 服务 DOWN、UP 和端点消失 |

已有配置提示 NETFILTER_NETLINK=m 无效，临时生成值为 y。`cs35l43.c:2192,2206` 两个组件读写函数已有缺少原型警告。宿主机桩只覆盖顺序控制流，不模拟 DMA、锁竞争、SSR、物理时序或真实功耗。没有整核链接、打包、故障注入上机，也没有修改发行内核。

## 有人值守的单变量验证与回退

1. **固定对照。** 只在另行授权、具备本地救援控制台和已验证回退路径时操作。原始稳定系统作为救援项。A 用原版源码和[独立诊断配置](../sheng-suspend-audit_zh.md#先补齐诊断能力)，B 只叠加一份候选。两边均核对 PM_DEBUG 和 PM_SLEEP_DEBUG 为 y，保留 systemd 睡眠禁令。记录源码 revision、补丁和 DTB 摘要、内核 store 路径、模块闭包、固件、命令行和世代。仅凭 7.3.0 版本号无法配对。
2. **先确认能退。** 传统启动对照 `boot_b` 和 `linux` 的配对镜像。EFI 使用各自匹配的 kernel、initrd、DTB、模块与系统世代，保留可选的旧启动项。基线 /boot 当时只余 327 MiB，先用 `findmnt /boot`、`df -h /boot` 核对当前介质和新旧载荷共存空间。空间不足时停止，不删除救援项。禁止写 Android A 槽或 userdata。
3. **先测冷启动。** 分别用 A 和 B 确认登录和 tty3、内置屏幕、触控、低音量播放、电池和 Type-C。用 `readlink -f /sys/bus/pci/devices/0000:01:00.0/driver`、`ip -br link` 核实实际网卡，检查 `/sys/class/remoteproc/*/state`、`/sys/class/typec` 和 `/sys/class/usb_role/*/role`。启动问题只做冷启动对照。L1、U1 用独立启动项记录启动日志，调试输出可改变时序，不与性能样本混合。
4. **再按首错选档。** A 先建立同档基线，保留无 USB、开盖、无播放、同一无线关联和显示状态。按[逐档流程](../sheng-suspend-audit_zh.md#逐档运行)先执行 `sudo bash scripts/sheng-suspend-diag.sh --collect`，确认空闲 PMIC RTC、闹钟 IRQ、独占和 tracefs。选定实际 RTC 后，每次只运行一档，例如 `sudo bash scripts/sheng-suspend-diag.sh --test freezer --mode s2idle --rtc "$rtc" --trace`。手工检查后才可将 freezer 改成 devices，再到 platform。换内核或模式从 freezer 重来。deep 必须另建对照，processors、core 仅限 deep。RTC 30 秒保护不能解死锁。禁止自动重试、直接写 mem 或测试 none。
5. **判定。** `kernel/power/suspend.c:423–449,523–534` 中 devices 在 late 之前返回，platform 才覆盖 late/noirq 及逆序恢复。逐次保存 result、before/after、dmesg.new 和 trace，按同设备同阶段关联回调开始、结束、errno、耗时与前后 suspend_stats。对比 wakeup_sources 增量、屏幕实显、输入、网络连接、电池和 USB 状态。A 未出现对应分支时，B 正常只能记为未复现。W1 即使去掉二次等待也须记录首错，不能算成功恢复。G2 和 W2 未满足上文隔离测试条件时禁止上机。不要在实机强制触发 SSR、断掉 PCIe 或制造供电故障。
6. **停止和复原。** 新增失败计数、未配对回调、pending wake、RTC 清理失败、黑屏、失去输入、Wi-Fi 消失、音频异常、充电状态异常或 ADSP 重启均立即停在该档。确认 pm_test 回到 [none]、mem_sleep 和闹钟归还，勿清其他任务的闹钟。能操作时先离线保存证据，失去响应时按已验证的本地救援流程恢复。EFI 退回旧启动项及系统世代，传统启动恢复整组已核对镜像。复查冷启动功能和睡眠禁令。仅在无异常时做一次回到 A 的复核。pm_test 不能验收实际低功耗驻留或唤醒能力。
