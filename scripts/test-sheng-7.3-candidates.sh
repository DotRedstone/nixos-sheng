#!/usr/bin/env bash
# 每轮从同一源码按顺序应用补丁，逆序还原后再测试下一组。
set -euo pipefail
cd "$(dirname "$0")/.."
source scripts/sheng-7.3-test-lib.sh
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
shopt -s nullglob
patches=("$PWD"/docs/patches/sheng-7.3-*.patch)
printf '%s\n' "${patches[@]##*/}" | sed -E 's/^sheng-7\.3-([a-z][0-9]+)-.+\.patch$/\1/' >"$tmp/inventory"
diff -u <(printf '%s\n' a1 a2 a3 a4 d1 d2 g1 g2 l1 u1 w1 w2) "$tmp/inventory"
declare -A by_id
for patch in "${patches[@]}"; do
    id=${patch##*/sheng-7.3-}
    by_id[${id%%-*}]=$patch
done
by_id[fpc]=$PWD/docs/patches/fpc1553-wake-cleanup-draft.patch
prepare_tree "$tmp" "${patches[@]}" "${by_id[fpc]}"
configure_kernel

check_dtb() {
    local variant=$1
    build_dtb
    python3 -I -B - "$out/$dtb" "$variant" <<'PY'
from subprocess import check_output
import sys
dtb, variant = sys.argv[1:]
ids = variant.split("+")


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
        expect("cirrus,vpbr-enable", "" if "a1" in ids else "0 0 0 1", "bx")
        props = check_output(["fdtget", "-p", dtb, node], text=True).splitlines()
        standby = "cirrus,low-pwr-mode-standby"
        if "a2" in ids:
            expect(standby, "", "bx")
        elif standby in props:
            raise ValueError(node)
PY
    echo "$variant DTB: six amplifiers verified"
}

check_amp() {
    local source=$tree/sound/soc/codecs/cs35l43.c
    local codecs=${source%/*}
    cp --remove-destination "$codecs/cs35l43.h" "$tmp/amp-regs.h"
    sed -n '/^void wm_adsp_sync_controls(/,/^}/p' "$codecs/wm_adsp.c" >"$tmp/a4.h"
    sed -n -E '/^static (void|int) cs35l43_(mask_events|stop_events|free_queues|disable_supplies|disable_works|shutdown_dsp|component_probe|component_remove)\(/,/^}/p
        /^static int cs35l43_dsp_reset\(/,/^}/p
        /^static int cs35l43_exit_hibernate\(.*\)$/,/^}/p
        /^int cs35l43_(probe|remove|resume_runtime)\(/,/^}/p' "$source" >>"$tmp/a4.h"
    sed -n '/^static void cs35l43_shutdown_dsp(/,$p' "$source" |
        sed -n -E '/^static int cs35l43_dsp_(audio|preload)_ev\(/,/^}/p' >>"$tmp/a4.h"
    check_host_c "$tmp/check-amp" "-DWITH_A3=$1" -I"$tmp" scripts/test-sheng-7.3-amp.c
}

extract_functions() {
    local id=$1 ath=$tree/drivers/net/wireless/ath/ath12k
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
}

check_stack() {
    local id variant patch path i
    variant=$(IFS=+; echo "$*")
    local -a stack=() paths=() objects=()
    echo "Checking $variant"
    for id in "$@"; do stack+=("${by_id[$id]}"); done
    git -C "$tree" apply --check --whitespace=error-all "${stack[@]}"
    for patch in "${stack[@]}"; do
        git -C "$tree" apply --check --whitespace=error-all "$patch"
        git -C "$tree" apply --whitespace=error-all "$patch"
    done
    mapfile -t paths < <(sed -n 's|^+++ b/||p' "${stack[@]}" | sort -u)
    for path in "${paths[@]}"; do
        [[ $path != *.c ]] || objects+=("${path%.c}.o")
    done
    case "+$variant+" in
        *+a3+*|*+a4+*) objects+=(sound/soc/codecs/cs35l43-{i2c,tables}.o) ;;
    esac
    case "+$variant+" in
        *+w1+*|*+w2+*) objects+=(drivers/net/wireless/ath/ath12k/wifi7/pci.o) ;;
    esac

    if [[ +$variant+ == *+fpc+* ]]; then configure_kernel; fi
    if (( $# > 1 )) || [[ $1 == a1 || $1 == a2 ]]; then check_dtb "$variant"; fi
    if [[ +$variant+ == *+fpc+* ]]; then check_fpc; fi
    if (( ${#objects[@]} )); then check_objects "${objects[@]}"; fi
    if [[ +$variant+ == *+a4+* ]]; then
        if [[ +$variant+ == *+a3+* ]]; then check_amp 1; else check_amp 0; fi
    fi
    if (( $# == 1 )); then extract_functions "$1"; fi

    for ((i=${#stack[@]}-1; i>=0; i--)); do
        git -C "$tree" apply --check -R "${stack[i]}"
        git -C "$tree" apply -R "${stack[i]}"
    done
    for path in "${paths[@]}"; do
        if [[ -f $src/$path ]]; then
            cmp "$src/$path" "$tree/$path"
        else
            [[ ! -e $tree/$path ]]
        fi
    done
}

check_dtb base
for patch in "${patches[@]}"; do
    id=${patch##*/sheng-7.3-}
    check_stack "${id%%-*}"
done
check_host_c "$tmp/check-pm" -I"$tmp" scripts/test-sheng-7.3-{pm,glink,panel}.c

check_stack a1 a2 a3 a4
check_stack w1 w2
check_stack g1 g2
check_stack d1 d2
# 保守组合与全量冲突检查分开。加入指纹节点的最后一组需重新生成配置。
check_stack a1 a3 a4 w1 l1 u1
check_stack a1 a2 a3 a4 w1 w2 g1 g2 d1 d2 l1 u1 fpc
echo 'sheng 7.3 independent and stacked patches, DTC, AArch64, ASan/UBSan checks passed'
