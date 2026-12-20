// 与驱动桩共享 GPIO、pending 和 PM 状态。使用虚拟单调时钟，不打开设备。
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdint.h>
#include <time.h>
#include "fpc_protocol.h"

struct fpc_qtee_client {
	bool prepared;
	char prepared_node[PATH_MAX];
	atomic_bool cancelled;
};
static struct fpc1552_data sensor;
static struct device platform;
static struct {
	int commands, sleeps, captures, asks, backs, polls, acks, fds;
	int cancel_at, cleanup, zones, change_wake;
	int64_t now;
	bool zero, no_irq, interrupted;
} client_mock;

static int sysfs_write(const char *node, const char *attr, const char *value)
{
	int ret;

	if (!strcmp(attr, "device_prepare")) {
		ret = device_prepare_store(&platform, NULL, value, strlen(value));
	} else {
		assert(!strcmp(attr, "irq") && !strcmp(value, "ack"));
		ret = irq_store(&platform, NULL, value, strlen(value));
		assert(sensor.irq_pending);
		client_mock.acks++;
	}
	return ret < 0 ? ret : 0;
}

static int mock_open(const char *path, int flags)
{
	assert(++client_mock.fds == 1);
	if (!strcmp(path, "mock/irq"))
		return 11;
	assert(!strcmp(path, "mock/device_prepare"));
	return 12;
}

static int mock_read(int fd, char *value, size_t size)
{
	char buf[8];
	int ret = fd == 11 ? irq_show(&platform, NULL, buf) :
		  device_prepare_show(&platform, NULL, buf);

	assert(size == 1 && client_mock.fds == 1);
	if (ret < 0) {
		errno = -ret;
		return -1;
	}
	*value = buf[0];
	return 1;
}

static int mock_poll(struct pollfd *pfd, int n, int ms)
{
	assert(ms > 0 && ms <= 100);
	if (!pfd) {
		assert(n == 0 && ms <= 20);
		client_mock.backs++;
		client_mock.now += ms;
		return 0;
	}
	assert(n == 1 && pfd->fd == 11 && client_mock.fds == 1);
	client_mock.polls++;
	if (client_mock.interrupted) {
		client_mock.now++;
		errno = EINTR;
		return -1;
	}
	if (client_mock.no_irq) {
		client_mock.now += ms;
		return 0;
	}
	client_mock.now++;
	fpc1552_irq_thread(40, &sensor);
	return 1;
}

static int mock_clock(clockid_t clock, struct timespec *ts)
{
	assert(clock == CLOCK_MONOTONIC);
	ts->tv_sec = client_mock.now / 1000;
	ts->tv_nsec = client_mock.now % 1000 * 1000000;
	return 0;
}

static int fpc_qtee_sensor_command(struct fpc_qtee_client *client, uint32_t op, uint32_t *detail)
{
	assert(sensor.prepared && client->prepared && !atomic_load(&client->cancelled));
	assert(++client_mock.commands < 50);
	if (op == FPC_SENSOR_IRQ_QUALIFICATION) {
		if (++client_mock.asks == client_mock.cancel_at)
			atomic_store(&client->cancelled, true);
		if (client_mock.change_wake)
			assert(wakeup_store(&platform, NULL, _disabled, 8) == 8);
		return !client_mock.zero;
	}
	if (op == FPC_SENSOR_ZONE_COUNT)
		*detail = client_mock.zones;
	if (op == FPC_SENSOR_CHECK_FINGER_LOST)
		return 1;
	return 0;
}

static int fpc_qtee_sensor_capture(struct fpc_qtee_client *client, int wait, uint32_t *result)
{
	assert(sensor.prepared && !atomic_load(&client->cancelled));
	client_mock.captures++;
	return 0;
}

static int fpc_qtee_sensor_deep_sleep(struct fpc_qtee_client *client)
{
	assert(sensor.prepared);
	client_mock.sleeps++;
	return client_mock.cleanup;
}

#define debug_log(...) ((void)0)
#define clock_gettime mock_clock
#define open mock_open
#define read mock_read
#define lseek(fd, offset, mode) 0
#define close(fd) assert(--client_mock.fds == 0)
#define poll mock_poll
#include "fpc-client.h"
#undef poll
#undef close
#undef lseek
#undef read
#undef open
#undef clock_gettime

static void check_unready(struct fpc_qtee_client *c)
{
	int before = client_mock.commands;
	uint32_t result;

	assert(fpc_qtee_sensor_wait_finger_down(c, "mock", 1, -1) == -EHOSTDOWN);
	assert(fpc_qtee_sensor_wait_finger_lost(c, "mock", -1) == -EHOSTDOWN);
	assert(fpc_qtee_sensor_wait_finger_lost_wet(c, "mock", -1) == -EHOSTDOWN);
	assert(fpc_qtee_sensor_capture_sequence(c, "mock", 1, -1, &result) == -EHOSTDOWN);
	assert(fpc_qtee_sensor_capture_sequence(c, NULL, 0, -1, &result) == -EHOSTDOWN);
	assert(client_mock.commands == before && !client_mock.fds);
}

static void check_client(void)
{
	struct fpc_qtee_client c = {};
	uint32_t result;

	sensor.dev = &platform;
	platform.data = &sensor;
	device_set_wakeup_capable(&platform, true);
	check_unready(&c);
	assert(!fpc_qtee_client_prepare(&c, "mock"));
	gpio = -EIO;
	assert(hw_reset_store(&platform, NULL, "reset", 5) == -EIO);
	check_unready(&c); /* 本地仍是 prepared，驱动已经回滚。 */
	assert(fpc_qtee_client_prepare(&c, "mock") == -EIO && !c.prepared);
	gpio = 0;
	assert(!fpc_qtee_client_prepare(&c, "mock"));
	assert(!device_wakeup_enable(&platform));
	assert(fpc_qtee_sensor_wait_finger_down(&c, "wrong", 1, -1) == -EINVAL);
	fpc_qtee_sensor_cancel(&c);
	assert(fpc_qtee_sensor_wait_finger_lost(&c, "mock", -1) == -ECANCELED);
	assert(!client_mock.commands);
	fpc_qtee_sensor_clear_cancel(&c);
	client_mock.zero = true;
	client_mock.cancel_at = 1;
	assert(fpc_qtee_sensor_capture_sequence(&c, "mock", 1, -1, &result) == -ECANCELED);
	assert(client_mock.asks == 1 && !client_mock.backs && client_mock.sleeps == 1);
	assert(!client_mock.fds && device_may_wakeup(&platform));
	fpc_qtee_sensor_clear_cancel(&c);
	client_mock = (typeof(client_mock)){.zero = true, .cancel_at = 3};
	client_mock.cleanup = -EIO;
	assert(fpc_qtee_sensor_capture_sequence(&c, "mock", 1, -1, &result) == -ECANCELED);
	assert(client_mock.asks == 3 && client_mock.backs == 2 && client_mock.sleeps == 1);
	assert(client_mock.acks == 1 && !sensor.irq_pending && !client_mock.captures);
	assert(!client_mock.fds && device_may_wakeup(&platform));
	fpc_qtee_sensor_clear_cancel(&c);
	for (int mode = 0; mode < 6; mode++) {
		client_mock = (typeof(client_mock)){.zero = mode < 3, .no_irq = mode == 3,
			.interrupted = mode == 4, .zones = mode == 5 ? 6 : 0};
		int ret;
		if (mode == 1)
			ret = fpc_qtee_sensor_wait_finger_down(&c, "mock", 1, 47);
		else if (mode == 2)
			ret = fpc_qtee_sensor_wait_finger_lost(&c, "mock", 47);
		else
			ret = fpc_qtee_sensor_capture_sequence(&c, "mock", 1, 47, &result);
		assert(ret == -ETIMEDOUT && client_mock.now == 47 && !client_mock.fds);
		if (mode < 3 || mode == 5)
			assert(client_mock.backs == 3);
	}
	client_mock = (typeof(client_mock)){0};
	assert(!fpc_qtee_sensor_capture_sequence(&c, "mock", 1, 100, &result));
	assert(device_may_wakeup(&platform) && client_mock.captures == 1);
	client_mock.change_wake = 1;
	client_mock.cleanup = -EIO;
	assert(fpc_qtee_sensor_capture_sequence(&c, "mock", 1, 100, &result) == -EIO);
	assert(!device_may_wakeup(&platform) && !sources && client_mock.sleeps == 2);
	assert(!fpc_qtee_client_unprepare(&c, "mock"));
	check_unready(&c);
	assert(!power && !irq_on && !client_mock.fds);
	puts("FPC paired client, cancellation, policy and deadline checks passed");
}
