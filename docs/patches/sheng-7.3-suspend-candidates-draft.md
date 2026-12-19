# sheng Linux 7.3 挂起与恢复候选补丁

基线为 `linux-sheng@125eb0c0bfb52e1ce3e15c1b8c976031fba09501`。所有行号均指该提交应用补丁前的源码。当前内核工作区检出 7.0 `bb2af7b1bcd70`，不要对它试装。六个候选按**首个异常**选择，一次只测一个。现有证据能确认控制流缺口，尚无同次设备挂起栈能认定根因。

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

> ```diff
> diff --git a/drivers/net/wireless/ath/ath12k/core.h b/drivers/net/wireless/ath/ath12k/core.h
> --- a/drivers/net/wireless/ath/ath12k/core.h
> +++ b/drivers/net/wireless/ath/ath12k/core.h
> @@ -1113,6 +1113,7 @@
>  	} fw;
>
>  	struct completion restart_completed;
> +	int pm_power_up_err;
>
>  #ifdef CONFIG_ACPI
>
> diff --git a/drivers/net/wireless/ath/ath12k/core.c b/drivers/net/wireless/ath/ath12k/core.c
> --- a/drivers/net/wireless/ath/ath12k/core.c
> +++ b/drivers/net/wireless/ath/ath12k/core.c
> @@ -124,6 +124,7 @@
>  	struct ath12k *ar;
>  	int ret, i;
>
> +	ab->pm_power_up_err = 0;
>  	ret = ath12k_core_continue_suspend_resume(ab);
>  	if (ret <= 0)
>  		return ret;
> @@ -191,6 +192,7 @@
>
>  	reinit_completion(&ab->restart_completed);
>  	ret = ath12k_hif_power_up(ab);
> +	ab->pm_power_up_err = ret;
>  	if (ret)
>  		ath12k_warn(ab, "failed to power up hif during resume: %d\n", ret);
>
> @@ -206,6 +208,10 @@
>  	ret = ath12k_core_continue_suspend_resume(ab);
>  	if (ret <= 0)
>  		return ret;
> +
> +	/* No firmware restart is expected after a failed early power-up. */
> +	if (ab->pm_power_up_err)
> +		return ab->pm_power_up_err;
>
>  	time_left = wait_for_completion_timeout(&ab->restart_completed,
>  						ATH12K_RESET_TIMEOUT_HZ);
> ```

**判定。** 在隔离的 HIF 替身上让 early 上电返回 `-EIO`，普通 resume 应立即返回原错，不再新增 `timeout while waiting for restart complete`。对照上电成功但故意缺失 FW_READY，仍应等到原 20 秒超时。若跳过 late，原先的预完成仍应生效。`mhi.c:16,486` 将控制器 timeout 设为 90000 ms，但 `drivers/bus/mhi/host/pm.c:1184–1192,1296–1317` 另有 SYS_ERR 复位及优先使用 ready_timeout_ms 的等待。W1 不缩短这些首段等待，也不恢复网络。若首错为 RC 链路，转查 `drivers/pci/controller/dwc/pcie-qcom.c:2340–2448`。

### W2　回收启动失败留下的 MHI 与 PCIe 状态

`pci.c:1439–1485` 先清 INIT_DONE，禁用 ASPM、开启 MSI，再启动 MHI。失败时直接返回，之后普通 power_down 又会被 INIT_DONE 拦住。`mhi.c:317–331,362–370,419–439,469–499` 仅在操作成功时更新位，INIT 成功而 POWER_ON 失败会留下 INIT。下次 INIT 要求该位为零。仅在本次 INIT 已经成功的分支做 DEINIT，保留首错。PCIe 层调用现有 `pci.c:725–748,900–917,939–947` 的反向操作。

> ```diff
> diff --git a/drivers/net/wireless/ath/ath12k/mhi.c b/drivers/net/wireless/ath/ath12k/mhi.c
> --- a/drivers/net/wireless/ath/ath12k/mhi.c
> +++ b/drivers/net/wireless/ath/ath12k/mhi.c
> @@ -490,8 +490,10 @@
>  		goto out;
>
>  	ret = ath12k_mhi_set_state(ab_pci, ATH12K_MHI_POWER_ON);
> -	if (ret)
> +	if (ret) {
> +		ath12k_mhi_set_state(ab_pci, ATH12K_MHI_DEINIT);
>  		goto out;
> +	}
>
>  	return 0;
>
> diff --git a/drivers/net/wireless/ath/ath12k/pci.c b/drivers/net/wireless/ath/ath12k/pci.c
> --- a/drivers/net/wireless/ath/ath12k/pci.c
> +++ b/drivers/net/wireless/ath/ath12k/pci.c
> @@ -1457,6 +1457,8 @@
>
>  	ret = ath12k_mhi_start(ab_pci);
>  	if (ret) {
> +		ath12k_pci_msi_disable(ab_pci);
> +		ath12k_pci_aspm_restore(ab_pci);
>  		ath12k_err(ab, "failed to start mhi: %d\n", ret);
>  		return ret;
>  	}
> ```

**判定。** 分开注入 INIT 失败与 POWER_ON 失败，前者不得额外释放上下文，后者应释放一次，INIT 和 POWER_ON 位均清零，不再报 `failed to set mhi state INIT`。成功路径 MSI 及 ASPM 恢复时点不变。`drivers/bus/mhi/host/pm.c:1223–1227,1270–1285,1312–1315` 在同步等待失败时已有 power_down，不能再做一次。`drivers/bus/mhi/host/init.c:1191–1207` 会释放 DMA 上下文。**仅在确认无并发 recovery、设备已停止 DMA、PCI 配置空间可读时评估 W2**。它还影响 `core.c:812,1746` 的冷启动和重置调用。需覆盖 RDDM、IRQ 平衡与后续正常启动，不能把超时后释放资源当成无线恢复成功。

## 2　ADSP、charger_pd 与 PMIC-GLINK

`drivers/soc/qcom/pmic_glink.c:236–243,246–285,344–349,392–409` 将 ADSP 端点和 `msm/adsp/charger_pd` 服务关联。`drivers/remoteproc/qcom_q6v5_pas.c:280–347,404–425,1566–1606` 的启动和停止等待不能直接计入每轮挂起。先核对 remoteproc fatal、watchdog、子系统重启（SSR）和 PDR 通知是否同窗。

### G1　服务已下线时拒绝仍持有端点的新请求

`pmic_glink.c:213–234` 已按 PDR 与端点发布 client_state，但 `121–149` 的发送路径只看端点。旧工作可在服务 DOWN、端点尚在时进入 `rpmsg_send`。在既有 state_lock 内使用同一有效状态，避免裸取端点后解锁与 remove 竞争。无 PDR 的端点在 `255–262` 由 probe 设置 UP。

> ```diff
> diff --git a/drivers/soc/qcom/pmic_glink.c b/drivers/soc/qcom/pmic_glink.c
> --- a/drivers/soc/qcom/pmic_glink.c
> +++ b/drivers/soc/qcom/pmic_glink.c
> @@ -126,9 +126,8 @@
>  	int ret;
>
>  	guard(mutex)(&pg->state_lock);
> -	if (!pg->ept) {
> +	if (!pg->ept || pg->client_state != SERVREG_SERVICE_STATE_UP)
>  		return -ECONNRESET;
> -	}
>
>  	start = jiffies;
>  	for (;;) {
> ```

**判定。** 模拟端点存在且服务为 DOWN，发送应返回 `-ECONNRESET`，底层发送次数为零。`drivers/power/supply/qcom_battmgr.c:354–358,1619–1628` 与 `drivers/usb/typec/ucsi/ucsi_glink.c:100–108,169–177,313–328,350–357` 应跳过本次 ACK 等待，重新 UP 后恢复电池读数、Type-C port 和角色。测试初次 probe 早于 UP、重复通知、端点先消失及无 PDR 的路径。若客户端提前发送后不再初始化，撤回 G1。已持锁卡在发送中的任务会阻塞 PDR 更新，G1 对此无效。

### G2　GLINK 移除先打断 TX，再等待 RX 工作退出

`drivers/rpmsg/qcom_glink_smem.c:370–379` 先禁 IRQ 再调用 native_remove。`drivers/rpmsg/qcom_glink_native.c:1947–1968` 先同步取消 RX 工作，之后才置 abort_tx。可构造闭环，`1794–1812` 的 CLOSE 经 `1710–1729` 到 `539–552`，发送 CLOSE_ACK 在 `342–395` 等 FIFO；对端已停时，每个 10 秒等待后还会重新检查。移除方等工作退出，工作等移除方发出中止。另一路 `1398–1409` 注销端点也可能等待持有 PMIC state_lock 的发送者。

将取消工作移到 TX 和 intent 唤醒之后，保留在注销子设备之前。将 abort 纳入无锁等待谓词，重新取得 tx_lock 后再查一次，覆盖中止和空间同时到达的竞态。中止时复用原 `-EIO` 语义，不在自旋锁内调用同步取消。

> ```diff
> diff --git a/drivers/rpmsg/qcom_glink_native.c b/drivers/rpmsg/qcom_glink_native.c
> --- a/drivers/rpmsg/qcom_glink_native.c
> +++ b/drivers/rpmsg/qcom_glink_native.c
> @@ -378,9 +378,14 @@
>  		spin_unlock_irqrestore(&glink->tx_lock, flags);
>
>  		wait_event_timeout(glink->tx_avail_notify,
> +				   READ_ONCE(glink->abort_tx) ||
>  				   qcom_glink_tx_avail(glink) >= tlen, 10 * HZ);
>
>  		spin_lock_irqsave(&glink->tx_lock, flags);
> +		if (glink->abort_tx) {
> +			ret = -EIO;
> +			goto out;
> +		}
>
>  		if (qcom_glink_tx_avail(glink) >= tlen)
>  			glink->sent_read_notify = false;
> @@ -1951,11 +1956,9 @@
>  	int cid;
>  	int ret;
>
> -	qcom_glink_cancel_rx_work(glink);
> -
> -	/* Fail all attempts at sending messages */
> +	/* A running RX worker may itself be waiting for TX space. */
>  	spin_lock_irqsave(&glink->tx_lock, flags);
> -	glink->abort_tx = true;
> +	WRITE_ONCE(glink->abort_tx, true);
>  	wake_up_all(&glink->tx_avail_notify);
>  	spin_unlock_irqrestore(&glink->tx_lock, flags);
>
> @@ -1965,6 +1968,8 @@
>  		qcom_glink_intent_req_abort(channel);
>  	spin_unlock_irqrestore(&glink->idr_lock, flags);
>
> +	qcom_glink_cancel_rx_work(glink);
> +
>  	ret = device_for_each_child(glink->dev, NULL, qcom_glink_remove_device);
>  	if (ret)
>  		dev_warn(glink->dev, "Can't remove GLINK devices: %d\n", ret);
> ```

**判定。** 用内存 FIFO 替身构造 TX 满、RX 正发送 CLOSE_ACK、并发移除。中止应唤醒发送者，移除不再等下一个 10 秒周期。同步注入空间变为可用时，abort 已持锁发布后不得再写 FIFO。无移除时，正常收发、非阻塞 `-EAGAIN`、intent 请求及其他 GLINK 通道须无回归。该改动影响所有 native 边，需查锁依赖、通道引用和撤销次序，优先在隔离环境验证。

**边界。** `pmic_glink.c:18,133–146` 的 5 秒只限制返回 `-EAGAIN` 的重试。无 SSR、对端保持 UP 却停止消费时，G1/G2 都不能给单次发送设上限。`qcom_glink_native.c:1436–1468,1490–1517,1522–1547,1560–1566` 显示 trysend 缺 intent 会返回 `-EBUSY` 且不会主动申请。不能直接替换为 trysend，也不能在分片已发送时盲目重发整包。此时保留等待栈、通道与 intent 证据，另审端到端超时和部分发送的处置。

## 3　NT36532E、双 DSI 与触控 follower

`drivers/gpu/drm/msm/disp/dpu1/dpu_kms.c:1474–1480` 与 `drivers/gpu/drm/msm/msm_kms.c:342–362` 在 prepare/complete 做 modeset 挂起恢复。`drivers/gpu/drm/bridge/panel.c:113–148,151–186,302` 继承 `drivers/gpu/drm/panel/panel-novatek-nt36532e.c:498` 的 prepare_prev_first。正常次序为先灭背光、发 DCS、通知触控下线、复位撤电，最后关闭 DSI 主机与 PHY。恢复时先启主机，面板上电、复位、初始化后再通知触控，随后允许背光。触控下载是异步的，亮屏不保证触控已就绪。主从 DSI 处理见 `drivers/gpu/drm/msm/dsi/dsi_manager.c:278–319,335–384`，不反转 bridge 顺序，不让 SPI 另占 GPIO133。

### D1　消除关屏失败留下的 enabled 状态，拦截未准备好的亮屏

`drivers/gpu/drm/drm_panel.c:327–340` 先关背光，再调用 disable。负返回会跳过清除 enabled，而独立的 unprepare 仍可在 `209–226` 复位、断电并清除 prepared。即使下轮 prepare 成功，`251–268` 也会因 enabled 仍为真跳过开背光。反过来，`154–174` 的 prepare 失败没有向 bridge 返回错误，后续 enable 也缺少准备状态校验。

仅对该面板的完整撤电流程，将 DCS 失败记录为告警并完成软件 disable。`include/drm/drm_mipi_dsi.h:307–310` 在 accum_err 非零时跳过延时，改为保留 50/120 ms 的物理等待。`drivers/gpu/drm/drm_mipi_dsi.c:1651–1667,1701–1717` 仍保留首错，display-off 失败时不会强发 sleep-in。增加 enable 回调，初始化失败时阻止开背光。

> ```diff
> diff --git a/drivers/gpu/drm/panel/panel-novatek-nt36532e.c b/drivers/gpu/drm/panel/panel-novatek-nt36532e.c
> --- a/drivers/gpu/drm/panel/panel-novatek-nt36532e.c
> +++ b/drivers/gpu/drm/panel/panel-novatek-nt36532e.c
> @@ -360,13 +360,18 @@
>
>  	mipi_dsi_dcs_set_display_off_multi(&dsi_ctx);
>
> -	mipi_dsi_msleep(&dsi_ctx, 50);
> +	msleep(50);
>
>  	mipi_dsi_dcs_enter_sleep_mode_multi(&dsi_ctx);
>
> -	mipi_dsi_msleep(&dsi_ctx, 120);
> -
> -	return dsi_ctx.accum_err;
> +	msleep(120);
> +
> +	/* Backlight is off. Full unprepare will assert reset and cut power. */
> +	if (dsi_ctx.accum_err)
> +		dev_warn(panel->dev, "DCS shutdown failed (%d), relying on reset\n",
> +			 dsi_ctx.accum_err);
> +
> +	return 0;
>  }
>
>  static int nt36532e_unprepare(struct drm_panel *panel)
> @@ -426,7 +431,18 @@
>  	return pinfo->orientation;
>  }
>
> +static int nt36532e_enable(struct drm_panel *panel)
> +{
> +	if (!panel->prepared) {
> +		dev_err(panel->dev, "panel not prepared, keeping backlight off\n");
> +		return -EIO;
> +	}
> +
> +	return 0;
> +}
> +
>  static const struct drm_panel_funcs nt36532e_panel_funcs = {
> +	.enable = nt36532e_enable,
>  	.disable = nt36532e_disable,
>  	.prepare = nt36532e_prepare,
>  	.unprepare = nt36532e_unprepare,
> ```

**判定。** 分别让关屏和 sleep-in 返回超时，确认原错误仍可见，完整撤电后 enabled、prepared 均为假。下轮初始化成功应重新开背光并有实际画面。反向测试使 `panel-novatek-nt36532e.c:333–353` 初始化失败，保持背光关闭。需先确认 `372–379` 的复位和 regulator_bulk_disable 实际成功，原驱动未检查两者的返回值。若没有完整 unprepare、遇到自刷新或屏幕仍工作，不能把 DCS 失败降级。`drivers/gpu/drm/msm/dsi/dsi_host.c:1209–1215,1459–1468` 的 video 70 ms 日志与 DMA 200 ms 错误应分开看。若首错是 `Failed to resume`，转查 `drivers/gpu/drm/drm_modeset_helper.c:237–260`，D1 无法修复原子提交失败。

### D2　触控固件和 REK 均通过后才打开 IRQ

`drivers/input/touchscreen/nt36532e/nt36xxx.c:1688–1712,1811–1842` 在 unprepare 前排空工作并关中断，prepared 后排入 resume_work。`1757–1807` 在下载失败或忽略 `605–638` 的 REK 失败后仍开 IRQ 和置 awake。失败分支保持原来的关闭状态，退出前释放锁。记录入口是否请求了唤醒保持，避免 `1860–1875` 改变标志导致退出时使用不同条件。该快照不提供跨设备 PM 同步。

> ```diff
> diff --git a/drivers/input/touchscreen/nt36532e/nt36xxx.c b/drivers/input/touchscreen/nt36532e/nt36xxx.c
> --- a/drivers/input/touchscreen/nt36532e/nt36xxx.c
> +++ b/drivers/input/touchscreen/nt36532e/nt36xxx.c
> @@ -1756,6 +1756,9 @@
>  *******************************************************/
>  static int32_t nvt_ts_resume(struct device *dev)
>  {
> +	bool hold_awake;
> +	int ret = 0;
> +
>  	if (bTouchIsAwake) {
>  		NVT_LOG("Touch is already resume\n");
>  		return 0;
> @@ -1766,7 +1769,8 @@
>  		return 0;
>  	}
>
> -	if (ts->dev_pm_suspend)
> +	hold_awake = READ_ONCE(ts->dev_pm_suspend);
> +	if (hold_awake)
>  		pm_stay_awake(dev);
>
>  	mutex_lock(&ts->lock);
> @@ -1776,10 +1780,12 @@
>  	ts->ic_state = NVT_IC_RESUME_IN;
>
>  	// please make sure display reset(RESX) sequence and mipi dsi cmds sent before this
> -	if (nvt_update_firmware(ts->fw_name)) {
> -		NVT_ERR("download firmware failed, ignore check fw state\n");
> -	} else {
> -		nvt_check_fw_reset_state(RESET_STATE_REK);
> +	if (nvt_update_firmware(ts->fw_name) ||
> +	    nvt_check_fw_reset_state(RESET_STATE_REK)) {
> +		NVT_ERR("firmware or REK failed, keeping touch IRQ disabled\n");
> +		ts->ic_state = NVT_IC_SUSPEND_OUT;
> +		ret = -EIO;
> +		goto out;
>  	}
>
>  	nvt_irq_enable(true);
> @@ -1798,13 +1804,14 @@
>  	//enter doze mode
>  	nvt_set_custom_cmd(0x01, 0x02);
>
> +out:
>  	mutex_unlock(&ts->lock);
>
>  	NVT_LOG("end\n");
>
> -	if (ts->dev_pm_suspend)
> +	if (hold_awake)
>  		pm_relax(dev);
> -	return 0;
> +	return ret;
>  }
>
>
> @@ -1860,7 +1867,7 @@
>  static int nvt_pm_suspend(struct device *dev)
>  {
>  	NVT_LOG("system enters into pm_suspend");
> -	ts->dev_pm_suspend = true;
> +	WRITE_ONCE(ts->dev_pm_suspend, true);
>  	reinit_completion(&ts->dev_pm_suspend_completion);
>  	NVT_LOG("system enters into pm_suspend2");
>  	return 0;
> @@ -1869,7 +1876,7 @@
>  static int nvt_pm_resume(struct device *dev)
>  {
>  	NVT_LOG("system resume from pm_suspend");
> -	ts->dev_pm_suspend = false;
> +	WRITE_ONCE(ts->dev_pm_suspend, false);
>  	complete(&ts->dev_pm_suspend_completion);
>  	NVT_LOG("system resume from pm_suspend2");
>  	return 0;
> ```

**判定。** 分别模拟下载失败、下载成功但 REK 不到位、两者成功。前两项不得执行 IRQ enable、置 awake 或发送后续 doze 命令，第三项应只开一次 IRQ，验证触摸和手写笔。`1293–1297` 的工作函数不向系统 PM 传播返回值，必须看驱动错误及 IRQ 增量。失败后本次可能完全没有触控，须有独立本地控制方式。此改动只限制错误扩散，不增加重试、不补发未经验证的 `0x11`，也不解决卡在 flush_workqueue 的底层 SPI 传输。

## 离线复核和后续实验

在本仓根目录将 `KERNEL_REPO` 设为本地内核仓库路径。下例只取 W1，改变 `id` 可单独核对其他候选。补丁在引用块中，复制渲染后的 diff 即可，原始 Markdown 需去掉引用前缀。

```bash
(
  set -euo pipefail
  export GIT_NO_LAZY_FETCH=1 GIT_OPTIONAL_LOCKS=0
  rev=125eb0c0bfb52e1ce3e15c1b8c976031fba09501
  id=W1
  tmp=$(mktemp -d)
  trap 'rm -r -- "$tmp"' EXIT
  awk -v id="$id" '
    $1 == "###" { selected = index($2, id) == 1 }
    selected && /^> ```diff$/ { capture=1; next }
    capture && /^> ```$/ { exit }
    capture { sub(/^> ?/, ""); print }
  ' docs/patches/sheng-7.3-suspend-candidates-draft.md > "$tmp/one.patch"
  test -s "$tmp/one.patch"
  mapfile -t paths < <(sed -n 's|^--- a/||p' "$tmp/one.patch")
  test "${#paths[@]}" -gt 0
  git -C "$KERNEL_REPO" archive "$rev" -- "${paths[@]}" | tar -xC "$tmp"
  git -C "$tmp" apply --check --whitespace=error-all one.patch
)
```

**已验证的范围。** 六段分别从本文提取，在固定提交的临时归档上通过 `git apply --check --whitespace=error-all`。用同版只读源码和独立临时输出目录，复制本仓 `nixos/hardware/xiaomi-sheng/kernel/config.aarch64`，执行 `ARCH=arm64 LLVM=1 HOSTCC=gcc` 的 `olddefconfig`，六项改动共同试编了 `ath12k/{core,mhi,pci}.o`、`pmic_glink.o`、`qcom_glink_native.o`、`panel-novatek-nt36532e.o` 和 `nt36xxx.o`。既有 NETFILTER_NETLINK=m 配置提示无效，生成值为 y。未做整核链接、故障注入或真机测量。

**后续仅限单独授权的本地值守验证。** 保持系统睡眠禁令。先用相同诊断配置的未改基线，按[逐档流程](../sheng-suspend-audit_zh.md#逐档运行)手动做 freezer、devices，再视结果做 platform。`kernel/power/suspend.c:523–534,423–449` 显示 devices 在 late 之前返回，platform 覆盖 late/noirq 与逆序恢复。比对同一档位、同一供电和显示状态下 `before/after`、`dmesg.new`、`suspend_stats` 及 `device_pm_callback_start/end`，按同设备和阶段对时，保留首个异常与未配对回调。提前唤醒、恢复计数增加、黑屏或失去输入时停止。pm_test 不能证明真实低功耗驻留或 RTC 唤醒。

本文件不接入构建，无需刷写。日后若试装，传统启动用已核对的 `boot_b` 与匹配 `linux` 模块闭包，EFI 选择配套内核、DTB、initrd 和系统世代。保留原始启动配对，异常时整组退回，勿写 userdata。
