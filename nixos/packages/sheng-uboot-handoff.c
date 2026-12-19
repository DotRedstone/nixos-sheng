// SPDX-License-Identifier: GPL-2.0+
/* 仅编入 sheng Direct 与 Preview。控制台和 booti 由环境脚本负责。 */
#include <blk.h>
#include <command.h>
#include <part.h>
#include <sheng-uboot-esp.h>
#include <dm/device.h>
#include <efi_loader.h>
#include <env.h>
#include <hexdump.h>
#include <u-boot/sha256.h>
#include <init.h>
#include <lmb.h>
#include <mapmem.h>
#include <asm/global_data.h>
#include <asm/unaligned.h>
#include <linux/libfdt.h>
#include <linux/sizes.h>
#ifdef CONFIG_ARM64
#include <asm/system.h>
#include <asm/armv8/mmu.h>
#endif

DECLARE_GLOBAL_DATA_PTR;

#define FD_BASE 0xa7100000UL
#define FD_SIZE 0x300000UL
#define IMAGE_BASE 0xa8000000UL
#define FV_SOURCE (IMAGE_BASE + 0xc0)
#define IMAGE_END (FV_SOURCE + FD_SIZE)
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

/* 使用重定位时记录的映射边界，不能先解引用待检查的树来证明它可读。 */
static bool in_dram(ulong addr, ulong len)
{
	int i;

	if (!len || addr + len < addr)
		return false;
	for (i = 0; i < CONFIG_NR_DRAM_BANKS; i++) {
		u64 base = gd->dram[i].start;
		u64 size = gd->dram[i].size;

		if (base + size >= base && addr >= base && size >= len &&
		    addr - base <= size - len)
			return true;
	}
	return false;
}

/* libfdt 对缺失的 #address-cells 会给出默认值，此处必须有显式声明。 */
static bool two_cells(const void *tree, int node, const char *name)
{
	int len;
	const fdt32_t *value = fdt_getprop(tree, node, name, &len);

	return value && len == sizeof(*value) && fdt32_ld(value) == 2;
}

static bool safe_layout(const void *tree)
{
	int memory = fdt_path_offset(tree, "/memory");
	int reserved = fdt_path_offset(tree, "/reserved-memory");
	int splash = fdt_path_offset(tree, "/reserved-memory/splash_region");
	bool image_ok = false, tree_ok = false;
	const fdt64_t *reg;
	int len, i, node;
	u64 start, size;

	if (memory < 0 || reserved < 0 || splash < 0 ||
	    !two_cells(tree, 0, "#address-cells") || !two_cells(tree, 0, "#size-cells") ||
	    !two_cells(tree, reserved, "#address-cells") || !two_cells(tree, reserved, "#size-cells") ||
	    !fdt_getprop(tree, reserved, "ranges", &len) || len)
		return false;

	reg = fdt_getprop(tree, memory, "reg", &len);
	if (!reg || len % 16)
		return false;
	for (i = 0; i < len / 8; i += 2) {
		start = fdt64_ld(reg + i);
		size = fdt64_ld(reg + i + 1);
		if (!size || start + size < start)
			return false;
		image_ok |= start <= FD_BASE && start + size >= IMAGE_END;
		tree_ok |= start <= TREE_BASE && start + size >= TREE_END;
	}
	if (!image_ok || !tree_ok || !in_dram(FD_BASE, IMAGE_END - FD_BASE) ||
	    !in_dram(TREE_BASE, TREE_SIZE) ||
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
		/* 只接受能直接转换为物理区间的静态保留，不猜测动态分配结果。 */
		if (!reg || !len || len % 16 || fdt_getprop(tree, node, "size", NULL))
			return false;
		for (i = 0; i < len / 8; i += 2) {
			size = fdt64_ld(reg + i + 1);
			if (!size || conflicts(fdt64_ld(reg + i), size))
				return false;
		}
	}
	return true;
}

static int prepare_tree(void)
{
	static const char *const stale[] = { "linux,initrd-start", "linux,initrd-end" };
	ulong addr = env_get_hex("prevbl_fdt_addr", 0);
	u32 size;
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
	if (!in_dram(addr, sizeof(struct fdt_header)))
		return CMD_RET_FAILURE;
	src = map_sysmem(addr, sizeof(struct fdt_header));
	size = fdt_totalsize(src);
	unmap_sysmem(src);
	if (size < sizeof(struct fdt_header) || size > SZ_1M ||
	    !in_dram(addr, size) || conflicts(addr, size))
		return CMD_RET_FAILURE;
	src = map_sysmem(addr, size);
	if (fdt_check_full(src, size) || !safe_layout(src)) {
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

/* sheng.fdf 的外层 FV 只有一组 4 KiB 块及终止项。结构校验不证明来源。 */
static int check_fv(void)
{
	const u8 *fv;
	const char *pin = SHENG_UNIXNU_FD_SHA256;
	u8 expected[SHA256_SUM_LEN], actual[SHA256_SUM_LEN];
	u16 sum = 0;
	int i;
	bool ok;

	if (strlen(pin) != 2 * SHA256_SUM_LEN || hex2bin(expected, pin, sizeof(expected)) ||
	    !in_dram(FV_SOURCE, FD_SIZE))
		return CMD_RET_FAILURE;
	fv = map_sysmem(FV_SOURCE, FD_SIZE);
	for (i = 0; i < 72; i += 2)
		sum += get_unaligned_le16(fv + i);
	ok = !sum && get_unaligned_le64(fv + 32) == FD_SIZE &&
	     !memcmp(fv + 40, "_FVH", 4) && get_unaligned_le16(fv + 48) == 72 &&
	     fv[55] == 2 && get_unaligned_le32(fv + 56) == FD_SIZE / SZ_4K &&
	     get_unaligned_le32(fv + 60) == SZ_4K && !get_unaligned_le64(fv + 64);
	/* 同盘摘要负责传输校验。允许执行的整个卷由固件构建时固定。 */
	if (ok) {
		sha256_csum_wd(fv, FD_SIZE, actual, CHUNKSZ_SHA256);
		ok = !memcmp(expected, actual, sizeof(expected));
	}
	unmap_sysmem(fv);
	return ok ? CMD_RET_SUCCESS : CMD_RET_FAILURE;
}

static int do_sheng_handoff(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	if (argc != 2)
		return CMD_RET_USAGE;
	if (!strcmp(argv[1], "select"))
		return sheng_esp_select();
	if (!strcmp(argv[1], "esp"))
		return sheng_esp_check(false);
	if (!strcmp(argv[1], "pending"))
		return sheng_esp_check(true);
	if (!strcmp(argv[1], "encode"))
		return next_request(true);
	if (!strcmp(argv[1], "decode"))
		return next_request(false);
	if (!strcmp(argv[1], "prepare"))
		return prepare_tree();
	if (!strcmp(argv[1], "fv"))
		return check_fv();
	return CMD_RET_USAGE;
}

U_BOOT_CMD(sheng_handoff, 2, 0, do_sheng_handoff,
	   "Sheng one-shot request and UniXNU ABL FDT", "select|esp|pending|encode|decode|prepare|fv");
