/*
 * Read-only Boot Loader Specification (BLS) catalog parser for Sheng ESP.
 * Reads /loader/loader.conf and /loader/entries/<name>.conf without modifying storage.
 */
#ifndef SHENG_BLS_H
#define SHENG_BLS_H

#include "efi_min.h"

#define SHENG_BLS_MAX_ENTRIES 48U
#define SHENG_BLS_DEFAULT_TIMEOUT 3U

typedef struct {
    char    filename[96];
    char    title[96];
    char    version[64];
    char    sort_key[64];
    char    efi_path[96];
    BOOLEAN is_nixos;
    BOOLEAN is_default;
    BOOLEAN has_gen_num;
    UINT64  gen_num;
} SHENG_BLS_ENTRY;

typedef struct {
    char            default_entry[96];
    UINT32          timeout_secs;
    SHENG_BLS_ENTRY nixos_entries[SHENG_BLS_MAX_ENTRIES];
    UINT32          nixos_count;
    INT32           default_nixos_idx;
    BOOLEAN         esp_ok;
    BOOLEAN catalog_limited;
} SHENG_BLS_CATALOG;

/* [Pure Parsers (host-testable)] */
VOID sheng_bls_catalog_init(SHENG_BLS_CATALOG *cat);
VOID sheng_bls_parse_loader_conf(SHENG_BLS_CATALOG *cat, const char *buf, UINTN len);
BOOLEAN sheng_bls_parse_entry_buf(
    SHENG_BLS_ENTRY *out,
    const char *filename,
    const char *buf,
    UINTN len);
VOID sheng_bls_finalize(SHENG_BLS_CATALOG *cat);

/* [UEFI Read-Only ESP Loader] */
EFI_STATUS sheng_bls_load_from_esp(
    EFI_BOOT_SERVICES *bs,
    EFI_HANDLE device_handle,
    SHENG_BLS_CATALOG *cat);

#endif /* SHENG_BLS_H */
