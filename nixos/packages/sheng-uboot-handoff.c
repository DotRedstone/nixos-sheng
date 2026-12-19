// SPDX-License-Identifier: GPL-2.0+
/* 仅编入 sheng direct 探针。FAT I/O、控制台和 booti 由环境脚本负责。 */
#include <blk.h>
#include <command.h>
#include <part.h>
#include <dm/device.h>
#include <efi_loader.h>
#include <env.h>
#include <init.h>
#include <lmb.h>
#include <mapmem.h>
#include <linux/libfdt.h>
#include <linux/sizes.h>
#ifdef CONFIG_ARM64
#include <asm/system.h>
#include <asm/armv8/mmu.h>
#endif

#define FD_BASE 0xa7100000UL
#define IMAGE_BASE 0xa8000000UL
#define IMAGE_END (IMAGE_BASE + 0x3000c0)
#define TREE_BASE 0xb4000000UL
#define TREE_SIZE SZ_2M
#define TREE_END (TREE_BASE + TREE_SIZE)

/* 不解释 ESP 上的命令或变量。兼容旧 Android env export -t 的结尾 NUL。 */
static int next_request(bool encode)
{
	static const char ui[] = "sheng_next=boot-ui\n";
	static const char android[] = "sheng_next=android-a\n";
	static const char unixnu[] = "sheng_next=unixnu\n";
	ulong addr = env_get_hex("scriptaddr", 0);
	ulong len = env_get_hex("filesize", 0);
	const char *target = env_get("sheng_next");
	char *buf;
	int ret = CMD_RET_FAILURE;

	if (!addr)
		return CMD_RET_FAILURE;
	buf = map_sysmem(addr, sizeof(android));
	if (encode) {
		if (target && !strcmp(target, "unixnu")) {
			memcpy(buf, unixnu, sizeof(unixnu) - 1);
			ret = env_set_hex("filesize", sizeof(unixnu) - 1);
		} else if (target && !strcmp(target, "android-a")) {
			memcpy(buf, android, sizeof(android) - 1);
			ret = env_set_hex("filesize", sizeof(android) - 1);
		}
	} else {
		env_set("sheng_next", NULL);
		if (len == sizeof(unixnu) - 1 && !memcmp(buf, unixnu, len))
			ret = env_set("sheng_next", "unixnu");
		else if (len == sizeof(ui) - 1 && !memcmp(buf, ui, len))
			ret = env_set("sheng_next", "boot-ui");
		else if ((len == sizeof(android) - 1 || len == sizeof(android)) &&
			 !memcmp(buf, android, len))
			ret = env_set("sheng_next", "android-a");
	}
	unmap_sysmem(buf);
	return ret;
}

/* 覆盖 FD、SEC 栈和堆、Image 与带 booti 额外填充的 FDT。 */
static bool conflicts(u64 start, u64 size)
{
	u64 end = start + size;

	return end < start || (start < IMAGE_END && FD_BASE < end) ||
	       (start < TREE_END && TREE_BASE < end);
}

static bool safe_layout(const void *tree, ulong source)
{
	int memory = fdt_path_offset(tree, "/memory");
	int reserved = fdt_path_offset(tree, "/reserved-memory");
	int splash = fdt_path_offset(tree, "/reserved-memory/splash_region");
	bool image_ok = false, tree_ok = false;
	const fdt64_t *reg;
	int len, i, node;
	u64 start, size;

	if (memory < 0 || reserved < 0 || splash < 0 ||
	    fdt_address_cells(tree, 0) != 2 || fdt_size_cells(tree, 0) != 2 ||
	    fdt_address_cells(tree, reserved) != 2 || fdt_size_cells(tree, reserved) != 2 ||
	    conflicts(source, fdt_totalsize(tree)))
		return false;

	reg = fdt_getprop(tree, memory, "reg", &len);
	if (!reg || len % 16)
		return false;
	for (i = 0; i < len / 8; i += 2) {
		start = fdt64_ld(reg + i);
		size = fdt64_ld(reg + i + 1);
		if (start + size < start)
			return false;
		image_ok |= start <= FD_BASE && start + size >= IMAGE_END;
		tree_ok |= start <= TREE_BASE && start + size >= TREE_END;
	}
	if (!image_ok || !tree_ok ||
	    lmb_get_free_size(FD_BASE) < IMAGE_END - FD_BASE ||
	    lmb_get_free_size(TREE_BASE) < TREE_SIZE)
		return false;

	reg = fdt_getprop(tree, splash, "reg", &len);
	if (!reg || len != 16 || fdt64_ld(reg) != 0xb8000000 ||
	    fdt64_ld(reg + 1) != 0x2b00000)
		return false;

	for (i = 0; i < fdt_num_mem_rsv(tree); i++)
		if (fdt_get_mem_rsv(tree, i, &start, &size) || conflicts(start, size))
			return false;
	fdt_for_each_subnode(node, tree, reserved) {
		reg = fdt_getprop(tree, node, "reg", &len);
		if (!reg)
			continue;
		if (len % 16)
			return false;
		for (i = 0; i < len / 8; i += 2)
			if (conflicts(fdt64_ld(reg + i), fdt64_ld(reg + i + 1)))
				return false;
	}
	return true;
}

static int prepare_tree(void)
{
	static const char *const stale[] = { "linux,initrd-start", "linux,initrd-end" };
	ulong addr = env_get_hex("prevbl_fdt_addr", 0);
	const void *src;
	void *dst;
	int chosen, i, err, ret = CMD_RET_FAILURE;

	/* 锁定版本 efi_setup.c 中 OBJ_LIST_NOT_INITIALIZED 为 1。 */
	if (!of_machine_is_compatible("xiaomi,sheng") || !addr || (addr & 7) ||
	    efi_obj_list_initialized != 1 ||
	    env_get_yesno("sheng_charger_boot") == 1)
		return CMD_RET_FAILURE;
#ifdef CONFIG_ARM64
	if (addr != get_prev_bl_fdt_addr())
		return CMD_RET_FAILURE;
	printf("UniXNU preboot EL%u\n", current_el());
#endif
	src = map_sysmem(addr, SZ_1M);
	if (fdt_check_full(src, SZ_1M) || !safe_layout(src, addr)) {
		puts("UniXNU: unsafe ABL FDT or RAM layout\n");
		unmap_sysmem(src);
		return CMD_RET_FAILURE;
	}
	dst = map_sysmem(TREE_BASE, TREE_SIZE);
	if (fdt_open_into(src, dst, TREE_SIZE - CONFIG_SYS_FDT_PAD))
		goto out;
	chosen = fdt_path_offset(dst, "/chosen");
	if (chosen < 0 || fdt_setprop_string(dst, chosen, "bootargs", ""))
		goto out;
	for (i = 0; i < ARRAY_SIZE(stale); i++) {
		err = fdt_delprop(dst, chosen, stale[i]);
		if (err && err != -FDT_ERR_NOTFOUND)
			goto out;
	}
	ret = CMD_RET_SUCCESS;
out:
	unmap_sysmem(dst);
	unmap_sysmem(src);
	return ret;
}

/* Hush 的 fatwrite 绕过 EFI BlockIO，必须单独核对 GPT 名称和 ESP 类型。 */
static int check_esp(void)
{
	const char *dev = env_get("android_esp_dev");
	ulong part = env_get_hex("android_esp_part", 0);
	const char *iface = IS_ENABLED(CONFIG_SANDBOX) ? "host" : "scsi";
	struct disk_partition info;
	struct blk_desc *desc;

	if (!dev || !part || blk_get_device_by_str(iface, dev, &desc) < 0 ||
	    desc->part_type != PART_TYPE_EFI || part_get_info(desc, part, &info) ||
	    !(info.bootable & PART_EFI_SYSTEM_PARTITION) ||
	    strcmp((const char *)info.name, "linux-boot"))
		return CMD_RET_FAILURE;
	return CMD_RET_SUCCESS;
}

static int do_sheng_handoff(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	if (argc != 2)
		return CMD_RET_USAGE;
	if (!strcmp(argv[1], "esp"))
		return check_esp();
	if (!strcmp(argv[1], "encode"))
		return next_request(true);
	if (!strcmp(argv[1], "decode"))
		return next_request(false);
	if (!strcmp(argv[1], "prepare"))
		return prepare_tree();
	return CMD_RET_USAGE;
}

U_BOOT_CMD(sheng_handoff, 2, 0, do_sheng_handoff,
	   "Sheng one-shot request and UniXNU ABL FDT", "esp|encode|decode|prepare");
