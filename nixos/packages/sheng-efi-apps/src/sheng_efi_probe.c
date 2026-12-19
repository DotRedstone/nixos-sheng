/*
 * M0 read-only UEFI probe for Xiaomi Pad 6S Pro (sheng).
 *
 * Guarantees:
 * - Disables the 5-minute UEFI watchdog timer.
 * - Strictly read-only: never modifies storage, variables, or boot order.
 * - Never calls SetMode() or ClearScreen() on GOP or ConOut.
 * - Reports GOP QueryMode geometry/pixel format/framebuffer, AbsolutePointer
 *   touch availability/range, ResetSystem capability, and interactive
 *   ReadKeyStroke / touch input events.
 */
#include "efi_min.h"
#include "efi_util.h"
#include "sheng_input.h"

#define PROBE_MAX_GOP_MODES     32U
#define PROBE_IDLE_TIMEOUT_SECS 30U
#define PROBE_POLL_SLICE_MS     1000ULL

/* [GOP Pixel Format Formatter] */
static const CHAR16 *gop_pixel_format_name(UINT32 fmt)
{
    switch (fmt) {
    case PixelRedGreenBlueReserved8BitPerColor:
        return L"PixelRedGreenBlueReserved8BitPerColor (RGBX8888)";
    case PixelBlueGreenRedReserved8BitPerColor:
        return L"PixelBlueGreenRedReserved8BitPerColor (BGRX8888)";
    case PixelBitMask:
        return L"PixelBitMask";
    case PixelBltOnly:
        return L"PixelBltOnly";
    default:
        return L"Unknown";
    }
}

/* [Section 1: Firmware Summary] */
static VOID probe_firmware_info(EFI_SYSTEM_TABLE *st)
{
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *out = st->ConOut;
    UINT32 rev = st->Hdr.Revision;

    efi_println(out, L"=== Sheng UEFI Probe (M0, read-only) ===");
    efi_print(out, L"UEFI Revision : ");
    efi_print_u64(out, (UINT64)(rev >> 16));
    efi_print(out, L".");
    efi_print_u64(out, (UINT64)(rev & 0xFFFFU));
    efi_print(out, L" (");
    efi_print_hex(out, (UINT64)rev, 8);
    efi_println(out, L")");

    efi_print(out, L"Firmware      : ");
    if (st->FirmwareVendor) {
        efi_print(out, st->FirmwareVendor);
    } else {
        efi_print(out, L"<null>");
    }
    efi_print(out, L" rev=");
    efi_print_hex(out, (UINT64)st->FirmwareRevision, 8);
    efi_println(out, L"");
}

/* [Section 2: GOP QueryMode & Framebuffer Inspection] */
static VOID probe_gop(EFI_SYSTEM_TABLE *st)
{
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *out = st->ConOut;
    EFI_BOOT_SERVICES *bs = st->BootServices;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;
    EFI_STATUS status;
    UINT32 max_modes;
    UINT32 m;

    efi_println(out, L"--- [GOP] ---");
    if (!bs || !bs->LocateProtocol) {
        efi_println(out, L"GOP: BootServices->LocateProtocol unavailable");
        return;
    }

    status = bs->LocateProtocol(&EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID, NULL, (VOID **)&gop);
    if (EFI_ERROR(status) || !gop) {
        efi_print(out, L"GOP: LocateProtocol failed: ");
        efi_print_status(out, status);
        efi_println(out, L"");
        return;
    }

    if (!gop->Mode) {
        efi_println(out, L"GOP: Mode pointer is NULL");
        return;
    }

    efi_print(out, L"GOP CurrentMode=");
    efi_print_u64(out, (UINT64)gop->Mode->Mode);
    efi_print(out, L" MaxMode=");
    efi_print_u64(out, (UINT64)gop->Mode->MaxMode);
    efi_println(out, L"");

    efi_print(out, L"GOP FrameBufferBase=");
    efi_print_hex(out, (UINT64)gop->Mode->FrameBufferBase, 16);
    efi_print(out, L" FrameBufferSize=");
    efi_print_hex(out, (UINT64)gop->Mode->FrameBufferSize, 8);
    efi_print(out, L" (");
    efi_print_u64(out, (UINT64)gop->Mode->FrameBufferSize);
    efi_println(out, L" bytes)");

    if (!gop->QueryMode) {
        efi_println(out, L"GOP: QueryMode function pointer is NULL");
        return;
    }

    max_modes = gop->Mode->MaxMode;
    if (max_modes > PROBE_MAX_GOP_MODES) {
        max_modes = PROBE_MAX_GOP_MODES;
    }

    for (m = 0; m < max_modes; m++) {
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info = NULL;
        UINTN info_size = 0;

        status = gop->QueryMode(gop, m, &info_size, &info);
        efi_print(out, L"  QueryMode(");
        efi_print_u64(out, (UINT64)m);
        efi_print(out, L"): ");
        if (EFI_ERROR(status) || !info) {
            efi_print_status(out, status);
            efi_println(out, L"");
            continue;
        }

        efi_print_u64(out, (UINT64)info->HorizontalResolution);
        efi_print(out, L"x");
        efi_print_u64(out, (UINT64)info->VerticalResolution);
        efi_print(out, L" PixelsPerScanLine=");
        efi_print_u64(out, (UINT64)info->PixelsPerScanLine);
        efi_print(out, L" InfoSize=");
        efi_print_u64(out, (UINT64)info_size);
        efi_println(out, L"");

        efi_print(out, L"    PixelFormat=");
        efi_print(out, gop_pixel_format_name(info->PixelFormat));
        efi_print(out, L" [");
        efi_print_u64(out, (UINT64)info->PixelFormat);
        efi_println(out, L"]");

        if (info->PixelFormat == PixelBitMask ||
            info->PixelInformation.RedMask != 0 ||
            info->PixelInformation.GreenMask != 0 ||
            info->PixelInformation.BlueMask != 0 ||
            info->PixelInformation.ReservedMask != 0) {
            efi_print(out, L"    BitMask R=");
            efi_print_hex(out, (UINT64)info->PixelInformation.RedMask, 8);
            efi_print(out, L" G=");
            efi_print_hex(out, (UINT64)info->PixelInformation.GreenMask, 8);
            efi_print(out, L" B=");
            efi_print_hex(out, (UINT64)info->PixelInformation.BlueMask, 8);
            efi_print(out, L" Res=");
            efi_print_hex(out, (UINT64)info->PixelInformation.ReservedMask, 8);
            efi_println(out, L"");
        }

        if (bs->FreePool) {
            bs->FreePool(info);
        }
    }
}

/* [Section 3: Absolute Pointer (Touch) Protocol Probe] */
static VOID probe_absolute_pointer(EFI_SYSTEM_TABLE *st, const SHENG_INPUT_CONTEXT *input)
{
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *out = st->ConOut;
    EFI_BOOT_SERVICES *bs = st->BootServices;
    EFI_HANDLE *handles = NULL;
    UINTN count = 0;
    UINTN i;
    EFI_STATUS status;

    efi_println(out, L"--- [AbsolutePointer / Touch] ---");
    if (!bs || !bs->LocateHandleBuffer || !bs->HandleProtocol) {
        efi_println(out, L"AbsolutePointer: LocateHandleBuffer unavailable");
        return;
    }

    status = bs->LocateHandleBuffer(
        ByProtocol,
        &EFI_ABSOLUTE_POINTER_PROTOCOL_GUID,
        NULL,
        &count,
        &handles);
    if (EFI_ERROR(status) || count == 0 || !handles) {
        efi_print(out, L"AbsolutePointer: NOT FOUND (");
        efi_print_status(out, status);
        efi_println(out, L")");
        return;
    }

    efi_print(out, L"AbsolutePointer: FOUND handles=");
    efi_print_u64(out, (UINT64)count);
    efi_print(out, L" active_primary=");
    efi_println(out, input->touch ? L"yes" : L"no");

    for (i = 0; i < count; i++) {
        EFI_ABSOLUTE_POINTER_PROTOCOL *absp = NULL;
        status = bs->HandleProtocol(handles[i], &EFI_ABSOLUTE_POINTER_PROTOCOL_GUID, (VOID **)&absp);
        efi_print(out, L"  Handle[");
        efi_print_u64(out, (UINT64)i);
        efi_print(out, L"]: ");
        if (EFI_ERROR(status) || !absp || !absp->Mode) {
            efi_print(out, L"HandleProtocol/Mode error: ");
            efi_print_status(out, status);
            efi_println(out, L"");
            continue;
        }

        efi_print(out, L"X=[");
        efi_print_u64(out, absp->Mode->AbsoluteMinX);
        efi_print(out, L"..");
        efi_print_u64(out, absp->Mode->AbsoluteMaxX);
        efi_print(out, L"] Y=[");
        efi_print_u64(out, absp->Mode->AbsoluteMinY);
        efi_print(out, L"..");
        efi_print_u64(out, absp->Mode->AbsoluteMaxY);
        efi_print(out, L"] Z=[");
        efi_print_u64(out, absp->Mode->AbsoluteMinZ);
        efi_print(out, L"..");
        efi_print_u64(out, absp->Mode->AbsoluteMaxZ);
        efi_print(out, L"] Attr=");
        efi_print_hex(out, (UINT64)absp->Mode->Attributes, 8);
        if (absp->Mode->Attributes & EFI_ABSP_SupportsAltActive) {
            efi_print(out, L" AltActive");
        }
        if (absp->Mode->Attributes & EFI_ABSP_SupportsPressureAsZ) {
            efi_print(out, L" PressureAsZ");
        }
        efi_println(out, L"");
    }

    if (bs->FreePool) {
        bs->FreePool(handles);
    }
}

/* [Section 4: ResetSystem Capability Info] */
static VOID probe_reset_capability(EFI_SYSTEM_TABLE *st)
{
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *out = st->ConOut;
    EFI_RUNTIME_SERVICES *rt = st->RuntimeServices;
    EFI_RT_PROPERTIES_TABLE *rt_props = NULL;
    VOID *reset_notify = NULL;
    UINTN i;

    efi_println(out, L"--- [ResetSystem Capability] ---");
    if (!rt) {
        efi_println(out, L"RuntimeServices: NULL");
        return;
    }

    efi_print(out, L"RuntimeServices ptr=");
    efi_print_hex(out, (UINT64)(UINTN)rt, 16);
    efi_print(out, L" sig=");
    efi_print_hex(out, rt->Hdr.Signature, 16);
    efi_print(out, L" rev=");
    efi_print_hex(out, (UINT64)rt->Hdr.Revision, 8);
    efi_println(out, L"");

    efi_print(out, L"ResetSystem fn=");
    efi_print_hex(out, (UINT64)(UINTN)rt->ResetSystem, 16);
    efi_println(out, rt->ResetSystem ? L" (callable at boot time)" : L" (NULL)");

    if (st->ConfigurationTable && st->NumberOfTableEntries > 0) {
        for (i = 0; i < st->NumberOfTableEntries; i++) {
            if (efi_guid_eq(&st->ConfigurationTable[i].VendorGuid, &EFI_RT_PROPERTIES_TABLE_GUID)) {
                rt_props = (EFI_RT_PROPERTIES_TABLE *)st->ConfigurationTable[i].VendorTable;
                break;
            }
        }
    }

    if (rt_props) {
        BOOLEAN rt_reset = (rt_props->RuntimeServicesSupported & EFI_RT_SUPPORTED_RESET_SYSTEM) != 0;
        efi_print(out, L"RT_PROPERTIES_TABLE: ver=");
        efi_print_u64(out, (UINT64)rt_props->Version);
        efi_print(out, L" len=");
        efi_print_u64(out, (UINT64)rt_props->Length);
        efi_print(out, L" mask=");
        efi_print_hex(out, (UINT64)rt_props->RuntimeServicesSupported, 8);
        efi_print(out, L" post-EBS ResetSystem=");
        efi_println(out, rt_reset ? L"supported" : L"not-supported (boot-time still available)");
    } else {
        efi_println(out, L"RT_PROPERTIES_TABLE: not present in ConfigurationTable");
    }

    if (st->BootServices && st->BootServices->LocateProtocol) {
        EFI_STATUS status = st->BootServices->LocateProtocol(
            &EFI_RESET_NOTIFICATION_PROTOCOL_GUID,
            NULL,
            &reset_notify);
        efi_print(out, L"ResetNotificationProtocol: ");
        if (!EFI_ERROR(status) && reset_notify) {
            efi_println(out, L"present");
        } else {
            efi_print(out, L"not present (");
            efi_print_status(out, status);
            efi_println(out, L")");
        }
    }
}

/* [Section 5: Interactive Key & Touch Event Loop] */
static VOID probe_interactive_input(EFI_SYSTEM_TABLE *st, SHENG_INPUT_CONTEXT *input)
{
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *out = st->ConOut;
    UINT32 idle_secs = 0;
    UINT32 power_streak = 0;

    efi_println(out, L"--- [Interactive Input Probe] ---");
    efi_println(out, L"Press Vol+/Vol-/Power (or touch screen if present).");
    efi_print(out, L"Exit: press Power/Enter twice consecutively, or wait ");
    efi_print_u64(out, (UINT64)PROBE_IDLE_TIMEOUT_SECS);
    efi_println(out, L"s idle.");

    while (idle_secs < PROBE_IDLE_TIMEOUT_SECS) {
        SHENG_INPUT_EVENT ev;
        SHENG_WAIT_RESULT wr = sheng_input_wait_ex(input, PROBE_POLL_SLICE_MS, &ev);
        if (wr == SHENG_WAIT_TIMEOUT) {
            idle_secs++;
            continue;
        }
        if (wr != SHENG_WAIT_EVENT) {
            continue;
        }

        idle_secs = 0;

        if (ev.type == SHENG_INPUT_KEY) {
            CHAR16 ch_str[2];
            BOOLEAN is_power_enter = (ev.key.ScanCode == EFI_SCAN_NULL) &&
                (ev.key.UnicodeChar == L'\r' || ev.key.UnicodeChar == L'\n');

            efi_print(out, L"  [KEY] ScanCode=");
            efi_print_hex(out, (UINT64)ev.key.ScanCode, 4);
            efi_print(out, L" UnicodeChar=");
            efi_print_hex(out, (UINT64)ev.key.UnicodeChar, 4);
            if (ev.key.UnicodeChar >= 0x20U && ev.key.UnicodeChar <= 0x7EU) {
                ch_str[0] = ev.key.UnicodeChar;
                ch_str[1] = 0;
                efi_print(out, L" '");
                efi_print(out, ch_str);
                efi_print(out, L"'");
            }
            efi_print(out, L" Action=");
            efi_print(out, sheng_input_action_name(ev.action));

            if (is_power_enter) {
                power_streak++;
                efi_print(out, L" (power-exit ");
                efi_print_u64(out, (UINT64)power_streak);
                efi_print(out, L"/2)");
            } else {
                power_streak = 0;
            }
            efi_println(out, L"");

            if (power_streak >= 2U) {
                efi_println(out, L"Power/Enter pressed twice consecutively; returning to loader.");
                return;
            }
        } else if (ev.type == SHENG_INPUT_TOUCH_DOWN ||
                   ev.type == SHENG_INPUT_TOUCH_MOVE ||
                   ev.type == SHENG_INPUT_TOUCH_UP) {
            const CHAR16 *kind = (ev.type == SHENG_INPUT_TOUCH_DOWN) ? L"DOWN" :
                                 (ev.type == SHENG_INPUT_TOUCH_MOVE) ? L"MOVE" : L"UP";
            power_streak = 0;
            efi_print(out, L"  [TOUCH ");
            efi_print(out, kind);
            efi_print(out, L"] X=");
            efi_print_u64(out, ev.touch.CurrentX);
            efi_print(out, L" Y=");
            efi_print_u64(out, ev.touch.CurrentY);
            efi_print(out, L" Z=");
            efi_print_u64(out, ev.touch.CurrentZ);
            efi_print(out, L" Buttons=");
            efi_print_hex(out, (UINT64)ev.touch.ActiveButtons, 8);
            efi_println(out, L"");
        }
    }

    efi_println(out, L"Idle timeout reached; returning to loader.");
}

/* [UEFI Application Entry Point] */
EFI_STATUS EFIAPI efi_main(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *systab)
{
    EFI_STATUS wd_status;
    SHENG_INPUT_CONTEXT input;

    (VOID)image_handle;

    if (!systab) {
        return EFI_INVALID_PARAMETER;
    }

    wd_status = efi_disable_watchdog(systab);

    probe_firmware_info(systab);
    efi_print(systab->ConOut, L"Watchdog      : SetWatchdogTimer(0) -> ");
    efi_print_status(systab->ConOut, wd_status);
    efi_println(systab->ConOut, L"");

    sheng_input_init(&input, systab);
    probe_gop(systab);
    probe_absolute_pointer(systab, &input);
    probe_reset_capability(systab);
    probe_interactive_input(systab, &input);

    return EFI_SUCCESS;
}
