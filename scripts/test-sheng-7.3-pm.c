// 由 test-sheng-7.3-candidates.sh 提取打过补丁的函数。只模拟单线程返回值与调用计数。
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>

struct ath12k { int unused; };
struct ath12k_base {
	int num_radios, pm_power_up_err, restart_completed;
	struct { struct ath12k *ar; } pdevs[1];
	bool static_window_map;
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

struct mhi { int timeout_ms; };
struct ath12k_pci { int register_window; struct mhi *mhi_ctrl; };
static struct mhi ctrl;
static struct ath12k_pci pci = { .mhi_ctrl = &ctrl };
enum state { ATH12K_MHI_INIT, ATH12K_MHI_POWER_ON, ATH12K_MHI_DEINIT };
static int init_error, power_error, on, deinit, msi, aspm_disabled;
static int ath12k_mhi_set_state(struct ath12k_pci *dev, enum state state)
{
	assert(dev == &pci && msi == 1 && aspm_disabled == 1);
	switch (state) {
	case ATH12K_MHI_INIT: return init_error;
	case ATH12K_MHI_POWER_ON: on++; return power_error;
	case ATH12K_MHI_DEINIT: deinit++; return 0;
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

static void check_unwind(void)
{
	struct ath12k_base ab = {0};

	init_error = -ENOMEM;
	assert(ath12k_pci_power_up(&ab) == -ENOMEM);
	assert(!on && !deinit && !msi && !aspm_disabled);
	init_error = 0;
	power_error = -ETIMEDOUT;
	assert(ath12k_pci_power_up(&ab) == -ETIMEDOUT);
	assert(on == 1 && deinit == 1 && !msi && !aspm_disabled);
	power_error = 0;
	assert(!ath12k_pci_power_up(&ab));
	assert(on == 2 && deinit == 1 && msi == 1 && aspm_disabled == 1);
}

struct pmic_glink { int state_lock; void *ept; unsigned int client_state; };
struct pmic_glink_client { struct pmic_glink *pg; };
static int sends;
#define SERVREG_SERVICE_STATE_DOWN 0x0fffffff
#define SERVREG_SERVICE_STATE_UP 0x1fffffff
#define guard(lock) (void)
#define jiffies 0UL
#define rpmsg_send(...) (++sends, 0)
#define usleep_range(...) assert(false)
#define PMIC_GLINK_SEND_TIMEOUT 1UL
#define time_after(a, b) ((a) > (b))
#include "g1.h"

static void check_service(void)
{
	struct pmic_glink pg = { .ept = &pg, .client_state = SERVREG_SERVICE_STATE_DOWN };
	struct pmic_glink_client client = { .pg = &pg };

	assert(pmic_glink_send(&client, NULL, 0) == -ECONNRESET && !sends);
	pg.client_state = SERVREG_SERVICE_STATE_UP;
	assert(!pmic_glink_send(&client, NULL, 0) && sends == 1);
	pg.ept = NULL;
	assert(pmic_glink_send(&client, NULL, 0) == -ECONNRESET && sends == 1);
}

struct cs35l43_private { int low_pwr_mode; };
enum { CS35L43_LOW_PWR_MODE_HIBERNATE, CS35L43_LOW_PWR_MODE_STANDBY };
static int gets, disables, puts_pm, supplies_off;
#define pm_runtime_get_sync(dev) (++gets)
#define pm_runtime_disable(dev) (++disables)
#define pm_runtime_put_noidle(dev) (++puts_pm)
#define regulator_bulk_disable(...) (++supplies_off)
#define snd_soc_unregister_component(dev) ((void)0)
#define wm_adsp2_remove(dsp) ((void)0)
#define mutex_destroy(lock) ((void)0)
#include "a3.h"

static void check_remove(void)
{
	struct cs35l43_private amp = { .low_pwr_mode = CS35L43_LOW_PWR_MODE_STANDBY };

	assert(!cs35l43_remove(&amp));
	assert(!gets && !disables && !puts_pm && supplies_off == 1);
	amp.low_pwr_mode = CS35L43_LOW_PWR_MODE_HIBERNATE;
	assert(!cs35l43_remove(&amp));
	assert(gets == 1 && disables == 1 && puts_pm == 1 && supplies_off == 2);
}

int main(void)
{
	check_remove();
	check_resume();
	check_unwind();
	check_service();
	return 0;
}
