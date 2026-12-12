/* 模拟同一 ESP 上 53 条顺序枚举的配置，精确默认项排在第 52 个。 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "sheng_bls.h"

static EFI_FILE_PROTOCOL root, loader, entries, config, entry;
static unsigned cursor, entry_reads;
static const char *loader_text;

static EFI_STATUS close_file(EFI_FILE_PROTOCOL *file)
{
    (void)file;
    return EFI_SUCCESS;
}

static EFI_STATUS open_file(EFI_FILE_PROTOCOL *parent, EFI_FILE_PROTOCOL **out, CHAR16 *name,
                            UINT64 mode, UINT64 attr)
{
    assert(mode == EFI_FILE_MODE_READ && attr == 0);
    if (parent == &root) *out = &loader;
    else if (parent == &loader) *out = name[0] == 'l' ? &config : &entries;
    else {
        assert(parent == &entries);
        *out = &entry;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS read_file(EFI_FILE_PROTOCOL *file, UINTN *size, void *data)
{
    if (file == &entries) {
        if (cursor == 53) {
            *size = 0;
            return EFI_SUCCESS;
        }
        char name[64];
        snprintf(name, sizeof(name), "nixos-sheng-generation-%u.conf", ++cursor);
        EFI_FILE_INFO *info = data;
        memset(info, 0, *size);
        for (size_t i = 0; name[i]; i++) info->FileName[i] = (CHAR16)name[i];
    } else {
        const char *text = loader_text;
        if (file == &entry) {
            entry_reads++;
            text = "title NixOS\nlinux /EFI/NixOS/linux\n";
        }
        assert(strlen(text) < *size);
        *size = strlen(text);
        memcpy(data, text, *size);
    }
    return EFI_SUCCESS;
}

static EFI_STATUS open_volume(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs, EFI_FILE_PROTOCOL **out)
{
    (void)fs;
    *out = &root;
    return EFI_SUCCESS;
}

static EFI_STATUS handle(EFI_HANDLE device, const EFI_GUID *guid, void **out)
{
    static EFI_SIMPLE_FILE_SYSTEM_PROTOCOL fs = {.OpenVolume=open_volume};
    (void)device;
    assert(!memcmp(guid, &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, sizeof(*guid)));
    *out = &fs;
    return EFI_SUCCESS;
}

static void scan(const char *text, unsigned expected_reads, const char *expected_default)
{
    EFI_BOOT_SERVICES bs = {.HandleProtocol=handle};
    SHENG_BLS_CATALOG cat;
    cursor = entry_reads = 0;
    loader_text = text;
    assert(sheng_bls_load_from_esp(&bs, &root, &cat) == EFI_SUCCESS);
    assert(cursor == 53 && entry_reads == expected_reads);
    assert(cat.nixos_count == SHENG_BLS_MAX_ENTRIES && cat.catalog_limited);
    if (expected_default) {
        assert(cat.default_nixos_idx >= 0);
        assert(!strcmp(cat.nixos_entries[cat.default_nixos_idx].filename, expected_default));
    } else {
        assert(cat.default_nixos_idx == -1);
    }
}

int main(void)
{
    root = loader = entries = config = entry =
        (EFI_FILE_PROTOCOL){.Open=open_file, .Read=read_file, .Close=close_file};
    scan("default nixos-sheng-generation-52.conf\n", 49, "nixos-sheng-generation-52.conf");
    scan("default nixos-sheng-generation-7.conf\n", 48, "nixos-sheng-generation-7.conf");
    scan("default nixos-sheng-generation-*.conf\n", 48, NULL);
    puts("Passed bounded ESP catalog, late exact default and wildcard delegation checks");
    return 0;
}
