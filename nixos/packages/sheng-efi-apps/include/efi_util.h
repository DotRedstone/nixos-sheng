/*
 * Minimal freestanding UEFI console, formatting, and watchdog utilities.
 * Never calls SetMode() or ClearScreen().
 */
#ifndef SHENG_EFI_UTIL_H
#define SHENG_EFI_UTIL_H

#include "efi_min.h"

/* [Console Output] */
VOID efi_print(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, const CHAR16 *str);
VOID efi_println(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, const CHAR16 *str);
VOID efi_print_ascii(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, const char *str);
VOID efi_print_u64(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, UINT64 val);
VOID efi_print_hex(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, UINT64 val, UINTN min_digits);

/* [Status & GUID Helpers] */
BOOLEAN efi_guid_eq(const EFI_GUID *a, const EFI_GUID *b);
const CHAR16 *efi_status_name(EFI_STATUS status);
VOID efi_print_status(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *con_out, EFI_STATUS status);

/* [Boot Services Helpers] */
EFI_STATUS efi_disable_watchdog(EFI_SYSTEM_TABLE *st);

#endif /* SHENG_EFI_UTIL_H */
