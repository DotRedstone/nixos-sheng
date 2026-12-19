/*
 * Read-only ESP BLS parser for /loader/loader.conf and /loader/entries/<name>.conf.
 * Zero libc dependencies; safe under freestanding AArch64 UEFI and host preview.
 */
#include "sheng_bls.h"

#define BLS_TEXT_CAP 2048U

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

static BOOLEAN str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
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
        UINT64 digit = (UINT64)(*s - '0');
        if (v > (~0ULL - digit) / 10ULL) {
            return FALSE;
        }
        v = v * 10ULL + digit;
        s++;
    }
    *out = v;
    return TRUE;
}

static BOOLEAN is_space(char c)
{
    return (c == ' ' || c == '\t' || c == '\r') ? TRUE : FALSE;
}

/* 线性回退到最近的星号，避免模式中的多个星号递归消耗 EFI 栈。 */
static BOOLEAN glob_imatch(const char *pat, const char *str)
{
    const char *star = NULL;
    const char *retry = NULL;

    while (*str) {
        if (*pat == '*') {
            star = pat++;
            retry = str;
        } else if (*pat == '?' || ascii_lower(*pat) == ascii_lower(*str)) {
            pat++;
            str++;
        } else if (star) {
            pat = star + 1;
            str = ++retry;
        } else {
            return FALSE;
        }
    }
    while (*pat == '*') {
        pat++;
    }
    return *pat == '\0';
}

static BOOLEAN is_id_char(char c)
{
    char lower = ascii_lower(c);
    return (lower >= 'a' && lower <= 'z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_' || c == '.';
}

static BOOLEAN is_id(const char *s)
{
    for (; *s; s++) {
        if (!is_id_char(*s)) {
            return FALSE;
        }
    }
    return TRUE;
}

static BOOLEAN is_nixos_id(const char *filename, const char *sort_key)
{
    return str_istarts_with(filename, "nixos-sheng-") ||
           str_istarts_with(filename, "nixos-generation-") ||
           str_ieq(sort_key, "nixos-sheng") || str_ieq(sort_key, "nixos-sheng-generation");
}

static BOOLEAN contains_nul(const char *s, UINTN len)
{
    for (UINTN i = 0; i < len; i++) {
        if (s[i] == '\0') {
            return TRUE;
        }
    }
    return FALSE;
}

/* [Line Key/Value Tokenizer] */
static BOOLEAN split_kv_line(
    const char *line,
    UINTN len,
    char *key_out,
    UINTN key_cap,
    char *val_out,
    UINTN val_cap,
    UINTN *val_len)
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
        if (k + 1 == key_cap) {
            return FALSE;
        }
        key_out[k++] = line[i++];
    }
    key_out[k] = '\0';

    while (i < len && is_space(line[i])) {
        i++;
    }

    while (len > i && is_space(line[len - 1])) {
        len--;
    }
    *val_len = len - i;

    while (i < len && v + 1 < val_cap) {
        val_out[v++] = line[i++];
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
    cat->android_a_configured = FALSE;
    cat->default_conflict = FALSE;
    cat->nixos_total = 0;
    cat->other_total = 0;
    cat->skipped_count = 0;
    cat->scan_status = EFI_SUCCESS;
    for (i = 0; i < SHENG_BLS_MAX_ENTRIES; i++) {
        cat->nixos_entries[i].filename[0] = '\0';
        cat->nixos_entries[i].title[0] = '\0';
        cat->nixos_entries[i].version[0] = '\0';
        cat->nixos_entries[i].sort_key[0] = '\0';
        cat->nixos_entries[i].efi_path[0] = '\0';
        cat->nixos_entries[i].is_nixos = FALSE;
        cat->nixos_entries[i].is_linux = FALSE;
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
    if (contains_nul(buf, len)) {
        cat->default_entry[0] = '\0';
        cat->scan_status = EFI_DEVICE_ERROR;
        return;
    }

    while (pos < len) {
        UINTN line_start = pos;
        char key[32];
        char val[96];
        UINTN val_len;

        while (pos < len && buf[pos] != '\n') {
            pos++;
        }
        if (split_kv_line(buf + line_start, pos - line_start, key, sizeof(key),
                          val, sizeof(val), &val_len)) {
            if (str_ieq(key, "default")) {
                str_copy(cat->default_entry, sizeof(cat->default_entry),
                         val_len < sizeof(cat->default_entry) ? val : NULL);
            } else if (str_ieq(key, "timeout")) {
                UINT64 t = 0;
                if (val_len < sizeof(val) && parse_u64_strict(val, &t) &&
                    t >= 1ULL && t <= 30ULL) {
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
    BOOLEAN has_efi = FALSE;
    BOOLEAN arch_ok = TRUE, has_arch = FALSE;

    if (!out || !filename || !buf || filename[0] == '.' || str_len(filename) >= sizeof(out->filename) ||
        !str_iends_with(filename, ".conf") || !is_id(filename) || contains_nul(buf, len)) {
        return FALSE;
    }

    str_copy(out->filename, sizeof(out->filename), filename);
    out->title[0] = '\0';
    out->version[0] = '\0';
    out->sort_key[0] = '\0';
    out->efi_path[0] = '\0';
    out->is_nixos = FALSE;
    out->is_linux = FALSE;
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
        UINTN val_len;

        while (pos < len && buf[pos] != '\n') {
            pos++;
        }
        if (split_kv_line(buf + line_start, pos - line_start, key, sizeof(key),
                          val, sizeof(val), &val_len)) {
            if (str_ieq(key, "title")) {
                str_copy(out->title, sizeof(out->title), val);
            } else if (str_ieq(key, "version")) {
                str_copy(out->version, sizeof(out->version), val);
            } else if (str_ieq(key, "sort-key")) {
                str_copy(out->sort_key, sizeof(out->sort_key),
                         val_len < sizeof(out->sort_key) && is_id(val) ? val : NULL);
            } else if (str_ieq(key, "architecture")) {
                if (has_arch) return FALSE;
                has_arch = TRUE;
                arch_ok = str_ieq(val, "aa64");
            } else if (str_ieq(key, "uki") || str_ieq(key, "uki-url")) {
                return FALSE;
            } else if (str_ieq(key, "linux") || str_ieq(key, "efi")) {
                if (has_linux || has_efi || val_len < 2 || val_len >= sizeof(val) || (val[0] != '/' && val[0] != '\\')) {
                    return FALSE;
                }
                for (UINTN i = 0; i < val_len; i++) {
                    if ((UINT8)val[i] <= ' ' || val[i] == 127) {
                        return FALSE;
                    }
                }
                if (str_ieq(key, "efi")) {
                    has_efi = TRUE;
                    str_copy(out->efi_path, sizeof(out->efi_path), val);
                } else {
                    has_linux = TRUE;
                }
            }
        }
        if (pos < len && buf[pos] == '\n') {
            pos++;
        }
    }

    if (has_linux == has_efi ||
        (has_efi && str_iends_with(out->efi_path, "sheng-boot-ui.efi"))) {
        return FALSE;
    }

    if (out->title[0] == '\0') {
        str_copy(out->title, sizeof(out->title), filename);
    }

    out->is_linux = has_linux && arch_ok;
    out->is_nixos = out->is_linux && is_nixos_id(filename, out->sort_key);

    static const char sheng_generation[] = "nixos-sheng-generation-";
    static const char nixos_generation[] = "nixos-generation-";
    const char *num_start = NULL;
    if (out->is_nixos && str_istarts_with(filename, sheng_generation)) {
        num_start = filename + sizeof(sheng_generation) - 1;
    } else if (out->is_nixos && str_istarts_with(filename, nixos_generation)) {
        num_start = filename + sizeof(nixos_generation) - 1;
    }
    if (num_start) {
        char num_buf[24];
        UINTN j = 0;
        while (num_start[j] >= '0' && num_start[j] <= '9' && j + 1 < sizeof(num_buf)) {
            num_buf[j] = num_start[j];
            j++;
        }
        num_buf[j] = '\0';
        if ((num_start[j] == '-' || str_ieq(num_start + j, ".conf")) &&
            parse_u64_strict(num_buf, &out->gen_num)) {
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

SHENG_BLS_SYSTEM_ID sheng_bls_system_id(const SHENG_BLS_ENTRY *entry)
{
    if (entry->is_nixos) {
        return (SHENG_BLS_SYSTEM_ID){SHENG_BLS_SYSTEM_NIXOS, "nixos"};
    }
    if (entry->sort_key[0] != '\0') {
        return (SHENG_BLS_SYSTEM_ID){SHENG_BLS_SYSTEM_SORT_KEY, entry->sort_key};
    }
    return (SHENG_BLS_SYSTEM_ID){SHENG_BLS_SYSTEM_ENTRY_ID, entry->filename};
}

BOOLEAN sheng_bls_same_system(const SHENG_BLS_ENTRY *a, const SHENG_BLS_ENTRY *b)
{
    SHENG_BLS_SYSTEM_ID left = sheng_bls_system_id(a), right = sheng_bls_system_id(b);
    return left.kind == right.kind && str_ieq(left.id, right.id);
}

/* [Bounded Catalog Ordering & Default] */
typedef BOOLEAN (*ENTRY_ORDER)(const SHENG_BLS_ENTRY *, const SHENG_BLS_ENTRY *);

static BOOLEAN version_comes_before(const SHENG_BLS_ENTRY *a, const SHENG_BLS_ENTRY *b)
{
    if (a->has_gen_num != b->has_gen_num) {
        return a->has_gen_num;
    }
    if (a->has_gen_num && a->gen_num != b->gen_num) {
        return a->gen_num > b->gen_num;
    }
    INT32 cmp = str_icmp(a->filename, b->filename);
    if (cmp == 0) {
        const char *p = a->filename;
        const char *q = b->filename;
        while (*p && *p == *q) {
            p++;
            q++;
        }
        cmp = (UINT8)*p - (UINT8)*q;
    }
    return cmp > 0;
}

static BOOLEAN discovery_comes_before(const SHENG_BLS_ENTRY *a, const SHENG_BLS_ENTRY *b)
{
    SHENG_BLS_SYSTEM_ID aa = sheng_bls_system_id(a);
    SHENG_BLS_SYSTEM_ID bb = sheng_bls_system_id(b);
    if (aa.kind != bb.kind) {
        return aa.kind < bb.kind;
    }
    INT32 cmp = str_icmp(aa.id, bb.id);
    if (!cmp && a->is_linux != b->is_linux) return a->is_linux;
    return cmp != 0 ? cmp < 0 : version_comes_before(a, b);
}

static VOID insert_sorted(SHENG_BLS_ENTRY *entries, UINT32 pos,
                          const SHENG_BLS_ENTRY *entry, ENTRY_ORDER precedes)
{
    while (pos && precedes(entry, &entries[pos - 1])) {
        entries[pos] = entries[pos - 1];
        pos--;
    }
    entries[pos] = *entry;
}

static UINT32 last_in_order(const SHENG_BLS_ENTRY *entries, UINT32 count, ENTRY_ORDER precedes)
{
    UINT32 last = 0;
    for (UINT32 i = 1; i < count; i++) {
        if (precedes(&entries[last], &entries[i])) {
            last = i;
        }
    }
    return last;
}

static VOID sample_entry(SHENG_BLS_ENTRY *entries, UINT32 *count, UINT32 cap,
                         const SHENG_BLS_ENTRY *entry, ENTRY_ORDER precedes)
{
    if (*count < cap) {
        entries[(*count)++] = *entry;
    } else {
        UINT32 last = last_in_order(entries, *count, precedes);
        if (precedes(entry, &entries[last])) {
            entries[last] = *entry;
        }
    }
}

static UINT32 default_rank(const char *pattern, const char *filename)
{
    if (!*pattern) {
        return 0;
    }
    if (str_ieq(pattern, filename)) {
        return 2;
    }
    for (const char *p = pattern; *p; p++) {
        if (!is_id_char(*p) && *p != '*' && *p != '?') {
            return 0;
        }
    }
    return glob_imatch(pattern, filename) ? 1 : 0;
}

VOID sheng_bls_finalize(SHENG_BLS_CATALOG *cat)
{
    if (!cat) {
        return;
    }
    for (UINT32 i = 1; i < cat->nixos_count; i++) {
        SHENG_BLS_ENTRY cur = cat->nixos_entries[i];
        insert_sorted(cat->nixos_entries, i, &cur, version_comes_before);
    }
    cat->default_nixos_idx = -1;
    UINT32 best_rank = 0;
    for (UINT32 i = 0; i < cat->nixos_count; i++) {
        SHENG_BLS_ENTRY *entry = &cat->nixos_entries[i];
        entry->is_default = FALSE;
        if (!EFI_ERROR(cat->scan_status) && !cat->default_conflict) {
            UINT32 rank = default_rank(cat->default_entry, entry->filename);
            if (rank > best_rank) {
                best_rank = rank;
                cat->default_nixos_idx = (INT32)i;
            }
        }
    }
    if (cat->default_nixos_idx >= 0) {
        cat->nixos_entries[cat->default_nixos_idx].is_default = TRUE;
    }
}

/* [UEFI File Reading Helpers] */
static EFI_STATUS open_regular_file(EFI_FILE_PROTOCOL *dir, CHAR16 *path, BOOLEAN allow_empty,
                                    EFI_FILE_PROTOCOL **out, UINT64 *size);
static EFI_STATUS read_exact(EFI_FILE_PROTOCOL *file, VOID *buf, UINTN bytes);

static EFI_STATUS read_small_file(
    EFI_FILE_PROTOCOL *dir,
    CHAR16 *name,
    char *buf,
    UINTN buf_cap,
    UINTN *out_len)
{
    EFI_FILE_PROTOCOL *file = NULL;
    UINT64 size;
    EFI_STATUS status = open_regular_file(dir, name, TRUE, &file, &size);
    if (EFI_ERROR(status)) {
        return status;
    }
    /* 短读可能恰好留下完整的 default 或 linux 行，不能据此前缀选择世代。 */
    if (size >= buf_cap) {
        status = EFI_BAD_BUFFER_SIZE;
    } else if (size) {
        status = read_exact(file, buf, (UINTN)size);
    }
    (VOID)file->Close(file);
    if (!EFI_ERROR(status)) *out_len = (UINTN)size;
    return status;
}

/* EFI_NOT_FOUND 表示无需解析的目录项，其他错误表示扫描不完整。 */
static EFI_STATUS read_entry_name(const EFI_FILE_INFO *info, UINTN size, UINTN *name_len)
{
    const UINTN offset = __builtin_offsetof(EFI_FILE_INFO, FileName);
    if (size < offset + sizeof(CHAR16) || info->Size > size ||
        info->Size < offset + sizeof(CHAR16)) {
        return EFI_DEVICE_ERROR;
    }
    const CHAR16 *name = (const CHAR16 *)((const UINT8 *)info + offset);
    UINTN room = (info->Size - offset) / sizeof(CHAR16);
    UINTN len = 0;
    while (len < room && name[len]) {
        len++;
    }
    if (len == room) {
        return EFI_DEVICE_ERROR;
    }
    if ((info->Attribute & EFI_FILE_DIRECTORY) || len <= 5 || name[0] == '.') {
        return EFI_NOT_FOUND;
    }
    static const char suffix[] = ".conf";
    for (UINTN i = 0; i < sizeof(suffix) - 1; i++) {
        CHAR16 c = name[len - (sizeof(suffix) - 1) + i];
        if (c >= 0x80U || ascii_lower((char)c) != suffix[i]) {
            return EFI_NOT_FOUND;
        }
    }
    *name_len = len;
    return EFI_SUCCESS;
}

static EFI_STATUS read_entry_id(EFI_FILE_INFO *info, UINTN size, char *id, UINTN cap)
{
    UINTN len;
    EFI_STATUS status = read_entry_name(info, size, &len);
    if (EFI_ERROR(status)) {
        return status;
    }
    if (len >= cap) {
        return EFI_UNSUPPORTED;
    }
    const CHAR16 *name = info->FileName;
    for (UINTN i = 0; i < len; i++) {
        if (name[i] >= 0x80U || !is_id_char((char)name[i])) {
            return EFI_UNSUPPORTED;
        }
        id[i] = (char)name[i];
    }
    id[len] = '\0';
    return EFI_SUCCESS;
}

static VOID scan_entries(EFI_FILE_PROTOCOL *dir, SHENG_BLS_CATALOG *cat,
                         SHENG_BLS_DISCOVERY *discovery, char *text, UINTN text_cap)
{
    /* FAT 长文件名最多 255 个 UTF-16 字符，连同 EFI_FILE_INFO 共 592 字节。 */
    UINT64 storage[75];
    SHENG_BLS_ENTRY default_entry;
    SHENG_BLS_ENTRY entry;
    UINT32 best_rank = 0;

    for (;;) {
        UINTN size = sizeof(storage);
        EFI_FILE_INFO *info = (EFI_FILE_INFO *)storage;
        char filename[sizeof(default_entry.filename)];
        UINTN len;
        EFI_STATUS status = dir->Read(dir, &size, storage);
        if (EFI_ERROR(status) || size > sizeof(storage)) {
            cat->scan_status = EFI_ERROR(status) ? status : EFI_BAD_BUFFER_SIZE;
            break;
        }
        if (size == 0) {
            break;
        }

        status = read_entry_id(info, size, filename, sizeof(filename));
        if (status == EFI_NOT_FOUND) {
            continue;
        }
        if (!EFI_ERROR(status)) {
            status = read_small_file(dir, info->FileName, text, text_cap, &len);
        }
        if (EFI_ERROR(status)) {
            cat->skipped_count++;
            if (!EFI_ERROR(cat->scan_status)) {
                cat->scan_status = status;
            }
            continue;
        }

        UINT32 rank = default_rank(cat->default_entry, filename);
        if (!sheng_bls_parse_entry_buf(&entry, filename, text, len)) {
            cat->skipped_count++;
            cat->default_conflict |= rank != 0;
        } else if (!entry.is_nixos) {
            entry.is_default = str_ieq(cat->default_entry, filename);
            cat->other_total++;
            cat->default_conflict |= rank != 0;
            if (discovery && discovery->entries && discovery->capacity) {
                sample_entry(discovery->entries, &discovery->count, discovery->capacity,
                             &entry, discovery_comes_before);
            }
        } else {
            cat->nixos_total++;
            sample_entry(cat->nixos_entries, &cat->nixos_count, SHENG_BLS_MAX_ENTRIES,
                         &entry, version_comes_before);
            if (rank > best_rank || (rank && rank == best_rank &&
                                     version_comes_before(&entry, &default_entry))) {
                default_entry = entry;
                best_rank = rank;
            }
        }
    }

    if (discovery) {
        for (UINT32 i = 1; i < discovery->count; i++) {
            entry = discovery->entries[i];
            insert_sorted(discovery->entries, i, &entry, discovery_comes_before);
        }
    }

    /* 保留最佳默认匹配，且其余名额仍按世代顺序选择。 */
    if (best_rank && !EFI_ERROR(cat->scan_status) && !cat->default_conflict &&
        cat->nixos_total > cat->nixos_count) {
        for (UINT32 i = 0; i < cat->nixos_count; i++) {
            if (str_ieq(cat->nixos_entries[i].filename, default_entry.filename)) {
                return;
            }
        }
        cat->nixos_entries[last_in_order(cat->nixos_entries, cat->nixos_count,
                                         version_comes_before)] = default_entry;
    }
}

/* 仅识别 ROM 配置工具生成的 v1 格式。实际分区和镜像由 U-Boot 再验证。 */
static BOOLEAN android_profile_valid(const char *text, UINTN len)
{
    static const struct {
        const char *prefix;
        UINTN max_value;
    } rows[] = {
        {"android_profile_version=1", 0}, {"android_profile_board=sheng", 0},
        {"android_profile_slot=_a", 0}, {"android_boot_devices=", 128},
        {"android_bootdevice=", 128}, {"android_fstab_suffix=", 32},
        {"android_dynamic_partitions=true", 0}, {"android_verifiedbootstate=orange", 0}
    };
    UINTN pos = 0;
    for (UINTN i = 0; i < sizeof(rows)/sizeof(rows[0]); i++) {
        for (const char *p = rows[i].prefix; *p; p++) {
            if (pos >= len || text[pos++] != *p) return FALSE;
        }
        UINTN start = pos;
        while (pos < len && text[pos] != '\n') {
            char c = text[pos++];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '.' || c == '_' ||
                  c == ',' || c == '/' || c == '+' || c == '-')) return FALSE;
        }
        if (pos - start > rows[i].max_value || (rows[i].max_value && pos == start) ||
            pos == len) return FALSE;
        pos++;
    }
    return pos == len;
}

EFI_STATUS sheng_bls_load_catalog_from_esp(
    EFI_BOOT_SERVICES *bs,
    EFI_HANDLE device_handle,
    SHENG_BLS_CATALOG *cat,
    SHENG_BLS_DISCOVERY *discovery)
{
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = NULL;
    EFI_FILE_PROTOCOL *root = NULL;
    EFI_FILE_PROTOCOL *loader_dir = NULL;
    EFI_FILE_PROTOCOL *entries_dir = NULL;
    EFI_STATUS status;
    char text_buf[BLS_TEXT_CAP];
    UINTN text_len;

    if (discovery) {
        discovery->count = 0;
    }
    if (!cat) {
        return EFI_INVALID_PARAMETER;
    }
    sheng_bls_catalog_init(cat);

    if (!bs || !bs->HandleProtocol || !device_handle) {
        return cat->scan_status = EFI_INVALID_PARAMETER;
    }

    status = bs->HandleProtocol(
        device_handle,
        &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
        (VOID **)&sfs);
    if (EFI_ERROR(status) || !sfs || !sfs->OpenVolume) {
        return cat->scan_status = EFI_ERROR(status) ? status : EFI_UNSUPPORTED;
    }

    status = sfs->OpenVolume(sfs, &root);
    if (EFI_ERROR(status) || !root || !root->Open || !root->Close) {
        return cat->scan_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }

    cat->esp_ok = TRUE;
    if (discovery) {
        status = read_small_file(root, (CHAR16 *)L"\\SHENG\\ANDROID.ENV",
                                 text_buf, sizeof(text_buf), &text_len);
        cat->android_a_configured = !EFI_ERROR(status) && android_profile_valid(text_buf, text_len);
    }

    status = root->Open(root, &loader_dir, (CHAR16 *)L"loader", EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(status) || !loader_dir || !loader_dir->Open || !loader_dir->Close) {
        if (loader_dir && loader_dir->Close) {
            loader_dir->Close(loader_dir);
        }
        root->Close(root);
        return cat->scan_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }

    status = read_small_file(loader_dir, (CHAR16 *)L"loader.conf",
                             text_buf, sizeof(text_buf), &text_len);
    if (!EFI_ERROR(status)) {
        sheng_bls_parse_loader_conf(cat, text_buf, text_len);
    } else if (status != EFI_NOT_FOUND) {
        cat->scan_status = status;
    }

    status = loader_dir->Open(loader_dir, &entries_dir, (CHAR16 *)L"entries", EFI_FILE_MODE_READ, 0);
    if (!EFI_ERROR(status) && entries_dir && entries_dir->Open && entries_dir->Read) {
        scan_entries(entries_dir, cat, discovery, text_buf, sizeof(text_buf));
    } else if (!EFI_ERROR(cat->scan_status)) {
        cat->scan_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }
    if (entries_dir && entries_dir->Close) {
        entries_dir->Close(entries_dir);
    }

    loader_dir->Close(loader_dir);
    root->Close(root);

    sheng_bls_finalize(cat);
    return cat->scan_status;
}

EFI_STATUS sheng_bls_load_from_esp(EFI_BOOT_SERVICES *bs, EFI_HANDLE device_handle,
                                   SHENG_BLS_CATALOG *cat)
{
    return sheng_bls_load_catalog_from_esp(bs, device_handle, cat, NULL);
}

/* 启动检查重新扫描完整目录，显示采样不能证明 ID 唯一。 */
static EFI_STATUS find_linux_entry(EFI_FILE_PROTOCOL *dir, const char *id, CHAR16 *filename)
{
    UINT64 storage[75];
    UINTN stem_len = str_len(id) - 5U;
    BOOLEAN found = FALSE;

    for (UINT32 i = 0; i <= 4096U; i++) {
        UINTN size = sizeof(storage);
        EFI_STATUS status = dir->Read(dir, &size, storage);
        if (EFI_ERROR(status)) {
            return status;
        }
        if (!size) {
            return found ? EFI_SUCCESS : EFI_NOT_FOUND;
        }
        if (size > sizeof(storage) || i == 4096U) {
            return EFI_BAD_BUFFER_SIZE;
        }

        const EFI_FILE_INFO *info = (const EFI_FILE_INFO *)storage;
        UINTN len;
        status = read_entry_name(info, size, &len);
        if (status == EFI_NOT_FOUND) {
            continue;
        }
        if (EFI_ERROR(status)) {
            return status;
        }
        UINTN j = 0;
        while (j < len && id[j] && info->FileName[j] < 0x80U &&
               ascii_lower((char)info->FileName[j]) == ascii_lower(id[j])) {
            j++;
        }
        /* systemd-boot 会去除计数后缀；所有可能冲突的变体均交给标准菜单。 */
        if (j == stem_len && info->FileName[j] == '+') {
            return EFI_ACCESS_DENIED;
        }
        if (j == len && !id[j]) {
            if (found) {
                return EFI_ACCESS_DENIED;
            }
            found = TRUE;
            for (UINTN k = 0; k <= len; k++) {
                filename[k] = info->FileName[k];
            }
        }
    }
    return EFI_BAD_BUFFER_SIZE;
}

static EFI_STATUS open_regular_file(EFI_FILE_PROTOCOL *dir, CHAR16 *path, BOOLEAN allow_empty,
                                    EFI_FILE_PROTOCOL **out, UINT64 *size)
{
    EFI_FILE_PROTOCOL *file = NULL;
    UINT64 storage[75];
    UINTN info_size = sizeof(storage);
    EFI_STATUS status = dir->Open(dir, &file, path, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(status) || !file) {
        return EFI_ERROR(status) ? status : EFI_NOT_FOUND;
    }
    if (!file->Read || !file->GetInfo || !file->Close) {
        status = EFI_UNSUPPORTED;
    } else {
        status = file->GetInfo(file, &EFI_FILE_INFO_GUID, &info_size, storage);
        if (!EFI_ERROR(status)) {
            const EFI_FILE_INFO *info = (const EFI_FILE_INFO *)storage;
            if (info_size < __builtin_offsetof(EFI_FILE_INFO, FileName) ||
                info_size > sizeof(storage) || info->Size > info_size ||
                info->Size < __builtin_offsetof(EFI_FILE_INFO, FileName) ||
                (!allow_empty && !info->FileSize) || (info->Attribute & EFI_FILE_DIRECTORY)) {
                status = EFI_LOAD_ERROR;
            } else {
                *out = file;
                *size = info->FileSize;
                return EFI_SUCCESS;
            }
        }
    }
    if (file->Close) {
        (VOID)file->Close(file);
    }
    return status;
}

static EFI_STATUS read_exact(EFI_FILE_PROTOCOL *file, VOID *buf, UINTN bytes)
{
    UINTN actual = bytes;
    EFI_STATUS status = file->Read(file, &actual, buf);
    return EFI_ERROR(status) ? status : actual == bytes ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

static UINT32 read_u32_le(const UINT8 *p)
{
    return (UINT32)p[0] | (UINT32)p[1] << 8 | (UINT32)p[2] << 16 | (UINT32)p[3] << 24;
}

static EFI_STATUS check_arm64_linux(EFI_FILE_PROTOCOL *file, UINT64 size)
{
    UINT8 image[64], pe[94];
    EFI_STATUS status = read_exact(file, image, sizeof(image));
    if (EFI_ERROR(status)) {
        return status;
    }
    UINT32 offset = read_u32_le(image + 60);
    /* ARM64 Image 文件头与 EFI 应用 PE 头均需存在，排除普通 AA64 EFI 应用。 */
    if (image[0] != 'M' || image[1] != 'Z' || read_u32_le(image + 56) != 0x644d5241U ||
        offset < sizeof(image) || (UINT64)offset + sizeof(pe) > size || !file->SetPosition) {
        return EFI_LOAD_ERROR;
    }
    status = file->SetPosition(file, offset);
    if (!EFI_ERROR(status)) {
        status = read_exact(file, pe, sizeof(pe));
    }
    if (EFI_ERROR(status)) {
        return status;
    }
    UINTN opt_size = pe[20] | (UINTN)pe[21] << 8;
    if (read_u32_le(pe) != 0x4550U || pe[4] != 0x64 || pe[5] != 0xaa ||
        !(pe[6] | pe[7]) || opt_size < 70U || (UINT64)offset + 24U + opt_size > size ||
        pe[24] != 0x0b || pe[25] != 0x02 || !read_u32_le(pe + 40) ||
        pe[92] != 10 || pe[93] != 0) {
        return EFI_LOAD_ERROR;
    }
    return EFI_SUCCESS;
}

typedef enum { LINUX_IMAGE, LINUX_INITRD, LINUX_DTB } LINUX_PAYLOAD;

static EFI_STATUS check_linux_payload(EFI_FILE_PROTOCOL *root, const char *value,
                                      UINTN len, LINUX_PAYLOAD kind)
{
    EFI_FILE_PROTOCOL *file = NULL;
    CHAR16 path[256];
    UINT64 size;
    if (len < 2 || len >= sizeof(path) / sizeof(path[0]) || value[0] != '/') {
        return EFI_INVALID_PARAMETER;
    }
    /* FAT 会折叠结尾的点，也支持短文件名别名；载荷只接受规范的绝对路径。 */
    for (UINTN i = 0; i < len; i++) {
        char c = value[i];
        if (c == '/') {
            if (value[i + 1] == '/' || value[i + 1] == '\0' || (i && value[i - 1] == '.')) {
                return EFI_INVALID_PARAMETER;
            }
            path[i] = '\\';
        } else if (is_id_char(c) || c == '+') {
            path[i] = (CHAR16)c;
        } else {
            return EFI_INVALID_PARAMETER;
        }
    }
    if (value[len - 1] == '.') {
        return EFI_INVALID_PARAMETER;
    }
    path[len] = 0;

    EFI_STATUS status = open_regular_file(root, path, FALSE, &file, &size);
    if (EFI_ERROR(status)) {
        return status;
    }
    if (kind == LINUX_IMAGE) {
        status = check_arm64_linux(file, size);
    } else {
        UINT8 header[40];
        status = read_exact(file, header, kind == LINUX_DTB ? sizeof(header) : 1);
        if (!EFI_ERROR(status) && kind == LINUX_DTB) {
            UINT32 total = (UINT32)header[4] << 24 | (UINT32)header[5] << 16 |
                           (UINT32)header[6] << 8 | header[7];
            if (read_u32_le(header) != 0xedfe0dd0U || total < sizeof(header) || total > size) {
                status = EFI_LOAD_ERROR;
            }
        }
    }
    (VOID)file->Close(file);
    return status;
}

static EFI_STATUS check_linux_config(EFI_FILE_PROTOCOL *root, const char *text, UINTN len,
                                     const char *id)
{
    enum {
        TITLE = 1U << 0, VERSION = 1U << 1, ARCH = 1U << 2, IMAGE = 1U << 3,
        INITRD = 1U << 4, DTB = 1U << 5, OPTIONS = 1U << 6,
        SORT_KEY = 1U << 7, MACHINE_ID = 1U << 8,
    };
    const UINT32 required = TITLE | VERSION | ARCH | IMAGE | INITRD | DTB | OPTIONS;
    UINT32 seen = 0;
    UINTN pos = 0;

    while (pos < len) {
        UINTN start = pos;
        while (pos < len && text[pos] != '\n') {
            UINT8 c = (UINT8)text[pos];
            if ((c < ' ' && c != '\t' && !(c == '\r' && pos + 1 < len && text[pos + 1] == '\n')) ||
                c >= 127) {
                return EFI_INVALID_PARAMETER;
            }
            pos++;
        }
        UINTN end = pos;
        pos += pos < len;
        while (start < end && is_space(text[start])) {
            start++;
        }
        if (start == end || text[start] == '#') {
            continue;
        }
        char key[32], val[256];
        UINTN val_len;
        if (!split_kv_line(text + start, end - start, key, sizeof(key),
                           val, sizeof(val), &val_len) || !val_len) {
            return EFI_INVALID_PARAMETER;
        }

        UINT32 field = 0;
        static const char *const keys[] = {
            "title", "version", "architecture", "linux", "initrd", "devicetree",
            "options", "sort-key", "machine-id",
        };
        for (UINTN i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
            if (str_eq(key, keys[i])) {
                field = 1U << i;
                break;
            }
        }
        if (!field || (seen & field & ~(INITRD | OPTIONS))) {
            return EFI_INVALID_PARAMETER;
        }
        seen |= field;
        if ((field == ARCH && (val_len != 4 || !str_ieq(val, "aa64"))) ||
            (field == SORT_KEY && (val_len >= sizeof(((SHENG_BLS_ENTRY *)0)->sort_key) ||
                                   !is_id(val) || is_nixos_id(id, val)))) {
            return EFI_UNSUPPORTED;
        }
        if (field & (IMAGE | INITRD | DTB)) {
            LINUX_PAYLOAD kind = field == IMAGE ? LINUX_IMAGE : field == INITRD ? LINUX_INITRD : LINUX_DTB;
            EFI_STATUS status = check_linux_payload(root, val, val_len, kind);
            if (EFI_ERROR(status)) {
                return status;
            }
        }
    }
    return (seen & required) == required ? EFI_SUCCESS : EFI_INVALID_PARAMETER;
}

EFI_STATUS sheng_bls_check_linux_entry(EFI_BOOT_SERVICES *bs, EFI_HANDLE device, const char *id)
{
    UINTN len = 0;
    if (!bs || !bs->HandleProtocol || !device || !id) {
        return EFI_INVALID_PARAMETER;
    }
    while (len < SHENG_BLS_ID_CAP && is_id_char(id[len])) {
        len++;
    }
    if (len <= 5 || len == SHENG_BLS_ID_CAP || id[len] ||
        id[0] == '.' || !str_iends_with(id, ".conf") || str_istarts_with(id, "auto-") ||
        is_nixos_id(id, "") || str_ieq(id, "sheng-boot-ui.conf")) {
        return EFI_INVALID_PARAMETER;
    }

    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = NULL;
    EFI_FILE_PROTOCOL *root = NULL, *dir = NULL, *file = NULL;
    CHAR16 filename[SHENG_BLS_ID_CAP];
    char text[BLS_TEXT_CAP];
    UINT64 text_size;
    EFI_STATUS status = bs->HandleProtocol(device, &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, (VOID **)&fs);
    if (EFI_ERROR(status) || !fs || !fs->OpenVolume) {
        return EFI_ERROR(status) ? status : EFI_UNSUPPORTED;
    }
    status = fs->OpenVolume(fs, &root);
    if (EFI_ERROR(status) || !root || !root->Close) {
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }
    status = root->Open ? root->Open(root, &dir, (CHAR16 *)L"\\loader\\entries", EFI_FILE_MODE_READ, 0)
                        : EFI_UNSUPPORTED;
    if (!EFI_ERROR(status)) {
        status = dir && dir->Open && dir->Read && dir->Close
            ? find_linux_entry(dir, id, filename) : EFI_DEVICE_ERROR;
    }
    if (!EFI_ERROR(status)) {
        status = open_regular_file(dir, filename, FALSE, &file, &text_size);
    }
    if (!EFI_ERROR(status)) {
        status = text_size >= sizeof(text) ? EFI_BAD_BUFFER_SIZE : read_exact(file, text, (UINTN)text_size);
        (VOID)file->Close(file);
    }
    if (!EFI_ERROR(status)) {
        status = check_linux_config(root, text, (UINTN)text_size, id);
    }
    if (dir && dir->Close) {
        (VOID)dir->Close(dir);
    }
    (VOID)root->Close(root);
    return status;
}
