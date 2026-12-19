/*
 * Read-only Boot Loader Specification (BLS) catalog parser for Sheng ESP.
 * Reads /loader/loader.conf and /loader/entries/<name>.conf without modifying storage.
 */
#ifndef SHENG_BLS_H
#define SHENG_BLS_H

#include "efi_min.h"

#define SHENG_BLS_MAX_ENTRIES 48U
#define SHENG_BLS_DEFAULT_TIMEOUT 3U
#define SHENG_BLS_ID_CAP 96U

typedef struct {
    /* 同一 ESP 内的 BLS ID，按 ASCII 忽略大小写比较。 */
    char    filename[SHENG_BLS_ID_CAP];
    char    title[96];
    char    version[64];
    char    sort_key[64];
    char    efi_path[96];
    BOOLEAN is_nixos; /* 符合现有 NixOS 交接规则，启动结果仍由 systemd-boot 决定。 */
    BOOLEAN is_linux;
    BOOLEAN is_default;
    BOOLEAN has_gen_num;
    UINT64  gen_num;
} SHENG_BLS_ENTRY;

typedef struct {
    char            default_entry[96];
    UINT32          timeout_secs;
    SHENG_BLS_ENTRY nixos_entries[SHENG_BLS_MAX_ENTRIES];
    UINT32          nixos_count;
    INT32           default_nixos_idx; /* -1 时由 systemd-boot 自行选择。 */
    BOOLEAN         esp_ok;
    BOOLEAN         android_a_configured;
    BOOLEAN         unixnu_present;
    BOOLEAN         unixnu_ready;
    BOOLEAN         default_conflict; /* 默认模式还匹配到不可交接或损坏的条目。 */
    UINT32          nixos_total;       /* 大于 nixos_count 表示只保留了目录样本。 */
    UINT32          other_total;
    UINT32          skipped_count;
    EFI_STATUS      scan_status;
} SHENG_BLS_CATALOG;

typedef enum {
    SHENG_BLS_SYSTEM_NIXOS,
    SHENG_BLS_SYSTEM_SORT_KEY,
    SHENG_BLS_SYSTEM_ENTRY_ID,
} SHENG_BLS_SYSTEM_KIND;

typedef struct {
    SHENG_BLS_SYSTEM_KIND kind;
    const char *id; /* 引用条目字段，比较时忽略 ASCII 大小写。 */
} SHENG_BLS_SYSTEM_ID;

/* 调用方可选提供存储，条目仅供展示。EFI 路径存在于元数据中时也不得直接执行。 */
typedef struct {
    SHENG_BLS_ENTRY *entries;
    UINT32 capacity;
    UINT32 count;
} SHENG_BLS_DISCOVERY;

SHENG_BLS_SYSTEM_ID sheng_bls_system_id(const SHENG_BLS_ENTRY *entry);
BOOLEAN sheng_bls_same_system(const SHENG_BLS_ENTRY *a, const SHENG_BLS_ENTRY *b);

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

EFI_STATUS sheng_bls_load_catalog_from_esp(
    EFI_BOOT_SERVICES *bs,
    EFI_HANDLE device_handle,
    SHENG_BLS_CATALOG *cat,
    SHENG_BLS_DISCOVERY *discovery);

/* 验证同一 ESP 上唯一、完整的社区 Linux Type #1 条目。 */
EFI_STATUS sheng_bls_check_linux_entry(EFI_BOOT_SERVICES *bs, EFI_HANDLE device,
                                       const char *entry_id);

#endif /* SHENG_BLS_H */
