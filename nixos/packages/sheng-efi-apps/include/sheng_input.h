/*
 * Unified UEFI input abstraction layer for Sheng Boot UI.
 * Covers both 3-button SimpleTextIn (Vol+/Vol-/Power) and EFI_ABSOLUTE_POINTER_PROTOCOL (touch).
 */
#ifndef SHENG_INPUT_H
#define SHENG_INPUT_H

#include "efi_min.h"

/* [Semantic Key Actions] */
typedef enum {
    SHENG_ACTION_NONE    = 0,
    SHENG_ACTION_UP      = 1,
    SHENG_ACTION_DOWN    = 2,
    SHENG_ACTION_CONFIRM = 3,
    SHENG_ACTION_BACK    = 4
} SHENG_KEY_ACTION;

/* [Unified Input Events] */
typedef enum {
    SHENG_INPUT_NONE       = 0,
    SHENG_INPUT_KEY        = 1,
    SHENG_INPUT_TOUCH_DOWN = 2,
    SHENG_INPUT_TOUCH_MOVE = 3,
    SHENG_INPUT_TOUCH_UP   = 4
} SHENG_INPUT_EVENT_TYPE;

/* [Hit-Test Rectangle] */
typedef struct {
    INT32 x;
    INT32 y;
    INT32 w;
    INT32 h;
} SHENG_RECT;

typedef struct {
    SHENG_INPUT_EVENT_TYPE     type;
    EFI_INPUT_KEY              key;
    SHENG_KEY_ACTION           action;
    EFI_ABSOLUTE_POINTER_STATE touch;
    INT32                      touch_x;
    INT32                      touch_y;
    BOOLEAN                    touch_mapped;
} SHENG_INPUT_EVENT;

/* [Input Context] */
typedef struct {
    EFI_BOOT_SERVICES               *bs;
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL  *con_in;
    EFI_ABSOLUTE_POINTER_PROTOCOL   *touch;
    EFI_STATUS                       touch_probe_status;
    UINTN                            touch_handle_count;
    BOOLEAN                          prev_touch_active;
    UINT64                           last_touch_x;
    UINT64                           last_touch_y;
    UINT64                           last_touch_z;
    UINT32                           screen_w;
    UINT32                           screen_h;
    /* 同一等待期限内跳过未命中的触点。 */
    BOOLEAN (*accept_event)(VOID *context, const SHENG_INPUT_EVENT *event);
    VOID *accept_context;
} SHENG_INPUT_CONTEXT;

/* [Timed Wait Outcome] */
typedef enum {
    SHENG_WAIT_TIMEOUT  = 0,
    SHENG_WAIT_EVENT    = 1,
    SHENG_WAIT_SPURIOUS = 2
} SHENG_WAIT_RESULT;

/* [API] */
VOID sheng_input_init(SHENG_INPUT_CONTEXT *ctx, EFI_SYSTEM_TABLE *st);
VOID sheng_input_set_screen(SHENG_INPUT_CONTEXT *ctx, UINT32 screen_w, UINT32 screen_h);
BOOLEAN sheng_rect_contains(const SHENG_RECT *rect, INT32 px, INT32 py);
INTN sheng_input_hit_test(const SHENG_RECT *rects, UINTN count, INT32 px, INT32 py);
SHENG_KEY_ACTION sheng_input_decode_key(EFI_INPUT_KEY key);
const CHAR16 *sheng_input_action_name(SHENG_KEY_ACTION action);
BOOLEAN sheng_input_poll(SHENG_INPUT_CONTEXT *ctx, SHENG_INPUT_EVENT *out_event);
SHENG_WAIT_RESULT sheng_input_wait_ex(SHENG_INPUT_CONTEXT *ctx, UINT64 timeout_ms, SHENG_INPUT_EVENT *out_event);
BOOLEAN sheng_input_wait(SHENG_INPUT_CONTEXT *ctx, UINT64 timeout_ms, SHENG_INPUT_EVENT *out_event);

#endif /* SHENG_INPUT_H */
