/*
 * Read-only ESP BLS parser for /loader/loader.conf and /loader/entries/<name>.conf.
 * Zero libc dependencies; safe under freestanding AArch64 UEFI and host preview.
 */
#include "sheng_bls.h"

/* [Small Freestanding String Helpers] */
static char ascii_lower(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return c;
}

static UINTN str_len(const char *s)
{
    UINTN n = 0;
    if (!s) {
        return 0;
    }
    while (s[n]) {
        n++;
    }
    return n;
}

static VOID str_copy(char *dst, UINTN cap, const char *src)
{
    UINTN i = 0;
    if (!dst || cap == 0) {
        return;
    }
    if (src) {
        while (src[i] && i + 1 < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static BOOLEAN str_ieq(const char *a, const char *b)
{
    if (!a || !b) {
        return FALSE;
    }
    while (*a && *b) {
        if (ascii_lower(*a) != ascii_lower(*b)) {
            return FALSE;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0') ? TRUE : FALSE;
}

static BOOLEAN str_istarts_with(const char *s, const char *prefix)
{
    if (!s || !prefix) {
        return FALSE;
    }
    while (*prefix) {
        if (ascii_lower(*s) != ascii_lower(*prefix)) {
            return FALSE;
        }
        s++;
        prefix++;
    }
    return TRUE;
}

static BOOLEAN str_iends_with(const char *s, const char *suffix)
{
    UINTN sl = str_len(s);
    UINTN xl = str_len(suffix);
    if (xl > sl) {
        return FALSE;
    }
    return str_ieq(s + (sl - xl), suffix);
}

static INT32 str_icmp(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = ascii_lower(*a);
        char cb = ascii_lower(*b);
        if (ca != cb) {
            return (INT32)(UINT8)ca - (INT32)(UINT8)cb;
        }
        a++;
        b++;
    }
    return (INT32)(UINT8)ascii_lower(*a) - (INT32)(UINT8)ascii_lower(*b);
}

static BOOLEAN parse_u64_strict(const char *s, UINT64 *out)
{
    UINT64 v = 0;
    if (!s || *s == '\0') {
        return FALSE;
    }
    while (*s) {
        if (*s < '0' || *s > '9') {
            return FALSE;
        }
        v = v * 10ULL + (UINT64)(*s - '0');
        s++;
    }
    *out = v;
    return TRUE;
}

static BOOLEAN is_space(char c)
{
    return (c == ' ' || c == '\t' || c == '\r') ? TRUE : FALSE;
}

/* Simple wildcard match ('*') for loader.conf default patterns. */
static BOOLEAN glob_imatch(const char *pat, const char *str)
{
    if (!pat || !str) {
        return FALSE;
    }
    while (*pat) {
        if (*pat == '*') {
            while (*pat == '*') {
                pat++;
            }
            if (*pat == '\0') {
                return TRUE;
            }
            while (*str) {
                if (glob_imatch(pat, str)) {
                    return TRUE;
                }
                str++;
            }
            return FALSE;
        }
        if (*str == '\0' || ascii_lower(*pat) != ascii_lower(*str)) {
            return FALSE;
        }
        pat++;
        str++;
    }
    return (*str == '\0') ? TRUE : FALSE;
}

/* [Line Key/Value Tokenizer] */
static BOOLEAN split_kv_line(
    const char *line,
    UINTN len,
    char *key_out,
    UINTN key_cap,
    char *val_out,
    UINTN val_cap)
{
    UINTN i = 0;
    UINTN k = 0;
    UINTN v = 0;

    while (i < len && is_space(line[i])) {
        i++;
    }
    if (i >= len || line[i] == '#') {
        return FALSE;
    }

    while (i < len && !is_space(line[i])) {
        if (k + 1 < key_cap) {
            key_out[k++] = line[i];
        }
        i++;
    }
    key_out[k] = '\0';

    while (i < len && is_space(line[i])) {
        i++;
    }

    while (len > i && is_space(line[len - 1])) {
        len--;
    }

    while (i < len) {
        if (v + 1 < val_cap) {
            val_out[v++] = line[i];
        }
        i++;
    }
    val_out[v] = '\0';

    return (k > 0) ? TRUE : FALSE;
}

/* [Catalog Initialization & Pure Parsers] */
VOID sheng_bls_catalog_init(SHENG_BLS_CATALOG *cat)
{
    UINTN i;
    if (!cat) {
        return;
    }
    cat->default_entry[0] = '\0';
    cat->timeout_secs = SHENG_BLS_DEFAULT_TIMEOUT;
    cat->nixos_count = 0;
    cat->default_nixos_idx = -1;
    cat->esp_ok = FALSE;
    cat->catalog_limited = FALSE;
    for (i = 0; i < SHENG_BLS_MAX_ENTRIES; i++) {
        cat->nixos_entries[i].filename[0] = '\0';
        cat->nixos_entries[i].title[0] = '\0';
        cat->nixos_entries[i].version[0] = '\0';
        cat->nixos_entries[i].sort_key[0] = '\0';
        cat->nixos_entries[i].efi_path[0] = '\0';
        cat->nixos_entries[i].is_nixos = FALSE;
        cat->nixos_entries[i].is_default = FALSE;
        cat->nixos_entries[i].has_gen_num = FALSE;
        cat->nixos_entries[i].gen_num = 0;
    }
}

VOID sheng_bls_parse_loader_conf(SHENG_BLS_CATALOG *cat, const char *buf, UINTN len)
{
    UINTN pos = 0;

    if (!cat || !buf) {
        return;
    }

    while (pos < len) {
        UINTN line_start = pos;
        char key[32];
        char val[96];

        while (pos < len && buf[pos] != '\n') {
            pos++;
        }
        if (split_kv_line(buf + line_start, pos - line_start, key, sizeof(key), val, sizeof(val))) {
            if (str_ieq(key, "default") && val[0] != '\0') {
                str_copy(cat->default_entry, sizeof(cat->default_entry), val);
            } else if (str_ieq(key, "timeout")) {
                UINT64 t = 0;
                if (parse_u64_strict(val, &t) && t >= 1ULL && t <= 30ULL) {
                    cat->timeout_secs = (UINT32)t;
                }
            }
        }
        if (pos < len && buf[pos] == '\n') {
            pos++;
        }
    }
}

BOOLEAN sheng_bls_parse_entry_buf(
    SHENG_BLS_ENTRY *out,
    const char *filename,
    const char *buf,
    UINTN len)
{
    UINTN pos = 0;
    BOOLEAN has_linux = FALSE;

    if (!out || !filename || !buf) {
        return FALSE;
    }

    str_copy(out->filename, sizeof(out->filename), filename);
    out->title[0] = '\0';
    out->version[0] = '\0';
    out->sort_key[0] = '\0';
    out->efi_path[0] = '\0';
    out->is_nixos = FALSE;
    out->is_default = FALSE;
    out->has_gen_num = FALSE;
    out->gen_num = 0;

    /* Filter out any self-referencing boot UI entry. */
    if (str_ieq(filename, "sheng-boot-ui.conf")) {
        return FALSE;
    }

    while (pos < len) {
        UINTN line_start = pos;
        char key[32];
        char val[96];

        while (pos < len && buf[pos] != '\n') {
            pos++;
        }
        if (split_kv_line(buf + line_start, pos - line_start, key, sizeof(key), val, sizeof(val))) {
            if (str_ieq(key, "title")) {
                str_copy(out->title, sizeof(out->title), val);
            } else if (str_ieq(key, "version")) {
                str_copy(out->version, sizeof(out->version), val);
            } else if (str_ieq(key, "sort-key")) {
                str_copy(out->sort_key, sizeof(out->sort_key), val);
            } else if (str_ieq(key, "efi")) {
                str_copy(out->efi_path, sizeof(out->efi_path), val);
            } else if (str_ieq(key, "linux")) {
                has_linux = TRUE;
            }
        }
        if (pos < len && buf[pos] == '\n') {
            pos++;
        }
    }

    /* Filter out any BLS entry that chainloads sheng-boot-ui.efi itself. */
    if (out->efi_path[0] != '\0' && str_iends_with(out->efi_path, "sheng-boot-ui.efi")) {
        return FALSE;
    }

    if (out->title[0] == '\0') {
        str_copy(out->title, sizeof(out->title), filename);
    }

    if (str_istarts_with(filename, "nixos-sheng-") ||
        str_istarts_with(filename, "nixos-generation-") ||
        str_istarts_with(out->sort_key, "nixos-sheng")) {
        out->is_nixos = TRUE;
    } else if (has_linux && out->efi_path[0] == '\0') {
        out->is_nixos = TRUE;
    }

    if (str_istarts_with(filename, "nixos-sheng-generation-") ||
        str_istarts_with(filename, "nixos-generation-")) {
        const char *num_start = str_istarts_with(filename, "nixos-sheng-generation-")
            ? (filename + 23)
            : (filename + 17);
        char num_buf[24];
        UINTN j = 0;
        while (num_start[j] >= '0' && num_start[j] <= '9' && j + 1 < sizeof(num_buf)) {
            num_buf[j] = num_start[j];
            j++;
        }
        num_buf[j] = '\0';
        if (j > 0 && parse_u64_strict(num_buf, &out->gen_num)) {
            out->has_gen_num = TRUE;
        }
    } else if (out->version[0] != '\0') {
        UINT64 parsed = 0;
        if (parse_u64_strict(out->version, &parsed)) {
            out->has_gen_num = TRUE;
            out->gen_num = parsed;
        }
    }

    return TRUE;
}

/* [Sort NixOS Entries & Resolve Default] */
static BOOLEAN entry_comes_before(const SHENG_BLS_ENTRY *a, const SHENG_BLS_ENTRY *b)
{
    /* Default entry always stays prominent only via badge; keep generation order natural:
     * numbered generations descending first, then immutable base payloads descending. */
    if (a->has_gen_num != b->has_gen_num) {
        return a->has_gen_num ? TRUE : FALSE;
    }
    if (a->has_gen_num && b->has_gen_num) {
        if (a->gen_num != b->gen_num) {
            return (a->gen_num > b->gen_num) ? TRUE : FALSE;
        }
    }
    return (str_icmp(a->filename, b->filename) > 0) ? TRUE : FALSE;
}

VOID sheng_bls_finalize(SHENG_BLS_CATALOG *cat)
{
    UINT32 i;
    UINT32 j;

    if (!cat) {
        return;
    }

    /* Simple insertion sort (N <= 48). */
    for (i = 1; i < cat->nixos_count; i++) {
        SHENG_BLS_ENTRY cur = cat->nixos_entries[i];
        j = i;
        while (j > 0 && entry_comes_before(&cur, &cat->nixos_entries[j - 1])) {
            cat->nixos_entries[j] = cat->nixos_entries[j - 1];
            j--;
        }
        cat->nixos_entries[j] = cur;
    }

    cat->default_nixos_idx = -1;
    if (cat->default_entry[0] != '\0') {
        for (i = 0; i < cat->nixos_count; i++) {
            if (str_ieq(cat->nixos_entries[i].filename, cat->default_entry)) {
                cat->nixos_entries[i].is_default = TRUE;
                cat->default_nixos_idx = (INT32)i;
                break;
            }
        }
        if (cat->default_nixos_idx < 0 && !cat->catalog_limited) {
            for (i = 0; i < cat->nixos_count; i++) {
                if (glob_imatch(cat->default_entry, cat->nixos_entries[i].filename)) {
                    cat->nixos_entries[i].is_default = TRUE;
                    cat->default_nixos_idx = (INT32)i;
                    break;
                }
            }
        }
    }

    if (cat->default_nixos_idx < 0 && cat->nixos_count > 0 && !cat->catalog_limited) {
        cat->nixos_entries[0].is_default = TRUE;
        cat->default_nixos_idx = 0;
    }
}

/* [UEFI File Reading Helpers] */
static EFI_STATUS read_small_file(
    EFI_FILE_PROTOCOL *dir,
    CHAR16 *name,
    char *buf,
    UINTN buf_cap,
    UINTN *out_len)
{
    EFI_FILE_PROTOCOL *file = NULL;
    EFI_STATUS status;
    UINTN to_read;

    if (!dir || !dir->Open || !buf || buf_cap < 2 || !out_len) {
        return EFI_INVALID_PARAMETER;
    }

    status = dir->Open(dir, &file, name, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(status) || !file) {
        return EFI_ERROR(status) ? status : EFI_NOT_FOUND;
    }

    to_read = buf_cap - 1;
    status = file->Read(file, &to_read, buf);
    file->Close(file);

    if (EFI_ERROR(status)) {
        return status;
    }
    buf[to_read] = '\0';
    *out_len = to_read;
    return EFI_SUCCESS;
}

static VOID utf16_to_ascii(char *dst, UINTN cap, const CHAR16 *src)
{
    UINTN i = 0;
    if (!dst || cap == 0) {
        return;
    }
    if (src) {
        while (src[i] != 0 && i + 1 < cap) {
            dst[i] = (src[i] < 0x80U) ? (char)src[i] : '?';
            i++;
        }
    }
    dst[i] = '\0';
}

EFI_STATUS sheng_bls_load_from_esp(
    EFI_BOOT_SERVICES *bs,
    EFI_HANDLE device_handle,
    SHENG_BLS_CATALOG *cat)
{
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = NULL;
    EFI_FILE_PROTOCOL *root = NULL;
    EFI_FILE_PROTOCOL *loader_dir = NULL;
    EFI_FILE_PROTOCOL *entries_dir = NULL;
    EFI_STATUS status;
    char text_buf[2048];
    UINTN text_len = 0;
    UINT64 dir_buf_storage[128]; /* 1024 bytes, 8-byte aligned for EFI_FILE_INFO */

    sheng_bls_catalog_init(cat);

    if (!bs || !bs->HandleProtocol || !device_handle) {
        return EFI_INVALID_PARAMETER;
    }

    status = bs->HandleProtocol(
        device_handle,
        &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
        (VOID **)&sfs);
    if (EFI_ERROR(status) || !sfs || !sfs->OpenVolume) {
        return EFI_ERROR(status) ? status : EFI_UNSUPPORTED;
    }

    status = sfs->OpenVolume(sfs, &root);
    if (EFI_ERROR(status) || !root || !root->Open) {
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }

    cat->esp_ok = TRUE;

    status = root->Open(root, &loader_dir, (CHAR16 *)L"loader", EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(status) || !loader_dir) {
        root->Close(root);
        return EFI_ERROR(status) ? status : EFI_NOT_FOUND;
    }

    if (!EFI_ERROR(read_small_file(loader_dir, (CHAR16 *)L"loader.conf",
                                   text_buf, sizeof(text_buf), &text_len))) {
        sheng_bls_parse_loader_conf(cat, text_buf, text_len);
    }

    status = loader_dir->Open(loader_dir, &entries_dir, (CHAR16 *)L"entries", EFI_FILE_MODE_READ, 0);
    if (!EFI_ERROR(status) && entries_dir) {
        for (;;) {
            UINTN buf_sz = sizeof(dir_buf_storage);
            VOID *read_buf = (VOID *)dir_buf_storage;
            VOID *dyn_buf = NULL;
            EFI_FILE_INFO *info;
            char fname[96];

            status = entries_dir->Read(entries_dir, &buf_sz, read_buf);
            if (status == EFI_BUFFER_TOO_SMALL && buf_sz > sizeof(dir_buf_storage) &&
                buf_sz <= 8192U && bs->AllocatePool) {
                if (!EFI_ERROR(bs->AllocatePool(EfiBootServicesData, buf_sz, &dyn_buf)) && dyn_buf) {
                    read_buf = dyn_buf;
                    status = entries_dir->Read(entries_dir, &buf_sz, read_buf);
                }
            }
            if (EFI_ERROR(status) || buf_sz == 0) {
                if (dyn_buf && bs->FreePool) {
                    bs->FreePool(dyn_buf);
                }
                break;
            }
            info = (EFI_FILE_INFO *)read_buf;
            if ((info->Attribute & EFI_FILE_DIRECTORY) != 0) {
                if (dyn_buf && bs->FreePool) {
                    bs->FreePool(dyn_buf);
                }
                continue;
            }

            utf16_to_ascii(fname, sizeof(fname), info->FileName);
            if (!str_iends_with(fname, ".conf")) {
                if (dyn_buf && bs->FreePool) {
                    bs->FreePool(dyn_buf);
                }
                continue;
            }
            /* 表满后只遍历名称；仍读取精确默认项，给它保留最后一个位置。 */
            BOOLEAN full = cat->nixos_count == SHENG_BLS_MAX_ENTRIES;
            if (full) cat->catalog_limited = TRUE;
            if ((!full || str_ieq(fname, cat->default_entry)) &&
                !EFI_ERROR(read_small_file(entries_dir, info->FileName,
                                           text_buf, sizeof(text_buf), &text_len))) {
                SHENG_BLS_ENTRY entry;
                if (sheng_bls_parse_entry_buf(&entry, fname, text_buf, text_len) && entry.is_nixos) {
                    UINT32 slot = full ? SHENG_BLS_MAX_ENTRIES-1 : cat->nixos_count++;
                    cat->nixos_entries[slot] = entry;
                }
            }
            if (dyn_buf && bs->FreePool) {
                bs->FreePool(dyn_buf);
            }
        }
        entries_dir->Close(entries_dir);
    }

    loader_dir->Close(loader_dir);
    root->Close(root);

    sheng_bls_finalize(cat);
    return EFI_SUCCESS;
}
