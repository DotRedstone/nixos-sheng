/*
 * MD3 Expressive Harmony touch-friendly graphical UEFI boot shell (sheng-boot-ui.efi)
 * for Xiaomi Pad 6S Pro (sheng).
 *
 * Guarantees:
 * - Disables the 5-minute UEFI watchdog timer immediately at entry.
 * - Never calls SetMode(), ClearScreen(), or ConOut->OutputString().
 * - Dynamically queries GOP QueryMode geometry/stride (no hardcoded stride).
 * - Renders only dirty rectangles via GOP Blt (EfiBltBufferToVideo / EfiBltVideoFill).
 * - Supports both 3-button navigation (Vol+/Vol-/Power) and EFI_ABSOLUTE_POINTER_PROTOCOL
 *   touchscreen tap hit-testing.
 * - Boots NixOS generations via non-persistent LoaderEntryOneShot + LoadImage/StartImage
 *   of /EFI/BOOT/BOOTAA64.EFI; hands off Android A via Phase 1 0010
 *   ShengOneShotTarget (with nested /SHENG/NEXT.ENV + EfiResetCold fallback).
 */
#include "efi_min.h"
#include "sheng_input.h"
#include "sheng_bls.h"
#include "sheng_boot.h"
#include "sheng_gfx.h"
#include "sheng_ui.h"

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

static const UINT8 NEXT_ENV_ANDROID_A[] = "sheng_next=android-a\n";
_Static_assert(sizeof(NEXT_ENV_ANDROID_A) - 1 == 21,
               "NEXT.ENV payload must be exact 21-byte 'sheng_next=android-a\\n'");

static const EFI_GUID linux_handoff_guard = {
    0xbc2f1816U, 0x0579U, 0x4adaU, {0xaeU, 0x09U, 0x95U, 0x8eU, 0x18U, 0x5fU, 0xb8U, 0x3aU},
};
static const EFI_GUID efi_global_variable = {
    0x8be4df61U, 0x93caU, 0x11d2U, {0xaaU, 0x0dU, 0x00U, 0xe0U, 0x98U, 0x03U, 0x2bU, 0x8cU},
};
static const CHAR16 systemd_boot_path[] = L"\\EFI\\BOOT\\BOOTAA64.EFI";

/* [UEFI GOP Blt Backend Callbacks] */
static VOID gop_commit_rect(
    VOID *ctx,
    const SHENG_COLOR *buf,
    UINT32 dst_x,
    UINT32 dst_y,
    UINT32 w,
    UINT32 h,
    UINT32 stride_pixels)
{
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = (EFI_GRAPHICS_OUTPUT_PROTOCOL *)ctx;
    if (!gop || !gop->Blt || !buf || w == 0 || h == 0) {
        return;
    }
    (VOID)gop->Blt(
        gop,
        (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)buf,
        EfiBltBufferToVideo,
        0,
        0,
        (UINTN)dst_x,
        (UINTN)dst_y,
        (UINTN)w,
        (UINTN)h,
        (UINTN)stride_pixels * sizeof(EFI_GRAPHICS_OUTPUT_BLT_PIXEL));
}

static VOID gop_fill_rect(
    VOID *ctx,
    SHENG_COLOR color,
    UINT32 dst_x,
    UINT32 dst_y,
    UINT32 w,
    UINT32 h)
{
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = (EFI_GRAPHICS_OUTPUT_PROTOCOL *)ctx;
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL px = color;
    if (!gop || !gop->Blt || w == 0 || h == 0) {
        return;
    }
    (VOID)gop->Blt(
        gop,
        &px,
        EfiBltVideoFill,
        0,
        0,
        (UINTN)dst_x,
        (UINTN)dst_y,
        (UINTN)w,
        (UINTN)h,
        0);
}

/* [Small Freestanding Helpers] */
static VOID set_status_msg(SHENG_UI_STATE *ui, const char *msg, BOOLEAN is_error)
{
    UINTN i = 0;
    if (!ui) {
        return;
    }
    if (msg) {
        while (msg[i] && i + 1 < sizeof(ui->status_msg)) {
            ui->status_msg[i] = msg[i];
            i++;
        }
    }
    ui->status_msg[i] = '\0';
    ui->status_is_error = is_error;
}

static BOOLEAN is_nested_efi_launch(
    EFI_BOOT_SERVICES *bs,
    EFI_RUNTIME_SERVICES *rt,
    EFI_LOADED_IMAGE_PROTOCOL *self_image)
{
    if (self_image && self_image->ParentHandle && bs && bs->HandleProtocol) {
        VOID *parent_li = NULL;
        if (!EFI_ERROR(bs->HandleProtocol(
                self_image->ParentHandle,
                &EFI_LOADED_IMAGE_PROTOCOL_GUID,
                &parent_li)) && parent_li != NULL) {
            return TRUE;
        }
    }

    if (rt && rt->GetVariable) {
        UINT8 tmp[8];
        UINTN sz = sizeof(tmp);
        EFI_STATUS st = rt->GetVariable(
            (CHAR16 *)L"LoaderInfo",
            &EFI_LOADER_GUID,
            NULL,
            &sz,
            tmp);
        if (st == EFI_SUCCESS || st == EFI_BUFFER_TOO_SMALL) {
            return TRUE;
        }
    }

    return FALSE;
}

/* [UEFI Variable Helpers] */
static EFI_STATUS set_volatile_var(
    EFI_RUNTIME_SERVICES *rt,
    const CHAR16 *name,
    const EFI_GUID *guid,
    UINT32 attributes,
    UINTN data_size,
    const VOID *data)
{
    if (!rt || !rt->SetVariable) {
        return EFI_UNSUPPORTED;
    }
    /* Clear any pre-existing variable first so differing attributes never cause INVALID_PARAMETER. */
    EFI_STATUS status = rt->SetVariable((CHAR16 *)name, guid, 0, 0, NULL);
    if (EFI_ERROR(status) && status != EFI_NOT_FOUND) return status;
    return rt->SetVariable((CHAR16 *)name, guid, attributes, data_size, data);
}

static EFI_STATUS set_loader_entry_oneshot(EFI_RUNTIME_SERVICES *rt, const char *entry_filename)
{
    CHAR16 u16[128];
    UINTN i = 0;

    if (!entry_filename || entry_filename[0] == '\0') {
        if (!rt || !rt->SetVariable) return EFI_UNSUPPORTED;
        EFI_STATUS status = rt->SetVariable((CHAR16 *)L"LoaderEntryOneShot", &EFI_LOADER_GUID, 0, 0, NULL);
        return status == EFI_NOT_FOUND ? EFI_SUCCESS : status;
    }

    while (entry_filename[i] && i + 1 < 128) {
        u16[i] = (CHAR16)(UINT8)entry_filename[i];
        i++;
    }
    if (entry_filename[i]) return EFI_BAD_BUFFER_SIZE;
    u16[i] = 0;

    return set_volatile_var(
        rt,
        L"LoaderEntryOneShot",
        &EFI_LOADER_GUID,
        EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
        (i + 1) * sizeof(CHAR16),
        u16);
}

/* [Device Path Construction for \EFI\BOOT\BOOTAA64.EFI] */
static EFI_DEVICE_PATH_PROTOCOL *build_file_device_path(
    EFI_BOOT_SERVICES *bs,
    EFI_HANDLE device_handle,
    const CHAR16 *file_path)
{
    EFI_DEVICE_PATH_PROTOCOL *dev_dp = NULL;
    const UINT8 *p;
    UINTN prefix_len = 0;
    UINTN path_chars = 0;
    UINTN fp_node_len;
    UINTN total_len;
    UINT8 *out = NULL;
    UINT8 *dst;
    EFI_STATUS status;
    UINTN i;

    if (!bs || !bs->HandleProtocol || !bs->AllocatePool || !device_handle || !file_path) {
        return NULL;
    }

    status = bs->HandleProtocol(
        device_handle,
        &EFI_DEVICE_PATH_PROTOCOL_GUID,
        (VOID **)&dev_dp);
    if (EFI_ERROR(status) || !dev_dp) {
        return NULL;
    }

    p = (const UINT8 *)dev_dp;
    while (prefix_len <= 4096U - 4U) {
        UINT8 type = p[0];
        UINT8 subtype = p[1];
        UINTN len = (UINTN)p[2] | ((UINTN)p[3] << 8);
        if (len < 4U || len > 4096U - prefix_len) {
            return NULL;
        }
        if (type == EFI_DP_TYPE_END && subtype == EFI_DP_SUBTYPE_END_ENTIRE) {
            break;
        }
        prefix_len += len;
        p += len;
    }
    if (prefix_len > 4096U - 4U) {
        return NULL;
    }

    while (file_path[path_chars] != 0) {
        path_chars++;
    }
    fp_node_len = 4U + (path_chars + 1U) * sizeof(CHAR16);
    total_len = prefix_len + fp_node_len + 4U;

    status = bs->AllocatePool(EfiBootServicesData, total_len, (VOID **)&out);
    if (EFI_ERROR(status) || !out) {
        return NULL;
    }

    /* Copy parent device path prefix. */
    dst = out;
    p = (const UINT8 *)dev_dp;
    for (i = 0; i < prefix_len; i++) {
        dst[i] = p[i];
    }
    dst += prefix_len;

    /* Append MEDIA_FILEPATH_DP node. */
    dst[0] = EFI_DP_TYPE_MEDIA;
    dst[1] = EFI_DP_SUBTYPE_MEDIA_FILEPATH;
    dst[2] = (UINT8)(fp_node_len & 0xFFU);
    dst[3] = (UINT8)((fp_node_len >> 8) & 0xFFU);
    dst += 4;
    for (i = 0; i <= path_chars; i++) {
        UINT16 ch = file_path[i];
        dst[2 * i] = (UINT8)(ch & 0xFFU);
        dst[2 * i + 1] = (UINT8)((ch >> 8) & 0xFFU);
    }
    dst += (path_chars + 1U) * sizeof(CHAR16);

    /* Append End-of-Device-Path node. */
    dst[0] = EFI_DP_TYPE_END;
    dst[1] = EFI_DP_SUBTYPE_END_ENTIRE;
    dst[2] = 4U;
    dst[3] = 0U;

    return (EFI_DEVICE_PATH_PROTOCOL *)out;
}

/* [Read File Into Pool Buffer (LoadImage Fallback)] */
static EFI_STATUS read_esp_binary(
    EFI_BOOT_SERVICES *bs,
    EFI_HANDLE device_handle,
    const CHAR16 *rel_path,
    VOID **out_buf,
    UINTN *out_size)
{
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = NULL;
    EFI_FILE_PROTOCOL *root = NULL;
    EFI_FILE_PROTOCOL *file = NULL;
    UINT64 info_buf[32]; /* 256 bytes, 8-byte aligned for EFI_FILE_INFO */
    UINTN info_sz = sizeof(info_buf);
    EFI_FILE_INFO *finfo;
    UINTN file_size;
    VOID *buf = NULL;
    EFI_STATUS status;

    if (!bs || !bs->HandleProtocol || !bs->AllocatePool || !bs->FreePool || !out_buf || !out_size) {
        return EFI_INVALID_PARAMETER;
    }

    status = bs->HandleProtocol(device_handle, &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, (VOID **)&sfs);
    if (EFI_ERROR(status) || !sfs || !sfs->OpenVolume) {
        return EFI_ERROR(status) ? status : EFI_UNSUPPORTED;
    }

    status = sfs->OpenVolume(sfs, &root);
    if (EFI_ERROR(status) || !root || !root->Close) {
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }
    status = root->Open ? root->Open(root, &file, (CHAR16 *)rel_path, EFI_FILE_MODE_READ, 0)
                        : EFI_UNSUPPORTED;
    if (EFI_ERROR(status) || !file || !file->Close) {
        root->Close(root);
        return EFI_ERROR(status) ? status : EFI_NOT_FOUND;
    }

    status = file->GetInfo ? file->GetInfo(file, &EFI_FILE_INFO_GUID, &info_sz, info_buf)
                           : EFI_UNSUPPORTED;
    if (EFI_ERROR(status)) {
        file->Close(file);
        root->Close(root);
        return status;
    }

    finfo = (EFI_FILE_INFO *)info_buf;
    if (info_sz < __builtin_offsetof(EFI_FILE_INFO, FileName) ||
        (finfo->Attribute & EFI_FILE_DIRECTORY) ||
        finfo->FileSize == 0 || finfo->FileSize > 16U * 1024U * 1024U) {
        file->Close(file);
        root->Close(root);
        return EFI_BAD_BUFFER_SIZE;
    }
    file_size = (UINTN)finfo->FileSize;

    status = bs->AllocatePool(EfiLoaderData, file_size, &buf);
    if (EFI_ERROR(status) || !buf) {
        file->Close(file);
        root->Close(root);
        return EFI_OUT_OF_RESOURCES;
    }

    UINTN expected_size = file_size;
    status = file->Read ? file->Read(file, &file_size, buf) : EFI_UNSUPPORTED;
    file->Close(file);
    root->Close(root);

    if (EFI_ERROR(status) || file_size != expected_size) {
        bs->FreePool(buf);
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }

    *out_buf = buf;
    *out_size = file_size;
    return EFI_SUCCESS;
}

static UINT32 read_le32(const UINT8 *p)
{
    return (UINT32)p[0] | (UINT32)p[1] << 8 | (UINT32)p[2] << 16 | (UINT32)p[3] << 24;
}

static BOOLEAN has_prefix(const UINT8 *data, const char *prefix)
{
    for (; *prefix; prefix++, data++) {
        if (*data != (UINT8)*prefix) {
            return FALSE;
        }
    }
    return TRUE;
}

static BOOLEAN is_aa64_systemd_boot(const UINT8 *data, UINTN size)
{
    static const char marker[] = "#### LoaderInfo: systemd-boot ";
    if (size < 64 || !has_prefix(data, "MZ")) {
        return FALSE;
    }
    UINTN pe = read_le32(data + 60);
    if (pe < 64 || pe > size || size - pe < 94 ||
        read_le32(data + pe) != 0x4550U || data[pe + 4] != 0x64 || data[pe + 5] != 0xaa ||
        data[pe + 24] != 0x0b || data[pe + 25] != 0x02 || data[pe + 92] != 10 || data[pe + 93]) {
        return FALSE;
    }
    UINTN count = data[pe + 6] | (UINTN)data[pe + 7] << 8;
    UINTN opt_size = data[pe + 20] | (UINTN)data[pe + 21] << 8;
    UINTN offset = pe + 24 + opt_size;
    if (opt_size < 70 || offset > size || count > (size - offset) / 40U) {
        return FALSE;
    }
    for (UINTN i = 0; i < count; i++) {
        const UINT8 *section = data + offset + i * 40;
        if (!has_prefix(section, ".sdmagic")) {
            continue;
        }
        UINTN length = read_le32(section + 16);
        UINTN start = read_le32(section + 20);
        return start <= size && length <= size - start && length >= sizeof(marker) - 1 &&
               has_prefix(data + start, marker);
    }
    return FALSE;
}

EFI_STATUS sheng_boot_linux_once(EFI_SYSTEM_TABLE *st, EFI_HANDLE image,
                                 const char *selected_id)
{
    EFI_BOOT_SERVICES *bs = st ? st->BootServices : NULL;
    EFI_RUNTIME_SERVICES *rt = st ? st->RuntimeServices : NULL;
    if (!image || !rt || !rt->GetVariable || !rt->SetVariable ||
        !bs || !bs->HandleProtocol || !bs->AllocatePool || !bs->FreePool ||
        !bs->LoadImage || !bs->StartImage || !bs->UnloadImage || !bs->LocateHandleBuffer ||
        !bs->InstallProtocolInterface || !bs->UninstallProtocolInterface) {
        return EFI_UNSUPPORTED;
    }

    UINT8 secure_boot = 0;
    UINTN size = sizeof(secure_boot);
    EFI_STATUS status = rt->GetVariable((CHAR16 *)L"SecureBoot", &efi_global_variable,
                                        NULL, &size, &secure_boot);
    /* systemd-boot 会在 Secure Boot 下跳过外置 DTB。 */
    if (status != EFI_NOT_FOUND && (status != EFI_SUCCESS || size != 1 || secure_boot)) {
        return EFI_SECURITY_VIOLATION;
    }

    static CHAR16 timeout[] = L"LoaderConfigTimeout";
    static const CHAR16 hidden_menu[] = L"menu-disabled";
    CHAR16 current_timeout[sizeof(hidden_menu)/sizeof(hidden_menu[0])];
    size = sizeof(current_timeout);
    status = rt->GetVariable(timeout, &EFI_LOADER_GUID, NULL, &size, current_timeout);
    BOOLEAN set_timeout = status == EFI_NOT_FOUND;
    if (!set_timeout) {
        if (status != EFI_SUCCESS || size != sizeof(hidden_menu)) return EFI_ACCESS_DENIED;
        for (UINTN i = 0; i < sizeof(hidden_menu)/sizeof(hidden_menu[0]); i++) {
            if (current_timeout[i] != hidden_menu[i]) return EFI_ACCESS_DENIED;
        }
    }
    size = 0;
    status = rt->GetVariable((CHAR16 *)L"LoaderConfigTimeoutOneShot", &EFI_LOADER_GUID,
                            NULL, &size, NULL);
    if (status != EFI_NOT_FOUND) return EFI_ACCESS_DENIED;

    CHAR16 *oneshot = (CHAR16 *)L"LoaderEntryOneShot";
    size = 0;
    status = rt->GetVariable(oneshot, &EFI_LOADER_GUID, NULL, &size, NULL);
    if (status != EFI_NOT_FOUND) {
        return status == EFI_BUFFER_TOO_SMALL || status == EFI_SUCCESS ? EFI_ACCESS_DENIED : status;
    }
    size = 0;
    status = rt->GetVariable((CHAR16 *)L"LoaderEntrySysFail", &EFI_LOADER_GUID, NULL, &size, NULL);
    if (status != EFI_NOT_FOUND) {
        return status == EFI_BUFFER_TOO_SMALL || status == EFI_SUCCESS ? EFI_ACCESS_DENIED : status;
    }

    EFI_LOADED_IMAGE_PROTOCOL *self = NULL;
    status = bs->HandleProtocol(image, &EFI_LOADED_IMAGE_PROTOCOL_GUID, (VOID **)&self);
    if (EFI_ERROR(status) || !self || !self->DeviceHandle) {
        return EFI_ERROR(status) ? status : EFI_UNSUPPORTED;
    }
    EFI_HANDLE device = self->DeviceHandle;
    EFI_HANDLE *volumes = NULL;
    UINTN count = 0;
    status = bs->LocateHandleBuffer(ByProtocol, &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
                                    NULL, &count, &volumes);
    if (EFI_ERROR(status)) return status;
    BOOLEAN single_volume = count == 1 && volumes && volumes[0] == device;
    if (volumes) bs->FreePool(volumes);
    if (!single_volume) return EFI_ACCESS_DENIED;

    status = sheng_bls_check_linux_entry(bs, device, selected_id);
    if (EFI_ERROR(status)) {
        return status;
    }

    VOID *buffer = NULL;
    status = read_esp_binary(bs, device, systemd_boot_path, &buffer, &size);
    if (EFI_ERROR(status)) {
        return status;
    }
    EFI_DEVICE_PATH_PROTOCOL *dp = NULL;
    EFI_HANDLE child = NULL;
    if (!is_aa64_systemd_boot(buffer, size)) {
        status = EFI_LOAD_ERROR;
        goto finish;
    }
    dp = build_file_device_path(bs, device, systemd_boot_path);
    if (!dp) {
        status = EFI_NOT_FOUND;
        goto finish;
    }
    /* 使用已检查的字节与同 ESP 设备路径，禁止失败后尝试其他管理器。 */
    status = bs->LoadImage(FALSE, image, dp, buffer, size, &child);
    if (EFI_ERROR(status) || !child) {
        status = EFI_ERROR(status) ? status : EFI_LOAD_ERROR;
        goto finish;
    }
    EFI_LOADED_IMAGE_PROTOCOL *manager = NULL;
    status = bs->HandleProtocol(child, &EFI_LOADED_IMAGE_PROTOCOL_GUID, (VOID **)&manager);
    if (EFI_ERROR(status) || !manager || manager->DeviceHandle != device) {
        status = EFI_ERROR(status) ? status : EFI_LOAD_ERROR;
        goto finish;
    }

    /* 标准引导器可能回到本菜单。守卫只在这次 StartImage 调用期间存在。 */
    EFI_HANDLE guard_handle = image;
    status = bs->InstallProtocolInterface(&guard_handle, &linux_handoff_guard, 0, NULL);
    if (EFI_ERROR(status)) {
        goto finish;
    }

    CHAR16 id[SHENG_BLS_ID_CAP];
    UINTN i = 0;
    do {
        id[i] = (CHAR16)(UINT8)selected_id[i];
    } while (selected_id[i++]);
    status = rt->SetVariable(oneshot, &EFI_LOADER_GUID,
                             EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                             i * sizeof(id[0]), id);
    if (!EFI_ERROR(status)) {
        EFI_STATUS timeout_write = EFI_SUCCESS;
        if (set_timeout) {
            timeout_write = status = rt->SetVariable(timeout, &EFI_LOADER_GUID,
                EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                sizeof(hidden_menu), hidden_menu);
        }
        if (!EFI_ERROR(status)) {
            status = bs->StartImage(child, NULL, NULL);
            if (!EFI_ERROR(status)) status = EFI_ABORTED;
        }
        if (set_timeout && !EFI_ERROR(timeout_write)) {
            EFI_STATUS cleared = rt->SetVariable(timeout, &EFI_LOADER_GUID, 0, 0, NULL);
            if (EFI_ERROR(cleared) && cleared != EFI_NOT_FOUND) status = cleared;
        }
    }
    EFI_STATUS cleanup = rt->SetVariable(oneshot, &EFI_LOADER_GUID, 0, 0, NULL);
    if (EFI_ERROR(cleanup) && cleanup != EFI_NOT_FOUND) {
        status = cleanup;
    }
    cleanup = bs->UninstallProtocolInterface(guard_handle, &linux_handoff_guard, NULL);
    if (EFI_ERROR(cleanup)) {
        status = cleanup;
    }

finish:
    if (child) {
        /* 正常退出的 EFI application 可能已经由固件卸载。 */
        (VOID)bs->UnloadImage(child);
    }
    if (dp) {
        (VOID)bs->FreePool(dp);
    }
    (VOID)bs->FreePool(buffer);
    return status;
}

/* [Handoff 1: NixOS via systemd-boot (/EFI/BOOT/BOOTAA64.EFI)] */
static EFI_STATUS handoff_nixos_entry(
    EFI_SYSTEM_TABLE *st,
    EFI_HANDLE image_handle,
    EFI_LOADED_IMAGE_PROTOCOL *self_image,
    const char *entry_filename)
{
    EFI_BOOT_SERVICES *bs = st->BootServices;
    EFI_DEVICE_PATH_PROTOCOL *dp = NULL;
    EFI_HANDLE child_handle = NULL;
    VOID *fallback_buf = NULL;
    UINTN fallback_size = 0;
    EFI_STATUS status;
    /* TimeoutOneShot forces systemd-boot to open its menu even for menu-disabled. */
    static CHAR16 timeout_name[] = L"LoaderConfigTimeout";
    static const CHAR16 hidden_menu[] = L"menu-disabled";

    if (!self_image || !self_image->DeviceHandle || !bs->LoadImage || !bs->StartImage) {
        return EFI_UNSUPPORTED;
    }

    /* 选择写入失败或旧选择无法清除时，静默启动可能进入另一个世代。 */
    status = set_loader_entry_oneshot(st->RuntimeServices, entry_filename);
    if (EFI_ERROR(status)) {
        return status;
    }

    dp = build_file_device_path(bs, self_image->DeviceHandle, systemd_boot_path);
    if (!dp) {
        status = set_loader_entry_oneshot(st->RuntimeServices, NULL);
        return EFI_ERROR(status) ? status : EFI_NOT_FOUND;
    }

    status = bs->LoadImage(TRUE, image_handle, dp, NULL, 0, &child_handle);
    if (EFI_ERROR(status)) {
        if (!EFI_ERROR(read_esp_binary(bs, self_image->DeviceHandle,
                                       systemd_boot_path,
                                       &fallback_buf, &fallback_size))) {
            status = bs->LoadImage(TRUE, image_handle, dp, fallback_buf, fallback_size, &child_handle);
        }
    }

    if (!EFI_ERROR(status) && child_handle != NULL) {
        /* 嵌套启动时保留调用者的超时策略。仅清理由本次交接创建的变量。 */
        EFI_RUNTIME_SERVICES *rt = st->RuntimeServices;
        UINTN size = 0;
        status = rt->GetVariable ? rt->GetVariable(timeout_name, &EFI_LOADER_GUID,
                                                   NULL, &size, NULL) : EFI_UNSUPPORTED;
        BOOLEAN created = FALSE;
        if (status == EFI_NOT_FOUND) {
            status = rt->SetVariable(timeout_name, &EFI_LOADER_GUID,
                                     EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                                     sizeof(hidden_menu), hidden_menu);
            created = !EFI_ERROR(status);
        } else if (status == EFI_BUFFER_TOO_SMALL) {
            status = EFI_SUCCESS;
        }
        if (!EFI_ERROR(status)) {
            status = bs->StartImage(child_handle, NULL, NULL);
        } else if (bs->UnloadImage) {
            (VOID)bs->UnloadImage(child_handle);
        }
        if (created) {
            EFI_STATUS cleared = rt->SetVariable(timeout_name, &EFI_LOADER_GUID, 0, 0, NULL);
            if (EFI_ERROR(cleared) && cleared != EFI_NOT_FOUND) status = cleared;
        }
    }

    EFI_STATUS cleanup = set_loader_entry_oneshot(st->RuntimeServices, NULL);
    if (EFI_ERROR(cleanup)) status = cleanup;

    if (fallback_buf && bs->FreePool) {
        bs->FreePool(fallback_buf);
    }
    if (dp && bs->FreePool) {
        bs->FreePool(dp);
    }
    return status;
}

/* [Handoff 2: Phase 1 0010 U-Boot OneShotTarget ("android-a")] */
static EFI_STATUS handoff_uboot_oneshot(
    EFI_SYSTEM_TABLE *st,
    EFI_HANDLE image_handle,
    const char *target_ascii,
    UINTN target_len,
    VOID *scratch_to_free)
{
    EFI_STATUS status;

    status = set_volatile_var(
        st->RuntimeServices,
        L"ShengOneShotTarget",
        &SHENG_VENDOR_GUID,
        EFI_VARIABLE_BOOTSERVICE_ACCESS,
        target_len,
        target_ascii);
    if (EFI_ERROR(status)) {
        return status;
    }

    if (scratch_to_free && st->BootServices && st->BootServices->FreePool) {
        st->BootServices->FreePool(scratch_to_free);
    }

    if (st->BootServices && st->BootServices->Exit) {
        (VOID)st->BootServices->Exit(image_handle, EFI_SUCCESS, 0, NULL);
    }
    return EFI_SUCCESS;
}

/* [Handoff 3: Nested Fallback for Android A (/SHENG/NEXT.ENV + EfiResetCold)] */
static VOID delete_next_env_file(EFI_BOOT_SERVICES *bs, EFI_HANDLE device_handle)
{
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = NULL;
    EFI_FILE_PROTOCOL *root = NULL;
    EFI_FILE_PROTOCOL *sheng_dir = NULL;
    EFI_FILE_PROTOCOL *next_file = NULL;

    if (!bs || !bs->HandleProtocol || !device_handle) {
        return;
    }
    if (EFI_ERROR(bs->HandleProtocol(device_handle, &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, (VOID **)&sfs)) ||
        !sfs || !sfs->OpenVolume) {
        return;
    }
    if (EFI_ERROR(sfs->OpenVolume(sfs, &root)) || !root) {
        return;
    }
    if (!EFI_ERROR(root->Open(root, &sheng_dir, (CHAR16 *)L"SHENG",
                              EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0)) && sheng_dir) {
        if (!EFI_ERROR(sheng_dir->Open(sheng_dir, &next_file, (CHAR16 *)L"NEXT.ENV",
                                       EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0)) && next_file) {
            (VOID)next_file->Delete(next_file);
        }
        (VOID)sheng_dir->Flush(sheng_dir);
        (VOID)sheng_dir->Close(sheng_dir);
    }
    (VOID)root->Close(root);
}

static EFI_STATUS handoff_android_a_next_env(
    EFI_SYSTEM_TABLE *st,
    EFI_LOADED_IMAGE_PROTOCOL *self_image)
{
    EFI_BOOT_SERVICES *bs = st->BootServices;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = NULL;
    EFI_FILE_PROTOCOL *root = NULL;
    EFI_FILE_PROTOCOL *sheng_dir = NULL;
    EFI_FILE_PROTOCOL *existing = NULL;
    EFI_FILE_PROTOCOL *next_file = NULL;
    UINT64 info_buf[32]; /* 256 bytes, 8-byte aligned for EFI_FILE_INFO */
    UINTN info_sz = sizeof(info_buf);
    UINTN expected_len = sizeof(NEXT_ENV_ANDROID_A) - 1;
    UINTN write_len = expected_len;
    EFI_STATUS status;

    if (!self_image || !self_image->DeviceHandle || !bs->HandleProtocol) {
        return EFI_UNSUPPORTED;
    }

    status = bs->HandleProtocol(
        self_image->DeviceHandle,
        &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
        (VOID **)&sfs);
    if (EFI_ERROR(status) || !sfs || !sfs->OpenVolume) {
        return EFI_ERROR(status) ? status : EFI_UNSUPPORTED;
    }

    status = sfs->OpenVolume(sfs, &root);
    if (EFI_ERROR(status) || !root) {
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }

    status = root->Open(
        root,
        &sheng_dir,
        (CHAR16 *)L"SHENG",
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
        EFI_FILE_DIRECTORY);
    if (EFI_ERROR(status) || !sheng_dir) {
        root->Close(root);
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }

    status = sheng_dir->Open(
        sheng_dir,
        &existing,
        (CHAR16 *)L"NEXT.ENV",
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
        0);
    if (!EFI_ERROR(status) && existing) {
        (VOID)existing->Delete(existing);
    }

    status = sheng_dir->Open(
        sheng_dir,
        &next_file,
        (CHAR16 *)L"NEXT.ENV",
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
        0);
    if (EFI_ERROR(status) || !next_file) {
        sheng_dir->Close(sheng_dir);
        root->Close(root);
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }

    status = next_file->Write(next_file, &write_len, (VOID *)NEXT_ENV_ANDROID_A);
    if (EFI_ERROR(status) || write_len != expected_len) {
        (VOID)next_file->Delete(next_file);
        sheng_dir->Close(sheng_dir);
        root->Close(root);
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }

    status = next_file->Flush(next_file);
    if (EFI_ERROR(status)) {
        (VOID)next_file->Delete(next_file);
        sheng_dir->Close(sheng_dir);
        root->Close(root);
        return status;
    }

    /* Verify exact 21-byte file size via GetInfo (catches stale trailing bytes if prior Delete failed). */
    status = next_file->GetInfo(next_file, &EFI_FILE_INFO_GUID, &info_sz, info_buf);
    if (EFI_ERROR(status) || ((EFI_FILE_INFO *)info_buf)->FileSize != (UINT64)expected_len) {
        (VOID)next_file->Delete(next_file);
        sheng_dir->Close(sheng_dir);
        root->Close(root);
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }

    status = next_file->Close(next_file);
    (VOID)sheng_dir->Flush(sheng_dir);
    (VOID)sheng_dir->Close(sheng_dir);
    (VOID)root->Close(root);
    if (EFI_ERROR(status)) {
        delete_next_env_file(bs, self_image->DeviceHandle);
        return status;
    }

    if (!st->RuntimeServices || !st->RuntimeServices->ResetSystem) {
        delete_next_env_file(bs, self_image->DeviceHandle);
        return EFI_UNSUPPORTED;
    }
    st->RuntimeServices->ResetSystem(EfiResetCold, EFI_SUCCESS, 0, NULL);

    /* If ResetSystem unexpectedly returns, remove /SHENG/NEXT.ENV so it cannot arm a later reboot. */
    delete_next_env_file(bs, self_image->DeviceHandle);
    return EFI_DEVICE_ERROR;
}

/* [Card Activation Dispatcher] */
/* 倒计时、单代直启和世代卡只在选择入口时分流，实际交接共用同一条路径。 */
static VOID launch_linux(EFI_SYSTEM_TABLE *st, EFI_HANDLE image_handle,
                         EFI_LOADED_IMAGE_PROTOCOL *self_image, SHENG_GFX *gfx,
                         SHENG_UI_STATE *ui, const SHENG_UI_SYSTEM *system, INT32 entry)
{
    if (entry < 0 && system->action == SHENG_CARD_BOOT_LINUX_ENTRY) entry = 0;
    const char *name = entry >= 0 ? system->entries[entry].filename : NULL;
    set_status_msg(ui, "Starting system...", FALSE);
    sheng_ui_draw_footer(gfx, ui);
    if (system->action == SHENG_CARD_BOOT_LINUX_ENTRY)
        (VOID)sheng_boot_linux_once(st, image_handle, name);
    else
        (VOID)handoff_nixos_entry(st, image_handle, self_image, name);
    set_status_msg(ui, "System could not start", TRUE);
    sheng_ui_draw_full(gfx, ui);
}

static BOOLEAN execute_card(
    EFI_SYSTEM_TABLE *st,
    EFI_HANDLE image_handle,
    EFI_LOADED_IMAGE_PROTOCOL *self_image,
    SHENG_GFX *gfx,
    SHENG_UI_STATE *ui,
    const SHENG_BLS_CATALOG *cat,
    UINT32 card_idx,
    EFI_STATUS *exit_status)
{
    const SHENG_UI_CARD *card;
    EFI_STATUS status;

    if (card_idx >= ui->card_count) {
        return FALSE;
    }
    card = &ui->cards[card_idx];

    switch (card->action) {
    case SHENG_CARD_BOOT_LINUX_ENTRY:
    case SHENG_CARD_BOOT_DEFAULT_NIXOS:
    case SHENG_CARD_BOOT_VERSION: {
        BOOLEAN version = card->action == SHENG_CARD_BOOT_VERSION;
        const SHENG_UI_SYSTEM *system = &ui->boot_systems[version ? ui->versions_system : (UINT32)card->entry_idx];
        INT32 entry = version ? card->entry_idx : system->default_index;
        launch_linux(st, image_handle, self_image, gfx, ui, system, entry);
        return FALSE;
    }

    case SHENG_CARD_BOOT_ANDROID_A:
        set_status_msg(ui, "Handing off to Android A...", FALSE);
        sheng_ui_draw_footer(gfx, ui);
        if (!ui->nested_mode) {
            status = handoff_uboot_oneshot(st, image_handle, "android-a", 9U, gfx->surface.pixels);
            if (!EFI_ERROR(status)) {
                *exit_status = EFI_SUCCESS;
                return TRUE;
            }
        }
        status = handoff_android_a_next_env(st, self_image);
        set_status_msg(ui, "Android A handoff failed (ESP write or reset error)", TRUE);
        sheng_ui_draw_footer(gfx, ui);
        (VOID)status;
        return FALSE;

    case SHENG_CARD_OPEN_VERSIONS:
        ui->home_focus = card_idx;
        if (ui->versions_system != (UINT32)card->entry_idx) ui->gen_page = 0;
        ui->versions_system = card->entry_idx;
        ui->view = SHENG_VIEW_GENERATIONS;
        break;
    case SHENG_CARD_PREV_GEN_PAGE:
    case SHENG_CARD_NEXT_GEN_PAGE:
    case SHENG_CARD_PREV_SYSTEM_PAGE:
    case SHENG_CARD_NEXT_SYSTEM_PAGE: {
        SHENG_CARD_ACTION direction = card->action;
        BOOLEAN gen = ui->view == SHENG_VIEW_GENERATIONS;
        UINT32 *page = gen ? &ui->gen_page : &ui->system_page;
        SHENG_CARD_ACTION prev = gen ? SHENG_CARD_PREV_GEN_PAGE : SHENG_CARD_PREV_SYSTEM_PAGE;
        SHENG_CARD_ACTION next = gen ? SHENG_CARD_NEXT_GEN_PAGE : SHENG_CARD_NEXT_SYSTEM_PAGE;
        if (direction == prev) (*page)--;
        else (*page)++;
        sheng_ui_build_cards(ui, cat);
        /* 在端点回到反方向，避免连续按 Power 时误启系统。 */
        for (UINT32 i = 0; i < ui->card_count; i++) {
            SHENG_CARD_ACTION a = ui->cards[i].action;
            if (a == prev || a == next) ui->selected = i;
            if (a == direction) break;
        }
        sheng_ui_draw_full(gfx, ui);
        return FALSE;
    }
    case SHENG_CARD_OPEN_CONFIRM:
        ui->home_focus = card_idx;
        ui->pending = card->entry_idx;
        ui->view = SHENG_VIEW_CONFIRM;
        break;
    case SHENG_CARD_BACK_TO_MAIN:
        break;
    case SHENG_CARD_CONFIRM: {
        EFI_RUNTIME_SERVICES *rt = st->RuntimeServices;
        if (ui->pending == SHENG_RESTART || ui->pending == SHENG_POWER_OFF) {
            if (rt && rt->ResetSystem)
                rt->ResetSystem(ui->pending == SHENG_RESTART ? EfiResetCold : EfiResetShutdown,
                                EFI_SUCCESS, 0, NULL);
            set_status_msg(ui, "ResetSystem unavailable or returned unexpectedly", TRUE);
        } else if (ui->nested_mode) {
            set_status_msg(ui, "Start the menu directly from U-Boot to use this action", TRUE);
        } else {
            /* 仅接受固件本次启动显式公布的能力。旧固件会丢弃未知目标并启动 Linux。 */
            UINT8 modes = 0;
            UINTN size = sizeof(modes);
            UINT32 attrs = 0;
            BOOLEAN fast = ui->pending == SHENG_FASTBOOT;
            if (rt && rt->GetVariable &&
                rt->GetVariable((CHAR16 *)L"ShengResetModes", &SHENG_VENDOR_GUID,
                                &attrs, &size, &modes) == EFI_SUCCESS &&
                size == 1 && attrs == EFI_VARIABLE_BOOTSERVICE_ACCESS &&
                (modes & (fast ? 1U : 2U))) {
                status = handoff_uboot_oneshot(st, image_handle, fast ? "fastboot" : "recovery",
                                              8U, gfx->surface.pixels);
                if (!EFI_ERROR(status)) {
                    *exit_status = EFI_SUCCESS;
                    return TRUE;
                }
                set_status_msg(ui, "U-Boot handoff failed", TRUE);
            } else {
                set_status_msg(ui, fast ? "Fastboot unavailable in this firmware" :
                                          "Recovery unavailable in this firmware", TRUE);
            }
        }
        ui->selected = 0;
        sheng_ui_draw_full(gfx, ui);
        return FALSE;
    }
    }

    if (card->action == SHENG_CARD_BACK_TO_MAIN) {
        ui->selected = ui->home_focus;
        ui->view = SHENG_VIEW_MAIN;
    } else {
        ui->selected = 0;
    }
    set_status_msg(ui, "", FALSE);
    sheng_ui_build_cards(ui, cat);
    sheng_ui_draw_full(gfx, ui);
    return FALSE;
}

/* 手指只改变其原始热区的按压层，保留方向键的独立焦点。 */
static VOID touch_feedback(SHENG_GFX *gfx, SHENG_UI_STATE *ui, INT32 pressed)
{
    INT32 old = ui->pressed_card;
    if (old == pressed) return;
    ui->pressed_card = pressed;
    if (old >= 0) sheng_ui_draw_touch(gfx, ui, (UINT32)old);
    if (pressed >= 0) sheng_ui_draw_touch(gfx, ui, (UINT32)pressed);
}

static VOID key_focus(SHENG_GFX *gfx, SHENG_UI_STATE *ui, UINT32 next)
{
    UINT32 old = ui->selected;
    BOOLEAN previous = ui->keyboard_focus;
    ui->selected = next;
    ui->keyboard_focus = TRUE;
    if (old == next && previous) return;
    if (old != next && previous) sheng_ui_draw_focus(gfx, ui, old);
    sheng_ui_draw_focus(gfx, ui, next);
}

static BOOLEAN menu_event(VOID *context, const SHENG_INPUT_EVENT *ev)
{
    const SHENG_UI_STATE *ui = context;
    if (!ui->countdown_active || ev->type == SHENG_INPUT_KEY) return TRUE;
    return ev->type == SHENG_INPUT_TOUCH_DOWN && ev->touch_mapped &&
           sheng_ui_hit_test(ui, ev->touch_x, ev->touch_y) >= 0;
}

/* [UEFI Application Entry Point] */
EFI_STATUS EFIAPI efi_main(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *systab)
{
    EFI_BOOT_SERVICES *bs;
    EFI_LOADED_IMAGE_PROTOCOL *self_image = NULL;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *mode_info = NULL;
    UINTN mode_info_size = 0;
    UINT32 screen_w = 0;
    UINT32 screen_h = 0;
    SHENG_INPUT_CONTEXT input;
    SHENG_BLS_CATALOG catalog;
    static SHENG_BLS_ENTRY discovered[SHENG_BLS_MAX_ENTRIES];
    SHENG_BLS_DISCOVERY discovery = {discovered, SHENG_BLS_MAX_ENTRIES, 0};
    SHENG_UI_STATE ui;
    SHENG_GFX gfx;
    UINT32 scratch_pixels;
    SHENG_COLOR *scratch = NULL;
    EFI_STATUS status;
    EFI_STATUS exit_status = EFI_SUCCESS;
    INTN touch_down_card = -1;

    if (!systab || !systab->BootServices) {
        return EFI_INVALID_PARAMETER;
    }
    bs = systab->BootServices;

    VOID *guard = NULL;
    if (bs->LocateProtocol &&
        bs->LocateProtocol(&linux_handoff_guard, NULL, &guard) == EFI_SUCCESS) {
        return EFI_ABORTED;
    }

    /* 1. Disable 5-minute UEFI watchdog immediately; never call SetMode/ClearScreen/OutputString. */
    if (bs->SetWatchdogTimer) {
        (VOID)bs->SetWatchdogTimer(0, 0, 0, NULL);
    }

    /* 2. Locate LoadedImage for ESP access and top-level vs nested detection. */
    if (bs->HandleProtocol) {
        (VOID)bs->HandleProtocol(
            image_handle,
            &EFI_LOADED_IMAGE_PROTOCOL_GUID,
            (VOID **)&self_image);
    }

    /* 3. Locate GOP and dynamically read geometry via QueryMode (never calling SetMode). */
    if (!bs->LocateProtocol) {
        return EFI_UNSUPPORTED;
    }
    status = bs->LocateProtocol(&EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID, NULL, (VOID **)&gop);
    if (EFI_ERROR(status) || !gop || !gop->Mode || !gop->Blt) {
        return EFI_ERROR(status) ? status : EFI_UNSUPPORTED;
    }

    if (gop->QueryMode &&
        !EFI_ERROR(gop->QueryMode(gop, gop->Mode->Mode, &mode_info_size, &mode_info)) &&
        mode_info != NULL) {
        screen_w = mode_info->HorizontalResolution;
        screen_h = mode_info->VerticalResolution;
        if (bs->FreePool) {
            bs->FreePool(mode_info);
        }
    } else if (gop->Mode->Info) {
        screen_w = gop->Mode->Info->HorizontalResolution;
        screen_h = gop->Mode->Info->VerticalResolution;
    }

    if (screen_w == 0 || screen_h == 0) {
        return EFI_DEVICE_ERROR;
    }

    /* 4. Initialize dual-mode input (3 buttons + AbsolutePointer touch) and read ESP BLS catalog. */
    sheng_input_init(&input, systab);
    sheng_input_set_screen(&input, screen_w, screen_h);

    sheng_bls_catalog_init(&catalog);
    if (self_image && self_image->DeviceHandle) {
        (VOID)sheng_bls_load_catalog_from_esp(bs, self_image->DeviceHandle, &catalog, &discovery);
    }

    /* 5. Compute responsive layout and allocate single local-Blt scratch surface. */
    memset(&ui, 0, sizeof(ui));
    sheng_ui_compute_layout(&ui, screen_w, screen_h);
    ui.nested_mode = is_nested_efi_launch(bs, systab->RuntimeServices, self_image);
    sheng_ui_set_systems(&ui, &catalog, &discovery);
    ui.view = SHENG_VIEW_MAIN;
    ui.gen_page = 0;
    ui.selected = 0;
    /* 不因找不到 Linux 而自动执行 Android 的跨复位交接。 */
    ui.countdown_active = ui.system_count && ui.boot_systems[0].count;
    ui.countdown_secs = catalog.timeout_secs;
    input.accept_event = menu_event;
    input.accept_context = &ui;
    sheng_ui_build_cards(&ui, &catalog);

    scratch_pixels = sheng_ui_required_scratch_pixels(&ui);
    if (!bs->AllocatePool ||
        EFI_ERROR(bs->AllocatePool(EfiBootServicesData,
                                   (UINTN)scratch_pixels * sizeof(SHENG_COLOR),
                                   (VOID **)&scratch)) ||
        !scratch) {
        return EFI_OUT_OF_RESOURCES;
    }

    gfx.screen_w = screen_w;
    gfx.screen_h = screen_h;
    gfx.surface.pixels = scratch;
    gfx.surface.capacity_pixels = scratch_pixels;
    gfx.surface.width = 0;
    gfx.surface.height = 0;
    gfx.backend_ctx = gop;
    gfx.commit_fn = gop_commit_rect;
    gfx.fill_fn = gop_fill_rect;

    /* 6. 通过 GOP Blt 绘制首帧。 */
    sheng_ui_draw_full(&gfx, &ui);

    /* 7. Main event loop: local dirty-rect Blt updates only. */
    for (;;) {
        SHENG_INPUT_EVENT ev;
        SHENG_WAIT_RESULT wr;
        UINT64 wait_ms = (ui.view == SHENG_VIEW_MAIN && ui.countdown_active) ? 1000ULL : 250ULL;
        BOOLEAN animate = ui.pressed_card >= 0 && ui.press_frame < SHENG_UI_TOUCH_LAST_FRAME;
        if (animate) wait_ms = 24;

        wr = sheng_input_wait_ex(&input, wait_ms, &ev);
        if (wr == SHENG_WAIT_TIMEOUT) {
            if (animate) {
                ui.press_frame++;
                sheng_ui_draw_touch(&gfx, &ui, (UINT32)ui.pressed_card);
            } else if (ui.view == SHENG_VIEW_MAIN && ui.countdown_active) {
                if (ui.countdown_secs <= 1U) {
                    ui.countdown_active = FALSE;
                    ui.countdown_secs = 0;
                    touch_down_card = -1;
                    sheng_ui_draw_timer(&gfx, &ui);
                    const SHENG_UI_SYSTEM *sys = &ui.boot_systems[0];
                    launch_linux(systab, image_handle, self_image, &gfx, &ui, sys, sys->default_index);
                } else {
                    ui.countdown_secs--;
                    sheng_ui_draw_timer(&gfx, &ui);
                }
            }
            continue;
        }
        if (wr != SHENG_WAIT_EVENT) {
            /* Spurious wakeup (e.g. NOT_READY touch jitter): do not tick countdown. */
            continue;
        }

        if (ev.type == SHENG_INPUT_KEY) {
            /* Any physical key press immediately pauses the auto-boot countdown. */
            if (ui.countdown_active) {
                ui.countdown_active = FALSE;
                if (ui.view == SHENG_VIEW_MAIN) {
                    sheng_ui_draw_timer(&gfx, &ui);
                }
            }
            if (ui.status_msg[0] != '\0') {
                set_status_msg(&ui, "", FALSE);
                sheng_ui_draw_footer(&gfx, &ui);
            }

            touch_down_card = -1;
            touch_feedback(&gfx, &ui, -1);
            UINT32 next = ui.selected;
            if (ev.action == SHENG_ACTION_UP) {
                next = (next + ui.card_count - 1U) % ui.card_count;
            } else if (ev.action == SHENG_ACTION_DOWN) {
                next = (next + 1U) % ui.card_count;
            }
            key_focus(&gfx, &ui, next);
            if (ev.action == SHENG_ACTION_CONFIRM) {
                if (execute_card(systab, image_handle, self_image, &gfx, &ui, &catalog,
                                 ui.selected, &exit_status)) {
                    return exit_status;
                }
            } else if (ev.action == SHENG_ACTION_BACK && ui.view != SHENG_VIEW_MAIN) {
                for (UINT32 i = 0; i < ui.card_count; i++) {
                    if (ui.cards[i].action == SHENG_CARD_BACK_TO_MAIN) {
                        (VOID)execute_card(systab, image_handle, self_image, &gfx, &ui, &catalog,
                                           i, &exit_status);
                        break;
                    }
                }
            }
        } else if (ev.type == SHENG_INPUT_TOUCH_DOWN && ev.touch_mapped) {
            INTN hit = sheng_ui_hit_test(&ui, ev.touch_x, ev.touch_y);
            touch_down_card = hit;
            /* Touch pauses countdown only when hitting a valid interactive card/button. */
            if (hit >= 0) {
                ui.press_frame = 0;
                if (ui.countdown_active) {
                    ui.countdown_active = FALSE;
                    sheng_ui_draw_timer(&gfx, &ui);
                }
                touch_feedback(&gfx, &ui, (INT32)hit);
                if (ui.status_msg[0] != '\0') {
                    set_status_msg(&ui, "", FALSE);
                    sheng_ui_draw_footer(&gfx, &ui);
                }
            }
        } else if (ev.type == SHENG_INPUT_TOUCH_MOVE && touch_down_card >= 0) {
            INTN hit = ev.touch_mapped
                ? sheng_ui_hit_test(&ui, ev.touch_x, ev.touch_y) : -1;
            touch_feedback(&gfx, &ui, hit == touch_down_card ? (INT32)hit : -1);
        } else if (ev.type == SHENG_INPUT_TOUCH_UP && touch_down_card >= 0) {
            INTN hit = ev.touch_mapped
                ? sheng_ui_hit_test(&ui, ev.touch_x, ev.touch_y) : -1;
            BOOLEAN confirm = hit == touch_down_card;
            touch_down_card = -1;
            touch_feedback(&gfx, &ui, -1);
            if (confirm && execute_card(systab, image_handle, self_image, &gfx, &ui, &catalog,
                                        (UINT32)hit, &exit_status)) {
                return exit_status;
            }
        }
    }
}
