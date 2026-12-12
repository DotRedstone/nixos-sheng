/* 主机回归：使用只读 UEFI 文件协议模拟 ESP 目录。 */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sheng_bls.h"

typedef struct {
    char name[260];
    const char *contents;
} FIXTURE;

static FIXTURE fixtures[128];
static UINTN fixture_count, dir_pos, text_pos;
static UINTN fault_pos = (UINTN)-1;
static EFI_STATUS fault;
static BOOLEAN malformed_record;
static unsigned allocations, open_count;
static const char *loader_conf, *text;
static EFI_FILE_PROTOCOL root, loader, entries, file;

static EFI_STATUS close_file(EFI_FILE_PROTOCOL *self)
{
    (void)self;
    assert(open_count > 0);
    open_count--;
    return EFI_SUCCESS;
}

static BOOLEAN name_matches(const CHAR16 *name, const char *ascii)
{
    while (*ascii && *name == (UINT8)*ascii) {
        ascii++;
        name++;
    }
    return !*ascii && !*name;
}

static EFI_STATUS open_file(EFI_FILE_PROTOCOL *self, EFI_FILE_PROTOCOL **out,
                            CHAR16 *name, UINT64 mode, UINT64 attrs)
{
    assert(mode == EFI_FILE_MODE_READ && attrs == 0);
    if (self == &root && name_matches(name, "loader")) {
        *out = &loader;
        open_count++;
        return EFI_SUCCESS;
    }
    if (self == &loader && name_matches(name, "entries")) {
        *out = &entries;
        dir_pos = 0;
        open_count++;
        return EFI_SUCCESS;
    }
    if (self == &loader && name_matches(name, "loader.conf") && loader_conf) {
        text = loader_conf;
    } else if (self == &entries && dir_pos && name_matches(name, fixtures[dir_pos - 1].name)) {
        text = fixtures[dir_pos - 1].contents;
    } else {
        return EFI_NOT_FOUND;
    }
    if (!text) {
        return EFI_DEVICE_ERROR;
    }
    *out = &file;
    text_pos = 0;
    open_count++;
    return EFI_SUCCESS;
}

static EFI_STATUS read_text(EFI_FILE_PROTOCOL *self, UINTN *size, VOID *data)
{
    assert(self == &file);
    UINTN remaining = strlen(text) - text_pos;
    if (remaining < *size) {
        *size = remaining;
    }
    memcpy(data, text + text_pos, *size);
    text_pos += *size;
    return EFI_SUCCESS;
}

static EFI_STATUS read_dir(EFI_FILE_PROTOCOL *self, UINTN *size, VOID *data)
{
    assert(self == &entries);
    if (dir_pos == fault_pos && EFI_ERROR(fault)) {
        *size = 8192;
        return fault;
    }
    if (dir_pos == fixture_count) {
        *size = 0;
        return EFI_SUCCESS;
    }
    const char *name = fixtures[dir_pos].name;
    UINTN name_size = strlen(name) + 1;
    UINTN record_size = offsetof(EFI_FILE_INFO, FileName) + name_size * sizeof(CHAR16);
    if (*size < record_size) {
        *size = record_size;
        return EFI_BUFFER_TOO_SMALL;
    }
    memset(data, 0, record_size);
    EFI_FILE_INFO *info = data;
    info->Size = record_size;
    for (UINTN i = 0; i < name_size; i++) {
        info->FileName[i] = (UINT8)name[i];
    }
    if (dir_pos == fault_pos && malformed_record) {
        info->FileName[name_size - 1] = 'X';
    }
    *size = record_size;
    dir_pos++;
    return EFI_SUCCESS;
}

static EFI_FILE_PROTOCOL root = {.Open = open_file, .Close = close_file};
static EFI_FILE_PROTOCOL loader = {.Open = open_file, .Close = close_file};
static EFI_FILE_PROTOCOL entries = {.Open = open_file, .Close = close_file, .Read = read_dir};
static EFI_FILE_PROTOCOL file = {.Close = close_file, .Read = read_text};

static EFI_STATUS open_volume(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *self, EFI_FILE_PROTOCOL **out)
{
    (void)self;
    *out = &root;
    open_count++;
    return EFI_SUCCESS;
}

static EFI_STATUS handle_protocol(EFI_HANDLE device, const EFI_GUID *guid, VOID **out)
{
    static EFI_SIMPLE_FILE_SYSTEM_PROTOCOL fs = {.OpenVolume = open_volume};
    assert(device == &root && !memcmp(guid, &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, sizeof(*guid)));
    *out = &fs;
    return EFI_SUCCESS;
}

static EFI_STATUS allocate_pool(UINT32 type, UINTN size, VOID **out)
{
    (void)type;
    (void)size;
    (void)out;
    allocations++;
    return EFI_OUT_OF_RESOURCES;
}

static EFI_BOOT_SERVICES boot_services = {
    .HandleProtocol = handle_protocol, .AllocatePool = allocate_pool,
};
static SHENG_BLS_CATALOG catalog;
static const char nixos[] = "title NixOS\nlinux /EFI/NixOS/sheng-test/linux\n";

static void add_fixture(const char *name, const char *contents)
{
    assert(fixture_count < sizeof(fixtures) / sizeof(fixtures[0]));
    FIXTURE *fixture = &fixtures[fixture_count++];
    assert(strlen(name) < sizeof(fixture->name));
    strcpy(fixture->name, name);
    fixture->contents = contents;
}

static void add_generation(unsigned generation)
{
    char name[96];
    snprintf(name, sizeof(name), "nixos-sheng-generation-%u.conf", generation);
    add_fixture(name, nixos);
}

static EFI_STATUS load(const char *config, SHENG_BLS_DISCOVERY *discovery)
{
    loader_conf = config;
    EFI_STATUS status = discovery ?
        sheng_bls_load_catalog_from_esp(&boot_services, &root, &catalog, discovery) :
        sheng_bls_load_from_esp(&boot_services, &root, &catalog);
    assert(allocations == 0 && open_count == 0);
    assert(status == catalog.scan_status);
    return status;
}

static void check_selection(int expected_idx)
{
    assert(catalog.default_nixos_idx == expected_idx);
    for (UINT32 i = 0; i < catalog.nixos_count; i++) {
        assert(catalog.nixos_entries[i].is_default == ((INT32)i == expected_idx));
    }
}

static void capacity_checks(void)
{
    for (unsigned i = 49; i > 0; i--) {
        add_generation(i);
    }
    assert(load("default NixOS-Sheng-Generation-1.conf\n", NULL) == EFI_SUCCESS);
    assert(dir_pos == 49 && catalog.nixos_total == 49 && catalog.nixos_count == SHENG_BLS_MAX_ENTRIES);
    check_selection(47);
    assert(catalog.nixos_entries[46].gen_num == 3);
    assert(catalog.nixos_entries[47].gen_num == 1);

    /* 同一组文件分别以倒序和置换顺序枚举，保留结果逐项一致。 */
    UINT64 expected[SHENG_BLS_MAX_ENTRIES];
    for (unsigned i = 0; i < SHENG_BLS_MAX_ENTRIES; i++) {
        expected[i] = catalog.nixos_entries[i].gen_num;
    }
    fixture_count = 0;
    for (unsigned i = 0; i < 49; i++) {
        add_generation((i * 23U) % 49U + 1U);
    }
    assert(load("default nixos-sheng-generation-1.conf\n", NULL) == EFI_SUCCESS);
    check_selection(47);
    for (unsigned i = 0; i < SHENG_BLS_MAX_ENTRIES; i++) {
        assert(catalog.nixos_entries[i].gen_num == expected[i]);
    }

    fixture_count = 0;
    for (unsigned i = 113; i > 0; i--) {
        add_generation(i);
    }
    assert(load("default NIXOS-*-generation-?*.conf\ntimeout 7\n", NULL) == EFI_SUCCESS);
    check_selection(0);
    assert(catalog.nixos_entries[0].gen_num == 113 && catalog.timeout_secs == 7);
    assert(load("default nixos-*-generation-?.conf\n", NULL) == EFI_SUCCESS);
    check_selection(47);
    assert(catalog.nixos_entries[47].gen_num == 9);

    assert(load(NULL, NULL) == EFI_SUCCESS);
    check_selection(-1);
    assert(catalog.nixos_entries[0].gen_num == 113 && catalog.nixos_entries[47].gen_num == 66);
    assert(load("default nixos-sheng-generation-114.conf\n", NULL) == EFI_SUCCESS);
    check_selection(-1);
    assert(load("default @saved\n", NULL) == EFI_SUCCESS);
    check_selection(-1);
    assert(load("default nixos-sheng-generation-11[23].conf\n", NULL) == EFI_SUCCESS);
    check_selection(-1);
}

static void multisystem_checks(void)
{
    static SHENG_BLS_ENTRY other[8];
    SHENG_BLS_DISCOVERY discovery = {.entries = other, .capacity = 8};
    fixture_count = 0;
    add_fixture("live.conf", "title Linux\nversion 1\nefi /EFI/Live/loader.efi\n");
    add_fixture("debian-9.conf",
                "title Linux\nversion 9\nsort-key debian\nlinux /EFI/Debian/9/linux\n");
    add_fixture("alpine.conf", "title Linux\nsort-key alpine\nlinux /EFI/Alpine/linux\n");
    add_fixture("debian-10.conf",
                "title Linux\nversion 10\nsort-key Debian\nlinux /EFI/Debian/10/linux\n");
    add_fixture("nixos-sheng-app.conf", "sort-key nixos-sheng\nefi /EFI/Live/loader.efi\n");
    add_fixture("nixos-sheng-foreign.conf", "architecture x64\nlinux /EFI/Other/linux\n");
    add_fixture("sheng-android-a.conf", "title Android A\nefi /EFI/sheng/android-a.efi\n");
    assert(load("default debian-10.conf\n", &discovery) == EFI_SUCCESS);
    assert(catalog.nixos_count == 0 && catalog.other_total == 7 && discovery.count == 7);
    assert(catalog.default_conflict);
    check_selection(-1);
    assert(!strcmp(other[0].filename, "alpine.conf"));
    assert(!strcmp(other[1].filename, "debian-10.conf"));
    assert(!strcmp(other[2].filename, "debian-9.conf"));
    assert(!strcmp(other[1].title, other[2].title));
    assert(!strcmp(other[1].version, "10") && !strcmp(other[2].version, "9"));
    assert(sheng_bls_system_id(&other[1]).kind == SHENG_BLS_SYSTEM_SORT_KEY);
    assert(!strcmp(sheng_bls_system_id(&other[1]).id, "Debian"));
    assert(!strcmp(sheng_bls_system_id(&other[2]).id, "debian"));
    assert(sheng_bls_system_id(&other[4]).kind == SHENG_BLS_SYSTEM_ENTRY_ID);
    assert(!strcmp(sheng_bls_system_id(&other[4]).id, "live.conf"));
    assert(!strcmp(other[4].efi_path, "/EFI/Live/loader.efi"));
    for (unsigned i = 0; i < discovery.count; i++) {
        assert(!other[i].is_nixos && !other[i].is_default);
    }

    discovery.capacity = 2;
    add_generation(99);
    add_fixture("nixos-generation-99-alt.conf", nixos);
    assert(load("default *.conf\n", &discovery) == EFI_SUCCESS);
    assert(catalog.nixos_count == 2 && catalog.other_total == 7 && discovery.count == 2);
    assert(catalog.default_conflict);
    check_selection(-1);
    assert(!strcmp(catalog.nixos_entries[0].filename, "nixos-sheng-generation-99.conf"));
    assert(!strcmp(catalog.nixos_entries[1].filename, "nixos-generation-99-alt.conf"));
    assert(sheng_bls_system_id(&catalog.nixos_entries[1]).kind == SHENG_BLS_SYSTEM_NIXOS);
    assert(!strcmp(other[0].filename, "alpine.conf") && !strcmp(other[1].filename, "debian-10.conf"));
    assert(load("default nixos-generation-99-alt.conf\n", NULL) == EFI_SUCCESS);
    check_selection(1);
    assert(catalog.other_total == 7);
}

static void error_checks(void)
{
    fixture_count = 0;
    static const char exact[] = "default nixos-sheng-generation-24.conf\n";
    add_generation(24);
    add_fixture(".hidden.conf", nixos);
    add_fixture("menu.conf", "efi /EFI/sheng/sheng-boot-ui.efi\n");
    add_fixture("nixos-sheng-no-linux.conf", "version 5\nlinux\n");
    add_fixture("nixos-sheng-mixed.conf", "linux /linux\nefi /efi.efi\n");
    assert(load(exact, NULL) == EFI_SUCCESS);
    assert(catalog.nixos_count == 1 && catalog.skipped_count == 3);
    check_selection(0);
    assert(load("default menu.conf\n", NULL) == EFI_SUCCESS);
    check_selection(-1);
    assert(load("default nixos-sheng*.conf\n", NULL) == EFI_SUCCESS);
    assert(catalog.default_conflict);
    check_selection(-1);

    fault_pos = 1;
    fault = EFI_OUT_OF_RESOURCES;
    assert(load(exact, NULL) == EFI_OUT_OF_RESOURCES);
    assert(catalog.esp_ok && catalog.nixos_count == 1);
    check_selection(-1);
    fault = EFI_BUFFER_TOO_SMALL;
    assert(load(exact, NULL) == EFI_BUFFER_TOO_SMALL);
    check_selection(-1);
    fault = EFI_SUCCESS;
    malformed_record = TRUE;
    assert(load(exact, NULL) == EFI_DEVICE_ERROR);
    assert(catalog.nixos_count == 1 && catalog.skipped_count == 4);
    check_selection(-1);
    malformed_record = FALSE;
    fault_pos = (UINTN)-1;

    add_fixture("unreadable.conf", NULL);
    assert(load(exact, NULL) == EFI_DEVICE_ERROR);
    check_selection(-1);
    fixture_count--;
    char oversized[2049];
    memset(oversized, 'x', sizeof(oversized) - 1);
    oversized[sizeof(oversized) - 1] = 0;
    add_fixture("oversized.conf", oversized);
    assert(load(exact, NULL) == EFI_BAD_BUFFER_SIZE);
    assert(catalog.nixos_count == 1);
    check_selection(-1);
    fixture_count--;

    char long_id[256];
    memset(long_id, 'x', sizeof(long_id));
    memcpy(long_id + sizeof(long_id) - sizeof(".conf"), ".conf", sizeof(".conf"));
    add_fixture(long_id, nixos);
    assert(load(exact, NULL) == EFI_UNSUPPORTED);
    check_selection(-1);
    fixture_count--;
    add_fixture("nixos-sheng-generation-99+0-1.conf", nixos);
    assert(load(exact, NULL) == EFI_UNSUPPORTED);
    check_selection(-1);
    fixture_count--;

    assert(load(oversized, NULL) == EFI_BAD_BUFFER_SIZE);
    check_selection(-1);
    SHENG_BLS_ENTRY entry;
    static const char embedded[] = "linux /linux\0\nefi /also.efi\n";
    assert(!sheng_bls_parse_entry_buf(&entry, "nixos-sheng-broken.conf",
                                     embedded, sizeof(embedded) - 1));
    static const char overflow[] = "version 18446744073709551616\nlinux /linux\n";
    assert(sheng_bls_parse_entry_buf(&entry, "nixos-sheng-generation-18446744073709551616.conf",
                                    overflow, sizeof(overflow) - 1));
    assert(!entry.has_gen_num);
}

int main(void)
{
    capacity_checks();
    multisystem_checks();
    error_checks();
    puts("BLS catalog checks passed (49/113 entries, multi-system metadata, degraded scan)");
    return EXIT_SUCCESS;
}
