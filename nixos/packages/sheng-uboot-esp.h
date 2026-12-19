// SPDX-License-Identifier: GPL-2.0+
#ifndef SHENG_UBOOT_ESP_H
#define SHENG_UBOOT_ESP_H

struct blk_desc;
struct disk_partition;
struct udevice;

bool sheng_esp_matches(struct blk_desc *desc, const struct disk_partition *part);
struct udevice *sheng_esp_partition(void);
int sheng_esp_select(void);
int sheng_esp_check(bool pending);
int sheng_fat_file_size(const char *name, loff_t *size);
int sheng_esp_save_report(void *data, size_t len);

#endif
