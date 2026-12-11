/*
 * M1 Android A direct-boot shim (android-a.efi) for Xiaomi Pad 6S Pro (sheng).
 *
 * Contract with U-Boot preboot (sheng_consume_next in sheng-uboot-android-direct.env):
 * - Disables the 5-minute UEFI watchdog timer.
 * - Never calls SetMode() or ClearScreen().
 * - Opens SimpleFileSystem on LoadedImage->DeviceHandle (the linux-boot ESP).
 * - Writes exact text payload "sheng_next=android-a\n" (21 bytes) to /SHENG/NEXT.ENV.
 * - Flushes and closes all file handles cleanly.
 * - Invokes ResetSystem(EfiResetCold) so U-Boot preboot consumes /SHENG/NEXT.ENV
 *   before EFI/LMB initialization and boots Android A cleanly.
 */
#include "efi_min.h"
#include "efi_util.h"

static const UINT8 SHENG_NEXT_ENV_PAYLOAD[] = "sheng_next=android-a\n";
_Static_assert(sizeof(SHENG_NEXT_ENV_PAYLOAD) - 1 == 21,
               "NEXT.ENV payload must be exact 21-byte 'sheng_next=android-a\\n'");

/* [Error Reporting Without Reboot] */
static EFI_STATUS fail_step(EFI_SYSTEM_TABLE *st, const CHAR16 *step, EFI_STATUS status)
{
    if (st && st->ConOut) {
        efi_print(st->ConOut, L"android-a.efi: ");
        efi_print(st->ConOut, step);
        efi_print(st->ConOut, L" failed: ");
        efi_print_status(st->ConOut, status);
        efi_println(st->ConOut, L"");
    }
    if (st && st->BootServices && st->BootServices->Stall) {
        st->BootServices->Stall(2000000);
    }
    return status;
}

/* [UEFI Application Entry Point] */
EFI_STATUS EFIAPI efi_main(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *systab)
{
    EFI_BOOT_SERVICES *bs;
    EFI_LOADED_IMAGE_PROTOCOL *loaded_image = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = NULL;
    EFI_FILE_PROTOCOL *root = NULL;
    EFI_FILE_PROTOCOL *sheng_dir = NULL;
    EFI_FILE_PROTOCOL *existing = NULL;
    EFI_FILE_PROTOCOL *next_file = NULL;
    EFI_STATUS status;
    UINTN expected_len = sizeof(SHENG_NEXT_ENV_PAYLOAD) - 1;
    UINTN write_len = expected_len;

    if (!systab || !systab->BootServices) {
        return EFI_INVALID_PARAMETER;
    }

    bs = systab->BootServices;
    (VOID)efi_disable_watchdog(systab);

    if (!bs->HandleProtocol) {
        return fail_step(systab, L"HandleProtocol unavailable", EFI_UNSUPPORTED);
    }

    /* 1. Resolve the ESP device handle that loaded this image. */
    status = bs->HandleProtocol(
        image_handle,
        &EFI_LOADED_IMAGE_PROTOCOL_GUID,
        (VOID **)&loaded_image);
    if (EFI_ERROR(status) || !loaded_image || !loaded_image->DeviceHandle) {
        return fail_step(systab, L"HandleProtocol(LoadedImage)",
                         EFI_ERROR(status) ? status : EFI_NOT_FOUND);
    }

    /* 2. Open SimpleFileSystem on that exact ESP handle. */
    status = bs->HandleProtocol(
        loaded_image->DeviceHandle,
        &EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
        (VOID **)&sfs);
    if (EFI_ERROR(status) || !sfs || !sfs->OpenVolume) {
        return fail_step(systab, L"HandleProtocol(SimpleFileSystem)",
                         EFI_ERROR(status) ? status : EFI_UNSUPPORTED);
    }

    status = sfs->OpenVolume(sfs, &root);
    if (EFI_ERROR(status) || !root || !root->Open) {
        return fail_step(systab, L"OpenVolume",
                         EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
    }

    /* 3. Ensure /SHENG directory exists on the ESP. */
    status = root->Open(
        root,
        &sheng_dir,
        (CHAR16 *)L"SHENG",
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
        EFI_FILE_DIRECTORY);
    if (EFI_ERROR(status) || !sheng_dir) {
        root->Close(root);
        return fail_step(systab, L"Open(\\SHENG)",
                         EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
    }

    /* 4. Unlink any stale /SHENG/NEXT.ENV so no trailing bytes survive. */
    status = sheng_dir->Open(
        sheng_dir,
        &existing,
        (CHAR16 *)L"NEXT.ENV",
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
        0);
    if (!EFI_ERROR(status) && existing) {
        /* UEFI File->Delete() always closes the handle. */
        (VOID)existing->Delete(existing);
        existing = NULL;
    }

    /* 5. Create fresh /SHENG/NEXT.ENV and write exact payload. */
    status = sheng_dir->Open(
        sheng_dir,
        &next_file,
        (CHAR16 *)L"NEXT.ENV",
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
        0);
    if (EFI_ERROR(status) || !next_file) {
        sheng_dir->Close(sheng_dir);
        root->Close(root);
        return fail_step(systab, L"Create(\\SHENG\\NEXT.ENV)",
                         EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
    }

    status = next_file->Write(next_file, &write_len, (VOID *)SHENG_NEXT_ENV_PAYLOAD);
    if (EFI_ERROR(status) || write_len != expected_len) {
        next_file->Close(next_file);
        sheng_dir->Close(sheng_dir);
        root->Close(root);
        return fail_step(systab, L"Write(\\SHENG\\NEXT.ENV)",
                         EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
    }

    /* 6. Flush and close all handles before resetting. */
    status = next_file->Flush(next_file);
    if (EFI_ERROR(status)) {
        next_file->Close(next_file);
        sheng_dir->Close(sheng_dir);
        root->Close(root);
        return fail_step(systab, L"Flush(\\SHENG\\NEXT.ENV)", status);
    }

    status = next_file->Close(next_file);
    if (EFI_ERROR(status)) {
        sheng_dir->Close(sheng_dir);
        root->Close(root);
        return fail_step(systab, L"Close(\\SHENG\\NEXT.ENV)", status);
    }

    (VOID)sheng_dir->Flush(sheng_dir);
    (VOID)sheng_dir->Close(sheng_dir);
    (VOID)root->Close(root);

    /* 7. Cold reset so U-Boot preboot consumes /SHENG/NEXT.ENV before EFI init. */
    efi_println(systab->ConOut, L"android-a.efi: staged /SHENG/NEXT.ENV, requesting cold reset...");
    if (!systab->RuntimeServices || !systab->RuntimeServices->ResetSystem) {
        return fail_step(systab, L"ResetSystem unavailable", EFI_UNSUPPORTED);
    }

    systab->RuntimeServices->ResetSystem(EfiResetCold, EFI_SUCCESS, 0, NULL);

    return fail_step(systab, L"ResetSystem returned unexpectedly", EFI_DEVICE_ERROR);
}
