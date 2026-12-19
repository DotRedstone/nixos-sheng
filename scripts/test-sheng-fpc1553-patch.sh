#!/usr/bin/env bash
# 外部仓库只读。内核与客户端的试贴、编译和回退全部在临时目录完成。
set -euo pipefail
repo=$(realpath "${1:?用法：test-sheng-fpc1553-patch.sh 内核仓库 [指纹客户端仓库]}")
client=$(realpath "${2:-$repo/../xiaomi-sheng-fingerprint}")
cd "$(dirname "$0")/.."
source scripts/sheng-7.3-test-lib.sh
patch=$PWD/docs/patches/fpc1553-wake-cleanup-draft.patch
backend=$PWD/docs/patches/fpc1553-client-drop-wait-draft.patch
dts=arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dts
misc=drivers/input/misc
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

git -C "$repo" apply --check --whitespace=error-all "$patch"
prepare_tree "$tmp" "$patch"
for path in "$dts" "$misc/Kconfig" "$misc/Makefile"; do
    git -C "$repo" show "$rev:$path" | cmp - "$src/$path"
done
git -C "$tree" apply --whitespace=error-all "$patch"
[[ $(git hash-object --no-filters "$tree/$dts") == 1658285555daac865b98b13d596d6ab68a1f06ca ]]
[[ $(git hash-object --no-filters "$tree/$misc/Kconfig") == 3c1193ac799b5f467042f5339711e8bd376ec116 ]]
[[ $(git hash-object --no-filters "$tree/$misc/Makefile") == f2085040c8c6650ca5c463a39578ceb8f71e3df1 ]]

driver=$tree/$misc/fpc1552.c
if grep -Eq 'fingerdown_wait|wakeup_enabled' "$driver"; then exit 1; fi
sed -n '/^struct fpc1552_data {/,/^static struct attribute /p' "$driver" |
    sed '/^static DEVICE_ATTR/d; /^static struct attribute /d' >"$tmp/fpc-abi.h"
sed -n -E '/^(static void devm_pm_clear_wake_irq|int devm_pm_set_wake_irq)\(/,/^}/p' \
    "$tree/drivers/base/power/wakeirq.c" >"$tmp/fpc-probe.h"
sed -n -E '/^static (void|int) fpc1552_(power_off|disable_wakeup|probe)\(/,/^}/p' \
    "$driver" >>"$tmp/fpc-probe.h"
check_host_c "$tmp/abi" -I"$tmp" scripts/test-sheng-fpc1553.c

# 现有用户态要求属性写入成功。只对实验客户端移除这两次写入。
client_rev=76e7301163b0e708f609c9864b3e5833e9f57402
grep -Fq "rev = \"$client_rev\"" nixos/packages/xiaomi-sheng-fingerprint.nix
mkdir "$tmp/client"
git -C "$client" archive "$client_rev" backend third_party patches/libfprint | tar -x -C "$tmp/client"
git -C "$tmp/client" apply "$PWD"/nixos/patches/xiaomi-sheng-fingerprint/000{1,2}-*.patch
(
    cd "$tmp/client"
    file=backend/src/fpc_qtee_client.c
    cp "$file" original.c
    git apply --check --whitespace=error-all "$backend"
    git apply "$backend"
    if grep -Fq fingerdown_wait "$file"; then exit 1; fi
    gcc -std=gnu11 -Wall -Werror -Ibackend/include -Ithird_party/mink/include \
        -Ithird_party/QCBOR/inc -c "$file" -o client.o
    git apply -R "$backend"
    cmp original.c "$file"
)
configure_kernel
build_dtb
check_fpc
check_objects "$misc/fpc1552.o"
git -C "$tree" apply -R --check "$patch"
git -C "$tree" apply -R "$patch"
[[ ! -e $driver ]]
for path in "$dts" "$misc/Kconfig" "$misc/Makefile"; do cmp "$src/$path" "$tree/$path"; done
echo 'sheng FPC kernel, client and ASan/UBSan checks passed'
