// G2 的宿主机并发替身。TX、建链、intent 和 remove 均由候选原函数执行。
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef uint16_t u16;
typedef uint32_t u32;
struct glink_msg { u16 cmd, param1; u32 param2; char data[]; };
struct fifo {
	size_t (*avail)(struct fifo *);
	void (*write)(struct fifo *, const void *, size_t, const void *, size_t);
	void (*kick)(struct fifo *);
	size_t length, used;
	unsigned char bytes[128];
	int writes;
};
struct glink_channel {
	const char *name;
	int refcount, lcid, rcid, intent_req_result;
	bool intent_received;
	pthread_mutex_t intent_req_lock;
	sem_t intent_req_wq;
};
struct idr { struct glink_channel *entry; int fail; };
struct qcom_glink {
	struct fifo *tx_pipe;
	pthread_mutex_t tx_lock, idr_lock;
	struct idr lcids, rcids;
	bool abort_tx, sent_read_notify, running;
	pthread_t worker;
	sem_t tx_avail_notify;
};
static sem_t waiting;
static struct glink_channel channel;
static int releases, result;
static size_t available(struct fifo *f)
{
	/* 为 READ_NOTIF 保留一个头。 */
	size_t left = f->length - f->used;
	return left > sizeof(struct glink_msg) ? left - sizeof(struct glink_msg) : 0;
}
static void append(struct fifo *f, const void *p, size_t n, const void *data, size_t len)
{
	assert(!len && f->used + n <= f->length);
	memcpy(f->bytes + f->used, p, n);
	f->used += n;
	f->writes++;
}
static void kick(struct fifo *f) { assert(f->writes > 0); }
static u16 command(struct fifo *f, size_t offset)
{
	u16 value;
	assert(offset + sizeof(value) <= f->used);
	memcpy(&value, f->bytes + offset, sizeof(value));
	return value;
}
static int insert(struct idr *map, struct glink_channel *c)
{
	assert(!map->entry);
	if (map->fail)
		return map->fail;
	map->entry = c;
	return 1;
}
static void idr_remove(struct idr *map, int index)
{
	assert(map->entry && index == 1);
	map->entry = NULL;
}
static void drop(int *count)
{
	assert(*count > 0);
	if (!--*count)
		releases++;
}
static void qcom_glink_cancel_rx_work(struct qcom_glink *g)
{
	assert(g->abort_tx);
	if (g->running) {
		assert(!pthread_join(g->worker, NULL));
		g->running = false;
	}
}

#define GLINK_NAME_SIZE 32
#define __packed __attribute__((packed))
#define DEFINE_RAW_FLEX(type, var, field, n) \
	_Alignas(type) unsigned char storage[sizeof(type)+(n)] = {0}; \
	type *var = (type *)storage
#define ALIGN(n, a) (((n)+(a)-1) & ~((a)-1))
#define strscpy(d,s,n) strcpy(d,s)
#define cpu_to_le16(x) (x)
#define cpu_to_le32(x) (x)
#define READ_ONCE(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define WRITE_ONCE(x,v) __atomic_store_n(&(x),(v),__ATOMIC_RELEASE)
#define mutex_lock(l) assert(!pthread_mutex_lock(l))
#define mutex_unlock(l) assert(!pthread_mutex_unlock(l))
#define spin_lock_irqsave(l,f) do { (f) = 0; mutex_lock(l); } while (0)
#define spin_unlock_irqrestore(l,f) do { (void)(f); mutex_unlock(l); } while (0)
#define kref_get(p) (++*(p))
#define kref_put(p,release) drop(p)
#define idr_alloc_cyclic(m,c,...) insert(m,c)
#define idr_find(m,id) ((id) == 1 ? (m)->entry : NULL)
#define WARN(condition,...) (condition)
#define qcom_glink_remove_rpmsg_device(...) ((void)0)
#define idr_for_each_entry(m,c,i) for ((i)=0; (i)==0 && ((c)=(m)->entry); ++(i))
#define idr_destroy(m) ((m)->entry = NULL)
#define wake_up_all(q) assert(!sem_post(q))
#define wait_event_timeout(q,condition,timeout) ({ \
	assert(!(condition)); \
	assert(!sem_post(&waiting)); \
	assert(!sem_wait(&(q))); \
	assert(condition); 1; })
#define wait_for_completion_timeout(...) 0
#define device_for_each_child(...) 0
static struct glink_channel *qcom_glink_alloc_channel(struct qcom_glink *g, const char *name)
{
	return &channel;
}
#define IS_ERR(p) false
#define ERR_CAST(p) (p)
#define ERR_PTR(n) ((void *)(intptr_t)(n))
#define dev_err(...) ((void)0)
#define dev_warn(...) ((void)0)
#define trace_qcom_glink_cmd_open_tx(...) ((void)0)
#define trace_qcom_glink_cmd_open_ack_tx(...) ((void)0)
#define trace_qcom_glink_cmd_close_tx(...) ((void)0)
#define trace_qcom_glink_cmd_close_ack_tx(...) ((void)0)
#define trace_qcom_glink_cmd_close_ack_rx(...) ((void)0)
#define trace_qcom_glink_cmd_rx_intent_req_tx(...) ((void)0)
#include "g2.h"

static void *remote_open(void *data)
{
	result = qcom_glink_create_remote(data, &channel);
	return NULL;
}
static void *close_ack(void *data)
{
	qcom_glink_send_close_ack(data, &channel);
	return NULL;
}
static void *intent(void *data)
{
	result = qcom_glink_request_intent(data, &channel, 16);
	return NULL;
}

enum test_case { CLOSE_ACK, ACK_ABORT, OPEN_ABORT, OPEN_TIMEOUT, LATE_ACK, OPEN_ENOSPC, LOCAL_ABORT, INTENT };
static void one_ssr(enum test_case test)
{
	struct fifo f = { available, append, kick, .length = sizeof(f.bytes) };
	struct qcom_glink g = { .tx_pipe = &f };
	void *(*work)(void *) = NULL;

	channel = (struct glink_channel){ .name = "pmic", .refcount = 1, .rcid = 7 };
	g.rcids.entry = &channel;
	releases = result = 0;
	assert(!sem_init(&waiting, 0, 0));
	assert(!sem_init(&g.tx_avail_notify, 0, 0));
	assert(!sem_init(&channel.intent_req_wq, 0, 0));
	assert(!pthread_mutex_init(&g.tx_lock, NULL));
	assert(!pthread_mutex_init(&g.idr_lock, NULL));
	assert(!pthread_mutex_init(&channel.intent_req_lock, NULL));

	switch (test) {
	case CLOSE_ACK:
		f.used = f.length - 8;
		work = close_ack;
		break;
	case ACK_ABORT:
		f.used = f.length - 8;
		work = remote_open;
		break;
	case OPEN_ABORT:
		f.used = f.length - 16;
		work = remote_open;
		break;
	case OPEN_TIMEOUT:
	case LATE_ACK:
		assert(qcom_glink_create_remote(&g, &channel) == -ETIMEDOUT);
		assert(channel.refcount == 2 && g.lcids.entry == &channel);
		assert(f.writes == 3 && command(&f, 0) == GLINK_CMD_OPEN_ACK);
		assert(command(&f, 8) == GLINK_CMD_OPEN && command(&f, 24) == GLINK_CMD_CLOSE);
		if (test == LATE_ACK) {
			qcom_glink_rx_close_ack(&g, channel.lcid);
			assert(!g.lcids.entry && !channel.lcid && channel.refcount == 1);
		}
		break;
	case OPEN_ENOSPC:
		g.lcids.fail = -ENOSPC;
		assert(qcom_glink_create_remote(&g, &channel) == -ENOSPC);
		assert(channel.refcount == 1 && !g.lcids.entry && f.writes == 1);
		break;
	case LOCAL_ABORT:
		g.rcids.entry = NULL;
		g.abort_tx = true;
		assert(qcom_glink_create_local(&g, "pmic") == ERR_PTR(-EIO));
		assert(!g.lcids.entry && !channel.refcount && !f.writes);
		break;
	case INTENT:
		channel.lcid = insert(&g.lcids, &channel);
		kref_get(&channel.refcount);
		work = intent;
		break;
	}
	if (work) {
		g.running = true;
		assert(!pthread_create(&g.worker, NULL, work, &g));
		assert(!sem_wait(&waiting));
		if (test == OPEN_ABORT) {
			assert(channel.refcount == 2 && g.lcids.entry == &channel);
			assert(command(&f, f.length - 16) == GLINK_CMD_OPEN_ACK);
		}
		if (test != INTENT)
			assert(command(&f, f.length - 8) == GLINK_CMD_READ_NOTIF);
		/* 中止与 TX 空间同时到达，重新持锁后不得再写。 */
		if (test == CLOSE_ACK)
			f.used = 0;
	}
	qcom_glink_native_remove(&g);
	assert(!g.lcids.entry && !g.rcids.entry && !channel.refcount && releases == 1);
	if (test == OPEN_ABORT)
		assert(result == -EIO && !channel.lcid && f.writes == 2);
	if (test == CLOSE_ACK)
		assert(f.writes == 1);
	if (test == ACK_ABORT)
		assert(result == -EIO && f.writes == 1);
	if (test == INTENT)
		assert(result == -ECANCELED && f.writes == 1);
	assert(!sem_destroy(&waiting));
	assert(!sem_destroy(&g.tx_avail_notify));
	assert(!sem_destroy(&channel.intent_req_wq));
	assert(!pthread_mutex_destroy(&g.tx_lock));
	assert(!pthread_mutex_destroy(&g.idr_lock));
	assert(!pthread_mutex_destroy(&channel.intent_req_lock));
}

void check_glink(void)
{
	for (int round = 0; round < 2; round++)
		for (int test = CLOSE_ACK; test <= INTENT; test++)
			one_ssr(test);
}
