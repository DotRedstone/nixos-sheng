/*
 * Unified UEFI input abstraction implementation (buttons + absolute pointer touch).
 */
#include "sheng_input.h"

/* [Initialization] */
VOID sheng_input_init(SHENG_INPUT_CONTEXT *ctx, EFI_SYSTEM_TABLE *st)
{
    EFI_HANDLE *handles = NULL;
    UINTN count = 0;
    EFI_STATUS status;

    if (!ctx) {
        return;
    }

    ctx->bs = (st && st->BootServices) ? st->BootServices : NULL;
    ctx->con_in = st ? st->ConIn : NULL;
    ctx->touch = NULL;
    ctx->touch_probe_status = EFI_NOT_FOUND;
    ctx->touch_handle_count = 0;
    ctx->prev_touch_active = FALSE;
    ctx->last_touch_x = 0;
    ctx->last_touch_y = 0;
    ctx->last_touch_z = 0;
    ctx->screen_w = 0;
    ctx->screen_h = 0;
    ctx->accept_event = NULL;
    ctx->accept_context = NULL;

    if (!ctx->bs || !ctx->bs->LocateHandleBuffer || !ctx->bs->HandleProtocol) {
        ctx->touch_probe_status = EFI_UNSUPPORTED;
        return;
    }

    status = ctx->bs->LocateHandleBuffer(
        ByProtocol,
        &EFI_ABSOLUTE_POINTER_PROTOCOL_GUID,
        NULL,
        &count,
        &handles);
    ctx->touch_probe_status = status;

    if (!EFI_ERROR(status) && count > 0 && handles != NULL) {
        ctx->touch_handle_count = count;
        status = ctx->bs->HandleProtocol(
            handles[0],
            &EFI_ABSOLUTE_POINTER_PROTOCOL_GUID,
            (VOID **)&ctx->touch);
        if (EFI_ERROR(status)) {
            ctx->touch = NULL;
            ctx->touch_probe_status = status;
        }
        if (ctx->bs->FreePool) {
            ctx->bs->FreePool(handles);
        }
    }
}

/* [Screen Geometry & Touch Mapping] */
VOID sheng_input_set_screen(SHENG_INPUT_CONTEXT *ctx, UINT32 screen_w, UINT32 screen_h)
{
    if (!ctx) {
        return;
    }
    ctx->screen_w = screen_w;
    ctx->screen_h = screen_h;
}

static INT32 map_axis(UINT64 value, UINT64 min_val, UINT64 max_val, UINT32 screen_dim)
{
    UINT64 span;
    UINT64 clamped;

    if (screen_dim == 0 || max_val <= min_val) {
        return 0;
    }
    if (value <= min_val) {
        return 0;
    }
    if (value >= max_val) {
        return (INT32)(screen_dim - 1U);
    }
    span = max_val - min_val;
    clamped = value - min_val;
    return (INT32)((clamped * (UINT64)(screen_dim - 1U)) / span);
}

static VOID map_touch_coords(const SHENG_INPUT_CONTEXT *ctx,
                             const EFI_ABSOLUTE_POINTER_STATE *state,
                             SHENG_INPUT_EVENT *out_event)
{
    out_event->touch_x = 0;
    out_event->touch_y = 0;
    out_event->touch_mapped = FALSE;

    if (!ctx || !ctx->touch || !ctx->touch->Mode || !state) {
        return;
    }
    if (ctx->screen_w == 0 || ctx->screen_h == 0) {
        return;
    }
    if (ctx->touch->Mode->AbsoluteMaxX <= ctx->touch->Mode->AbsoluteMinX ||
        ctx->touch->Mode->AbsoluteMaxY <= ctx->touch->Mode->AbsoluteMinY) {
        return;
    }

    out_event->touch_x = map_axis(
        state->CurrentX,
        ctx->touch->Mode->AbsoluteMinX,
        ctx->touch->Mode->AbsoluteMaxX,
        ctx->screen_w);
    out_event->touch_y = map_axis(
        state->CurrentY,
        ctx->touch->Mode->AbsoluteMinY,
        ctx->touch->Mode->AbsoluteMaxY,
        ctx->screen_h);
    out_event->touch_mapped = TRUE;
}

BOOLEAN sheng_rect_contains(const SHENG_RECT *rect, INT32 px, INT32 py)
{
    if (!rect || rect->w <= 0 || rect->h <= 0) {
        return FALSE;
    }
    return (px >= rect->x && px < rect->x + rect->w &&
            py >= rect->y && py < rect->y + rect->h) ? TRUE : FALSE;
}

INTN sheng_input_hit_test(const SHENG_RECT *rects, UINTN count, INT32 px, INT32 py)
{
    UINTN i;
    if (!rects) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        if (sheng_rect_contains(&rects[i], px, py)) {
            return (INTN)i;
        }
    }
    return -1;
}

/* [Key Decoding] */
SHENG_KEY_ACTION sheng_input_decode_key(EFI_INPUT_KEY key)
{
    if (key.ScanCode == EFI_SCAN_UP) {
        return SHENG_ACTION_UP;
    }
    if (key.ScanCode == EFI_SCAN_DOWN) {
        return SHENG_ACTION_DOWN;
    }
    if (key.ScanCode == EFI_SCAN_ESC) {
        return SHENG_ACTION_BACK;
    }
    if (key.ScanCode == EFI_SCAN_NULL) {
        if (key.UnicodeChar == L'\r' || key.UnicodeChar == L'\n' || key.UnicodeChar == L' ') {
            return SHENG_ACTION_CONFIRM;
        }
    }
    return SHENG_ACTION_NONE;
}

const CHAR16 *sheng_input_action_name(SHENG_KEY_ACTION action)
{
    switch (action) {
    case SHENG_ACTION_UP:      return L"UP";
    case SHENG_ACTION_DOWN:    return L"DOWN";
    case SHENG_ACTION_CONFIRM: return L"CONFIRM";
    case SHENG_ACTION_BACK:    return L"BACK";
    default:                   return L"RAW";
    }
}

/* [Non-Blocking Poll] */
BOOLEAN sheng_input_poll(SHENG_INPUT_CONTEXT *ctx, SHENG_INPUT_EVENT *out_event)
{
    EFI_INPUT_KEY key;
    EFI_ABSOLUTE_POINTER_STATE state;
    EFI_STATUS status;
    BOOLEAN touch_active;

    if (!ctx || !out_event) {
        return FALSE;
    }

    out_event->type = SHENG_INPUT_NONE;
    out_event->key.ScanCode = 0;
    out_event->key.UnicodeChar = 0;
    out_event->action = SHENG_ACTION_NONE;
    out_event->touch_x = 0;
    out_event->touch_y = 0;
    out_event->touch_mapped = FALSE;

    if (ctx->con_in && ctx->con_in->ReadKeyStroke) {
        status = ctx->con_in->ReadKeyStroke(ctx->con_in, &key);
        if (status == EFI_SUCCESS) {
            out_event->type = SHENG_INPUT_KEY;
            out_event->key = key;
            out_event->action = sheng_input_decode_key(key);
            return TRUE;
        }
    }

    if (ctx->touch && ctx->touch->GetState) {
        status = ctx->touch->GetState(ctx->touch, &state);
        if (status == EFI_SUCCESS) {
            touch_active = (state.ActiveButtons & EFI_ABSP_TouchActive) != 0 ? TRUE : FALSE;
            out_event->touch = state;

            if (touch_active && !ctx->prev_touch_active) {
                ctx->prev_touch_active = TRUE;
                ctx->last_touch_x = state.CurrentX;
                ctx->last_touch_y = state.CurrentY;
                ctx->last_touch_z = state.CurrentZ;
                map_touch_coords(ctx, &state, out_event);
                out_event->type = SHENG_INPUT_TOUCH_DOWN;
                return TRUE;
            }
            if (!touch_active && ctx->prev_touch_active) {
                EFI_ABSOLUTE_POINTER_STATE release_state = state;
                /* Preserve last active coordinates when firmware zeros X/Y on lift. */
                if (release_state.CurrentX == 0 && release_state.CurrentY == 0 &&
                    (ctx->last_touch_x != 0 || ctx->last_touch_y != 0)) {
                    release_state.CurrentX = ctx->last_touch_x;
                    release_state.CurrentY = ctx->last_touch_y;
                }
                ctx->prev_touch_active = FALSE;
                out_event->touch = release_state;
                map_touch_coords(ctx, &release_state, out_event);
                out_event->type = SHENG_INPUT_TOUCH_UP;
                return TRUE;
            }
            if (touch_active &&
                (state.CurrentX != ctx->last_touch_x ||
                 state.CurrentY != ctx->last_touch_y ||
                 state.CurrentZ != ctx->last_touch_z)) {
                ctx->last_touch_x = state.CurrentX;
                ctx->last_touch_y = state.CurrentY;
                ctx->last_touch_z = state.CurrentZ;
                map_touch_coords(ctx, &state, out_event);
                out_event->type = SHENG_INPUT_TOUCH_MOVE;
                return TRUE;
            }
        }
    }

    return FALSE;
}

static BOOLEAN poll_accepted(SHENG_INPUT_CONTEXT *ctx, SHENG_INPUT_EVENT *ev)
{
    return sheng_input_poll(ctx, ev) && (!ctx->accept_event || ctx->accept_event(ctx->accept_context, ev));
}

/* [Timed Wait Across Key + Touch Events] */
SHENG_WAIT_RESULT sheng_input_wait_ex(SHENG_INPUT_CONTEXT *ctx, UINT64 timeout_ms, SHENG_INPUT_EVENT *out_event)
{
    EFI_EVENT timer = NULL;
    EFI_EVENT events[3];
    UINTN event_count = 0;
    UINTN triggered_idx = 0;
    EFI_STATUS status;

    if (!ctx || !out_event) {
        return SHENG_WAIT_SPURIOUS;
    }

    /* Return immediately if an event is already queued. */
    if (poll_accepted(ctx, out_event)) {
        return SHENG_WAIT_EVENT;
    }

    if (!ctx->bs) {
        return SHENG_WAIT_SPURIOUS;
    }

    if (ctx->bs->CreateEvent && ctx->bs->SetTimer && ctx->bs->WaitForEvent && ctx->bs->CloseEvent) {
        status = ctx->bs->CreateEvent(EVT_TIMER, TPL_CALLBACK, NULL, NULL, &timer);
        if (!EFI_ERROR(status) && timer != NULL) {
            /* UEFI timer units are 100 nanoseconds (1 ms = 10,000 units). */
            status = ctx->bs->SetTimer(timer, TimerRelative, timeout_ms * 10000ULL);
            if (!EFI_ERROR(status)) {
                events[event_count++] = timer;
                if (ctx->con_in && ctx->con_in->WaitForKey) {
                    events[event_count++] = ctx->con_in->WaitForKey;
                }
                if (ctx->touch && ctx->touch->WaitForInput) {
                    events[event_count++] = ctx->touch->WaitForInput;
                }

                SHENG_WAIT_RESULT result = SHENG_WAIT_SPURIOUS;
                for (;;) {
                    status = ctx->bs->WaitForEvent(event_count, events, &triggered_idx);
                    if (EFI_ERROR(status)) break;
                    if (poll_accepted(ctx, out_event)) {
                        result = SHENG_WAIT_EVENT;
                        break;
                    }
                    if (triggered_idx == 0) {
                        result = SHENG_WAIT_TIMEOUT;
                        break;
                    }
                    /* 未映射触点和空白拖动共用原 timer，不推迟自动启动。 */
                    if (!ctx->accept_event) break;
                }
                ctx->bs->SetTimer(timer, TimerCancel, 0);
                ctx->bs->CloseEvent(timer);
                /* 失效的等待句柄不能让主循环空转，改走下方的定时轮询。 */
                if (!EFI_ERROR(status)) return result;
            } else {
                ctx->bs->CloseEvent(timer);
            }
        }
    }

    /* Fallback: 10 ms Stall polling if timer/event services are unavailable. */
    if (ctx->bs->Stall) {
        UINT64 elapsed = 0;
        while (elapsed < timeout_ms) {
            ctx->bs->Stall(10000);
            elapsed += 10;
            if (poll_accepted(ctx, out_event)) {
                return SHENG_WAIT_EVENT;
            }
        }
        return SHENG_WAIT_TIMEOUT;
    }

    return SHENG_WAIT_SPURIOUS;
}

BOOLEAN sheng_input_wait(SHENG_INPUT_CONTEXT *ctx, UINT64 timeout_ms, SHENG_INPUT_EVENT *out_event)
{
    return (sheng_input_wait_ex(ctx, timeout_ms, out_event) == SHENG_WAIT_EVENT) ? TRUE : FALSE;
}
