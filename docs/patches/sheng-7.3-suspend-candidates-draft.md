# sheng Linux 7.3 挂起与恢复候选补丁

基线为 `linux-sheng@125eb0c0bfb52e1ce3e15c1b8c976031fba09501`。所有行号均指该提交应用补丁前的源码。以 Nix 实际选择的只读源码复核，不能用其他分支的工作目录替代。**先看同次挂起的首个异常，一次只测一个补丁。** W、G、D 是错误处理候选，L1、U1 只增加动态调试信息。功放的四个独立候选见[六路定位与功耗手册](../sheng-audio-fingerprint-next_zh.md)。这些文件均未接入默认构建。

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
| MHI POWER_ON 报错后 INIT 残留，后一次初始化遇到非法状态 | W2 | 先确认复位。状态不明则保留 DMA 资源，禁止重入并停止实验 |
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

### W2　确认端点复位后才回收失败启动的 MHI 资源

[W2 独立补丁](sheng-7.3-w2-ath12k-mhi-unwind.patch) 覆盖 `pci.c:1439–1485` 的 POWER_ON 失败。`mhi.c:317–331,362–370,419–439,469–499` 的 INIT 位只说明执行过 prepare。`wifi7/hw.c:491–526`、`drivers/bus/mhi/host/init.c:1153–1175,1191–1207` 和 `boot.c:22–52` 表明此时 WCN7850 可能已经持有 RDDM 向量地址。DEINIT 会回收镜像和设备上下文。

`drivers/bus/mhi/host/pm.c:1172–1192,1223–1227,1296–1317` 的早退与 mission 超时路径不同。后者已请求非优雅关闭，不能再发一次 power_down。`488–527,756–772,1246–1286` 允许跳过复位、轮询失败后继续或禁用工作入队失败。MSI 屏蔽、工作排空和软件 DISABLE 均不足以单独证明 DMA 停止。

| 现场 | 处理与隔离测试判据 |
| --- | --- |
| 已有 INIT、并行上电或 RDDM 恢复已排队 | 在改 PCI 寄存器前拒绝重入。互斥锁串行化上电和下电，短自旋锁让 RDDM 与启动互斥认领恢复。仅该设备的 reset_work 可在其持有恢复权时启动 |
| INIT 未取得资源 | 掩蔽 MSI，无 DEINIT。无并发崩溃才恢复 ASPM |
| POWER_ON 失败且仍有 INIT | 启动者统一收尾。排空状态工作，检查 DISABLE、pending_pkts 和 dev_wake，核对 MHIVER 与 EE。请求 RESET 并等待自清，再核 MHIVER 一致，要求回到 PBL 类环境或 AMSS 同时具备 READY 状态与就绪位。确认无启动期 RDDM 后才允许一次 DEINIT 和恢复 ASPM。下一次启动须重新取得 INIT |
| 入队失败留下 fatal、复位读写异常、超时、失联、RDDM、仍有活动或 DEINIT 出错 | 不确定时不释放，保留启动首错，清理错误单列 `restart blocked`。禁止再上电、再次下电清理或另排 reset_work。启动本身成功却撞上 RDDM 也报错隔离 |

**停止条件。** 这是按 MHI 复位协议收尾的隔离草案。MMIO 写本身无返回值，须另外确认控制器确实接受 RESET、DMA 停止、无迟到 IRQ，不能从宿主机寄存器替身推断板上行为。额外轮询可耗尽 `timeout_ms`。隔离会保留资源，不能靠清软件位、解绑、卸载或再次挂起来恢复。停止并依救援流程冷启动旧系统。还须单测 `core.c:812,1746` 的探测失败退出、正常下电、移除、组内其他设备和 IRQ 平衡。只有在安全复位后才测下一轮，核对 QRTR/IPCR、FW_READY、无线重新关联和实际传输。

## 2　ADSP、charger_pd 与 PMIC-GLINK

`drivers/soc/qcom/pmic_glink.c:236–243,246–285,344–349,392–409` 将 ADSP 端点和 `msm/adsp/charger_pd` 服务关联。`drivers/remoteproc/qcom_q6v5_pas.c:280–347,404–425,1566–1606` 的启动和停止等待不能直接计入每轮挂起。先核对 remoteproc fatal、watchdog、子系统重启（SSR）和 PDR 通知是否同窗。

### G1　服务已下线时拒绝仍持有端点的新请求

`pmic_glink.c:213–234` 已按 PDR 与端点发布 client_state，但 `121–149` 的发送路径只看端点。旧工作可在服务 DOWN、端点尚在时进入 `rpmsg_send`。在既有 state_lock 内使用同一有效状态，避免裸取端点后解锁与 remove 竞争。无 PDR 的端点在 `255–262` 由 probe 设置 UP。

[G1 独立补丁](sheng-7.3-g1-pmic-glink-state.patch)

`drivers/usb/typec/ucsi/ucsi_glink.c:96–124,313–328,350–359` 和 `ucsi.c:2339–2363` 中读版本可同步失败。注册工作在锁内快照服务代次，锁外调用 `ucsi_register()`，仅成功且仍处在同一 UP 时提交注册状态。DOWN、UP 即使合并成一次工作也能通过代次识别。过期成功和旧注册先停通知工作再注销，重新调度时以最新状态为准。持续在线的同步失败只额外尝试一次。`ucsi.c:2371–2396` 同时清空旧连接器指针、通知掩码、事件位及初始化计数，避免下一次初始化被取消时再次释放旧数组。该处影响通用 UCSI，须单独审查其他传输。

**判定。** 端点存在但服务 DOWN 时返回 `-ECONNRESET`，发送次数为零。覆盖 UP 后读版本前 DOWN 并快速 UP、读后掉线、已注册期间合并的 DOWN/UP、端点消失、无 PDR 的 probe/remove 和持续失败。每次仅保留一个有效注册，失败不能伪报成功。注册成功只表示排入异步初始化。仍须核实 PPM 初始化、端口重新出现、正反插方向、USB 角色和通知恢复，复查 `qcom_battmgr.c:354–358,1604–1628` 与 `pmic_glink_altmode.c:162–174,546–562` 在再次 UP 后的订阅。任一功能缺失就回退。已持锁卡在发送中的任务会阻塞 PDR 更新，G1 对此无效。

### G2　GLINK 移除先打断 TX，再等待 RX 工作退出

`drivers/rpmsg/qcom_glink_smem.c:370–379` 先禁 IRQ 再调用 native_remove。`drivers/rpmsg/qcom_glink_native.c:1947–1968` 先同步取消 RX 工作，之后才置 abort_tx。可构造闭环，`1794–1812` 的 CLOSE 经 `1710–1729` 到 `539–552`，发送 CLOSE_ACK 在 `342–395` 等 FIFO；对端已停时，每个 10 秒等待后还会重新检查。移除方等工作退出，工作等移除方发出中止。另一路 `1398–1409` 注销端点也可能等待持有 PMIC state_lock 的发送者。

将取消工作移到 TX 和 intent 唤醒之后，保留在注销子设备之前。将 abort 纳入无锁等待谓词，重新取得 tx_lock 后再查一次，覆盖中止和空间同时到达的竞态。中止时复用原 `-EIO` 语义，不在自旋锁内调用同步取消。

[G2 独立补丁](sheng-7.3-g2-glink-tx-abort.patch)

`qcom_glink_native.c:424–437,489–521,1244–1316` 中 OPEN_ACK 发送失败直接返回。发送 OPEN 请求前已取一份引用。若 lcid 分配或 TX 失败，远端创建路径只归还这份引用，保留 rcid 的所有权。本地创建路径沿用原有两次 put。若 OPEN 已发送且等 ACK 超时，发送 CLOSE，保留 lcid 到 CLOSE_ACK 或移除。intent 的等待条件与返回分支配对使用 `READ_ONCE`。

**判定。** 宿主机内存 FIFO 复现 TX 满时发送 CLOSE_ACK、OPEN_ACK 受阻、远端 OPEN 中途移除、已发 OPEN 超时后有无 CLOSE_ACK、IDR 分配失败、本地取消和 intent 等待。中止和空间同时到达也不得继续写。每种场景重建两次，要求释放一次、引用归零且两个 IDR 清空。该改动影响所有 native 边，仍须在隔离环境核查正常双向流量、非阻塞 `-EAGAIN`、多通道、实际 IRQ 停止与子设备撤销次序。

**边界。** `pmic_glink.c:18,133–146` 的 5 秒只限制返回 `-EAGAIN` 的重试。无 SSR、对端保持 UP 却停止消费时，G1/G2 都不能给单次发送设上限。`qcom_glink_native.c:1436–1468,1490–1517,1522–1547,1560–1566` 显示 trysend 缺 intent 会返回 `-EBUSY` 且不会主动申请。不能直接替换为 trysend，也不能在分片已发送时盲目重发整包。此时保留等待栈、通道与 intent 证据，另审端到端超时和部分发送的处置。

## 3　NT36532E、双 DSI 与触控 follower

`drivers/gpu/drm/msm/disp/dpu1/dpu_kms.c:1474–1480` 与 `drivers/gpu/drm/msm/msm_kms.c:342–362` 在 prepare/complete 做 modeset 挂起恢复。`drivers/gpu/drm/bridge/panel.c:113–148,151–186,302` 继承 `drivers/gpu/drm/panel/panel-novatek-nt36532e.c:498` 的 prepare_prev_first。正常次序为先灭背光、发 DCS、通知触控下线、复位撤电，最后关闭 DSI 主机与 PHY。恢复时先启主机，面板上电、复位、初始化后再通知触控，随后允许背光。触控下载是异步的，亮屏不保证触控已就绪。主从 DSI 处理见 `drivers/gpu/drm/msm/dsi/dsi_manager.c:278–319,335–384`，不反转 bridge 顺序，不让 SPI 另占 GPIO133。

### D1　消除关屏失败留下的 enabled 状态，拦截未准备好的亮屏

`drivers/gpu/drm/drm_panel.c:327–340` 尝试关闭背光，失败只记录日志，仍调用 disable。负返回会跳过清除 enabled，而独立的 unprepare 仍可在 `209–226` 复位、断电并清除 prepared。即使下轮 prepare 成功，`251–268` 也会因 enabled 仍为真跳过开背光。反过来，`154–174` 的 prepare 失败没有向 bridge 返回错误，后续 enable 也缺少准备状态校验。

仅对该面板的完整撤电流程，将 DCS 失败记录为告警并完成软件 disable。`include/drm/drm_mipi_dsi.h:307–310` 在 accum_err 非零时跳过延时，改为保留 50/120 ms 的物理等待。`drivers/gpu/drm/drm_mipi_dsi.c:1651–1667,1701–1717` 仍保留首错，display-off 失败时不会强发 sleep-in。增加 enable 回调，初始化失败时阻止开背光。

[D1 独立补丁](sheng-7.3-d1-nt36532e-panel.patch)

**判定。** 分别注入背光失败、关屏或 sleep-in 超时、复位 GPIO 失败和供电关闭失败。DCS 首错保留到 unprepare，先检查复位，成功才请求撤电。复位或撤电失败分别报错并返回首错，prepared 保留，拒绝再次 enable。仅完整成功后清除错误，期望 enabled、prepared 均为假。核对实际供电、背光和下一轮完整准备后的画面，初始化失败应拒绝 enable。软件位不能证明已经熄屏或断电。若背光关闭失败、缺少完整 unprepare、自刷新、follower 已停止但面板仍工作，立即停止并回退。`drivers/gpu/drm/msm/dsi/dsi_host.c:1209–1215,1459–1468` 的 video 70 ms 日志与 DMA 200 ms 错误应分开看。若首错是 `Failed to resume`，转查 `drivers/gpu/drm/drm_modeset_helper.c:237–260`，D1 无法修复原子提交失败。

### D2　触控固件和 REK 均通过后才打开 IRQ

`drivers/input/touchscreen/nt36532e/nt36xxx.c:1688–1712,1811–1842` 在 unprepare 前排空工作并关中断，prepared 后排入 resume_work。`1757–1807` 在下载失败或忽略 `605–638` 的 REK 失败后仍开 IRQ 和置 awake。失败分支保持原来的关闭状态，退出前释放锁。记录入口是否请求了唤醒保持，避免 `1860–1875` 改变标志导致退出时使用不同条件。该快照不提供跨设备 PM 同步。

[D2 独立补丁](sheng-7.3-d2-nt36532e-touch.patch)

`nt36xxx_fw_update.c:829–875` 分别记录下载与 FW 信息错误。下载成功后仍可能因信息读取失败而跳过 REK。`nt36xxx.c:605–638,648–677` 检查选页和 SPI 返回值，信息校验失败报 `-EBADMSG`，REK 超时报 `-ETIMEDOUT`，恢复工作记录原错。IRQ 在 `978–985` 持锁读取标志，suspend 用同一锁先重置 completion 再发布 true，resume 不取这把锁即可清标志并唤醒等待者。

**判定。** 分开测试固件缺失、下载失败、选页失败、SPI 读失败、坏信息、REK 超时。均不得开启 IRQ、置 awake 或发后续 doze 指令。异步工作不会把错误传回系统 PM，本轮亮屏可能一直无触控。只在有独立本地输入且面板供电正常的隔离环境，保留日志，手动切到完整灭屏并确认 unprepare，再亮屏确认新的 prepared 触发一次恢复。连续两轮检查 IRQ 增量、触摸与手写笔。没有新事件、再次失败或失去控制时退回救援项，勿强拉共享复位。`nt36xxx.c:1513–1538,1688–1712,1818–1836` 和 `nt36xxx_fw_update.c:886–900` 的启动更新使用另一队列，event_wq 不会排空它。D2 不提供启动下载、SPI 卡死或触控唤醒保证，原挂起代码只填充 `0x11` 缓冲区，关 IRQ 不能证明进入深睡。

## 离线复核

在本仓根目录运行以下检查。需要已缓存的 flake 输入、Bash、Python 3.9+、Git、GNU make、带 ASan/UBSan 的 GCC、Clang/LLD/LLVM、内核宿主构建工具、readelf 和 fdtget。需 GNU timeout 和 jq。若 PATH 缺少 LLVM 工具，可从本地缓存的锁定 Nixpkgs 选择宿主 LLVM 21。使用相同版本的 LLVM 工具组，检查脚本默认使用 6 个编译任务。若只核对一项，前两条命令已足够。

```bash
src=$(nix eval --offline --no-write-lock-file --raw ./nixos#nixosConfigurations.sheng-minimal.config.mobile.boot.stage-1.kernel.package.src)
git -C "$src" apply --check --whitespace=error-all "$PWD/docs/patches/sheng-7.3-w1-ath12k-resume-error.patch"
bash scripts/test-sheng-7.3-candidates.sh
```

[复核脚本](../../scripts/test-sheng-7.3-candidates.sh) 需要本地历史提交 `65a5910b3d61b4540fa70e9a3f4d4486fcd91410`。比对其锁定输入、当前锁、求值源码 rev、store NAR 哈希及稳定内核 drvPath，检查磁盘 `sheng-7.3-*.patch` 全集的编号、数量和每个 Base。缺项、重复、额外候选或基准变化均停止。写入限于临时副本，构建输出使用单独的 O 目录。每份反向应用后逐文件 cmp，禁止前一个改动进入下一个实验。用本仓 config.aarch64、`ARCH=arm64 LLVM=1 HOSTCC=gcc olddefconfig`、Clang 21.1.8 得到以下结果。

| 检查项 | 通过范围 |
| --- | --- |
| 原版、A1、A2 | Kbuild DTC 三份 DTB，fdtget 核对六路 compatible、reg、前缀、IRQ 线号与极性、VPBR 数据长度及 standby 存在性 |
| A3、A4、D1、D2 | cs35l43、cs35l43-i2c、cs35l43-tables、wm_adsp、panel-novatek-nt36532e、nt36xxx 的 AArch64 对象 |
| L1、U1、G1、G2 | drivers/base/core、ucsi/psy、ucsi/ucsi_glink、ucsi/ucsi、pmic_glink、qcom_glink_native 的 AArch64 对象 |
| W1、W2 | 各编 ath12k/core 与 wifi7/pci。W2 另编 MHI host/pm、ath12k/mhi 和 pci。两者改动共享结构，交付时须重建全部相关模块 |
| [宿主机原函数测试](../../scripts/test-sheng-7.3-pm.c) | A3 双模式注册失败与 remove 引用计数，W1 上电失败、跳过 early、缺失或收到完成事件，W2 故障与并行 RDDM、复位及下一次启动，G1 快速重连、注册失败及无 PDR |
| [GLINK 内存 FIFO](../../scripts/test-sheng-7.3-glink.c) | 直接抽取 G2 的 TX、收发控制、建链、intent 和移除函数。pthread 与信号量控制交错，单槽 IDR 和计数器替代内核对象 |
| [显示与输入](../../scripts/test-sheng-7.3-panel.c) | D1 首错与使能门槛，D2 选页、读取、信息、REK 及两轮 completion 与恢复回调 |

### 有序组合矩阵

12 份 `sheng-7.3-*.patch` 分别验证后，脚本按下表逐栈执行整体及逐步 `git apply --check --whitespace=error-all`，逐份实际应用，重建 DTB、读回六路属性，强制删除再编译对应对象，以 `readelf` 核对 AArch64。每组逆序试退、还原、cmp 后才开始下一组。临时副本不使用三方合并或忽略空白。组合按表中从左到右的顺序，特别是 **A3 先于 A4**。二者可分别从原版试贴，反序堆叠会有上下文冲突。

| 顺序 | AArch64 对象编译次数 | 追加检查 |
| --- | ---: | --- |
| A1+A2+A3+A4 | 4 | 六个 VPBR 和 standby 均为空属性，检查 A3 计数与 A4 拆除 |
| W1+W2 | 5 | 合并后的 core、MHI host、ath12k PCI/MHI、wifi7 PCI |
| G1+G2 | 4 | PMIC、UCSI 核心和传输、native GLINK |
| D1+D2 | 2 | 面板与触控 |
| A1+A3+A4+W1+L1+U1 | 8 | 保守组合，保留原待机策略，避免修改 MHI 复位、GLINK 状态机和显示顺序 |
| A1+A2+A3+A4+W1+W2+G1+G2+D1+D2+L1+U1+FPC | 19 | 全量兼容性检查。末项为 [FPC 内核草案](fpc1553-wake-cleanup-draft.patch)，重新生成配置并核验指纹节点。客户端另按[配对流程](../sheng-audio-fingerprint-next_zh.md#离线复核)验证 |

本次矩阵合计 9 份 DTB、64 次对象编译，含单项与重复编译。独立指纹脚本另编 1 份 DTB 和 2 个内核对象（驱动及 PM 核心）。保守组合仍是候选，完整栈只用于验证集成。无需将组合直接部署。先逐项按下节取得证据，再以已验组合为 A，仅增加一个候选作为 B。涉及内核结构、模块和设备树时要重新链接、构建并核对整套启动与 rootfs 载荷。

已有配置提示 NETFILTER_NETLINK=m 无效，临时生成值为 y。`cs35l43.c:2192,2206` 两个组件读写函数已有缺少原型警告。宿主机桩覆盖指定控制流和线程交错，不模拟真实 DMA、内核调度、硬件 SSR、物理时序或功耗。没有整核链接、打包、故障注入上机，也没有修改发行内核。

## 有人值守的单变量验证与回退

1. **固定对照。** 只在另行授权、具备本地救援控制台和已验证回退路径时操作。原始稳定系统作为救援项。A 用原版源码和[独立诊断配置](../sheng-suspend-audit_zh.md#先补齐诊断能力)，B 只叠加一份候选。两边均核对 PM_DEBUG 和 PM_SLEEP_DEBUG 为 y，保留 systemd 睡眠禁令。记录源码 revision、补丁和 DTB 摘要、内核 store 路径、模块闭包、固件、命令行和世代。仅凭 7.3.0 版本号无法配对。
2. **先确认能退。** 传统启动对照 `boot_b` 和 `linux` 的配对镜像。EFI 使用各自匹配的 kernel、initrd、DTB、模块与系统世代，保留可选的旧启动项。基线 /boot 当时只余 327 MiB，先用 `findmnt /boot`、`df -h /boot` 核对当前介质和新旧载荷共存空间。空间不足时停止，不删除救援项。禁止写 Android A 槽或 userdata。
3. **先测冷启动。** 分别用 A 和 B 确认登录和 tty3、内置屏幕、触控、低音量播放、电池和 Type-C。用 `readlink -f /sys/bus/pci/devices/0000:01:00.0/driver`、`ip -br link` 核实实际网卡，检查 `/sys/class/remoteproc/*/state`、`/sys/class/typec` 和 `/sys/class/usb_role/*/role`。启动问题只做冷启动对照。L1、U1 用独立启动项记录启动日志，调试输出可改变时序，不与性能样本混合。
4. **再按首错选档。** A 先建立同档基线，保留无 USB、开盖、无播放、同一无线关联和显示状态。按[逐档流程](../sheng-suspend-audit_zh.md#逐档运行)先执行 `sudo bash scripts/sheng-suspend-diag.sh --collect`，确认空闲 PMIC RTC、闹钟 IRQ、独占和 tracefs。选定实际 RTC 后，每次只运行一档，例如 `sudo bash scripts/sheng-suspend-diag.sh --test freezer --mode s2idle --rtc "$rtc" --trace`。手工检查后才可将 freezer 改成 devices，再到 platform。换内核或模式从 freezer 重来。deep 必须另建对照，processors、core 仅限 deep。RTC 30 秒保护不能解死锁。禁止自动重试、直接写 mem 或测试 none。
5. **判定。** `kernel/power/suspend.c:423–449,523–534` 中 devices 在 late 之前返回，platform 才覆盖 late/noirq 及逆序恢复。逐次保存 result、before/after、dmesg.new 和 trace，按同设备同阶段关联回调开始、结束、errno、耗时与前后 suspend_stats。对比 wakeup_sources 增量、屏幕实显、输入、网络连接、电池和 USB 状态。A 未出现对应分支时，B 正常只能记为未复现。W1 即使去掉二次等待也须记录首错，不能算成功恢复。G1、G2 和 W2 未满足上文隔离测试条件时禁止上机。不要在实机强制触发 SSR、断掉 PCIe 或制造供电故障。
6. **停止和复原。** 新增失败计数、未配对回调、pending wake、RTC 清理失败、黑屏、失去输入、Wi-Fi 消失、音频异常、充电状态异常或 ADSP 重启均立即停在该档。确认 pm_test 回到 [none]、mem_sleep 和闹钟归还，勿清其他任务的闹钟。能操作时先离线保存证据，失去响应时按已验证的本地救援流程恢复。EFI 退回旧启动项及系统世代，传统启动恢复整组已核对镜像。复查冷启动功能和睡眠禁令。仅在无异常时做一次回到 A 的复核。pm_test 不能验收实际低功耗驻留或唤醒能力。
