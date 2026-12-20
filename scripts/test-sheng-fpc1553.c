// 驱动函数与 devm_pm_set_wake_irq 取自测试中的内核副本。
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
struct device {
	void *data;
	bool source, visible;
	struct {
		bool can_wakeup;
		struct wakeup_source *wakeup;
		void *wakeirq;
	} power;
	int kobj;
};
struct device_attribute {
};
struct mutex {
	int locked;
};
typedef int atomic_t;
typedef long long atomic64_t;
typedef int irqreturn_t;
#include <pthread.h>
#include <semaphore.h>
#include <stdlib.h>
static int irq_on, pulses, gpio, power, fail_off, fail_wake;
#define IRQ_HANDLED 1
#define FPC1552_WAKEUP_MS 2000
#define dev_get_drvdata(d) ((d)->data)
#define atomic_set(p, v) (*(p) = (v))
#define atomic64_inc(p) (++*(p))
#define atomic64_read(p) (*(p))
#define atomic_xchg(p, v) __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST)
#define device_may_wakeup(d) ((d)->power.can_wakeup && !!(d)->power.wakeup)
#define device_can_wakeup(d) ((d)->power.can_wakeup)
#define device_set_wakeup_capable(d, v) ((d)->visible = (d)->power.can_wakeup = (v))
#define pm_wakeup_event(d, n) (++pulses)
#define sysfs_notify(...) ((void)0)
#define sysfs_emit sprintf
#define sysfs_streq(a, b) (!strcmp(a, b))
#define kstrtobool(a, b) (-EINVAL)
#define regulator_enable(d) (++power, 0)
static int disables, warnings, errors;

static int drop_vote(void)
{
	assert(power == 1);
	disables++;
	if (fail_off != 1)
		power--;
	return fail_off ? -EBUSY : 0;
}

#define regulator_disable(d) drop_vote()
#define gpiod_set_value_cansleep(d, v) 0
#define gpiod_get_value_cansleep(d) gpio
#define usleep_range(...) ((void)0)
#define dev_err(...) (++errors)
#define dev_warn(...) (++warnings)
#define mutex_lock(p) assert((p)->locked++ == 0)
#define mutex_unlock(p) assert(--(p)->locked == 0)
#define lockdep_assert_held(p) assert((p)->locked == 1)
static void unlock(struct mutex **p)
{
	mutex_unlock(*p);
}
#define guard(x) GUARD
#define GUARD(p)                                                                                        \
	struct mutex *guardp __attribute__((cleanup(unlock))) = p;                                      \
	mutex_lock(p)
#define enable_irq(n) assert(++irq_on == 1)
#define disable_irq(n) assert(--irq_on == 0)
/* 标准 wakeup_store 已通过能力检查，等待 kernfs 撤销入口时才完成 attach。 */
struct wakeup_source { int unused; };
static int sources, revoked, concurrent;
static sem_t entered, finish;
static pthread_t writer;
static const char _enabled[] = "enabled", _disabled[] = "disabled";
#define device_is_registered(d) true
#define list_empty(p) false
#define spin_lock_irq(p) ((void)0)
#define spin_unlock_irq(p) ((void)0)
#define device_wakeup_attach_irq(d,w) assert(0)
#define pm_sleep_transition_in_progress() false
#define dev_dbg(...) ((void)0)

static struct wakeup_source *wakeup_source_register(struct device *dev, ...)
{
	if (fail_wake)
		return NULL;
	if (concurrent) {
		assert(dev->visible);
		assert(!sem_post(&entered));
		assert(!sem_wait(&finish));
	}
	sources++;
	return calloc(1, sizeof(struct wakeup_source));
}

static void wakeup_source_unregister(struct wakeup_source *ws)
{
	if (ws) {
		assert(--sources >= 0);
		free(ws);
	}
}

#define dev_name(d) "mock"
static void wakeup_sysfs_remove(struct device *dev)
{
	assert(dev->visible && device_can_wakeup(dev));
	dev->visible = false;
	revoked++;
	if (concurrent) {
		assert(!sem_post(&finish));
		assert(!pthread_join(writer, NULL));
		assert(device_may_wakeup(dev));
		concurrent = 0;
	}
}

#include "fpc-pm.h"
#include "fpc-abi.h"

static void check_abi(void)
{
	struct fpc1552_data f = {};
	struct device d = {.data = &f, .power.can_wakeup = true};
	f.dev = &d;
	char buf[64] = {};
	assert(device_prepare_store(&d, NULL, "enable", 6) == 6 && power == 1 && irq_on == 1);
	assert(fpc1552_irq_thread(1, &f) == 1 && !pulses);
	assert(irq_store(&d, NULL, "ack", 3) == 3 && irq_store(&d, NULL, "bad", 3) == -EINVAL);
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n"));
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "0\n"));
	fail_wake = 1;
	assert(wakeup_enable_store(&d, NULL, "enable", 6) == -ENOMEM && !device_may_wakeup(&d));
	fail_wake = 0;
	assert(wakeup_enable_store(&d, NULL, "enable", 6) == 6 && device_may_wakeup(&d));
	fpc1552_irq_thread(1, &f);
	fpc1552_irq_thread(1, &f);
	assert(pulses == 2 && f.irq_count == 3 && f.irq_pending);
	assert(irq_count_show(&d, NULL, buf) == 2 && !strcmp(buf, "3\n"));
	assert(irq_store(&d, NULL, "ack", 3) == 3 && f.irq_pending);
	gpio = -EIO;
	assert(irq_show(&d, NULL, buf) == -EIO && f.irq_pending);
	gpio = 0;
	assert(hw_reset_store(&d, NULL, "reset", 5) == 5 && !f.irq_pending && irq_on && power == 1);
	assert(wakeup_enable_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n"));
	assert(wakeup_enable_store(&d, NULL, "disable", 7) == 7 && !device_may_wakeup(&d));
	assert(wakeup_store(&d, NULL, _enabled, 7) == 7); /* power/wakeup 写入，私有接口立即可见 */
	assert(wakeup_enable_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n"));
	assert(fpc1552_irq_thread(1, &f) == IRQ_HANDLED && pulses == 3);
	assert(wakeup_store(&d, NULL, _disabled, 8) == 8);
	assert(wakeup_enable_show(&d, NULL, buf) == 2 && !strcmp(buf, "0\n"));
	assert(fpc1552_irq_thread(1, &f) == IRQ_HANDLED && pulses == 3);
	assert(irq_store(&d, NULL, "ack", 3) == 3 && f.irq_pending);
	gpio = 1;
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n") && !f.irq_pending);
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n"));
	gpio = 0;
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "0\n"));
	assert(device_prepare_store(&d, NULL, "disable", 7) == 7 && !power);
	assert(irq_show(&d, NULL, buf) == -EHOSTDOWN);
	assert(hw_reset_store(&d, NULL, "reset", 5) == -EHOSTDOWN);
	assert(device_prepare_show(&d, NULL, buf) == 2 && !strcmp(buf, "0\n"));
	gpio = -EIO;
	assert(device_prepare_store(&d, NULL, "enable", 6) == -EIO && !f.prepared && !power && !irq_on);
	puts("FPC ABI and power mock passed");
}

struct platform_device {
	struct device dev;
};
struct action {
	void (*run)(void *);
	void *arg;
};
static struct action actions[4];
static int nr, registered, bound, clears;
static struct fpc1552_data instance;
enum fail_at { NORMAL, CAP_ACTION, IRQ, POWER_ACTION, WAKE_IRQ, WAKE_ACTION };
static enum fail_at inject;

static int devm_add_action_or_reset(struct device *d, void (*fn)(void *), void *arg)
{
	if ((inject == CAP_ACTION && !registered) || (inject == POWER_ACTION && registered && !bound) ||
	    (inject == WAKE_ACTION && bound)) {
		fn(arg);
		return -ENOMEM;
	}
	assert(nr < 4);
	actions[nr++] = (struct action){fn, arg};
	return 0;
}

static void release_irq(void *data)
{
	assert(registered && !bound && !irq_on && !power);
	registered = 0;
}

static int request_irq(void)
{
	if (inject == IRQ)
		return -EBUSY;
	assert(!registered && nr < 4);
	registered = 1;
	actions[nr++] = (struct action){release_irq, NULL};
	return 0;
}

static int dev_pm_set_wake_irq(struct device *d, int irq)
{
	assert(registered && device_can_wakeup(d) && !bound && irq == 40);
	if (inject == WAKE_IRQ)
		return -EIO;
	bound = 1;
	return 0;
}

static void dev_pm_clear_wake_irq(struct device *d)
{
	assert(bound && registered && device_can_wakeup(d));
	clears++;
	bound = 0;
}

#define device_property_read_bool(d, prop) ((d)->source)
#define of_machine_is_compatible(name) true
#define devm_kzalloc(...) (&instance)
#define atomic64_set atomic_set
#define mutex_init(p) ((p)->locked = 0)
#define platform_set_drvdata(p, d) ((p)->dev.data = (d))
#define devm_regulator_get(...) ((void *)&instance)
#define devm_gpiod_get(...) ((void *)&instance)
#define IS_ERR(p) false
#define dev_err_probe(d, err, ...) (err)
#define PTR_ERR(p) (-EINVAL)
#define platform_get_irq(p, i) 40
#define IRQF_NO_AUTOEN 1
#define IRQF_ONESHOT 2
#define IRQF_TRIGGER_RISING 4
#define devm_request_threaded_irq(d, irq, h, th, flags, n, data)                                        \
	(assert((flags) & IRQF_NO_AUTOEN), request_irq())
#include "fpc-probe.h"

static void check_probe(enum fail_at failure, bool platform, bool source)
{
	struct platform_device p = {.dev = {.source = source}};
	if (platform) {
		device_set_wakeup_capable(&p.dev, true);
		assert(!device_wakeup_enable(&p.dev));
	}
	const int errors[] = {0, -ENOMEM, -EBUSY, -ENOMEM, -EIO, -ENOMEM};

	inject = failure;
	instance = (struct fpc1552_data){0};
	clears = revoked = gpio = 0;
	assert(fpc1552_probe(&p) == errors[failure]);
	if (failure == NORMAL) {
		assert(registered && !irq_on && bound == source && device_may_wakeup(&p.dev) == platform);
		assert(device_prepare_store(&p.dev, NULL, "enable", 6) == 6 && irq_on && power);
		if (source)
			assert(wakeup_enable_store(&p.dev, NULL, "enable", 6) == 6);
	}
	/* probe 返回错误和 remove 都经驱动核心逆序释放 devres。 */
	while (nr) {
		struct action a = actions[--nr];
		a.run(a.arg);
	}
	assert(!registered && !irq_on && !bound && !power);
	assert(revoked == (source && !platform));
	assert(clears == (source && (failure == NORMAL || failure == WAKE_ACTION)));
	assert(device_can_wakeup(&p.dev) == platform && device_may_wakeup(&p.dev) == platform);
	if (platform)
		device_wakeup_disable(&p.dev);
	assert(!sources);
}

static void *enable_standard(void *arg)
{
	assert(wakeup_store(arg, NULL, _enabled, 7) == 7);
	return NULL;
}

static void check_rebind(void)
{
	struct platform_device p = {.dev.source = true};

	assert(!sem_init(&entered, 0, 0) && !sem_init(&finish, 0, 0));
	for (int pass = 0; pass < 3; pass++) {
		instance = (struct fpc1552_data){0};
		inject = pass ? NORMAL : WAKE_IRQ;
		assert(fpc1552_probe(&p) == (pass ? 0 : -EIO));
		assert(p.dev.visible && !device_may_wakeup(&p.dev));
		if (pass == 2) {
			assert(!device_wakeup_enable(&p.dev));
			assert(device_wakeup_enable(&p.dev) == -EEXIST && sources == 1);
		}
		concurrent = 1;
		assert(!pthread_create(&writer, NULL, enable_standard, &p.dev));
		assert(!sem_wait(&entered));
		while (nr) {
			struct action a = actions[--nr];
			a.run(a.arg);
		}
		assert(!sources && !p.dev.visible && !device_can_wakeup(&p.dev));
		assert(!p.dev.power.wakeup && !registered && !bound && !concurrent);
	}
	assert(!sem_destroy(&entered) && !sem_destroy(&finish));
}

static void check_shutdown(void)
{
	for (int mode = 1; mode <= 2; mode++) {
		struct fpc1552_data f = {};
		struct device d = {.data = &f};
		char buf[8];
		f.dev = &d;
		gpio = errors = disables = warnings = 0;
		assert(device_prepare_store(&d, NULL, "enable", 6) == 6);
		assert(device_prepare_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n"));
		fail_off = mode;
		if (mode == 2)
			assert(device_prepare_store(&d, NULL, "disable", 7) == -EBUSY);
		fpc1552_power_off(&f);
		assert(!irq_on && !f.prepared && f.power_error == -EBUSY);
		assert(errors == 1 && warnings == 1 && power == (mode == 1));
		assert(device_prepare_store(&d, NULL, "enable", 6) == -EBUSY);
		assert(device_prepare_store(&d, NULL, "disable", 7) == -EBUSY);
		assert(disables == 1 && power == (mode == 1));
		/* 重置独立供电模型，不把本级残留引用当作已成功释放。 */
		power = fail_off = 0;
	}
}

#include "test-sheng-fpc1553-client.h"

int main(void)
{
	check_abi();
	for (int failure = NORMAL; failure <= WAKE_ACTION; failure++)
		check_probe(failure, false, true);
	check_probe(NORMAL, false, false);
	check_probe(NORMAL, true, true);
	check_probe(WAKE_IRQ, true, true);
	check_rebind();
	check_shutdown();
	check_client();
	puts("FPC devres, concurrent wakeup revoke/rebind and VDD failure checks passed");
}
