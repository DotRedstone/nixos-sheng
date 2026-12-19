// 驱动函数与 devm_pm_set_wake_irq 取自测试中的内核副本。
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
struct device {
	void *data;
	bool wake, capable, source;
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
static int irq_on, pulses, gpio, power, fail_off, fail_wake;
#define IRQ_HANDLED 1
#define FPC1552_WAKEUP_MS 2000
#define dev_get_drvdata(d) ((d)->data)
#define atomic_set(p, v) (*(p) = (v))
#define atomic64_inc(p) (++*(p))
#define atomic64_read(p) (*(p))
#define atomic_xchg(p, v) __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST)
#define device_may_wakeup(d) ((d)->capable && (d)->wake)
#define device_set_wakeup_enable(d, v) (fail_wake ? -ENOMEM : ((d)->wake = (v), 0))
#define pm_wakeup_event(d, n) (++pulses)
#define sysfs_notify(...) ((void)0)
#define sysfs_emit sprintf
#define sysfs_streq(a, b) (!strcmp(a, b))
#define kstrtobool(a, b) (-EINVAL)
#define regulator_enable(d) (++power, 0)
#define regulator_disable(d) (fail_off ? -EBUSY : (--power, 0))
#define gpiod_set_value_cansleep(d, v) 0
#define gpiod_get_value_cansleep(d) gpio
#define usleep_range(...) ((void)0)
#define dev_err(...) ((void)0)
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
#include "fpc-abi.h"

static void check_abi(void)
{
	struct fpc1552_data f = {};
	struct device d = {.data = &f, .capable = true};
	f.dev = &d;
	char buf[64] = {};
	assert(device_prepare_store(&d, NULL, "enable", 6) == 6 && power == 1 && irq_on == 1);
	assert(fpc1552_irq_thread(1, &f) == 1 && !pulses);
	assert(irq_store(&d, NULL, "ack", 3) == 3 && irq_store(&d, NULL, "bad", 3) == -EINVAL);
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n"));
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "0\n"));
	fail_wake = 1;
	assert(wakeup_enable_store(&d, NULL, "enable", 6) == -ENOMEM && !d.wake);
	fail_wake = 0;
	assert(wakeup_enable_store(&d, NULL, "enable", 6) == 6 && d.wake);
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
	assert(wakeup_enable_store(&d, NULL, "disable", 7) == 7 && !d.wake);
	d.wake = true; /* power/wakeup 写入，私有接口立即可见 */
	assert(wakeup_enable_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n"));
	assert(fpc1552_irq_thread(1, &f) == IRQ_HANDLED && pulses == 3);
	d.wake = false;
	assert(wakeup_enable_show(&d, NULL, buf) == 2 && !strcmp(buf, "0\n"));
	assert(fpc1552_irq_thread(1, &f) == IRQ_HANDLED && pulses == 3);
	assert(irq_store(&d, NULL, "ack", 3) == 3 && f.irq_pending);
	gpio = 1;
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n") && !f.irq_pending);
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "1\n"));
	gpio = 0;
	assert(irq_show(&d, NULL, buf) == 2 && !strcmp(buf, "0\n"));
	fail_off = 1;
	assert(device_prepare_store(&d, NULL, "disable", 7) == -EBUSY && !f.prepared && !irq_on &&
	       f.powered);
	fail_off = 0;
	assert(device_prepare_store(&d, NULL, "disable", 7) == 7 && !power);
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
static int nr, registered, bound, revoked, clears;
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
	assert(registered && d->capable && !bound && irq == 40);
	if (inject == WAKE_IRQ)
		return -EIO;
	bound = 1;
	return 0;
}

static void dev_pm_clear_wake_irq(struct device *d)
{
	assert(bound && registered && d->capable);
	clears++;
	bound = 0;
}

static void device_init_wakeup(struct device *d, bool enable)
{
	assert(!enable && !bound && !registered && d->capable);
	revoked++;
	d->wake = d->capable = false;
}

#define device_can_wakeup(d) ((d)->capable)
#define device_set_wakeup_capable(d, v) ((d)->capable = (v))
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
	struct platform_device p = {.dev = {.capable = platform, .wake = platform, .source = source}};
	const int errors[] = {0, -ENOMEM, -EBUSY, -ENOMEM, -EIO, -ENOMEM};

	inject = failure;
	instance = (struct fpc1552_data){0};
	clears = revoked = gpio = 0;
	assert(fpc1552_probe(&p) == errors[failure]);
	if (failure == NORMAL) {
		assert(registered && !irq_on && bound == source && p.dev.wake == platform);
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
	assert(p.dev.capable == platform && p.dev.wake == platform);
}

int main(void)
{
	check_abi();
	for (int failure = NORMAL; failure <= WAKE_ACTION; failure++)
		check_probe(failure, false, true);
	check_probe(NORMAL, false, false);
	check_probe(NORMAL, true, true);
	check_probe(WAKE_IRQ, true, true);
	puts("FPC devres rollback checks passed");
}
