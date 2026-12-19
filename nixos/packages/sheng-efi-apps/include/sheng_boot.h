#ifndef SHENG_BOOT_H
#define SHENG_BOOT_H

#include "efi_min.h"

/*
 * 只从用户确认事件调用。固件应只暴露选中 ESP，且不得注入同名 SMBIOS 条目。
 * 从当前映像所在 ESP 重新验证条目。子程序返回即本次交接结束。
 */
EFI_STATUS sheng_boot_linux_once(EFI_SYSTEM_TABLE *st, EFI_HANDLE image,
                                 const char *selected_id);

#endif /* SHENG_BOOT_H */
