/* 主机回归：使用只读 UEFI 文件协议模拟 ESP 目录。 */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sheng_bls.h"
#include "sheng_boot.h"

extern EFI_STATUS efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st);

typedef struct {
    char name[260];
    const char *contents;
} FIXTURE;

static FIXTURE fixtures[4097];
static UINTN fixture_count, dir_pos, text_pos, file_size;
static UINTN fault_pos = (UINTN)-1;
static EFI_STATUS fault;
static BOOLEAN malformed_record;
static const char *probe;
static const char *sidecar;
static UINTN probe_size, sidecar_size;
static BOOLEAN probe_dir, sidecar_dir;
static unsigned allocations, open_count;
static const char *loader_conf, *text;
static EFI_FILE_PROTOCOL root, loader, entries, file;
static UINT8 linux_image[512], dtb[40], manager_image[512];
static UINTN initrd_size = 1;
static BOOLEAN missing_initrd, short_read, dtb_directory;
static const char *short_text;

static EFI_STATUS opened(EFI_FILE_PROTOCOL **out, const void *data, UINTN size)
{
    if (!data) {
        return EFI_DEVICE_ERROR;
    }
    text = data;
    file_size = size;
    text_pos = 0;
    *out = &file;
    open_count++;
    return EFI_SUCCESS;
}

static EFI_STATUS opened_text(EFI_FILE_PROTOCOL **out, const char *data)
{
    return opened(out, data, data ? strlen(data) : 0);
}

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
    if (self == &root && name_matches(name, "\\SHENG\\UNIXNU-UEFI.bin"))
        return opened(out, probe, probe_size);
    if (self == &root && name_matches(name, "\\SHENG\\UNIXNU-UEFI.sha256"))
        return opened(out, sidecar, sidecar_size);
    if (self == &root && name_matches(name, "loader")) {
        *out = &loader;
        open_count++;
        return EFI_SUCCESS;
    }
    if ((self == &loader && name_matches(name, "entries")) ||
        (self == &root && name_matches(name, "\\loader\\entries"))) {
        *out = &entries;
        dir_pos = 0;
        open_count++;
        return EFI_SUCCESS;
    }
    if (self == &loader && name_matches(name, "loader.conf") && loader_conf) {
        return opened_text(out, loader_conf);
    }
    if (self == &entries) {
        for (UINTN i = 0; i < fixture_count; i++) {
            if (name_matches(name, fixtures[i].name)) {
                return opened_text(out, fixtures[i].contents);
            }
        }
    }
    if (self == &root) {
        if (name_matches(name, "\\EFI\\Debian\\linux")) {
            return opened(out, linux_image, sizeof(linux_image));
        }
        if (name_matches(name, "\\EFI\\Debian\\sheng.dtb")) {
            return opened(out, dtb, sizeof(dtb));
        }
        if (name_matches(name, "\\EFI\\Debian\\first.img") ||
            (!missing_initrd && name_matches(name, "\\EFI\\Debian\\initrd.img"))) {
            return opened(out, "i", initrd_size);
        }
        if (name_matches(name, "\\EFI\\BOOT\\BOOTAA64.EFI")) {
            return opened(out, manager_image, sizeof(manager_image));
        }
    }
    return EFI_NOT_FOUND;
}

static EFI_STATUS read_text(EFI_FILE_PROTOCOL *self, UINTN *size, VOID *data)
{
    assert(self == &file);
    UINTN remaining = file_size - text_pos;
    if (remaining < *size) {
        *size = remaining;
    }
    if (short_read && *size && text == (const char *)linux_image) {
        (*size)--;
    }
    if (text == short_text && *size >= 5) *size -= 5;
    memcpy(data, text + text_pos, *size);
    text_pos += *size;
    return EFI_SUCCESS;
}

static EFI_STATUS seek(EFI_FILE_PROTOCOL *self, UINT64 position)
{
    assert(self == &file && position <= file_size);
    text_pos = position;
    return EFI_SUCCESS;
}

static EFI_STATUS get_info(EFI_FILE_PROTOCOL *self, const EFI_GUID *guid, UINTN *size, VOID *data)
{
    assert(self == &file && *size >= sizeof(EFI_FILE_INFO));
    assert(!memcmp(guid, &EFI_FILE_INFO_GUID, sizeof(*guid)));
    *size = sizeof(EFI_FILE_INFO);
    memset(data, 0, *size);
    EFI_FILE_INFO *info = data;
    info->Size = *size;
    info->FileSize = file_size;
    info->Attribute = (probe_dir && text == probe) || (sidecar_dir && text == sidecar) ||
                      (dtb_directory && text == (const char *)dtb) ? EFI_FILE_DIRECTORY : 0;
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
static EFI_FILE_PROTOCOL file = {
    .Close = close_file, .Read = read_text, .GetInfo = get_info, .SetPosition = seek,
};

static int image_handle, child_handle;
static EFI_LOADED_IMAGE_PROTOCOL loaded_self = {.DeviceHandle = &root};
static EFI_LOADED_IMAGE_PROTOCOL loaded_child = {.DeviceHandle = &root};
static UINT8 device_path[] = {1, 1, 4, 0, 0x7f, 0xff, 4, 0};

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
    if (device == &root && !memcmp(guid, &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, sizeof(*guid))) {
        *out = &fs;
        return EFI_SUCCESS;
    }
    if (!memcmp(guid, &EFI_LOADED_IMAGE_PROTOCOL_GUID, sizeof(*guid))) {
        assert(device == &image_handle || device == &child_handle);
        *out = device == &image_handle ? &loaded_self : &loaded_child;
        return EFI_SUCCESS;
    }
    if (device == &root && !memcmp(guid, &EFI_DEVICE_PATH_PROTOCOL_GUID, sizeof(*guid))) {
        *out = device_path;
        return EFI_SUCCESS;
    }
    return EFI_NOT_FOUND;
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
        assert(!other[i].is_nixos && other[i].is_default == (i == 1));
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
    short_text = "default nixos-sheng-generation-24.conf.bak\n";
    assert(load(short_text, NULL) == EFI_DEVICE_ERROR);
    check_selection(-1);
    short_text = nixos;
    assert(load(exact, NULL) == EFI_DEVICE_ERROR && !catalog.nixos_count);
    check_selection(-1);
    short_text = NULL;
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

static const char debian_id[] = "debian-sheng-1.conf";
#define DEBIAN_FIELDS \
    "title Debian (Sheng)\r\nversion 1\r\nsort-key debian-sheng\r\n" \
    "linux /EFI/Debian/linux\r\ninitrd /EFI/Debian/first.img\r\n" \
    "initrd /EFI/Debian/initrd.img\r\ndevicetree /EFI/Debian/sheng.dtb\r\n" \
    "options console=tty0 root=PARTUUID=00000000-0000-4000-8000-000000000001 ro\r\n"
static const char debian[] = DEBIAN_FIELDS "architecture aa64\r\noptions loglevel=7";

static void make_pe(UINT8 *data)
{
    memcpy(data, "MZ", 2);
    data[60] = 64;
    memcpy(data + 64, "PE\0\0\x64\xaa\x01", 7);
    data[84] = 112;
    memcpy(data + 88, "\x0b\x02", 2);
    data[104] = 1;
    data[156] = 10;
}

static EFI_STATUS check_linux(const char *id, const char *conf)
{
    fixtures[0].contents = conf;
    EFI_STATUS status = sheng_bls_check_linux_entry(&boot_services, &root, id);
    assert(!open_count);
    return status;
}

static void linux_checks(void)
{
    make_pe(linux_image);
    memcpy(linux_image + 56, "ARM\x64", 4);
    memcpy(dtb, "\xd0\x0d\xfe\xed\0\0\0\x28", 8);

    fixture_count = 0;
    add_fixture(debian_id, debian);
    assert(check_linux("DEBIAN-SHENG-1.CONF", debian) == EFI_SUCCESS);
    assert(check_linux("missing.conf", debian) == EFI_NOT_FOUND);
    assert(check_linux("debian-*.conf", debian) == EFI_INVALID_PARAMETER);
    assert(check_linux("debian-sheng-1+2.conf", debian) == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "architecture x64") == EFI_UNSUPPORTED);
    assert(check_linux(debian_id, DEBIAN_FIELDS) == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "ARCHITECTURE aa64") == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "architecture aa64\nlinux /bad") == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "architecture aa64\nuki /bad") == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "architecture aa64\nefi /bad") == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "architecture aa64\ninitrd /EFI/../test") == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "architecture aa64\ninitrd /EFI//test") == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "architecture aa64\ninitrd /EFI/BOOT~1") == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "architecture aa64\ninitrd /EFI\\test") == EFI_INVALID_PARAMETER);
    assert(check_linux(debian_id, DEBIAN_FIELDS "architecture aa64\noptions") == EFI_INVALID_PARAMETER);

    char oversized[2049];
    memset(oversized, 'x', sizeof(oversized) - 1);
    oversized[sizeof(oversized) - 1] = 0;
    assert(check_linux(debian_id, oversized) == EFI_BAD_BUFFER_SIZE);
    memcpy(oversized + 90, ".conf", 6);
    assert(check_linux(oversized, debian) == EFI_NOT_FOUND); /* 95 字节 ID 完整查找。 */
    memcpy(oversized + 91, ".conf", 6);
    assert(check_linux(oversized, debian) == EFI_INVALID_PARAMETER);

    missing_initrd = TRUE;
    assert(check_linux(debian_id, debian) == EFI_NOT_FOUND);
    missing_initrd = FALSE;
    initrd_size = 0;
    assert(check_linux(debian_id, debian) == EFI_LOAD_ERROR);
    initrd_size = 1;
    dtb_directory = TRUE;
    assert(check_linux(debian_id, debian) == EFI_LOAD_ERROR);
    dtb_directory = FALSE;
    dtb[7]++;
    assert(check_linux(debian_id, debian) == EFI_LOAD_ERROR);
    dtb[7]--;
    linux_image[56] = 0;
    assert(check_linux(debian_id, debian) == EFI_LOAD_ERROR);
    linux_image[56] = 'A';
    linux_image[69] = 0x86;
    assert(check_linux(debian_id, debian) == EFI_LOAD_ERROR);
    linux_image[69] = 0xaa;
    short_read = TRUE;
    assert(check_linux(debian_id, debian) == EFI_DEVICE_ERROR);
    short_read = FALSE;

    for (UINTN i = 1; i < 4096; i++) {
        add_fixture("unrelated.conf", nixos);
    }
    assert(check_linux(debian_id, debian) == EFI_SUCCESS);
    add_fixture("overflow.conf", nixos);
    assert(check_linux(debian_id, debian) == EFI_BAD_BUFFER_SIZE);
    fixture_count = 100;
    add_fixture("DEBIAN-SHENG-1.CONF", "broken");
    assert(check_linux(debian_id, debian) == EFI_ACCESS_DENIED);
    fixture_count--;
    add_fixture("debian-sheng-1+3-0.conf", nixos);
    assert(check_linux(debian_id, debian) == EFI_ACCESS_DENIED);
    fixture_count--;
    fault_pos = 99;
    fault = EFI_DEVICE_ERROR;
    assert(check_linux(debian_id, debian) == EFI_DEVICE_ERROR);
    fault = EFI_SUCCESS;
    fault_pos = (UINTN)-1;
    fixture_count = 1;
}

static EFI_GUID installed_guard;
static BOOLEAN guard_active, oneshot_active, pending_sysfail, secure_boot, consume_oneshot, timeout_active;
static const char *selected_for_boot;
static BOOLEAN arm_loses_status;
static EFI_STATUS load_status, start_status, set_status, clear_status;
static UINTN allocations_live, loads, starts, unloads, arms, clears;
static EFI_RUNTIME_SERVICES runtime;
static EFI_SYSTEM_TABLE systab = {.BootServices = &boot_services, .RuntimeServices = &runtime};

static EFI_STATUS allocate_for_boot(UINT32 type, UINTN size, VOID **out)
{
    (void)type;
    *out = malloc(size);
    assert(*out);
    allocations_live++;
    return EFI_SUCCESS;
}

static EFI_STATUS free_for_boot(VOID *buffer)
{
    assert(allocations_live-- > 0);
    free(buffer);
    return EFI_SUCCESS;
}

static EFI_STATUS load_manager(BOOLEAN policy, EFI_HANDLE parent, VOID *path, VOID *source,
                               UINTN length, EFI_HANDLE *child)
{
    assert(!policy && parent == &image_handle && !oneshot_active);
    assert(path && !memcmp(path, device_path, 4));
    assert(!memcmp((UINT8 *)path + 8, L"\\EFI\\BOOT\\BOOTAA64.EFI", sizeof(L"\\EFI\\BOOT\\BOOTAA64.EFI")));
    assert(length == sizeof(manager_image) && !memcmp(source, manager_image, length));
    loads++;
    if (!EFI_ERROR(load_status) || load_status == EFI_SECURITY_VIOLATION) {
        *child = &child_handle;
    }
    return load_status;
}

static EFI_STATUS start_manager(EFI_HANDLE child, UINTN *size, CHAR16 **data)
{
    assert(child == &child_handle && !size && !data);
    assert(oneshot_active && guard_active && timeout_active);
    starts++;
    if (consume_oneshot) {
        oneshot_active = FALSE;
    }
    assert(efi_main(child, &systab) == EFI_ABORTED);
    return start_status;
}

static EFI_STATUS unload_manager(EFI_HANDLE child)
{
    assert(child == &child_handle && !guard_active);
    unloads++;
    return EFI_SUCCESS;
}

static EFI_STATUS install_guard(EFI_HANDLE *handle, const EFI_GUID *guid, UINT32 type, VOID *interface)
{
    assert(*handle == &image_handle && type == 0 && !interface && !guard_active);
    installed_guard = *guid;
    guard_active = TRUE;
    return EFI_SUCCESS;
}

static EFI_STATUS remove_guard(EFI_HANDLE handle, const EFI_GUID *guid, VOID *interface)
{
    assert(guard_active && handle == &image_handle && !interface);
    assert(!memcmp(guid, &installed_guard, sizeof(*guid)));
    guard_active = FALSE;
    return EFI_SUCCESS;
}

static EFI_STATUS locate_guard(const EFI_GUID *guid, VOID *unused, VOID **interface)
{
    (void)unused;
    *interface = NULL;
    return guard_active && !memcmp(guid, &installed_guard, sizeof(*guid)) ? EFI_SUCCESS : EFI_NOT_FOUND;
}

static EFI_STATUS get_variable(CHAR16 *name, const EFI_GUID *guid, UINT32 *attrs, UINTN *size, VOID *data)
{
    assert(!attrs);
    if (name_matches(name, "SecureBoot")) {
        assert(*size == 1 && data);
        *(UINT8 *)data = secure_boot;
        return EFI_SUCCESS;
    }
    assert(!memcmp(guid, &EFI_LOADER_GUID, sizeof(*guid)));
    if (name_matches(name, "LoaderConfigTimeout") || name_matches(name, "LoaderConfigTimeoutOneShot")) {
        return EFI_NOT_FOUND;
    }
    assert(!*size && !data);
    if (name_matches(name, "LoaderEntryOneShot")) {
        return oneshot_active ? EFI_BUFFER_TOO_SMALL : EFI_NOT_FOUND;
    }
    assert(name_matches(name, "LoaderEntrySysFail"));
    return pending_sysfail ? EFI_BUFFER_TOO_SMALL : EFI_NOT_FOUND;
}

static EFI_STATUS set_variable(CHAR16 *name, const EFI_GUID *guid, UINT32 attrs, UINTN size, const VOID *data)
{
    assert(guard_active);
    if (name_matches(name, "LoaderConfigTimeout")) {
        assert(oneshot_active || !size);
        if (size) assert(name_matches(data, "menu-disabled"));
        timeout_active = size != 0;
        return EFI_SUCCESS;
    }
    assert(name_matches(name, "LoaderEntryOneShot"));
    assert(!memcmp(guid, &EFI_LOADER_GUID, sizeof(*guid)));
    if (!size) {
        assert(!attrs && !data);
        clears++;
        if (EFI_ERROR(clear_status)) {
            return clear_status;
        }
        EFI_STATUS status = oneshot_active ? EFI_SUCCESS : EFI_NOT_FOUND;
        oneshot_active = FALSE;
        return status;
    }
    assert(!oneshot_active && size == sizeof(debian_id) * sizeof(CHAR16));
    assert(attrs == (EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS));
    assert(name_matches(data, selected_for_boot));
    arms++;
    if (!EFI_ERROR(set_status) || arm_loses_status) {
        oneshot_active = TRUE;
    }
    return set_status;
}

static BOOLEAN extra_volume;

static EFI_STATUS locate_volumes(UINT32 search, const EFI_GUID *guid, VOID *key,
                                 UINTN *count, EFI_HANDLE **volumes)
{
    assert(search == ByProtocol && !key);
    assert(!memcmp(guid, &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, sizeof(*guid)));
    *count = extra_volume ? 2 : 1;
    EFI_STATUS status = allocate_for_boot(EfiBootServicesData, *count * sizeof(**volumes), (VOID **)volumes);
    assert(status == EFI_SUCCESS);
    (*volumes)[0] = &root;
    if (extra_volume) (*volumes)[1] = &child_handle;
    return EFI_SUCCESS;
}

static EFI_STATUS boot_linux(const char *selected)
{
    selected_for_boot = selected;
    EFI_STATUS status = sheng_boot_linux_once(&systab, &image_handle, selected);
    assert(!allocations_live && !guard_active && !open_count && !timeout_active);
    return status;
}

static void linux_handoff_checks(void)
{
    boot_services.AllocatePool = allocate_for_boot;
    boot_services.FreePool = free_for_boot;
    boot_services.LoadImage = load_manager;
    boot_services.StartImage = start_manager;
    boot_services.UnloadImage = unload_manager;
    boot_services.InstallProtocolInterface = install_guard;
    boot_services.UninstallProtocolInterface = remove_guard;
    boot_services.LocateProtocol = locate_guard;
    boot_services.LocateHandleBuffer = locate_volumes;
    runtime.GetVariable = get_variable;
    runtime.SetVariable = set_variable;
    make_pe(manager_image);
    memcpy(manager_image + 200, ".sdmagic", 8);
    manager_image[216] = 64;
    manager_image[221] = 1;
    static const char manager_marker[] = "#### LoaderInfo: systemd-boot 260.1 ####";
    memcpy(manager_image + 256, manager_marker, sizeof(manager_marker));

    assert(boot_linux(NULL) == EFI_INVALID_PARAMETER);
    assert(boot_linux("debian-*.conf") == EFI_INVALID_PARAMETER);
    extra_volume = TRUE;
    assert(boot_linux(debian_id) == EFI_ACCESS_DENIED);
    extra_volume = FALSE;
    oneshot_active = TRUE;
    assert(boot_linux(debian_id) == EFI_ACCESS_DENIED && oneshot_active);
    oneshot_active = FALSE;
    pending_sysfail = TRUE;
    assert(boot_linux(debian_id) == EFI_ACCESS_DENIED);
    pending_sysfail = FALSE;
    secure_boot = TRUE;
    assert(boot_linux(debian_id) == EFI_SECURITY_VIOLATION);
    secure_boot = FALSE;
    missing_initrd = TRUE;
    assert(boot_linux(debian_id) == EFI_NOT_FOUND);
    missing_initrd = FALSE;
    manager_image[256] = 'X';
    assert(boot_linux(debian_id) == EFI_LOAD_ERROR);
    manager_image[256] = '#';
    assert(!loads && !unloads && !starts && !arms && !clears);

    load_status = EFI_NOT_FOUND;
    assert(boot_linux(debian_id) == EFI_NOT_FOUND);
    load_status = EFI_SECURITY_VIOLATION;
    assert(boot_linux(debian_id) == EFI_SECURITY_VIOLATION);
    assert(loads == 2 && unloads == 1 && !arms && !starts && !clears);
    load_status = EFI_SUCCESS;
    loaded_child.DeviceHandle = &entries;
    assert(boot_linux(debian_id) == EFI_LOAD_ERROR);
    loaded_child.DeviceHandle = &root;
    set_status = EFI_WRITE_PROTECTED;
    arm_loses_status = TRUE;
    assert(boot_linux(debian_id) == EFI_WRITE_PROTECTED && !oneshot_active);
    assert(loads == 4 && unloads == 3 && arms == 1 && !starts && clears == 1);

    set_status = EFI_SUCCESS;
    arm_loses_status = FALSE;
    start_status = EFI_DEVICE_ERROR;
    assert(boot_linux(debian_id) == EFI_DEVICE_ERROR && !oneshot_active);
    consume_oneshot = TRUE;
    start_status = EFI_SUCCESS;
    assert(boot_linux("DEBIAN-SHENG-1.CONF") == EFI_ABORTED && !oneshot_active);
    assert(loads == 6 && unloads == 5 && arms == 3 && starts == 2 && clears == 3);
    clear_status = EFI_WRITE_PROTECTED;
    assert(boot_linux(debian_id) == EFI_WRITE_PROTECTED);
}

int main(void)
{
    SHENG_BLS_DISCOVERY discovery = {0};
    probe = "image";
    probe_size = 0x3000c0;
    assert(load("", &discovery) == EFI_SUCCESS && catalog.unixnu_present && !catalog.unixnu_ready);
    sidecar = "digest";
    for (sidecar_size = 31; sidecar_size <= 33; sidecar_size++) {
        assert(load("", &discovery) == EFI_SUCCESS && catalog.unixnu_ready == (sidecar_size == 32));
    }
    sidecar_size = 32;
    sidecar_dir = TRUE;
    assert(load("", &discovery) == EFI_SUCCESS && !catalog.unixnu_ready);
    sidecar_dir = FALSE;
    for (probe_size = 0x3000bf; probe_size <= 0x3000c1; probe_size++) {
        assert(load("", &discovery) == EFI_SUCCESS && catalog.unixnu_ready == (probe_size == 0x3000c0));
    }
    probe_size = 0x3000c0;
    probe_dir = TRUE;
    assert(load("", &discovery) == EFI_SUCCESS && !catalog.unixnu_present);
    probe_dir = FALSE;
    probe_size = 0;
    assert(load("", &discovery) == EFI_SUCCESS && !catalog.unixnu_present);
    probe = NULL;
    assert(load("", &discovery) == EFI_SUCCESS && !catalog.unixnu_present);
    capacity_checks();
    multisystem_checks();
    error_checks();
    linux_checks();
    linux_handoff_checks();
    puts("BLS catalog and community Linux handoff checks passed");
    return EXIT_SUCCESS;
}
