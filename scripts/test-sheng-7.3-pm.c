// 由 test-sheng-7.3-candidates.sh 提取打过补丁的函数。模拟故障时序和内存 FIFO。
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct ath12k { int unused; };
struct ath12k_base {
	int num_radios, pm_power_up_err, restart_completed;
	struct { struct ath12k *ar; } pdevs[1];
	bool static_window_map;
	bool mhi_starting, mhi_start_crash, mhi_reset_pending, mhi_blocked;
	int mhi_start_lock, mhi_power_lock, reset_work;
	unsigned long dev_flags;
};
static int hif_error, waits;
#define ath12k_core_continue_suspend_resume(ab) 1
#define wiphy_lock(hw) ((void)0)
#define wiphy_unlock(hw) ((void)0)
#define ath12k_mac_wait_tx_complete(ar) 0
#define ath12k_warn(...) ((void)0)
#define complete(p) (*(p) = 1)
#define reinit_completion(p) (*(p) = 0)
#define ath12k_hif_power_up(ab) hif_error
#define wait_for_completion_timeout(p, timeout) (++waits, *(p))
#include "w1.h"

static void check_resume(void)
{
	struct ath12k_base ab = {0};

	hif_error = -EIO;
	assert(!ath12k_core_suspend(&ab));
	assert(ath12k_core_resume_early(&ab) == -EIO);
	assert(ath12k_core_resume(&ab) == -EIO);
	assert(!waits && !ab.restart_completed);

	/* 另一设备中止挂起，跳过 late/early。不能沿用上一轮错误。 */
	assert(!ath12k_core_suspend(&ab));
	assert(!ath12k_core_resume(&ab) && waits == 1);

	hif_error = 0;
	assert(!ath12k_core_suspend(&ab));
	assert(!ath12k_core_resume_early(&ab));
	assert(ath12k_core_resume(&ab) == -ETIMEDOUT && waits == 2);
	assert(!ath12k_core_suspend(&ab));
	assert(!ath12k_core_resume_early(&ab));
	complete(&ab.restart_completed);
	assert(!ath12k_core_resume(&ab) && waits == 3);
}

#define READ_ONCE(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define WRITE_ONCE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)
#define guard(lock) (void)
#define spin_lock_irq(lock) ((void)(lock))
#define spin_unlock_irq(lock) ((void)(lock))
#define test_bit(n,p) (*(p) & (1UL << (n)))
#define set_bit(n,p) (*(p) |= (1UL << (n)))
static int *worker;
#define current_work() worker
#define queue_work(queue,work) (++queued, true)
#define mutex_trylock(p) (!*(p) && ++*(p))
#define mutex_unlock(p) (--*(p))
#define atomic_read(p) (*(p))
#define flush_work(p) ((void)(p))
typedef unsigned int u32;
#define U32_MAX UINT32_MAX
enum mhi_ee_type { MHI_EE_PBL, MHI_EE_AMSS, MHI_EE_RDDM, MHI_EE_MAX };
enum { MHI_PM_DISABLE, MHI_PM_FATAL, MHI_STATE_READY, ATH12K_FLAG_UNREGISTERING,
       ATH12K_FLAG_RECOVERY, ATH12K_FLAG_CRASH_FLUSH };
struct mhi_controller {
	int timeout_ms, pm_mutex, st_worker, pm_state, pending_pkts, dev_wake;
	int write_error, poll_error, writes, state;
	enum mhi_ee_type ee;
	bool reset_ack, lost_link, ready;
};
struct ath12k_pci {
	struct ath12k_base *ab;
	unsigned long mhi_state;
	int register_window;
	struct mhi_controller *mhi_ctrl;
};
static struct mhi_controller ctrl;
static struct ath12k_pci pci;
static int init_error, power_error, cleanup_error, on, deinit, msi, aspm_disabled, queued;
static bool crash, parallel_crash;
static sem_t resetting, callback_done;
static int poll_reset(struct mhi_controller *c)
{
	if (parallel_crash) {
		assert(!sem_post(&resetting));
		assert(!sem_wait(&callback_done));
	}
	c->reset_ack = !c->poll_error;
	return c->poll_error;
}
#define MHI_IN_PBL(env) ((env) == MHI_EE_PBL)
#define mhi_read_reg(c,regs,addr,out) (*(out) = !((c)->lost_link && (c)->reset_ack), 0)
#define mhi_read_reg_field(c,regs,addr,mask,out) (*(out) = (c)->ready, 0)
#define mhi_get_exec_env(c) ((c)->ee)
#define mhi_get_mhi_state(c) ((c)->state)
#define mhi_write_reg_field(c,...) (++(c)->writes, (c)->write_error)
#define mhi_poll_reg_field(c,...) poll_reset(c)
enum state { ATH12K_MHI_INIT, ATH12K_MHI_POWER_ON, ATH12K_MHI_DEINIT };
static void ath12k_mhi_rddm(struct ath12k_base *ab);
static int ath12k_mhi_set_state(struct ath12k_pci *dev, enum state state)
{
	assert(dev == &pci && aspm_disabled == 1);
	switch (state) {
	case ATH12K_MHI_INIT:
		assert(msi && !dev->mhi_state);
		if (!init_error)
			set_bit(ATH12K_MHI_INIT, &dev->mhi_state);
		return init_error;
	case ATH12K_MHI_POWER_ON:
		on++;
		assert(msi && dev->mhi_state);
		if (crash)
			ath12k_mhi_rddm(dev->ab);
		return power_error;
	case ATH12K_MHI_DEINIT:
		assert(!msi && ctrl.reset_ack && !dev->ab->mhi_start_crash);
		assert(dev->mhi_state && ++deinit == 1);
		if (!cleanup_error)
			dev->mhi_state = 0;
		return cleanup_error;
	}
	return -EINVAL;
}
#define MHI_TIMEOUT_DEFAULT_MS 90000
#define ath12k_pci_priv(ab) (&pci)
#define clear_bit(...) ((void)0)
#define ath12k_pci_sw_reset(...) ((void)0)
#define ath12k_pci_aspm_disable(dev) (++aspm_disabled)
#define ath12k_pci_aspm_restore(dev) (--aspm_disabled)
#define ath12k_pci_msi_enable(dev) (++msi)
#define ath12k_pci_msi_disable(dev) (--msi)
#define ath12k_fw_feature_supported(...) false
#define ath12k_pci_update_qrtr_node_id(ab) ((void)0)
#define ath12k_pci_select_static_window(dev) ((void)0)
#define ath12k_err(...) ((void)0)
#include "w2.h"

static void *rddm_during_reset(void *data)
{
	struct ath12k_base *ab = data;
	assert(!sem_wait(&resetting));
	assert(!msi && !deinit && ab->mhi_starting);
	ath12k_mhi_rddm(ab);
	assert(ath12k_pci_power_up(ab) == -EBUSY);
	assert(!sem_post(&callback_done));
	return NULL;
}

static void fresh_controller(struct ath12k_base *ab)
{
	*ab = (struct ath12k_base){0};
	ctrl = (struct mhi_controller){ .pm_state = MHI_PM_DISABLE };
	pci = (struct ath12k_pci){ .mhi_ctrl = &ctrl, .ab = ab };
	init_error = cleanup_error = on = deinit = msi = aspm_disabled = queued = 0;
	power_error = -EIO;
	crash = false;
}

static void check_unwind(void)
{
	struct ath12k_base ab;
	pthread_t callback;
	fresh_controller(&ab);
	init_error = -ENOMEM;
	assert(ath12k_pci_power_up(&ab) == -ENOMEM);
	assert(!on && !deinit && !msi && !aspm_disabled && !ctrl.writes);

	init_error = 0;
	assert(ath12k_pci_power_up(&ab) == -EIO);
	assert(on == 1 && deinit == 1 && !msi && !aspm_disabled);
	power_error = 0;
	assert(!ath12k_pci_power_up(&ab));
	assert(on == 2 && deinit == 1 && msi == 1 && aspm_disabled == 1);

	/* 独立故障现场。每次重建替身，不在隔离中的控制器上重置软件位。 */
	for (int fault = 0; fault < 11; fault++) {
		fresh_controller(&ab);
		switch (fault) {
		case 0: ctrl.pm_state = MHI_PM_FATAL; break; /* 禁用任务入队失败 */
		case 1: ctrl.poll_error = -ETIMEDOUT; break;
		case 2: ctrl.write_error = -ENODEV; break;
		case 3: crash = true; break; /* 上电中同步插入 RDDM 回调 */
		case 4: ctrl.ee = MHI_EE_RDDM; break;
		case 5: cleanup_error = -EINVAL; break;
		case 6: ctrl.ee = MHI_EE_AMSS; break; /* RESET 已清，设备未就绪 */
		case 7: ctrl.lost_link = true; break;
		case 8: ctrl.dev_wake = 1; break;
		case 9: ctrl.pending_pkts = 1; break;
		case 10: ctrl.ee = MHI_EE_AMSS; ctrl.state = MHI_STATE_READY; break;
		}
		assert(ath12k_pci_power_up(&ab) == -EIO);
		assert(ab.mhi_blocked && !msi && pci.mhi_state && deinit == (fault == 5));
		ath12k_mhi_rddm(&ab);
		assert(!queued && ath12k_pci_power_up(&ab) == -EBUSY && on == 1);
	}
	fresh_controller(&ab);
	parallel_crash = true;
	assert(!sem_init(&resetting, 0, 0) && !sem_init(&callback_done, 0, 0));
	assert(!pthread_create(&callback, NULL, rddm_during_reset, &ab));
	assert(ath12k_pci_power_up(&ab) == -EIO);
	assert(!pthread_join(callback, NULL));
	assert(ctrl.reset_ack && ab.mhi_blocked && !deinit && !queued && on == 1);
	assert(!sem_destroy(&resetting) && !sem_destroy(&callback_done));
	parallel_crash = false;
	fresh_controller(&ab);
	ctrl.ee = MHI_EE_AMSS;
	ctrl.state = MHI_STATE_READY;
	ctrl.ready = true;
	assert(ath12k_pci_power_up(&ab) == -EIO && deinit == 1 && !ab.mhi_blocked);
	fresh_controller(&ab);
	ath12k_mhi_rddm(&ab);
	ath12k_mhi_rddm(&ab);
	assert(queued == 1 && ath12k_pci_power_up(&ab) == -EBUSY && !on);
}

struct pmic_glink_client;
struct pmic_glink {
	int state_lock, client_lock;
	void *ept;
	unsigned int client_state, pdr_state;
	bool pdr_available;
	struct pmic_glink_client *clients;
};
struct pmic_glink_client { struct pmic_glink *pg; void *priv; void (*pdr_notify)(void *, int); };
struct rpmsg_device { void *ept; struct { bool driver_data; } id; };
static struct pmic_glink *__pmic_glink;
static int __pmic_glink_lock, sends;
#define SERVREG_SERVICE_STATE_DOWN 0x0fffffff
#define SERVREG_SERVICE_STATE_UP 0x1fffffff
#define jiffies 0UL
#define rpmsg_send(...) (++sends, 0)
#define usleep_range(...) assert(false)
#define PMIC_GLINK_SEND_TIMEOUT 1UL
#define time_after(a, b) ((a) > (b))
#define dev_err_probe(dev,err,...) (err)
#define dev_set_drvdata(...) ((void)0)
#define list_for_each_entry(item,head,node) for ((item) = *(head); item; item = NULL)
#define spin_lock_irqsave(lock,flags) ((flags) = 0)
#define spin_unlock_irqrestore(lock,flags) ((void)(flags))
#include "g1.h"

struct work_struct { bool queued; int disabled; };
struct pmic_glink_ucsi {
	struct work_struct register_work, notify_work;
	struct pmic_glink_client *ucsi;
	int state_lock;
	bool pd_running, ucsi_registered, retried;
	unsigned int pd_generation, registered_generation;
};
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define schedule_work(work) ((work)->queued = true)
#define disable_work_sync(work) (++(work)->disabled)
#define enable_work(work) (--(work)->disabled)
#define dev_err(...) ((void)0)
enum scenario { NORMAL, DOWN_BEFORE_READ, DOWN_AFTER_READ, READ_FAIL };
static enum scenario scenario;
static int attempts, unregisters, active;
static int ucsi_register(struct pmic_glink_client *client)
{
	struct pmic_glink *pg = client->pg;
	int ret;

	assert(!active);
	attempts++;
	if (scenario == DOWN_BEFORE_READ)
		pmic_glink_pdr_callback(SERVREG_SERVICE_STATE_DOWN, NULL, pg);
	ret = pmic_glink_send(client, NULL, 0);
	if (scenario == DOWN_AFTER_READ)
		pmic_glink_pdr_callback(SERVREG_SERVICE_STATE_DOWN, NULL, pg);
	if (scenario == DOWN_BEFORE_READ || scenario == DOWN_AFTER_READ)
		pmic_glink_pdr_callback(SERVREG_SERVICE_STATE_UP, NULL, pg);
	if (scenario == READ_FAIL)
		return -ETIMEDOUT;
	if (!ret)
		active++;
	return ret;
}
static void ucsi_unregister(struct pmic_glink_client *client)
{
	struct pmic_glink_ucsi *u = client->priv;
	assert(active == 1 && u->notify_work.disabled);
	active--;
	unregisters++;
}
#include "ucsi.h"
static void run_register(struct pmic_glink_ucsi *u)
{
	assert(u->register_work.queued);
	u->register_work.queued = false;
	pmic_glink_ucsi_register(&u->register_work);
	assert((bool)active == u->ucsi_registered && !u->notify_work.disabled);
}
static void check_service(void)
{
	struct pmic_glink pg = {0};
	struct pmic_glink_ucsi u = {0};
	struct pmic_glink_client client = { &pg, &u, pmic_glink_ucsi_pdr_notify };
	struct rpmsg_device rp = { .ept = &rp, .id.driver_data = true };

	__pmic_glink = &pg;
	u.ucsi = pg.clients = &client;
	assert(!pmic_glink_rpmsg_probe(&rp) && !u.register_work.queued);
	pmic_glink_pdr_callback(SERVREG_SERVICE_STATE_UP, NULL, &pg);
	scenario = DOWN_BEFORE_READ;
	run_register(&u);
	assert(!sends && !active && !unregisters);
	scenario = NORMAL;
	run_register(&u);
	assert(active && sends == 1 && attempts == 2);
	pmic_glink_pdr_callback(SERVREG_SERVICE_STATE_DOWN, NULL, &pg);
	pmic_glink_pdr_callback(SERVREG_SERVICE_STATE_UP, NULL, &pg);
	run_register(&u);
	assert(!active && unregisters == 1);
	scenario = DOWN_AFTER_READ;
	run_register(&u);
	assert(!active && unregisters == 2);
	scenario = NORMAL;
	run_register(&u);
	assert(active && !u.register_work.queued);
	pmic_glink_rpmsg_remove(&rp);
	assert(pmic_glink_send(&client, NULL, 0) == -ECONNRESET);
	run_register(&u);
	assert(!active);

	/* 无 PDR 的端点由 probe/remove 驱动状态。连续失败仅补一次。 */
	rp.id.driver_data = false;
	assert(!pmic_glink_rpmsg_probe(&rp));
	scenario = READ_FAIL;
	run_register(&u);
	run_register(&u);
	assert(!active && !u.register_work.queued);
	pmic_glink_rpmsg_remove(&rp);
	assert(!pmic_glink_rpmsg_probe(&rp));
	scenario = NORMAL;
	run_register(&u);
	assert(active && !u.register_work.queued);
	pmic_glink_rpmsg_remove(&rp);
	run_register(&u);
	assert(!active && !u.register_work.queued);
	__pmic_glink = NULL;
}

struct cs35l43_private { int low_pwr_mode; };
enum { CS35L43_LOW_PWR_MODE_HIBERNATE, CS35L43_LOW_PWR_MODE_STANDBY };
static int gets, disables, puts_pm, supplies_off, pm_result;
static int resume_amp(void)
{
	gets++;
	return pm_result;
}
#define pm_runtime_get_sync(dev) resume_amp()
#define pm_runtime_disable(dev) (++disables)
#define pm_runtime_put_noidle(dev) (++puts_pm)
#define regulator_bulk_disable(...) (++supplies_off)
#define snd_soc_unregister_component(dev) ((void)0)
#define wm_adsp2_remove(dsp) ((void)0)
#define mutex_destroy(lock) ((void)0)
#include "a3.h"

static int registration_failure(struct cs35l43_private *cs35l43)
{
	int ret = -ENODEV;
	if (cs35l43)
		goto err_pm;
	goto err;
#include "a3-err.h"

static void check_remove(void)
{
	struct cs35l43_private amp = { .low_pwr_mode = CS35L43_LOW_PWR_MODE_STANDBY };

	assert(!cs35l43_remove(&amp));
	assert(!gets && !disables && !puts_pm && supplies_off == 1);
	assert(registration_failure(&amp) == -ENODEV);
	assert(!gets && !disables && !puts_pm && supplies_off == 2);
	amp.low_pwr_mode = CS35L43_LOW_PWR_MODE_HIBERNATE;
	assert(!cs35l43_remove(&amp));
	assert(gets == 1 && disables == 1 && puts_pm == 1 && supplies_off == 3);
	pm_result = -EIO;
	assert(!cs35l43_remove(&amp));
	assert(gets == 2 && disables == 2 && puts_pm == 2 && supplies_off == 4);
	assert(registration_failure(&amp) == -ENODEV);
	assert(gets == 2 && disables == 3 && puts_pm == 3 && supplies_off == 5);
}

void check_glink(void);
void check_panel(void);

int main(void)
{
	check_remove();
	check_resume();
	check_unwind();
	check_service();
	check_glink();
	check_panel();
	return 0;
}
