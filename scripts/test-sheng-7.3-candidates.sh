#!/usr/bin/env bash
# 每次仅在临时源码树上应用一个候选。只读使用固定的 Nix store 源码。
set -euo pipefail
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_OPTIONAL_LOCKS=0
cd "$(dirname "$0")/.."
# 固定审计起点，防止三个 profile 同时漂移仍然通过。
base=65a5910b3d61b4540fa70e9a3f4d4486fcd91410
lock=$(git show "$base:nixos/flake.lock" | jq -ce '.nodes.shengKernelSrc.locked')
rev=$(jq -er .rev <<<"$lock")
[[ $rev == 125eb0c0bfb52e1ce3e15c1b8c976031fba09501 ]]
jq -e --argjson lock "$lock" '.nodes.shengKernelSrc.locked == $lock' nixos/flake.lock >/dev/null
kernel=$(nix eval --offline --no-write-lock-file --json \
    ./nixos#nixosConfigurations.sheng-minimal.config.mobile.boot.stage-1.kernel.package \
    --apply 'k: { inherit (k) drvPath; src = toString k.src; inherit (k.src) rev; }')
src=$(jq -er .src <<<"$kernel")
[[ $src == /nix/store/* && -f $src/Makefile && $(jq -er .rev <<<"$kernel") == "$rev" ]]
[[ $(jq -er .drvPath <<<"$kernel") == /nix/store/4c4rgf0704cvbhmdpil056ringjmlbqq-linux-7.3.0.drv ]]
nix path-info --offline --json --json-format 1 "$src" | \
    jq -e --arg src "$src" --argjson lock "$lock" '.[$src].narHash == $lock.narHash' >/dev/null
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
tree=$tmp/src
out=$tmp/build
mkdir "$tree" "$out"
printf 'Kernel source: %s\n' "$src"
clang --version | head -n1
shopt -s nullglob
patches=("$PWD"/docs/patches/sheng-7.3-*.patch)
printf '%s\n' "${patches[@]##*/}" | sed -E 's/^sheng-7\.3-([a-z][0-9]+)-.+\.patch$/\1/' >"$tmp/inventory"
diff -u <(printf '%s\n' a1 a2 a3 d1 d2 g1 g2 l1 u1 w1 w2) "$tmp/inventory"
for patch in "${patches[@]}"; do
    [[ $(grep '^Base:' "$patch") == "Base: linux-sheng $rev" ]] || {
        echo "Unexpected Base in $patch" >&2
        exit 1
    }
    git -C "$src" apply --check --whitespace=error-all "$patch"
done
# 仅复制待写文件和祖先目录。其余目录链接到不可变源码，Kbuild 输出另存。
python3 -I -B - "$src" "$tree" "${patches[@]}" <<'PY'
from pathlib import Path
from shutil import copyfile
import sys
src, tree, *patches = map(Path, sys.argv[1:])
for patch in patches:
    for line in patch.read_text().splitlines():
        if line.startswith("--- a/"):
            name = line[6:]
            if not (src / name).resolve().is_relative_to(src):
                raise ValueError(name)
            (tree / name).parent.mkdir(parents=True, exist_ok=True)
            copyfile(src / name, tree / name)


def link_rest(directory):
    for child in directory.iterdir():
        dest = tree / child.relative_to(src)
        if not dest.exists():
            dest.symlink_to(child)
        elif dest.is_dir():
            link_rest(child)


link_rest(src)
PY
cp nixos/hardware/xiaomi-sheng/kernel/config.aarch64 "$out/.config"
kmake() {
    make -s -j"${JOBS:-6}" -C "$tree" O="$out" ARCH=arm64 LLVM=1 HOSTCC=gcc "$@"
}
kmake olddefconfig
dtb=arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dtb
check_dtb() {
    local variant=$1
    rm -f "$out/$dtb"
    kmake qcom/sm8550-xiaomi-sheng.dtb
    python3 -I -B - "$out/$dtb" "$variant" <<'PY'
from subprocess import check_output
import sys
dtb, variant = sys.argv[1:]


def expect(prop, result, fmt="s"):
    value = check_output(["fdtget", "-t", fmt, dtb, node, prop], text=True).strip()
    if result != value:
        raise ValueError((node, prop, result, value))


for path, speakers in [
    ("geniqup@8c0000/i2c@880000", [("BLH", 8), ("BLL", 17), ("BRL", 85)]),
    ("geniqup@ac0000/i2c@a94000", [("TRL", 98), ("TLH", 99), ("TLL", 119)]),
]:
    for addr, (prefix, gpio) in enumerate(speakers, 0x40):
        node = f"/soc@0/{path}/cs35l43@{addr:x}"
        expect("compatible", "cirrus,cs35l43")
        expect("reg", str(addr), "u")
        expect("sound-name-prefix", prefix)
        expect("interrupts", f"{gpio} 8", "u")
        expect("cirrus,vpbr-enable", "" if variant == "a1" else "0 0 0 1", "bx")
        props = check_output(["fdtget", "-p", dtb, node], text=True).splitlines()
        standby = "cirrus,low-pwr-mode-standby"
        if variant == "a2":
            expect(standby, "", "bx")
        elif standby in props:
            raise ValueError(node)
PY
    echo "$variant DTB: six amplifiers verified"
}
check_dtb base
for patch in "${patches[@]}"; do
    id=${patch##*/sheng-7.3-}
    id=${id%%-*}
    echo "Checking ${patch##*/}"
    mapfile -t paths < <(sed -n 's|^--- a/||p' "$patch")
    git -C "$tree" apply --whitespace=error-all "$patch"
    case $id in
        a1|a2) check_dtb "$id" ;;
        *)
            objects=()
            for path in "${paths[@]}"; do
                [[ $path != *.c ]] || objects+=("${path%.c}.o")
            done
            case $id in
                a3) objects+=(sound/soc/codecs/cs35l43-{i2c,tables}.o) ;;
                w1|w2) objects+=(drivers/net/wireless/ath/ath12k/wifi7/pci.o) ;;
            esac
            [[ ${#objects[@]} -gt 0 ]]
            rm -f -- "${objects[@]/#/$out/}"
            kmake "${objects[@]}"
            for obj in "${objects[@]}"; do
                readelf -h "$out/$obj" | grep -E 'Machine: +AArch64'
                echo "$obj"
            done
            ;;
    esac
    # 从各自的独立版本抽取函数，避免在宿主机测试中另写一套实现。
    ath="$tree/drivers/net/wireless/ath/ath12k"
    case $id in
        a3) sed -n '/^int cs35l43_remove(/,/^}/p' "$tree/sound/soc/codecs/cs35l43.c" >"$tmp/a3.h"
            sed -n '/^err_pm:$/,/^}/p' "$tree/sound/soc/codecs/cs35l43.c" >"$tmp/a3-err.h" ;;
        d1) sed -n -E '/^static int nt36532e_(disable|unprepare|enable)\(/,/^}/p' \
                "$tree/drivers/gpu/drm/panel/panel-novatek-nt36532e.c" >"$tmp/d1.h" ;;
        d2) sed -n -E '/^(static )?(int32_t|int) nvt_(get_fw_info|check_fw_reset_state|ts_resume|pm_suspend|pm_resume)\(.*\)$/,/^}/p' \
                "$tree/drivers/input/touchscreen/nt36532e/nt36xxx.c" >"$tmp/d2.h" ;;
        w1) sed -n -E '/^int ath12k_core_(suspend|resume_early|resume)\(/,/^}/p' \
                "$ath/core.c" >"$tmp/w1.h" ;;
        w2) sed -n '/^int mhi_reset_failed_start(/,/^}/p' "$tree/drivers/bus/mhi/host/pm.c" >"$tmp/w2.h"
            sed -n -E '/^(static void ath12k_mhi_rddm|int ath12k_mhi_(start|cleanup_failed_start))\(/,/^}/p' \
                "$ath/mhi.c" >>"$tmp/w2.h"
            sed -n '/^int ath12k_pci_power_up(/,/^}/p' "$ath/pci.c" >>"$tmp/w2.h" ;;
        g1) sed -n '/^int pmic_glink_send(/,/^}/p' "$tree/drivers/soc/qcom/pmic_glink.c" >"$tmp/g1.h"
            sed -n -E '/^static (void|int) pmic_glink_(state_notify_clients|pdr_callback|rpmsg_probe|rpmsg_remove)\(/,/^}/p' \
                "$tree/drivers/soc/qcom/pmic_glink.c" >>"$tmp/g1.h"
            sed -n -E '/^static void pmic_glink_ucsi_(unregister|register|pdr_notify)\(/,/^}/p' \
                "$tree/drivers/usb/typec/ucsi/ucsi_glink.c" >"$tmp/ucsi.h" ;;
        g2) sed -n -E '/^#define GLINK_CMD_/p
                /^(static )?(int|void|size_t) qcom_glink_(tx|tx_avail|tx_write|tx_kick|send_read_notify|send_open_ack|send_open_req|send_close_req|send_close_ack|rx_close_ack|intent_req_abort|create_remote|request_intent|native_remove)\(/,/^}/p
                /^static struct glink_channel \*qcom_glink_create_local\(/,/^}/p' \
                "$tree/drivers/rpmsg/qcom_glink_native.c" >"$tmp/g2.h" ;;
    esac
    git -C "$tree" apply -R "$patch"
    for path in "${paths[@]}"; do
        cmp "$src/$path" "$tree/$path"
    done
done
gcc -pthread -std=gnu11 -Wall -Werror -I"$tmp" scripts/test-sheng-7.3-{pm,glink,panel}.c -o "$tmp/check-pm"
timeout 30s "$tmp/check-pm"
echo 'sheng 7.3 independent patch, DTC, AArch64 and PM mock checks passed'
