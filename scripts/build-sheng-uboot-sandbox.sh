#!/usr/bin/env bash
# 用同一版 U-Boot、ESP 校验与 FAT 写入限制构建文件级回归环境。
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
patch -p1 < "$patches/0013-sheng-verified-esp.patch"
cp "$root/nixos/packages/sheng-uboot-esp.h" include/
cp "$root/nixos/packages/sheng-uboot-esp.c" cmd/sheng_esp.c
echo 'obj-y += sheng_esp.o' >> cmd/Makefile
sed -i 's/compatible = "sandbox";/compatible = "sandbox", "xiaomi,sheng";/' arch/sandbox/dts/sandbox64.dts
make sandbox64_defconfig
scripts/config --disable LTO --disable SANDBOX_SDL --disable TOOLS_MKEFICAPSULE \
    --disable MAC_PARTITION --disable AMIGA_PARTITION \
    --enable HUSH_PARSER --enable PARTITION_TYPE_GUID --enable CMD_MEMORY --enable CMD_PART \
    --enable CMD_FAT --enable FAT_WRITE --enable CMD_IMPORTENV --enable CMD_EXPORTENV \
    --enable CMD_ITEST --enable BOOTEFI_HELLO_COMPILE --enable FS_FAT_HANDLE_SECTOR_SIZE_MISMATCH \
    --set-val SYS_CBSIZE 4096
make olddefconfig
# 保持与 DirectV4 和 Preview 相同的分区探测顺序，检查 Kconfig 最终选择。
for option in MAC_PARTITION AMIGA_PARTITION; do
    grep -Fx "# CONFIG_${option} is not set" .config
done
make -j"${JOBS:-4}" NO_PYTHON=1 CONFIG_PYLIBFDT= u-boot u-boot.dtb
