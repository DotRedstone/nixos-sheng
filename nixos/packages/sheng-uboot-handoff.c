// SPDX-License-Identifier: GPL-2.0+
/* 仅编入绑定 FD 的 sheng Preview 与回归沙盒。控制台和 booti 由环境脚本负责。 */
#include <blk.h>
#include <command.h>
#include <part.h>
#include <sheng-uboot-esp.h>
#include <dm/device.h>
#include <efi_loader.h>
#include <env.h>
#include <fat.h>
#include <hexdump.h>
#include <u-boot/sha256.h>
#include <init.h>
#include <lmb.h>
#include <mapmem.h>
#include <malloc.h>
#include <memalign.h>
#include <vsprintf.h>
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
#define FV_SOURCE (IMAGE_BASE + 0x150)
#define IMAGE_END (FV_SOURCE + FD_SIZE)
#define TREE_BASE 0xb4000000UL
#define TREE_SIZE SZ_2M
#define TREE_END (TREE_BASE + TREE_SIZE)
/* 仅与带保留描述符的 shengPkg 一起使用，紧邻 RMTFS。 */
#define RD_BASE 0xbfd00000UL
#define RD_CAP (208UL * SZ_1M)
#define RD_END (RD_BASE + RD_CAP)
/* SEC 在建立 MMU 前就用具名 DXE Heap 创建 HOB，不能借用其中任何一页。 */
#define HEAP_BASE 0xbab00000UL
#define HEAP_END (SHENG_INITRD_SIZE ? RD_BASE : 0xc7cc0000UL)
#define HEAP_SIZE (HEAP_END - HEAP_BASE)

static_assert(TREE_END <= 0xb8000000UL && 0xb8000000UL + 0x2b00000 == HEAP_BASE);
static_assert(HEAP_SIZE == (SHENG_INITRD_SIZE ? 0x05200000UL : 0x0d1c0000UL));
static_assert(RD_END == 0xccd00000UL);
static_assert(!SHENG_INITRD_SIZE || (SHENG_INITRD_SIZE >= SZ_32M &&
	      SHENG_INITRD_SIZE <= RD_CAP && !(SHENG_INITRD_SIZE % 512)));
static bool tree_ready, volume_ready;

/* 不解释 ESP 上的命令或变量。兼容旧 Android env export -t 的结尾 NUL。 */
static int next_request(bool encode)
{
	static const char ui[] = "sheng_next=boot-ui\n";
	static const char android[] = "sheng_next=android-a\n";
	static const char touch[] = "sheng_next=touch-probe\n";
	static const char firmware[] = "sheng_next=touch-fw\n";
	static const char diagnostic[] = "sheng_next=unixnu-fdt\n";
	static const char unixnu[] = "sheng_next=unixnu\n";
	ulong addr = env_get_hex("scriptaddr", 0);
	ulong len = env_get_hex("filesize", 0);
	const char *target = env_get("sheng_next");
	char *buf;
	int ret = CMD_RET_FAILURE;

	if (!addr)
		return CMD_RET_FAILURE;
	buf = map_sysmem(addr, max(sizeof(android), sizeof(diagnostic)));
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
		else if (len == sizeof(touch) - 1 && !memcmp(buf, touch, len))
			ret = env_set("sheng_next", "touch-probe");
		else if (len == sizeof(firmware) - 1 && !memcmp(buf, firmware, len))
			ret = env_set("sheng_next", "touch-fw");
		else if (len == sizeof(diagnostic) - 1 && !memcmp(buf, diagnostic, len))
			ret = env_set("sheng_next", "unixnu-fdt");
		else if (len == sizeof(ui) - 1 && !memcmp(buf, ui, len))
			ret = env_set("sheng_next", "boot-ui");
		else if ((len == sizeof(android) - 1 || len == sizeof(android)) &&
			 !memcmp(buf, android, len))
			ret = env_set("sheng_next", "android-a");
	}
	unmap_sysmem(buf);
	return ret;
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

/* 日志只记布局和判定，不复制 bootargs、FDT 原文、内存内容或设备标识。 */
#define REPORT_MAX SZ_32K

struct layout_log {
	char *data;
	size_t used;
	bool overflow;
	bool heap_blocked, rd_blocked;
};

/* 实际占用逐窗记录。动态池的候选选址只作试算，不能记成已发生的冲突。 */
static bool conflicts(u64 start, u64 size, struct layout_log *log)
{
	u64 end = start + size;
	bool heap = start < HEAP_END && HEAP_BASE < end;
	bool rd = SHENG_INITRD_SIZE && start < RD_END && RD_BASE < end;

	if (log) {
		log->heap_blocked |= heap;
		log->rd_blocked |= rd;
	}
	return end < start || (start < IMAGE_END && FD_BASE < end) ||
	       (start < TREE_END && TREE_BASE < end) || heap || rd;
}

static void __printf(2, 3) record(struct layout_log *log, const char *fmt, ...)
{
	va_list args;
	int n;

	if (!log || log->overflow)
		return;
	va_start(args, fmt);
	n = vsnprintf(log->data + log->used, REPORT_MAX - log->used, fmt, args);
	va_end(args);
	if (n < 0 || n >= REPORT_MAX - log->used)
		log->overflow = true;
	else
		log->used += n;
}

static bool listed(const char *name, const char *const *names, int count)
{
	int i;

	for (i = 0; i < count; i++)
		if (!strcmp(name, names[i]))
			return true;
	return false;
}

/* 仅接受单个、完整的兼容字符串，不能匹配列表中的任意一项。 */
static bool exact_string(const void *tree, int node, const char *prop, const char *value)
{
	int len;
	const char *s = fdt_getprop(tree, node, prop, &len);

	return s && len == strlen(value) + 1 && !memcmp(s, value, len);
}

static bool pstore_window(const void *tree, int node, const char *name, u64 start, u64 size)
{
	/* 仅同一块 sheng Linux pstore。其他用途的标志或额外描述一律不借用。 */
	static const char *const props[] = {
		"compatible", "reg", "console-size", "pmsg-size", "record-size",
		"ecc-size", "mem-type", "phandle", "linux,phandle", "status",
	};
	int offset;

	if ((strcmp(name, "ramoops@0xa7000000") && strcmp(name, "ramoops@a7000000")) ||
	    start != 0xa7000000 || size != SZ_4M || start + size != FD_BASE + FD_SIZE ||
	    !exact_string(tree, node, "compatible", "ramoops") ||
	    (fdt_getprop(tree, node, "status", NULL) && !exact_string(tree, node, "status", "okay")))
		return false;
	fdt_for_each_property_offset(offset, tree, node) {
		const char *key;

		if (!fdt_getprop_by_offset(tree, offset, &key, NULL) ||
		    !listed(key, props, ARRAY_SIZE(props)))
			return false;
	}
	return true;
}

/* 只认历史 ABL 样本中的空描述符。动态池的 alloc-ranges 是 Linux 的选址
 * 约束，尚无物理分配。ShengBootMemoryDxe 也只消费非零 reg。 */
static bool unallocated(const void *tree, int node, const char *name, struct layout_log *log)
{
	static const char *const empty[] = {
		"xbl_dt_log_merged@81a00000", "trust_ui_vm_region@f3800000",
		"trust_ui_vm_dump@0xf78ee000", "trust_ui_vm_qrtr@0xf78ef000",
		"trust_ui_vm_vblk0_ring@0xf78f8000", "trust_ui_vm_vblk1_ring@0xf78fc000",
		"trust_ui_vm_swiotlb@0xf7900000", "oem_vm_vblk0_ring@f7afc000",
		"oem_vm_swiotlb@f7b00000",
	};
	static const char *const dynamic[] = {
		"va_md_mem_region", "sp_region", "cdsp_eva_region", "adsp_heap_region",
		"user_contig_region", "qseecom_region", "secure_cdsp_region",
		"non_secure_display_region", "demura_heap_region", "qseecom_ta_region",
		"qmc_dma_region", "audio_cma_region", "sdsp_region", "linux,cma",
		"debug_kinfo_region", "mem_dump_region", "cnss_wlan_region",
	};
	int len, alen, rlen, i;
	const fdt64_t *size = fdt_getprop(tree, node, "size", &len);
	const fdt64_t *align = fdt_getprop(tree, node, "alignment", &alen);
	const fdt64_t *ranges = fdt_getprop(tree, node, "alloc-ranges", &rlen);
	u64 bytes = 0, alignment = 1;
	bool fits = !ranges;

	if (align) {
		if (alen != 8)
			return false;
		alignment = fdt64_ld(align);
		if (!alignment || (alignment & (alignment - 1)))
			return false;
	}
	if (size) {
		if (len != 8 || !listed(name, dynamic, ARRAY_SIZE(dynamic)))
			return false;
		bytes = fdt64_ld(size);
		if (!bytes)
			return false;
	} else if (align) {
		int flag_len;

		if (ranges || strcmp(name, "oem_vm_region@f7c00000") ||
		    alignment != 0x400000 ||
		    !exact_string(tree, node, "compatible", "shared-dma-pool") ||
		    !fdt_getprop(tree, node, "reusable", &flag_len) || flag_len ||
		    fdt_getprop(tree, node, "no-map", NULL))
			return false;
	} else if (!((!ranges && listed(name, empty, ARRAY_SIZE(empty))) ||
		     (!strcmp(name, "ramoops_region") &&
		      exact_string(tree, node, "compatible", "ramoops")))) {
		return false;
	}
	if (ranges && (!rlen || rlen % 16))
		return false;
	for (i = 0; ranges && i < rlen / 8; i += 2) {
		u64 base = fdt64_ld(ranges + i), span = fdt64_ld(ranges + i + 1);
		u64 pad = -base & (alignment - 1);

		record(log, "  alloc %llx +%llx\n", base, span);
		if (!span || base + span < base)
			return false;
		/* 不能把只允许落在交接窗口内的申请视作未定位的普通池。 */
		if (pad <= span && bytes <= span - pad) {
			u64 first = base + pad;
			u64 last = (base + span - bytes) & ~(alignment - 1);

			fits |= !bytes || !conflicts(first, bytes, NULL) || !conflicts(last, bytes, NULL);
		}
	}
	record(log, "  %s size=%llx align=%llx\n", size ? "dynamic" : "placeholder",
	       bytes, alignment);
	return fits;
}

static bool reservation(const void *tree, int node, const char *name, bool *pstore,
			struct layout_log *log)
{
	int len, i;
	const fdt64_t *reg = fdt_getprop(tree, node, "reg", &len);
	bool ok = true;

	if (fdt_first_subnode(tree, node) != -FDT_ERR_NOTFOUND)
		return false;
	if (!reg)
		return len == -FDT_ERR_NOTFOUND && unallocated(tree, node, name, log);
	if (!len || len % 16 || fdt_getprop(tree, node, "size", NULL) ||
	    fdt_getprop(tree, node, "alloc-ranges", NULL))
		return false;
	for (i = 0; i < len / 8; i += 2) {
		u64 start = fdt64_ld(reg + i), size = fdt64_ld(reg + i + 1);
		const char *result = "clear";

		if (!size && len == 16 && !start &&
		    (!strcmp(name, "demura_region_0") || !strcmp(name, "demura_region_1"))) {
			result = "placeholder";
		} else if (!size || conflicts(start, size, log)) {
			if (!*pstore && len == 16 && pstore_window(tree, node, name, start, size)) {
				result = "PERSISTENT_LOG_OVERWRITE";
				*pstore = true;
			} else {
				result = "BLOCK";
				ok = false;
			}
		}
		record(log, "  reg %llx +%llx %s\n", start, size, result);
	}
	return ok;
}

static bool check_lmb(struct layout_log *log)
{
	struct lmb *lmb = lmb_get();
	u64 image = lmb_get_free_size(FD_BASE), tree = lmb_get_free_size(TREE_BASE);
	u64 heap = lmb_get_free_size(HEAP_BASE);
	bool heap_ok = in_dram(HEAP_BASE, HEAP_SIZE) && heap >= HEAP_SIZE;
	bool ok = in_dram(FD_BASE, IMAGE_END - FD_BASE) && in_dram(TREE_BASE, TREE_SIZE) &&
		  image >= IMAGE_END - FD_BASE && tree >= TREE_SIZE && heap_ok;
	int i;

	record(log, "FD %lx..%lx free=%llx FDT %lx..%lx free=%llx\n",
	       FD_BASE, IMAGE_END, image, TREE_BASE, TREE_END, tree);
	record(log, "HEAP %lx..%lx free=%llx RAM/LMB=%s\n", HEAP_BASE, HEAP_END,
	       heap, heap_ok ? "OK" : "BLOCK");
	if (log)
		log->heap_blocked = !heap_ok;
	if (SHENG_INITRD_SIZE) {
		u64 avail = lmb_get_free_size(RD_BASE);
		bool rd_ok = in_dram(RD_BASE, RD_CAP) && avail >= RD_CAP;

		record(log, "INITRD %lx..%lx reserve-end=%lx free=%llx RAM/LMB=%s\n",
		       RD_BASE, RD_BASE + SHENG_INITRD_SIZE, RD_END, avail, rd_ok ? "OK" : "BLOCK");
		if (log)
			log->rd_blocked = !rd_ok;
		ok &= rd_ok;
	} else {
		record(log, "INITRD none\n");
	}
	for (i = 0; i < CONFIG_NR_DRAM_BANKS; i++)
		if (gd->dram[i].size)
			record(log, "bank %llx +%llx\n", (u64)gd->dram[i].start, (u64)gd->dram[i].size);
	for (i = 0; i < lmb->used_mem.count; i++) {
		const struct lmb_region *r = alist_get(&lmb->used_mem, i, struct lmb_region);
		bool hit = conflicts(r->base, r->size, log);

		record(log, "LMB used %llx +%llx flags=%x %s\n", (u64)r->base, (u64)r->size,
		       r->flags, hit ? "BLOCK" : "clear");
		ok &= !hit;
	}
	record(log, "RAM/LMB %s\n", ok ? "OK" : "BLOCK");
	return ok;
}

static bool safe_layout(const void *tree, struct layout_log *log)
{
	int memory = fdt_path_offset(tree, "/memory");
	int reserved = fdt_path_offset(tree, "/reserved-memory");
	int splash = fdt_path_offset(tree, "/reserved-memory/splash_region");
	bool image_ok = false, tree_ok = false, pstore = false, ok = true;
	bool heap_ok = false, rd_ok = !SHENG_INITRD_SIZE;
	const fdt64_t *reg;
	int len, i, node;
	u64 start, size;

	if (memory < 0 || reserved < 0 || !two_cells(tree, 0, "#address-cells") ||
	    !two_cells(tree, 0, "#size-cells") || !two_cells(tree, reserved, "#address-cells") ||
	    !two_cells(tree, reserved, "#size-cells") ||
	    !fdt_getprop(tree, reserved, "ranges", &len) || len) {
		record(log, "BLOCK memory/reserved-memory cells or ranges\n");
		return false;
	}

	reg = fdt_getprop(tree, memory, "reg", &len);
	if (!reg || !len || len % 16) {
		record(log, "BLOCK memory reg\n");
		return false;
	}
	for (i = 0; i < len / 8; i += 2) {
		start = fdt64_ld(reg + i);
		size = fdt64_ld(reg + i + 1);
		record(log, "memory %llx +%llx\n", start, size);
		if (!size)
			continue;
		if (start + size < start)
			ok = false;
		image_ok |= start <= FD_BASE && start + size >= IMAGE_END;
		tree_ok |= start <= TREE_BASE && start + size >= TREE_END;
		heap_ok |= start <= HEAP_BASE && start + size >= HEAP_END;
		rd_ok |= start <= RD_BASE && start + size >= RD_END;
	}
	if (log) {
		log->heap_blocked |= !heap_ok;
		log->rd_blocked |= !rd_ok;
	}
	if (!image_ok || !tree_ok || !heap_ok || !rd_ok || !ok) {
		record(log, "BLOCK memory coverage FD=%d FDT=%d HEAP=%d INITRD=%d\n",
		       image_ok, tree_ok, heap_ok, rd_ok);
		ok = false;
	}
	reg = splash < 0 ? NULL : fdt_getprop(tree, splash, "reg", &len);
	if (!reg || len != 16 || fdt64_ld(reg) != 0xb8000000 ||
	    fdt64_ld(reg + 1) != 0x2b00000) {
		record(log, "BLOCK splash\n");
		ok = false;
	}
	if (fdt_path_offset(tree, "/chosen") < 0) {
		record(log, "BLOCK chosen\n");
		ok = false;
	}
	for (i = 0; i < fdt_num_mem_rsv(tree); i++) {
		bool hit;

		if (fdt_get_mem_rsv(tree, i, &start, &size))
			return false;
		hit = conflicts(start, size, log);
		record(log, "memreserve %llx +%llx %s\n", start, size,
		       hit ? "BLOCK" : "clear");
		ok &= !hit;
	}
	fdt_for_each_subnode(node, tree, reserved) {
		const char *name = fdt_get_name(tree, node, &len);
		bool valid;

		if (!name || len <= 0 || len > 127 || strpbrk(name, "\r\n"))
			return false;
		record(log, "node %s%s%s\n", name,
		       exact_string(tree, node, "compatible", "ramoops") ? " compatible=ramoops" : "",
		       fdt_getprop(tree, node, "no-map", NULL) ? " no-map" : "");
		valid = reservation(tree, node, name, &pstore, log);
		if (!valid)
			record(log, "  BLOCK reservation\n");
		ok &= valid;
	}
	if (pstore && ok && !log)
		puts("UniXNU: FD will overwrite sheng ramoops/pstore\n");
	return ok;
}

/* 诊断与真实路径共用所有只读检查，只有真实交接可以映射目标工作区。 */
static int inspect_tree(struct layout_log *log)
{
	static const char *const stale[] = { "linux,initrd-start", "linux,initrd-end" };
	ulong addr = env_get_hex("prevbl_fdt_addr", 0);
	u32 size;
	const void *src;
	void *dst;
	int chosen, i, err, ret = CMD_RET_FAILURE;
	bool ok = check_lmb(log);

	record(log, "prevbl_fdt_addr=%lx\n", addr);
#ifdef CONFIG_ARM64
	record(log, "x0=%llx EL%u\n", (u64)get_prev_bl_fdt_addr(), current_el());
	if (addr != get_prev_bl_fdt_addr()) {
		record(log, "BLOCK x0 mismatch\n");
		return CMD_RET_FAILURE;
	}
	if (!log)
		printf("UniXNU preboot EL%u\n", current_el());
#endif
	if (!addr || (addr & 7) || !in_dram(addr, sizeof(struct fdt_header))) {
		record(log, "BLOCK source header\n");
		return CMD_RET_FAILURE;
	}
	src = map_sysmem(addr, sizeof(struct fdt_header));
	size = fdt_totalsize(src);
	unmap_sysmem(src);
	record(log, "totalsize=%x\n", size);
	if (size < sizeof(struct fdt_header) || size > SZ_1M || !in_dram(addr, size)) {
		record(log, "BLOCK source length\n");
		return CMD_RET_FAILURE;
	}
	if (conflicts(addr, size, log)) {
		record(log, "BLOCK source overlap\n");
		ok = false;
	}
	src = map_sysmem(addr, size);
	err = fdt_check_full(src, size);
	if (err) {
		record(log, "BLOCK fdt_check_full=%d\n", err);
		goto out_src;
	}
	if (!safe_layout(src, log) || !ok) {
		puts("UniXNU: unsafe ABL FDT or RAM layout\n");
		goto out_src;
	}
	if (log) {
		ret = CMD_RET_SUCCESS;
		goto out_src;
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
out_src:
	unmap_sysmem(src);
	return ret;
}

/* 仅在同一 ESP 上确认请求已消费且目标不存在后创建一次。失败不重写或删除。 */
static int sheng_esp_save_report(void *data, size_t len)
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

static int prepare_tree(bool diagnostic)
{
	struct layout_log log = {};
	int ret;

	tree_ready = volume_ready = false;
	/* 锁定版本 efi_setup.c 中 OBJ_LIST_NOT_INITIALIZED 为 1。 */
	if (!of_machine_is_compatible("xiaomi,sheng") || efi_obj_list_initialized != 1 ||
	    env_get_yesno("sheng_charger_boot") == 1 || env_get_yesno("sheng_maintenance") == 1)
		return CMD_RET_FAILURE;
	if (!diagnostic) {
		ret = inspect_tree(NULL);
		tree_ready = !ret;
		return ret;
	}
	if (!env_get("unixnu_fdt") || !env_get("sheng_entry") ||
	    strcmp(env_get("sheng_entry"), "fallback"))
		return CMD_RET_FAILURE;
	log.data = malloc_cache_aligned(REPORT_MAX);
	if (!log.data)
		return CMD_RET_FAILURE;
	record(&log, "UXFDT v1 preboot layout only, no jump\n");
	ret = inspect_tree(&log);
	/* 源树无效或提前退出时不能给未检完的窗口签发 PASS。 */
	record(&log, "HEAP=%s INITRD=%s\n",
	       log.heap_blocked ? "BLOCK" : ret ? "UNVERIFIED" : "PASS",
	       !SHENG_INITRD_SIZE ? "NONE" : log.rd_blocked ? "BLOCK" : ret ? "UNVERIFIED" : "PASS");
	record(&log, "layout=%s\nEND UXFDT\n", ret ? "BLOCK" : "PASS");
	/* 即使布局不合格也要保留证据。日志截断或旧文件存在时不写。 */
	ret = log.overflow || sheng_esp_save_report(log.data, log.used);
	free(log.data);
	return ret;
}

static bool find_bytes(const u8 *hay, size_t hay_len, const char *needle, size_t needle_len)
{
	size_t i;

	if (!needle_len || needle_len > hay_len)
		return false;
	for (i = 0; i <= hay_len - needle_len; i++)
		if (hay[i] == (u8)needle[0] && !memcmp(hay + i, needle, needle_len))
			return true;
	return false;
}

/* 66421cb 的 SEC 内存表为静态 72 字节描述符；39e7a6e 起在 SEC 中直接解析
 * /chosen/linux,initrd-start..end 并动态扣除 FDT RAM。两者均须由构建期 FD 摘要绑定。 */
static bool reserved_initrd(const u8 *fv)
{
	static const struct {
		char name[32];
		u64 base, size;
		u32 hob, resource, caps, type, cache, pad;
	} map[] = {
		{ "DXE Heap", HEAP_BASE, RD_BASE - HEAP_BASE, 1, 0, 0x703c07, 7, 1, 0 },
		{ "Sheng Initrd", RD_BASE, RD_CAP, 1, 5, 0x703c07, 0, 1, 0 },
	};
	uint i;

	for (i = 0; i <= FD_SIZE - sizeof(map); i += 8)
		if (fv[i] == 'D' && !memcmp(fv + i, map, sizeof(map)))
			return true;
	return find_bytes(fv, FD_SIZE, "linux,initrd-start", 18) &&
	       find_bytes(fv, FD_SIZE, "FDT RAM", 7);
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

	volume_ready = false;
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
		if (ok && SHENG_INITRD_SIZE && !reserved_initrd(fv)) {
			puts("UniXNU: FD lacks paired DXE Heap and Sheng Initrd descriptors\n");
			ok = false;
		}
	}
	unmap_sysmem(fv);
	volume_ready = tree_ready && ok;
	return ok ? CMD_RET_SUCCESS : CMD_RET_FAILURE;
}

/* 接受原始 FAT32 或 UNXNFAT1 分块压缩载荷，避免 booti 误识别其他封装。 */
static bool fat32_payload(const u8 *buf)
{
	if (!memcmp(buf, "UNXNFAT1", 8)) {
		u64 logical = get_unaligned_le64(buf + 8);
		u32 chunk_sz = get_unaligned_le32(buf + 16);
		u32 chunks = get_unaligned_le32(buf + 20);

		return chunk_sz == SZ_1M && logical > 0 && logical <= SZ_1G &&
		       !(logical % 512) &&
		       chunks == (logical + SZ_1M - 1) / SZ_1M &&
		       24ULL + (u64)chunks * 8 <= SHENG_INITRD_SIZE;
	}
	u32 sectors = get_unaligned_le32(buf + 32);
	u32 table = get_unaligned_le32(buf + 36);
	u32 reserved = get_unaligned_le16(buf + 14);
	u32 cluster = buf[13], fats = buf[16], count;
	u64 used = reserved + (u64)fats * table;

	if ((buf[0] != 0xeb && buf[0] != 0xe9) || get_unaligned_le16(buf + 510) != 0xaa55 ||
	    get_unaligned_le16(buf + 11) != 512 || get_unaligned_le16(buf + 17) ||
	    get_unaligned_le16(buf + 19) || get_unaligned_le16(buf + 22) ||
	    sectors != SHENG_INITRD_SIZE / 512 || memcmp(buf + 82, "FAT32   ", 8) ||
	    !cluster || (cluster & (cluster - 1)) || !reserved || !table ||
	    (fats != 1 && fats != 2) || used >= sectors)
		return false;
	count = (sectors - (u32)used) / cluster;
	return count >= 65525 && table * 128 >= count + 2;
}

/* 文件长度、目标及摘要不从 ESP 导入。一次 prepare/fv 只允许一次读入。
 * 固定大小读取，拒绝短读及 BPB 与实际长度不符的 FAT32。 */
static int load_initrd(void)
{
	const char *pin = SHENG_INITRD_SHA256;
	u8 expected[SHA256_SUM_LEN], actual[SHA256_SUM_LEN], *buf;
	loff_t size, done;
	char arg[40];
	int ret;

	if (!volume_ready)
		return CMD_RET_FAILURE;
	tree_ready = volume_ready = false;
	if (sheng_esp_check(true) || !env_get("sheng_pending") ||
	    strcmp(env_get("sheng_pending"), "empty"))
		return CMD_RET_FAILURE;
	ret = sheng_fat_file_size("UNIXNU-INITRD.img", &size);
	if (!SHENG_INITRD_SIZE) {
		if (ret != -ENOENT && (ret || size))
			return CMD_RET_FAILURE;
		return env_set("unixnu_ramdisk", "-");
	}
	/* prepare 已检查全图。fatload 随后会在 LMB 占用 Image 本身，
	 * 此时仅复核即将写入的窗口。boot_ramdisk_high 最终原地预留它。 */
	if (ret || size != SHENG_INITRD_SIZE || strlen(pin) != 2 * SHA256_SUM_LEN ||
	    hex2bin(expected, pin, sizeof(expected)) || lmb_get_free_size(RD_BASE) < RD_CAP)
		return CMD_RET_FAILURE;
	buf = map_sysmem(RD_BASE, SHENG_INITRD_SIZE);
	ret = CMD_RET_FAILURE;
	if (fat_read_file("/SHENG/UNIXNU-INITRD.img", buf, 0, SHENG_INITRD_SIZE, &done) ||
	    done != SHENG_INITRD_SIZE || !fat32_payload(buf))
		goto out;
	sha256_csum_wd(buf, SHENG_INITRD_SIZE, actual, CHUNKSZ_SHA256);
	if (memcmp(expected, actual, sizeof(actual)))
		goto out;
	snprintf(arg, sizeof(arg), "0x%lx:0x%lx", RD_BASE, SHENG_INITRD_SIZE);
	ret = env_set("unixnu_ramdisk", arg);
out:
	unmap_sysmem(buf);
	return ret;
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
		return prepare_tree(false);
	if (!strcmp(argv[1], "diagnose"))
		return prepare_tree(true);
	if (!strcmp(argv[1], "fv"))
		return check_fv();
	if (!strcmp(argv[1], "initrd"))
		return load_initrd();
	return CMD_RET_USAGE;
}

U_BOOT_CMD(sheng_handoff, 2, 0, do_sheng_handoff,
	   "Sheng one-shot request and UniXNU ABL FDT", "select|esp|pending|encode|decode|prepare|diagnose|fv|initrd");
