#!/usr/bin/env bash
# 用同一版 U-Boot、EFI 返回钩子及 sheng_handoff 构建文件级回归环境。
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
src=${1:?需要已解包的 U-Boot a06e89ab 源码}
out=${2:?需要新建的构建目录}
test -f "$src/configs/sandbox64_defconfig"
mkdir -m 700 "$out"
cp -R "$src/." "$out/"
cd "$out"
chmod -R u+w .
patches=$root/nixos/patches/u-boot/sheng-baseline/sheng
# 只替换总线类型，保留 ESP 类型、分区名与只读判定。
sed 's/UCLASS_SCSI/UCLASS_HOST/' "$patches/0009-efi-esp-linux-boot-only.patch" | patch -p1
patch -p1 < "$patches/0010-efi-oneshot-target.patch"
patch -p1 < "$patches/0013-sheng-verified-esp.patch"
# 只链接板级 EFI 回调，不带入 Qualcomm MMIO 初始化。
cp "$root/nixos/packages/sheng-uboot-esp.h" include/
cp "$root/nixos/packages/sheng-uboot-esp.c" cmd/sheng_esp.c
# 仅沙盒固定合成 FD，不将任何私有卷或摘要带入测试。
pin=$(python3 -B -c 'import runpy, sys; print(runpy.run_path(sys.argv[1])["FV_SHA256"])' \
    "$root/scripts/test-prepare-unixnu-uboot.py")
cp "$root/nixos/packages/sheng-uboot-handoff.c" cmd/sheng_handoff.c
{
    echo '#include <efi_variable.h>'
    echo '#include <log.h>'
    sed -n '/^void efi_platform_consume_oneshot_target(void)$/,$p' arch/arm/mach-snapdragon/board.c
} >> cmd/sheng_handoff.c
# 让已登记的物理 bank 恰少一字节，保持 FDT /memory 和 LMB 不变。
cat >> cmd/sheng_handoff.c <<'EOF'
static int short_bank(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	gd->dram[0].size = HEAP_END - gd->dram[0].start - 1;
	return CMD_RET_SUCCESS;
}
U_BOOT_CMD(test_short_bank, 1, 0, short_bank, "truncate sandbox DRAM bank", "");
EOF
echo 'obj-y += sheng_handoff.o sheng_esp.o' >> cmd/Makefile
sed -i 's/compatible = "sandbox";/compatible = "sandbox", "xiaomi,sheng";/' arch/sandbox/dts/sandbox64.dts
# sandbox 的 booti_setup 默认直接失败。用同版 ARM64 的定位代码与原生
# bootm/LMB/FDT 路径，最终仍以 sandbox 的 do_bootm_linux 代替跳转。
sed -i '/^\/\* used for testing .booti. command \*\//,$d' arch/sandbox/lib/bootm.c
cat arch/arm/lib/image.c >> arch/sandbox/lib/bootm.c
sed -i '/^config SYS_BOOT_RAMDISK_HIGH$/,/^$/s/NIOS2 || SANDBOX || SH/NIOS2 || SH/' boot/Kconfig
# 新进程的匿名映射已由宿主内核清零，避免每例给整块虚拟 RAM 分配物理页。
grep -q 'MAP_PRIVATE | MAP_ANONYMOUS' arch/sandbox/cpu/os.c
sed -i '/Zero the RAM buffer if we didn/,+2d' arch/sandbox/cpu/start.c
make sandbox64_defconfig
# sandbox64 以虚拟 RAM 覆盖探针的实际物理地址。
scripts/config --disable PYLIBFDT --disable TOOLS_MKEFICAPSULE \
    --disable MAC_PARTITION --disable AMIGA_PARTITION \
    --enable FS_FAT_HANDLE_SECTOR_SIZE_MISMATCH \
    --enable CMD_ITEST --enable CMD_IMPORTENV --enable CMD_EXPORTENV \
    --set-val SYS_CBSIZE 4096 --set-val SANDBOX_RAM_SIZE_MB 3584
make olddefconfig
grep -qx CONFIG_SYS_BOOT_RAMDISK_HIGH=y .config
for option in MAC_PARTITION AMIGA_PARTITION; do
    grep -Fx "# CONFIG_${option} is not set" .config
done
sed -i '1i#include "sheng_pins.h"' cmd/sheng_handoff.c
build_sandbox() {
    printf '#define SHENG_UNIXNU_FD_SHA256 "%s"\n#define SHENG_INITRD_SHA256 "%s"\n#define SHENG_INITRD_SIZE %sUL\n' \
        "$1" "$2" "$3" > cmd/sheng_pins.h
    make -j"${JOBS:-4}" NO_LTO=1 NO_SDL=1 NO_PYTHON=1 u-boot u-boot.dtb
}
# 仅在沙盒绑定合成 FAT32。专用负对照绑定旧 FD 本身的正确摘要，
# 确认拒绝来自 SEC 描述符检查，而非 FD 摘要或缺卷。
rd_pin=$(python3 -B -c 'import runpy, sys; print(runpy.run_path(sys.argv[1])["RD_FV_SHA256"])' \
    "$root/scripts/test-prepare-unixnu-uboot.py")
for mib in 176 208; do
    volume="fixture-$mib.img"
    mformat -C -F -T "$((mib * 2048))" -N 53484e47 -i "$volume" ::
    digest=$(sha256sum "$volume" | cut -d' ' -f1)
    build_sandbox "$rd_pin" "$digest" "$((mib * 1024 * 1024))"
    cp u-boot "u-boot-initrd-$mib"
    if [[ $mib == 208 ]]; then
        build_sandbox "$pin" "$digest" 218103808
        cp u-boot u-boot-old-fd
    fi
done
build_sandbox "$pin" "" 0
