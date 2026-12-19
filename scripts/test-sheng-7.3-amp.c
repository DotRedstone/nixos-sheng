// A4 原函数的资源生命周期测试。以待执行工作和同步等待中的最后一次回调模拟竞争。
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

struct device { bool of_node; };
struct cs35l43_platform_data { int unused; };
struct work { bool initialized, pending, disabled; };
struct queue { struct work *work; };
struct cs35l43_private {
	struct device *dev;
	struct cs35l43_platform_data pdata;
	struct { const char *supply; } supplies[2];
	int num_supplies, hibernate_state, low_pwr_mode, hb_lock, err_lock, irq;
	void *reset_gpio;
	struct queue *mbox_wq, *err_wq;
	struct work mbox_work, err_work;
	struct { struct work boot_work; } dsp;
};
static const char *cs35l43_supplies[] = { "VA", "VP" };
enum { IRQF_TRIGGER_HIGH = 1, IRQF_SHARED = 2, IRQF_ONESHOT = 4,
       CS35L43_HIBERNATE_NOT_LOADED, CS35L43_LOW_PWR_MODE_HIBERNATE };
enum fault { OK, ALLOC_MBOX, ALLOC_ERR, INIT_DSP, REQUEST_IRQ, REGISTER, MASK, RESUME };
static struct {
	enum fault fail;
	struct cs35l43_private *amp;
	bool powered, dsp, irq, component;
	int allocations, queues, locks, irq_frees, registrations, masks, stopped, pm_refs, pm_disabled;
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
	a->mbox_work.pending = a->err_work.pending = a->dsp.boot_work.pending = true;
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
	queue_pending(a);
	state.irq = false;
	state.irq_frees++;
}

static void disable_work_sync(struct work *work)
{
	assert(!state.irq && state.powered && state.dsp && state.locks == 2);
	assert(work->initialized && work->pending && !work->disabled);
	work->pending = false;
	work->disabled = true;
	state.stopped++;
}

static int register_component(void)
{
	assert(state.irq);
	state.registrations++;
	if (state.fail == REGISTER)
		return -ENODEV;
	state.component = true;
	return 0;
}

static void unregister_component(void)
{
	struct cs35l43_private *a = state.amp;

	assert(state.component && state.powered && state.dsp && state.stopped == 3);
	/* 模拟 PRE_PMD 再次请求错误恢复。此时队列仍有效，但工作已停用。 */
	assert(a->err_wq->work->disabled && a->mbox_wq->work->disabled);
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
	assert(state.fail == REQUEST_IRQ || state.stopped == 3);
	state.dsp = false;
}

static int disable_supplies(void)
{
	assert(state.powered && !state.dsp && !state.irq && !state.component);
	assert(!state.locks && !state.queues);
	state.powered = false;
	return 0;
}

static int mask(void)
{
	assert(state.powered);
	if (state.dsp)
		state.masks++;
	return state.fail == MASK ? -EIO : 0;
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
#define dev_err(...) ((void)0)
#define dev_info(...) ((void)0)
#define dev_warn(...) ((void)0)
#define usleep_range(...) ((void)0)
#define gpiod_set_value_cansleep(...) ((void)0)
#define regmap_read(map,reg,val) (*(val) = 0, 0)
#define regmap_update_bits(...) ((void)0)
#define regmap_write(...) mask()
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
		.low_pwr_mode = standby ? 0 : CS35L43_LOW_PWR_MODE_HIBERNATE };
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
		assert(!cs35l43_remove(&a));
		assert(state.masks == 6);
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
	for (int fault = OK; fault <= RESUME; fault++) {
		run_case(fault, false);
		run_case(fault, true);
	}
	puts("CS35L43 teardown checks passed");
}
