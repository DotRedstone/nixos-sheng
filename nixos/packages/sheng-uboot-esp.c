// SPDX-License-Identifier: GPL-2.0+
/* linux-boot 的 GPT 检查和本次启动的写入边界。仅用于 sheng Direct 和 Preview。 */
#include <blk.h>
#include <dm.h>
#include <dm/device-internal.h>
#include <env.h>
#include <fat.h>
#include <log.h>
#include <malloc.h>
#include <memalign.h>
#include <part.h>
#include <part_efi.h>
#include <sheng-uboot-esp.h>
#include <u-boot/crc.h>

/* 只支持板级 GPT v1、128 字节表项及常用扇区大小。限制损坏表头触发的分配。 */
#define MAX_ENTRIES 256

struct sheng_esp {
	struct blk_desc *desc;
	unsigned int number;
	u64 start, size;
	efi_guid_t disk;
	char uuid[UUID_STR_LEN + 1];
};

static struct sheng_esp bound;
static const efi_guid_t empty_guid;
static const efi_guid_t esp_type = PARTITION_SYSTEM_GUID;

/* 在使用任意长度或表地址之前验证两侧头部。归一化镜像字段后逐字节比对。 */
static bool read_header(struct blk_desc *desc, bool backup, gpt_header *hdr, u64 *table)
{
	u64 last = desc->lba - 1, lba = backup ? last : 1;
	u32 count, blocks, crc, per_block = desc->blksz / sizeof(gpt_entry);

	if (blk_dread(desc, lba, 1, hdr) != 1 ||
	    le64_to_cpu(hdr->signature) != GPT_HEADER_SIGNATURE_UBOOT ||
	    le32_to_cpu(hdr->revision) != GPT_HEADER_REVISION_V1 ||
	    le32_to_cpu(hdr->header_size) != sizeof(*hdr))
		return false;
	crc = le32_to_cpu(hdr->header_crc32);
	hdr->header_crc32 = 0;
	count = le32_to_cpu(hdr->num_partition_entries);
	if (crc32(0, (u8 *)hdr, sizeof(*hdr)) != crc || hdr->reserved1 ||
	    le64_to_cpu(hdr->my_lba) != lba || le64_to_cpu(hdr->alternate_lba) != (backup ? 1 : last) ||
	    !memcmp(&hdr->disk_guid, &empty_guid, sizeof(empty_guid)) ||
	    le32_to_cpu(hdr->sizeof_partition_entry) != sizeof(gpt_entry) ||
	    count < per_block || count > MAX_ENTRIES || count % per_block)
		return false;
	/* UFS 实际使用 1 或 3 个 4 KiB 块，仍为两端表项各预留 16 KiB。
	 * 备表起点以头部记录为准，表项末尾与备份头之间允许留白。 */
	blocks = count / per_block;
	*table = le64_to_cpu(hdr->partition_entry_lba);
	if (last <= 16384 / desc->blksz || last <= blocks + 2 || *table < 2 || *table > last - blocks ||
	    le64_to_cpu(hdr->first_usable_lba) < 2 + 16384 / desc->blksz ||
	    le64_to_cpu(hdr->last_usable_lba) >= last - 16384 / desc->blksz ||
	    le64_to_cpu(hdr->first_usable_lba) > le64_to_cpu(hdr->last_usable_lba) ||
	    (backup ? *table <= le64_to_cpu(hdr->last_usable_lba) :
		      *table + blocks > le64_to_cpu(hdr->first_usable_lba)))
		return false;
	hdr->my_lba = hdr->alternate_lba = hdr->partition_entry_lba = 0;
	return true;
}

/* 在同一主表中核对成对的 _a/_b，单独的后缀不足以证明是槽位。 */
static bool paired_slot(const gpt_entry *entries, u32 count, u32 index)
{
	u16 peer[PARTNAME_SZ];
	u32 len = 0, i;

	memcpy(peer, entries[index].partition_name, sizeof(peer));
	while (len < PARTNAME_SZ && peer[len])
		len++;
	if (len < 3 || peer[len - 2] != '_' ||
	    (peer[len - 1] != 'a' && peer[len - 1] != 'b'))
		return false;
	for (i = len; i < PARTNAME_SZ; i++)
		if (peer[i])
			return false;
	peer[len - 1] = peer[len - 1] == 'a' ? 'b' : 'a';
	for (i = 0; i < count; i++)
		if (!memcmp(entries[i].partition_name, peer, sizeof(peer)) &&
		    memcmp(&entries[i].partition_type_guid, &empty_guid, sizeof(empty_guid)))
			return true;
	return false;
}

/* 兼容高通 ABL 切槽仅更新非 ESP 盘 _a/_b 分区字节 54（A/B 槽位属性位 48..55）
 * 且不重写或滞后更新备份表项 CRC 的实机行为。除该字节外两张表必须逐字节相同，
 * 任何含 ESP 或 linux-boot 的盘均不允许此例外。 */
static bool slot_mirror(const gpt_entry *a, const gpt_entry *b, u32 count)
{
	static const u16 esp_name[PARTNAME_SZ] = u"linux-boot";
	const size_t slot = offsetof(gpt_entry, attributes) + 6;
	bool changed = false;
	u32 i;

	for (i = 0; i < count; i++) {
		const u8 *main = (const u8 *)&a[i], *mirror = (const u8 *)&b[i];

		if (!memcmp(&a[i].partition_type_guid, &esp_type, sizeof(esp_type)) ||
		    !memcmp(&b[i].partition_type_guid, &esp_type, sizeof(esp_type)) ||
		    !memcmp(a[i].partition_name, esp_name, sizeof(esp_name)) ||
		    !memcmp(b[i].partition_name, esp_name, sizeof(esp_name)))
			return false;
		if (!memcmp(main, mirror, sizeof(*a)))
			continue;
		if (!memcmp(&a[i].partition_type_guid, &empty_guid, sizeof(empty_guid)) ||
		    !paired_slot(a, count, i) ||
		    memcmp(main, mirror, slot) ||
		    memcmp(main + slot + 1, mirror + slot + 1, sizeof(*a) - slot - 1))
			return false;
		changed = true;
	}
	/* 两侧表项完全相同而备表 CRC 错误时，没有可归因的槽位差异。 */
	return changed;
}

static bool check_entries(struct blk_desc *desc, const gpt_header *hdr,
			  const gpt_entry *entries, struct sheng_esp *found)
{
	static const u16 name[PARTNAME_SZ] = u"linux-boot";
	u32 i, j;

	for (i = 0; i < le32_to_cpu(hdr->num_partition_entries); i++) {
		const gpt_entry *e = entries + i;
		u64 start = le64_to_cpu(e->starting_lba), end = le64_to_cpu(e->ending_lba);

		if (!memcmp(&e->partition_type_guid, &empty_guid, sizeof(empty_guid)))
			continue;
		if (start > end || start < le64_to_cpu(hdr->first_usable_lba) ||
		    end > le64_to_cpu(hdr->last_usable_lba) ||
		    !memcmp(&e->unique_partition_guid, &empty_guid, sizeof(empty_guid)))
			return false;
		for (j = 0; j < i; j++) {
			const gpt_entry *other = entries + j;

			if (!memcmp(&other->partition_type_guid, &empty_guid, sizeof(empty_guid)))
				continue;
			if ((start <= le64_to_cpu(other->ending_lba) &&
			     end >= le64_to_cpu(other->starting_lba)) ||
			    !memcmp(&e->unique_partition_guid, &other->unique_partition_guid,
				    sizeof(empty_guid)))
				return false;
		}
		if (memcmp(e->partition_name, name, sizeof(u"linux-boot")))
			continue;
		if (found->desc || memcmp(e->partition_name, name, sizeof(name)) ||
		    memcmp(&e->partition_type_guid, &esp_type, sizeof(esp_type)))
			return false;
		found->desc = desc;
		found->number = i + 1;
		found->start = start;
		found->size = end - start + 1;
		found->disk = hdr->disk_guid;
		uuid_bin_to_str(e->unique_partition_guid.b, found->uuid, UUID_STR_FORMAT_GUID);
	}
	return true;
}

/* 未识别的 LUN 不能掩盖损坏或读不全的第二份 GPT。只看分区表元数据。 */
static bool non_gpt_lun(struct blk_desc *desc)
{
	legacy_mbr *mbr = malloc_cache_aligned(desc->blksz);
	gpt_header *hdr = (void *)mbr;
	bool ok = false;
	int i;

	if (!mbr || blk_dread(desc, 0, 1, mbr) != 1)
		goto out;
	if (le16_to_cpu(mbr->signature) == MSDOS_MBR_SIGNATURE)
		for (i = 0; i < ARRAY_SIZE(mbr->partition_record); i++)
			if (mbr->partition_record[i].sys_ind == EFI_PMBR_OSTYPE_EFI_GPT)
				goto out;
	ok = blk_dread(desc, 1, 1, hdr) == 1 &&
	     le64_to_cpu(hdr->signature) != GPT_HEADER_SIGNATURE_UBOOT &&
	     blk_dread(desc, desc->lba - 1, 1, hdr) == 1 &&
	     le64_to_cpu(hdr->signature) != GPT_HEADER_SIGNATURE_UBOOT;
out:
	free(mbr);
	return ok;
}

static bool check_disk(struct blk_desc *desc, struct sheng_esp *found)
{
	gpt_header *primary, *backup;
	gpt_entry *a = NULL, *b = NULL;
	u64 first, second;
	u32 bytes, blocks, count, backup_crc;
	bool ok = false;

	if ((desc->blksz != 512 && desc->blksz != 4096) || desc->lba < 6)
		return false;
	if (desc->part_type != PART_TYPE_EFI)
		return non_gpt_lun(desc);
	primary = malloc_cache_aligned(desc->blksz);
	backup = malloc_cache_aligned(desc->blksz);
	if (!primary || !backup ||
	    !read_header(desc, false, primary, &first) ||
	    !read_header(desc, true, backup, &second))
		goto out;
	/* 两个 header CRC 已分别核验。仅将表项 CRC 留给下方按表内容判断。 */
	backup_crc = le32_to_cpu(backup->partition_entry_array_crc32);
	backup->partition_entry_array_crc32 = primary->partition_entry_array_crc32;
	if (memcmp(primary, backup, sizeof(*primary)))
		goto out;
	count = le32_to_cpu(primary->num_partition_entries);
	bytes = count * sizeof(gpt_entry);
	blocks = bytes / desc->blksz;
	a = malloc_cache_aligned(blocks * desc->blksz);
	b = malloc_cache_aligned(blocks * desc->blksz);
	if (!a || !b || blk_dread(desc, first, blocks, a) != blocks ||
	    blk_dread(desc, second, blocks, b) != blocks ||
	    crc32(0, (u8 *)a, bytes) != le32_to_cpu(primary->partition_entry_array_crc32) ||
	    !check_entries(desc, primary, a, found))
		goto out;
	if (!memcmp(a, b, bytes))
		ok = crc32(0, (u8 *)b, bytes) == backup_crc;
	else if (desc->blksz == 4096 && slot_mirror(a, b, count)) {
		debug("sheng: non-ESP A/B LUN %d slot attributes differ, backup CRC %s\n",
		      desc->devnum, crc32(0, (u8 *)b, bytes) == backup_crc ? "valid" : "stale");
		ok = true;
	}
out:
	free(a);
	free(b);
	free(primary);
	free(backup);
	return ok;
}

static bool discover(struct sheng_esp *found)
{
	enum uclass_id bus = IS_ENABLED(CONFIG_SANDBOX) ? UCLASS_HOST : UCLASS_SCSI;
	struct uclass *uc;
	struct udevice *dev;

	if (uclass_get(UCLASS_BLK, &uc))
		return false;
	uclass_foreach_dev(dev, uc) {
		struct blk_desc *desc = dev_get_uclass_plat(dev);

		if (desc->uclass_id != bus)
			continue;
		if (device_probe(dev))
			return false;
		if (!check_disk(desc, found))
			return false;
	}
	return found->desc != NULL;
}

bool sheng_esp_matches(struct blk_desc *desc, const struct disk_partition *part)
{
	return bound.desc && bound.desc == desc && part && part->start == bound.start &&
	       part->size == bound.size && part->blksz == desc->blksz &&
	       (part->bootable & PART_EFI_SYSTEM_PARTITION) &&
	       !strcmp((const char *)part->name, "linux-boot") &&
	       !strcmp(disk_partition_uuid(part), bound.uuid);
}

int sheng_esp_select(void)
{
	struct sheng_esp found = {};
	struct disk_partition info;

	memset(&bound, 0, sizeof(bound));
	if (!discover(&found) || part_get_info(found.desc, found.number, &info))
		return 1;
	bound = found;
	if (!sheng_esp_matches(found.desc, &info) ||
	    env_set_hex("android_esp_dev", found.desc->devnum) ||
	    env_set_hex("android_esp_part", found.number)) {
		memset(&bound, 0, sizeof(bound));
		return 1;
	}
	return 0;
}

int sheng_esp_check(bool pending)
{
	struct sheng_esp found = {};
	struct disk_partition info;
	loff_t size;
	int ret;

	if (!bound.desc || !discover(&found) || found.desc != bound.desc ||
	    found.number != bound.number || found.start != bound.start || found.size != bound.size ||
	    strcmp(found.uuid, bound.uuid) || memcmp(&found.disk, &bound.disk, sizeof(found.disk)) ||
	    env_get_hex("android_esp_dev", ~0UL) != found.desc->devnum ||
	    env_get_hex("android_esp_part", 0) != found.number ||
	    part_get_info(found.desc, found.number, &info) || !sheng_esp_matches(found.desc, &info))
		return 1;
	if (!pending)
		return 0;
	if (fat_set_blk_dev(found.desc, &info))
		return 1;
	ret = sheng_fat_file_size("NEXT.ENV", &size);
	if (ret == -ENOENT)
		return env_set("sheng_pending", "absent");
	if (ret)
		return 1;
	return env_set("sheng_pending", !size ? "empty" : size > 256 ? "oversize" : "present");
}

/* SCSI 扫描早于 select。EFI 初始化时只发布与重新核对的表项一致的分区设备。 */
struct udevice *sheng_esp_partition(void)
{
	struct udevice *child;

	if (sheng_esp_check(false))
		return NULL;
	device_foreach_child(child, bound.desc->bdev) {
		struct disk_part *part = dev_get_uclass_plat(child);

		if (device_get_uclass_id(child) == UCLASS_PARTITION &&
		    part->partnum == bound.number && sheng_esp_matches(bound.desc, &part->gpt_part_info))
			return child;
	}
	return NULL;
}

/* 仅在同一 ESP 上确认请求已消费且目标不存在后创建一次。失败不重写或删除。 */
int sheng_esp_save_report(void *data, size_t len)
{
	static const char path[] = "/SHENG/UXFDT.TXT";
	loff_t size, done;
	void *copy;
	int ret = 1;

	if (sheng_esp_check(true) || !env_get("sheng_pending") ||
	    strcmp(env_get("sheng_pending"), "empty") ||
	    sheng_fat_file_size("UXFDT.TXT", &size) != -ENOENT)
		return 1;
	copy = malloc_cache_aligned(len);
	if (!copy)
		return 1;
	if (!file_fat_write(path, data, 0, len, &done) && done == len &&
	    !sheng_fat_file_size("UXFDT.TXT", &size) && size == len &&
	    !fat_read_file(path, copy, 0, len, &done) && done == len && !memcmp(data, copy, len))
		ret = 0;
	free(copy);
	return ret;
}
