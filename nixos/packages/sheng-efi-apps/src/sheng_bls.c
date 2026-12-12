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
    BOOLEAN arch_ok = TRUE;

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
                arch_ok = str_ieq(val, "aa64");
            } else if (str_ieq(key, "uki") || str_ieq(key, "uki-url")) {
                return FALSE;
            } else if (str_ieq(key, "linux") || str_ieq(key, "efi")) {
                if (val_len < 2 || val_len >= sizeof(val) || (val[0] != '/' && val[0] != '\\')) {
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

    out->is_nixos = has_linux && arch_ok &&
        (str_istarts_with(filename, "nixos-sheng-") ||
         str_istarts_with(filename, "nixos-generation-") ||
         str_ieq(out->sort_key, "nixos-sheng") ||
         str_ieq(out->sort_key, "nixos-sheng-generation"));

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
static EFI_STATUS read_small_file(
    EFI_FILE_PROTOCOL *dir,
    CHAR16 *name,
    char *buf,
    UINTN buf_cap,
    UINTN *out_len)
{
    EFI_FILE_PROTOCOL *file = NULL;
    EFI_STATUS status;
    UINTN to_read = buf_cap;

    status = dir->Open(dir, &file, name, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(status) || !file) {
        return EFI_ERROR(status) ? status : EFI_NOT_FOUND;
    }

    status = file->Read ? file->Read(file, &to_read, buf) : EFI_UNSUPPORTED;
    if (file->Close) {
        file->Close(file);
    }
    if (EFI_ERROR(status)) {
        return status;
    }
    /* 缓冲区读满时无法区分恰好读完和文件还有内容，统一交给标准引导器。 */
    if (to_read >= buf_cap) {
        return EFI_BAD_BUFFER_SIZE;
    }
    *out_len = to_read;
    return EFI_SUCCESS;
}

/* EFI_NOT_FOUND 表示无需解析的目录项，其他错误表示扫描不完整。 */
static EFI_STATUS read_entry_id(EFI_FILE_INFO *info, UINTN size, char *id, UINTN cap)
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
    if (len >= cap) {
        return EFI_UNSUPPORTED;
    }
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
    char text_buf[2048];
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
