// A4 原函数的资源生命周期测试。以待执行工作和同步等待中的最后一次回调模拟竞争。
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <semaphore.h>
#include "amp-regs.h"

struct device { bool of_node; };
struct cs35l43_platform_data { int unused; };
struct work { bool initialized, pending; int disabled; };
struct wm_coeff_ctl { struct work work; };
struct cs_dsp_coeff_ctl { struct wm_coeff_ctl *priv; struct cs_dsp_coeff_ctl *next; };
struct wm_adsp {
	struct work boot_work;
	struct {
		bool booted, running;
		int alg_regions;
		struct cs_dsp_coeff_ctl *ctl_list;
	} cs_dsp;
	bool preloaded, control_add, debugfs;
};
struct snd_soc_component { bool card; };
struct snd_soc_dapm_widget { struct snd_soc_component *dapm; };
struct snd_kcontrol;
static struct snd_soc_component component;
static struct snd_soc_dapm_widget widget = { &component };
static struct wm_coeff_ctl ctl;
static struct cs_dsp_coeff_ctl sys_ctl, coeff;
static int cs35l43_component_probe(struct snd_soc_component *);
static void cs35l43_component_remove(struct snd_soc_component *);
static int cs35l43_dsp_audio_ev(struct snd_soc_dapm_widget *, struct snd_kcontrol *, int);
static int cs35l43_dsp_preload_ev(struct snd_soc_dapm_widget *, struct snd_kcontrol *, int);
int cs35l43_resume_runtime(struct device *);
enum { SND_SOC_DAPM_POST_PMU, SND_SOC_DAPM_PRE_PMD, SND_SOC_DAPM_POST_PMD, SND_SOC_DAPM_PRE_PMU };
enum { CS35L43_HIBERNATE_STANDBY, CS35L43_HIBERNATE_UPDATE, CS35L43_HIBERNATE_AWAKE,
       CS35L43_LOW_PWR_MODE_STANDBY };
static sem_t writing, removing;
static pthread_t writer;
static bool overlap;
static pthread_mutex_t hb = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local int held, posting;
struct queue { struct work *work; };
struct cs35l43_private {
	struct device *dev;
	struct cs35l43_platform_data pdata;
	struct { const char *supply; } supplies[2];
	int num_supplies, hibernate_state, low_pwr_mode, hb_lock, err_lock, irq;
	void *reset_gpio;
	struct queue *mbox_wq, *err_wq;
	struct work mbox_work, err_work;
	struct wm_adsp dsp;
	struct snd_soc_component *component;
	bool stopping, first_event, write_seq_initialized;
	int delta_applied;
	void (*limit_spi_clock)(struct cs35l43_private *, bool);
};
static const char *cs35l43_supplies[] = { "VA", "VP" };
enum { IRQF_TRIGGER_HIGH = 1, IRQF_SHARED = 2, IRQF_ONESHOT = 4,
       CS35L43_HIBERNATE_NOT_LOADED, CS35L43_LOW_PWR_MODE_HIBERNATE };
enum fault { OK, ALLOC_MBOX, ALLOC_ERR, INIT_DSP, REQUEST_IRQ, REGISTER, MASK, RESUME, PRELOAD, STOPPED, CARD_FIRST, RESET, RAIL, WRITER };
static struct {
	enum fault fail;
	struct cs35l43_private *amp;
	bool powered, dsp, irq, component;
	int allocations, queues, locks, irq_frees, registrations, masks, pm_refs, pm_disabled;
	unsigned int regs[3];
	int plays, unmask, stops, downs, warnings, errors, drained, writes;
} state;

static struct queue *allocate(void)
{
	assert(state.powered && state.locks == 2);
	state.allocations++;
	if ((state.allocations == 1 && state.fail == ALLOC_MBOX) ||
	    (state.allocations == 2 && state.fail == ALLOC_ERR))
		return NULL;
	struct queue *q = calloc(1, sizeof(*q));
	assert(q);
	state.queues++;
	return q;
}

static void destroy_workqueue(struct queue *q)
{
	assert(state.powered && !state.irq && !state.component && !state.dsp);
	assert(q && q->work && !q->work->pending && state.locks == 2);
	state.queues--;
	free(q);
}

static void queue_pending(struct cs35l43_private *a)
{
	assert(a == state.amp && state.irq && state.powered && state.dsp);
	if (!a->mbox_work.disabled)
		a->mbox_work.pending = true;
	if (!a->err_work.disabled)
		a->err_work.pending = true;
}

static int request_irq(struct cs35l43_private *a, int flags)
{
	assert((flags & IRQF_SHARED) && (flags & IRQF_ONESHOT));
	assert(state.dsp && state.queues == 2 && !state.irq);
	if (state.fail == REQUEST_IRQ)
		return -EBUSY;
	state.irq = true;
	queue_pending(a);
	return 0;
}

static void devm_free_irq(struct device *dev, int irq, struct cs35l43_private *a)
{
	assert(dev == state.amp->dev && irq == 217 && state.masks >= 3);
	assert(!held && a->stopping && a->err_work.disabled && a->mbox_work.disabled);
	assert(a->dsp.boot_work.disabled && !a->err_work.pending);
	if (state.fail != MASK)
		for (int i = 0; i < 3; i++)
			assert(state.regs[i] == ~0U);
	queue_pending(a);
	state.irq = false;
	state.irq_frees++;
}

static void disable_work_sync(struct work *work)
{
	struct cs35l43_private *a = state.amp;

	assert(!held && state.powered && state.dsp && state.locks == 2);
	assert(work->initialized);
	if (work == &a->err_work && a->stopping && work->pending) {
		/* 模拟 reset 在线程已启动、尚未进入 POST_PMU 时遇到拆除。 */
		a->first_event = false;
		assert(cs35l43_dsp_audio_ev(&widget, NULL, SND_SOC_DAPM_POST_PMU) == -ESHUTDOWN);
		assert(cs35l43_dsp_preload_ev(&widget, NULL, SND_SOC_DAPM_PRE_PMU) == -ESHUTDOWN);
	}
	work->pending = false;
	work->disabled++;
}

static void bind_card(void)
{
	assert(!component.card);
	component.card = true;
	assert(!cs35l43_component_probe(&component));
	assert(state.amp->dsp.debugfs);
}

static void unbind_card(void)
{
	assert(component.card);
	cs35l43_component_remove(&component);
	assert(!ctl.work.pending && !state.amp->component && !state.amp->dsp.debugfs);
	assert(!state.amp->dsp.cs_dsp.alg_regions);
	component.card = false;
}

static int register_component(void)
{
	assert(state.irq);
	state.registrations++;
	if (state.fail == REGISTER)
		return -ENODEV;
	state.component = true;
	bind_card();
	return 0;
}

static void unregister_component(void)
{
	struct cs35l43_private *a = state.amp;

	assert(state.component && state.powered && state.dsp && a->stopping);
	/* IRQ 已释放，重入 POST_PMU 和 runtime resume 均不得解屏蔽。 */
	assert(a->err_wq->work->disabled && a->mbox_wq->work->disabled);
	a->first_event = false;
	assert(cs35l43_dsp_audio_ev(&widget, NULL, SND_SOC_DAPM_POST_PMU) == -ESHUTDOWN);
	a->hibernate_state = CS35L43_HIBERNATE_STANDBY;
	assert(!cs35l43_resume_runtime(a->dev));
	unbind_card();
	state.component = false;
}

static int init_dsp(struct cs35l43_private *a)
{
	if (state.fail == INIT_DSP)
		return -EINVAL;
	state.dsp = a->dsp.boot_work.initialized = true;
	return 0;
}

static void drop_dsp(void)
{
	assert(state.powered && state.dsp && !state.component && !state.irq);
	assert(!component.card && !ctl.work.pending && !state.amp->dsp.debugfs);
	state.dsp = false;
}

static int disable_supplies(void)
{
	assert(state.powered && !state.dsp && !state.irq && !state.component);
	assert(!state.locks && !state.queues);
	state.powered = false;
	return state.fail == RAIL ? -EBUSY : 0;
}

static int reg_write(unsigned int reg, unsigned int val)
{
	assert(state.powered);
	state.writes++;
	if (reg == CS35L43_DSP_VIRTUAL1_MBOX_1 && val == CS35L43_MBOX_CMD_AUDIO_PLAY) {
		assert(state.irq && !state.amp->stopping && held);
		state.plays++;
	}
	if (reg < CS35L43_IRQ1_MASK_1 || reg > CS35L43_IRQ1_MASK_3)
		return 0;
	if (state.dsp && !held) {
		assert(!state.irq || state.amp->stopping);
		state.masks++;
		if (state.fail == MASK)
			return -EIO;
	}
	state.regs[(reg - CS35L43_IRQ1_MASK_1) / 4] = val;
	return 0;
}

static void reg_update(unsigned int reg, unsigned int mask, unsigned int val)
{
	if (reg < CS35L43_IRQ1_MASK_1 || reg > CS35L43_IRQ1_MASK_3)
		return;
	unsigned int *slot = &state.regs[(reg - CS35L43_IRQ1_MASK_1) / 4];
	if (reg == CS35L43_IRQ1_MASK_1 && (mask & ~val & CS35L43_DSP_VIRTUAL2_MBOX_WR_EINT1_MASK)) {
		assert(held && !state.amp->stopping && state.irq);
		state.unmask++;
		if (overlap) {
			assert(!sem_post(&writing));
			assert(!sem_wait(&removing));
		}
	}
	*slot = (*slot & ~mask) | (val & mask);
}

static void acquire(int *lock)
{
	assert(lock == &state.amp->hb_lock && !held);
	if (overlap && !posting) {
		assert(!sem_post(&removing));
		overlap = false;
	}
	assert(!pthread_mutex_lock(&hb));
	held++;
}

static void release(int *lock)
{
	assert(held-- == 1);
	assert(!pthread_mutex_unlock(&hb));
}

static void release_guard(int **lock) { release(*lock); }

static void wm_adsp_stop(struct wm_adsp *d)
{
	assert(held && d->cs_dsp.running && d->cs_dsp.booted && d->debugfs);
	d->cs_dsp.running = false;
	state.stops++;
}

static void wm_adsp_power_down(struct wm_adsp *d)
{
	assert(held && !d->cs_dsp.running && d->cs_dsp.alg_regions && d->debugfs);
	d->cs_dsp.alg_regions = 0;
	d->cs_dsp.booted = false;
	state.downs++;
}

static void cancel_work_sync(struct work *w)
{
	assert(!held && component.card && state.amp->dsp.debugfs);
	assert(state.amp->dsp.boot_work.disabled && !state.amp->dsp.boot_work.pending);
	if (w->pending)
		state.drained++;
	w->pending = false;
}

static void *post_pmu(void *arg)
{
	posting = 1;
	assert(!cs35l43_dsp_audio_ev(&widget, NULL, SND_SOC_DAPM_POST_PMU));
	return NULL;
}

static int resume_amp(void)
{
	state.pm_refs++;
	return state.fail == RESUME ? -EIO : 0;
}

#define ARRAY_SIZE(v) (sizeof(v) / sizeof((v)[0]))
#define devm_regulator_bulk_get(...) 0
#define cs35l43_handle_of_data(...) 0
#define regulator_bulk_enable(...) (state.powered = true, 0)
#define regulator_bulk_disable(...) disable_supplies()
#define devm_gpiod_get_optional(...) NULL
#define IS_ERR(p) false
#define PTR_ERR(p) (-EINVAL)
#define dev_err(...) (++state.errors)
#define dev_warn(...) (++state.warnings)
#define dev_dbg(...) ((void)0)
#define lockdep_assert_held(p) assert(held)
#define list_empty(p) (!*(p))
#define list_for_each_entry(i,head,member) for (i = *(head); i; i = i->next)
#define schedule_work(w) ((w)->pending = true)
#define flush_work(w) assert(!(w)->pending)
#define enable_work(w) assert(--(w)->disabled >= 0)
#define mutex_lock acquire
#define mutex_unlock release
#define guard(x) GUARD
#define GUARD(p) int *g __attribute__((cleanup(release_guard))) = (p); acquire(g)
#define WRITE_ONCE(field, value) ((field) = (value))
#define READ_ONCE(field) (field)
#define mutex_is_locked(p) false
#define dev_get_drvdata(dev) state.amp
#define snd_soc_component_get_drvdata(c) ((void)(c), state.amp)
#define snd_soc_dapm_to_component(d) (d)
#define cs35l43_set_pdata(a) ((void)0)
#define wm_adsp2_component_probe(d,c) ((d)->debugfs = true, 0)
#define wm_adsp2_component_remove(d,c) ((d)->debugfs = false)
#define snd_soc_component_to_dapm(c) (c)
#define cs35l43_main_amp_event(...) ((void)0)
#define cs35l43_log_status(a) ((void)0)
#define wm_adsp_write_ctl(...) 0
#define cpu_to_be32(v) (v)
#define wm_adsp_early_event(...) do { \
	assert(!cs35l43->dsp.cs_dsp.booted && held); \
	cs35l43->dsp.cs_dsp.booted = true; \
	cs35l43->dsp.cs_dsp.alg_regions = 1; \
} while (0)
#define wm_adsp_event(...) do { \
	assert(cs35l43->dsp.cs_dsp.booted && held); \
	cs35l43->dsp.cs_dsp.running = true; \
} while (0)
#define wm_adsp_read_ctl(d,n,m,id,p,l) (*(p) = CS35L43_AUDIO_STATE_RUNNING)
#define be32_to_cpu(v) (v)
#define cs35l43_check_dsp_regs(a) 0
#define queue_work(q,w) assert(0)
#define regcache_cache_only(...) ((void)0)
#define regcache_sync_region(...) ((void)0)
#define cs35l43_write_seq_update(...) ((void)0)
#define regmap_multi_reg_write_bypassed(...) ((void)0)
#define pm_runtime_enabled(dev) (!state.pm_disabled && state.amp->low_pwr_mode == CS35L43_LOW_PWR_MODE_HIBERNATE)
#define pm_runtime_status_suspended(dev) (state.fail == RESUME)
#define pm_runtime_resume_and_get(dev) (state.fail == RESUME ? -EIO : ++state.pm_refs)
#define dev_info(...) ((void)0)
#define usleep_range(...) ((void)0)
#define gpiod_set_value_cansleep(...) ((void)0)
static int read_reg(unsigned int *val)
{
	*val = 0;
	return 0;
}
#define regmap_read(map,reg,val) read_reg(val)
#define regmap_update_bits(m,r,b,v) reg_update(r,b,v)
#define regmap_write(m,r,v) reg_write(r,v)
#define regmap_register_patch(...) 0
#define mutex_init(l) do { assert(!*(l)); *(l) = 1; state.locks++; } while (0)
#define mutex_destroy(l) do { assert(*(l) && !state.queues); *(l) = 0; state.locks--; } while (0)
#define create_singlethread_workqueue(name) allocate()
#define INIT_WORK(w,fn) do { (w)->initialized = true; \
	((w) == &cs35l43->mbox_work ? cs35l43->mbox_wq : cs35l43->err_wq)->work = (w); } while (0)
#define cs35l43_irq_gpio_config(a) IRQF_TRIGGER_HIGH
#define cs35l43_dsp_init(a) init_dsp(a)
#define devm_request_threaded_irq(dev,irq,h,thread,flags,name,a) request_irq(a,flags)
#define cs35l43_pm_runtime_setup(dev) (++state.pm_refs)
#define pm_runtime_get_sync(dev) resume_amp()
#define pm_runtime_put_autosuspend(dev) (--state.pm_refs)
#define pm_runtime_put_noidle(dev) (--state.pm_refs)
#define pm_runtime_disable(dev) (++state.pm_disabled)
#define snd_soc_register_component(...) register_component()
#define snd_soc_unregister_component(dev) unregister_component()
#define wm_adsp2_remove(dsp) drop_dsp()
#include "a4.h"

static void run_case(enum fault fault, bool standby)
{
	struct device dev = { .of_node = true };
	struct cs35l43_private a = { .dev = &dev, .irq = 217,
		.low_pwr_mode = standby ? CS35L43_LOW_PWR_MODE_STANDBY : CS35L43_LOW_PWR_MODE_HIBERNATE };
	state = (typeof(state)){ .amp = &a, .fail = fault };
	int ret = cs35l43_probe(&a, NULL);

	switch (fault) {
	case ALLOC_MBOX:
	case ALLOC_ERR:
		assert(ret == -ENOMEM && state.allocations == (fault == ALLOC_MBOX ? 1 : 2));
		break;
	case INIT_DSP: assert(ret == -EINVAL); break;
	case REQUEST_IRQ: assert(ret == -EBUSY && state.masks == 3); break;
	case REGISTER: assert(ret == -ENODEV); break;
	default:
		assert(!ret && state.component && state.queues == 2);
		/* boot 已结束，非系统控件工作尚未执行。 */
		ctl = (struct wm_coeff_ctl){ .work = { .pending = true } };
		coeff = (struct cs_dsp_coeff_ctl){ &ctl, &sys_ctl };
		a.dsp.cs_dsp.ctl_list = &coeff;
		a.dsp.cs_dsp.booted = true;
		a.dsp.cs_dsp.alg_regions = 1;
		a.dsp.cs_dsp.running = fault != PRELOAD;
		a.dsp.preloaded = fault == PRELOAD;
		if (fault == RESET) {
			assert(!cs35l43_dsp_reset(&a));
			assert(a.dsp.preloaded && a.dsp.cs_dsp.running && state.plays == 1);
			assert(state.stops == 1 && state.downs == 1);
		}
		if (fault == RESUME && !standby) {
			int writes = state.writes;
			assert(cs35l43_dsp_reset(&a) == -EIO);
			assert(state.writes == writes && !state.pm_refs);
		}
		queue_pending(&a);
		if (fault == CARD_FIRST) {
			unbind_card();
			assert(state.irq && state.powered && state.drained == 1);
			queue_pending(&a);
			assert(!a.err_work.pending);
			bind_card();
			assert(ctl.work.pending && !a.err_work.disabled);
		}
		if (fault == STOPPED || a.dsp.preloaded) {
			assert(!cs35l43_dsp_preload_ev(&widget, NULL, SND_SOC_DAPM_PRE_PMD));
			assert(state.downs == (fault == STOPPED || fault == RESET));
		}
		if (fault == WRITER) {
			a.hibernate_state = CS35L43_HIBERNATE_STANDBY;
			assert(!cs35l43_resume_runtime(a.dev) && state.unmask == 1);
			overlap = true;
			assert(!pthread_create(&writer, NULL, post_pmu, NULL));
			assert(!sem_wait(&writing));
		}
		assert(cs35l43_remove(&a) == (fault == RAIL ? -EBUSY : 0));
		if (fault == WRITER) {
			assert(!pthread_join(writer, NULL));
			overlap = false;
			assert(state.unmask == 2 && state.plays == 1);
		}
		assert(state.masks == 3);
		assert(state.warnings == (fault == MASK ? 3 : (fault == RESUME && !standby)));
		if (fault == RAIL)
			assert(state.errors == 1);
		assert(state.stops == (fault != PRELOAD) + (fault == RESET));
		assert(state.downs == 1 + (fault == RESET));
		assert(state.drained == 1 + (fault == CARD_FIRST));
	}
	assert(!state.queues && !state.locks && !state.powered && !state.dsp && !state.irq);
	assert(state.registrations == state.irq_frees);
	assert(state.registrations == (fault == OK || fault >= REGISTER));
	if (WITH_A3 || !standby) {
		assert(!state.pm_refs);
		assert(state.pm_disabled == (!standby && state.registrations));
	}
}

int main(void)
{
	assert(!sem_init(&writing, 0, 0) && !sem_init(&removing, 0, 0));
	for (int fault = OK; fault <= WRITER; fault++) {
		run_case(fault, false);
		run_case(fault, true);
	}
	assert(!sem_destroy(&writing) && !sem_destroy(&removing));
	puts("CS35L43 IRQ, DSP, control and teardown checks passed");
}
