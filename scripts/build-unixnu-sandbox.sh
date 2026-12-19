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
# 只链接板级 EFI 回调，不带入 Qualcomm MMIO 初始化。
cp "$root/nixos/packages/sheng-uboot-handoff.c" cmd/sheng_handoff.c
{
    echo '#include <efi_variable.h>'
    echo '#include <log.h>'
    sed -n '/^void efi_platform_consume_oneshot_target(void)$/,$p' arch/arm/mach-snapdragon/board.c
} >> cmd/sheng_handoff.c
echo 'obj-y += sheng_handoff.o' >> cmd/Makefile
sed -i 's/compatible = "sandbox";/compatible = "sandbox", "xiaomi,sheng";/' arch/sandbox/dts/sandbox64.dts
make sandbox64_defconfig
# sandbox64 以虚拟 RAM 覆盖探针的实际物理地址。
scripts/config --disable PYLIBFDT --disable TOOLS_MKEFICAPSULE \
    --enable CMD_ITEST --enable CMD_IMPORTENV --enable CMD_EXPORTENV \
    --set-val SYS_CBSIZE 4096 --set-val SANDBOX_RAM_SIZE_MB 3072
make olddefconfig
make -j"${JOBS:-4}" NO_LTO=1 NO_SDL=1 NO_PYTHON=1 u-boot u-boot.dtb
