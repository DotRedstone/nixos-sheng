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
                out_event->type = SHENG_INPUT_TOUCH_DOWN;
                return TRUE;
            }
            if (!touch_active && ctx->prev_touch_active) {
                ctx->prev_touch_active = FALSE;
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
                out_event->type = SHENG_INPUT_TOUCH_MOVE;
                return TRUE;
            }
        }
    }

    return FALSE;
}

/* [Timed Wait Across Key + Touch Events] */
BOOLEAN sheng_input_wait(SHENG_INPUT_CONTEXT *ctx, UINT64 timeout_ms, SHENG_INPUT_EVENT *out_event)
{
    EFI_EVENT timer = NULL;
    EFI_EVENT events[3];
    UINTN event_count = 0;
    UINTN triggered_idx = 0;
    EFI_STATUS status;

    if (!ctx || !out_event) {
        return FALSE;
    }

    /* Return immediately if an event is already queued. */
    if (sheng_input_poll(ctx, out_event)) {
        return TRUE;
    }

    if (!ctx->bs) {
        return FALSE;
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

                status = ctx->bs->WaitForEvent(event_count, events, &triggered_idx);
                ctx->bs->SetTimer(timer, TimerCancel, 0);
                ctx->bs->CloseEvent(timer);

                if (!EFI_ERROR(status)) {
                    return sheng_input_poll(ctx, out_event);
                }
                return FALSE;
            }
            ctx->bs->CloseEvent(timer);
        }
    }

    /* Fallback: 10 ms Stall polling if timer/event services are unavailable. */
    if (ctx->bs->Stall) {
        UINT64 elapsed = 0;
        while (elapsed < timeout_ms) {
            ctx->bs->Stall(10000);
            elapsed += 10;
            if (sheng_input_poll(ctx, out_event)) {
                return TRUE;
            }
        }
    }

    return FALSE;
}
