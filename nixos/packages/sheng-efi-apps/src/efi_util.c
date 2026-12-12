/*
 * Freestanding UEFI console, formatting, watchdog, and memory helpers.
 */
#include "efi_util.h"

/* [Compiler-Emitted Freestanding Memory Primitives] */
void *memcpy(void *dst, const void *src, UINTN n)
{
    UINT8 *d = (UINT8 *)dst;
    const UINT8 *s = (const UINT8 *)src;
    while (n--) {
        *d++ = *s++;
        __asm__ volatile("" ::: "memory");
    }
    return dst;
}

void *memset(void *dst, int val, UINTN n)
{
    UINT8 *d = (UINT8 *)dst;
    UINT8 v = (UINT8)val;
    while (n--) {
        *d++ = v;
        __asm__ volatile("" ::: "memory");
    }
    return dst;
}

/* [Console Output] */
VOID efi_print(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, const CHAR16 *str)
{
    if (!con_out || !con_out->OutputString || !str) {
        return;
    }
    con_out->OutputString(con_out, str);
}

VOID efi_println(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, const CHAR16 *str)
{
    if (str) {
        efi_print(con_out, str);
    }
    efi_print(con_out, L"\r\n");
}

VOID efi_print_ascii(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, const char *str)
{
    CHAR16 buf[64];
    UINTN pos = 0;

    if (!con_out || !con_out->OutputString || !str) {
        return;
    }

    while (*str) {
        char c = *str++;
        if (c == '\n') {
            if (pos + 2 >= 63) {
                buf[pos] = 0;
                efi_print(con_out, buf);
                pos = 0;
            }
            buf[pos++] = (CHAR16)'\r';
            buf[pos++] = (CHAR16)'\n';
        } else {
            buf[pos++] = (CHAR16)(UINT8)c;
        }
        if (pos >= 63) {
            buf[pos] = 0;
            efi_print(con_out, buf);
            pos = 0;
        }
    }
    if (pos > 0) {
        buf[pos] = 0;
        efi_print(con_out, buf);
    }
}

VOID efi_print_u64(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, UINT64 val)
{
    CHAR16 tmp[24];
    CHAR16 out[24];
    UINTN len = 0;
    UINTN i;

    if (val == 0) {
        efi_print(con_out, L"0");
        return;
    }

    while (val > 0 && len < 23) {
        tmp[len++] = (CHAR16)(L'0' + (val % 10U));
        val /= 10U;
    }
    for (i = 0; i < len; i++) {
        out[i] = tmp[len - 1 - i];
    }
    out[len] = 0;
    efi_print(con_out, out);
}

VOID efi_print_hex(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, UINT64 val, UINTN min_digits)
{
    static const CHAR16 hex[] = L"0123456789ABCDEF";
    CHAR16 buf[19];
    UINTN digits = 0;
    UINT64 v = val;
    UINTN i;

    if (min_digits == 0) {
        min_digits = 1;
    }
    if (min_digits > 16) {
        min_digits = 16;
    }

    do {
        digits++;
        v >>= 4;
    } while (v != 0 && digits < 16);

    if (digits < min_digits) {
        digits = min_digits;
    }

    buf[0] = L'0';
    buf[1] = L'x';
    for (i = 0; i < digits; i++) {
        UINTN shift = (digits - 1 - i) * 4;
        buf[2 + i] = hex[(val >> shift) & 0xFULL];
    }
    buf[2 + digits] = 0;
    efi_print(con_out, buf);
}

/* [Status & GUID Helpers] */
BOOLEAN efi_guid_eq(const EFI_GUID *a, const EFI_GUID *b)
{
    UINTN i;
    if (!a || !b) {
        return FALSE;
    }
    if (a->Data1 != b->Data1 || a->Data2 != b->Data2 || a->Data3 != b->Data3) {
        return FALSE;
    }
    for (i = 0; i < 8; i++) {
        if (a->Data4[i] != b->Data4[i]) {
            return FALSE;
        }
    }
    return TRUE;
}

const CHAR16 *efi_status_name(EFI_STATUS status)
{
    switch (status) {
    case EFI_SUCCESS:            return L"EFI_SUCCESS";
    case EFI_LOAD_ERROR:         return L"EFI_LOAD_ERROR";
    case EFI_INVALID_PARAMETER:  return L"EFI_INVALID_PARAMETER";
    case EFI_UNSUPPORTED:        return L"EFI_UNSUPPORTED";
    case EFI_BAD_BUFFER_SIZE:    return L"EFI_BAD_BUFFER_SIZE";
    case EFI_BUFFER_TOO_SMALL:   return L"EFI_BUFFER_TOO_SMALL";
    case EFI_NOT_READY:          return L"EFI_NOT_READY";
    case EFI_DEVICE_ERROR:       return L"EFI_DEVICE_ERROR";
    case EFI_WRITE_PROTECTED:    return L"EFI_WRITE_PROTECTED";
    case EFI_OUT_OF_RESOURCES:   return L"EFI_OUT_OF_RESOURCES";
    case EFI_VOLUME_FULL:        return L"EFI_VOLUME_FULL";
    case EFI_NO_MEDIA:           return L"EFI_NO_MEDIA";
    case EFI_NOT_FOUND:          return L"EFI_NOT_FOUND";
    case EFI_ACCESS_DENIED:      return L"EFI_ACCESS_DENIED";
    case EFI_TIMEOUT:            return L"EFI_TIMEOUT";
    case EFI_ABORTED:            return L"EFI_ABORTED";
    case EFI_SECURITY_VIOLATION: return L"EFI_SECURITY_VIOLATION";
    default:                     return L"EFI_STATUS_OTHER";
    }
}

VOID efi_print_status(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, EFI_STATUS status)
{
    efi_print(con_out, efi_status_name(status));
    efi_print(con_out, L" (");
    efi_print_hex(con_out, (UINT64)status, 16);
    efi_print(con_out, L")");
}

/* [Watchdog] */
EFI_STATUS efi_disable_watchdog(EFI_SYSTEM_TABLE *st)
{
    if (!st || !st->BootServices || !st->BootServices->SetWatchdogTimer) {
        return EFI_UNSUPPORTED;
    }
    return st->BootServices->SetWatchdogTimer(0, 0, 0, NULL);
}
