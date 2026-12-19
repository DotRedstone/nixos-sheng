// 只验证回调的状态与返回值。背光、共享复位、实际 SPI 和 IRQ 需在板上单测。
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>

struct drm_panel { bool prepared; };
struct panel_info { struct drm_panel panel; int dsi[2], shutdown_error; };
struct mipi_dsi_multi_context { int dsi, accum_err; };
static int dcs_error, reset_error, rail_error, elapsed, rail_calls;
#define to_panel_info(panel) ((struct panel_info *)(panel))
#define mipi_dsi_dcs_set_display_off_multi(ctx) ((ctx)->accum_err = dcs_error)
#define mipi_dsi_dcs_enter_sleep_mode_multi(ctx) assert(elapsed == 50)
#define msleep(ms) (elapsed += (ms))
#define dev_warn(...) ((void)0)
#define dev_err(...) ((void)0)
#define gpiod_set_value_cansleep(...) reset_error
#define regulator_bulk_disable(...) (++rail_calls, rail_error)
#include "d1.h"

struct device { int unused; };
static struct touch {
	int dev_pm_suspend_completion, lock, ic_state, fw_ver, x_num, y_num;
	int abs_x_max, abs_y_max, nvt_pid, x_gang_num, y_gang_num;
	bool pen_support, dev_pm_suspend;
	const char *fw_name;
} touch, *ts = &touch;
static int page_error, spi_error, download_error, wake, irq, doze, rek_reads;
static bool bTouchIsAwake, bad_info, late;
typedef int RST_COMPLETE_STATE;
enum { RESET_STATE_INIT, RESET_STATE_REK, RESET_STATE_MAX, EVENT_MAP_RESET_COMPLETE,
       EVENT_MAP_FWINFO, TOUCH_DEFAULT_NUM_X, TOUCH_DEFAULT_NUM_Y, TOUCH_DEFAULT_MAX_WIDTH,
       TOUCH_DEFAULT_MAX_HEIGHT, NVT_IC_RESUME_IN, NVT_IC_RESUME_OUT, NVT_IC_SUSPEND_OUT };
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x) = (v))
#define likely(x) (x)
#define unlikely(x) (x)
#define NVT_LOG(...) ((void)0)
#define NVT_ERR(...) ((void)0)
#define complete(p) (*(p) = 1)
#define reinit_completion(p) do { assert(ts->lock && !ts->dev_pm_suspend); *(p) = 0; } while (0)
#define mutex_lock(p) assert(++*(p) == 1)
#define mutex_unlock(p) assert(--*(p) == 0)
#define pm_stay_awake(dev) (++wake)
#define pm_relax(dev) (--wake)
#define nvt_irq_enable(v) (irq = (v))
#define nvt_set_custom_cmd(...) (++doze)
#define nvt_set_doze_delay(...) ((void)0)
#define nvt_set_page(addr) page_error
#define usleep_range(...) ((void)0)
#define CTP_SPI_READ(client,buf,len) spi_read(buf)
static int spi_read(uint8_t *buf)
{
	if (*buf == EVENT_MAP_FWINFO) {
		buf[1] = bad_info ? 0 : 255;
	} else {
		assert(*buf == EVENT_MAP_RESET_COMPLETE);
		rek_reads++;
		buf[1] = late ? 0 : RESET_STATE_REK;
	}
	return spi_error;
}

int32_t nvt_get_fw_info(void);
static int nvt_update_firmware(const char *name)
{
	assert(ts->lock);
	return download_error ?: nvt_get_fw_info();
}
#include "d2.h"

void check_panel(void)
{
	struct panel_info p = {0};
	struct device dev = {0};

	assert(nt36532e_enable(&p.panel) == -EIO);
	p.panel.prepared = true;
	dcs_error = -ETIMEDOUT;
	assert(!nt36532e_disable(&p.panel) && elapsed == 170);
	assert(nt36532e_enable(&p.panel) == -EIO);
	reset_error = -EBUSY;
	assert(nt36532e_unprepare(&p.panel) == dcs_error && !rail_calls);
	reset_error = 0;
	rail_error = -EIO;
	assert(nt36532e_unprepare(&p.panel) == dcs_error && rail_calls == 1);
	assert(nt36532e_enable(&p.panel) == -EIO);
	rail_error = 0;
	assert(!nt36532e_unprepare(&p.panel) && rail_calls == 2);
	p.panel.prepared = false;
	assert(nt36532e_enable(&p.panel) == -EIO);
	p.panel.prepared = true;
	assert(!nt36532e_enable(&p.panel));

	ts->fw_name = "mock";
	for (int round = 0; round < 2; round++) {
		assert(!nvt_pm_suspend(&dev) && ts->dev_pm_suspend && !ts->dev_pm_suspend_completion);
		download_error = -ENOENT;
		assert(nvt_ts_resume(&dev) == -ENOENT);
		download_error = 0;
		page_error = -ENXIO;
		assert(nvt_ts_resume(&dev) == -ENXIO);
		assert(nvt_check_fw_reset_state(RESET_STATE_REK) == -ENXIO);
		page_error = 0;
		spi_error = -EREMOTEIO;
		assert(nvt_ts_resume(&dev) == -EREMOTEIO);
		assert(nvt_check_fw_reset_state(RESET_STATE_REK) == -EREMOTEIO);
		spi_error = 0;
		rek_reads = 0;
		bad_info = true;
		assert(nvt_ts_resume(&dev) == -EBADMSG && !rek_reads);
		bad_info = false;
		late = true;
		assert(nvt_ts_resume(&dev) == -ETIMEDOUT && rek_reads > 0);
		assert(!wake && !irq && !doze && !ts->lock && !bTouchIsAwake);
		assert(!nvt_pm_resume(&dev) && !ts->dev_pm_suspend && ts->dev_pm_suspend_completion);
		late = false;
		/* 模拟另一次完整准备事件，然后由测试夹具复位输入状态。 */
		assert(!nvt_ts_resume(&dev) && irq && bTouchIsAwake && doze == 2);
		assert(!wake && !ts->lock);
		bTouchIsAwake = false;
		irq = doze = 0;
	}
}
