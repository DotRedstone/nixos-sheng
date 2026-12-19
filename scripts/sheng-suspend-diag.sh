#!/usr/bin/env bash
# 默认只采集。一次明确请求只执行一档 pm_test，不进入真实睡眠。
set -euo pipefail
umask 077

sys=/sys
proc=/proc
run=/run
logbase=/var/tmp

usage() {
    cat <<'HELP'
用法
  sheng-suspend-diag.sh [--collect]
  sheng-suspend-diag.sh --test 级别 [--mode s2idle|deep] --rtc rtcN [--trace]

级别依次为 freezer、devices、platform、processors、core。后两档仅支持 deep。
默认 s2idle，必须指定带 alarm IRQ 的 PMIC RTC。须在 sheng 本地独占、有恢复手段时逐档执行。
RTC 仅作 30 秒后备唤醒，无法解除内核死锁。--trace 需要独立的 tracefs 实例。
HELP
}

die() { printf '%s\n' "$*" >&2; exit 1; }
is_root() { (( EUID == 0 )); }
put() { printf '%s\n' "$2" > "$1"; }

selected() {
    local value
    value=$(cat "$1") || return 1
    [[ $value =~ \[([a-z0-9]+)\] ]] || return 1
    printf '%s\n' "${BASH_REMATCH[1]}"
}

snapshot() {
    local dir=$1 path value rc=0
    mkdir "$dir" || return 1
    dmesg --raw --color=never > "$dir/dmesg" || rc=1
    cat "$sys/kernel/debug/wakeup_sources" > "$dir/wakeup_sources" || rc=1
    cat "$proc/interrupts" > "$dir/interrupts" || rc=1
    # wakeup_count 的读取可能一直等活动事件释放。避免主动查询电池和触发 GLINK。
    for path in "$proc"/{uptime,sys/kernel/random/boot_id,version,modules} \
        "$power"/{state,mem_sleep,pm_test,pm_async,pm_wakeup_irq,autosleep,pm_print_times,pm_debug_messages} \
        "$power"/suspend_stats/* "$sys/kernel/debug/suspend_stats" \
        "$sys"/class/rtc/rtc*/{name,since_epoch,wakealarm,device/power/wakeup} \
        "$sys"/class/remoteproc/*/{name,state} "$sys"/class/usb_role/*/role \
        "$sys"/class/typec/*/data_role "$sys"/class/udc/*/state \
        "$sys"/class/backlight/*/{brightness,bl_power} "$proc"/asound/card*/pcm*/sub*/status \
        "$sys"/bus/pci/devices/*/{vendor,device,power_state,d3cold_allowed,power/wakeup} \
        "$sys"/bus/{spi,i2c,pci}/devices/*/power/runtime_status \
        "$sys"/bus/platform/devices/*/power/wakeup; do
        [[ -r $path ]] || continue
        printf '\n%s\n' "$path"
        cat "$path" 2>/dev/null || printf '<unavailable>\n'
    done > "$dir/status" || rc=1
    for path in "$sys"/class/rtc/rtc*/device/driver; do
        [[ -L $path ]] || continue
        printf '%s -> %s\n' "$path" "$(readlink "$path")" >> "$dir/status" || rc=1
    done
    if [[ -n $level ]]; then
        for path in fail failed_freeze failed_prepare failed_suspend{,_late,_noirq} failed_resume{,_early,_noirq}; do
            value=$(cat "$power/suspend_stats/$path") || rc=1
            [[ $value =~ ^[0-9]+$ ]] || rc=1
            printf '%s %s\n' "$path" "$value"
        done > "$dir/failures" || rc=1
        value=$(cat "$power/suspend_stats/success") || rc=1
        [[ $value =~ ^[0-9]+$ ]] || rc=1
        printf '%s\n' "$value" > "$dir/success" || rc=1
    fi
    return "$rc"
}

restore_choice() {
    local current
    current=$(selected "$1") || return 1
    [[ $current == "$3" ]] && return 0
    [[ $current == "$2" ]] || return 1
    put "$1" "$3" && [[ $(selected "$1") == "$3" ]]
}

disarm() {
    local current
    [[ $(readlink "$rtc/device/driver") == "$rtc_driver" && $(cat "$rtc/name") == "$rtc_name" ]] || return 1
    current=$(cat "$rtc/wakealarm") || return 1
    [[ -z $current ]] && return 0
    # 别的进程更换了闹钟时，保留新值并报告冲突。
    [[ $current == "$alarm" ]] || return 1
    put "$rtc/wakealarm" 0 || return 1
    current=$(cat "$rtc/wakealarm") && [[ -z $current ]]
}

# dmesg 环形缓冲若已滚动，不能唯一归属本轮标记，保守拒绝。
check_window() {
    LC_ALL=C awk -v delay="$delay" -v mode="$mode" '
        NR == FNR { old[NR]=$0; next }
        FNR <= length(old) { if ($0 != old[FNR]) bad=1; next }
        { print }
        /PM: suspend entry/ {
            if (step || !index($0, "PM: suspend entry (" mode ")")) bad=1
            step=1
        }
        /PM: suspend debug: Waiting/ {
            if (step != 1 || !index($0, "Waiting for " delay " second(s).")) bad=1
            step=2
        }
        /PM: suspend exit/ { if (step != 2) bad=1; step=3 }
        /Wakeup pending|aborting suspend|PM: failed|PM: .*failed to (suspend|resume)|PM: .*returned -[0-9]+/ { bad=1 }
        END { exit(bad || step != 3) }
    ' "$out/before/dmesg" "$out/after/dmesg" > "$out/dmesg.new" || return 1
    LC_ALL=C awk -v start="$started" -v stop="$stopped" -v delay="$delay" '
        BEGIN { exit(start !~ /^[0-9]+[.][0-9]+$/ || stop !~ /^[0-9]+[.][0-9]+$/ ||
                     stop - start + 0.02 < delay) }'
}

finish() {
    local rc=$? before after
    trap - EXIT
    trap '' INT TERM HUP QUIT
    set +e
    if [[ -n $alarm ]] && ! disarm; then
        echo "RTC 清理失败或闹钟已更换，请核对 $rtc/wakealarm" >&2
        rc=1
    fi
    if (( changed_mode )) && ! restore_choice "$power/mem_sleep" deep "$old_mode"; then
        echo "mem_sleep 恢复失败，原值 $old_mode" >&2
        rc=1
    fi
    if (( changed_test )) && ! restore_choice "$power/pm_test" "$level" none; then
        echo 'pm_test 恢复失败，请核对是否为 [none]' >&2
        rc=1
    fi
    if [[ -n $instance ]]; then
        put "$instance/tracing_on" 0 || rc=1
        cat "$instance/trace" > "$out/trace" || rc=1
        rmdir "$instance" || rc=1
    fi
    snapshot "$out/after" || rc=1
    if (( rc == 0 )); then
        before=$(cat "$out/before/success")
        after=$(cat "$out/after/success")
        if ! cmp -s "$out/before/failures" "$out/after/failures" ||
            [[ ! $before =~ ^[0-9]+$ || ! $after =~ ^[0-9]+$ ]] ||
            (( after != before + 1 )); then
            echo 'PM 统计异常，请核对前后差异及恢复日志' >&2
            rc=1
        fi
    fi
    if (( rc == 0 )) && ! check_window; then
        echo '本轮 PM 标记、错误或等待时间异常，检查日志并停止升级' >&2
        rc=1
    fi
    printf 'exit=%s\n' "$rc" >> "$out/result" || rc=1
    printf '诊断退出码 %s，检查 %s 后再决定下一步\n' "$rc" "$out" >&2
    exit "$rc"
}

exit_on_signal() {
    trap 'exit 130' INT
    trap 'exit 143' TERM
    trap 'exit 129' HUP
    trap 'exit 131' QUIT
}

check_rtc() {
    local driver name
    driver=$(readlink "$rtc/device/driver") || die '无法确认 RTC 驱动'
    name=$(cat "$rtc/name") || die '无法确认 RTC 名称'
    [[ $driver == */rtc-pm8xxx && $name == "rtc-pm8xxx "* &&
       ! -e $rtc/device/of_node/qcom,no-alarm && -w $rtc/wakealarm &&
       $(cat "$rtc/device/power/wakeup") == enabled ]] || die '需要已启用唤醒的 PMIC RTC'
    if ! grep -Fzxq qcom,pmk8350-rtc "$rtc/device/of_node/compatible" ||
        ! grep -qw pm8xxx_rtc_alarm "$proc/interrupts"; then
        die '无法确认 PMIC RTC alarm IRQ'
    fi
    [[ $name == "$rtc_name" && $driver == "$rtc_driver" ]] || die 'RTC 已更换'
}

confirm_test() {
    local answer
    [[ -t 0 && -t 2 && -z ${SSH_CONNECTION:-} && -z ${SSH_TTY:-} ]] ||
        die '须在本地交互控制台执行'
    printf '%s %s %s %s\n' "$mode" "$level" "$rtc" "$rtc_name" >&2
    read -r -p '确认本地值守、可恢复、已排除其他 PM 和 RTC 写入者，输入 SHENG 继续 > ' answer
    [[ $answer == SHENG ]] || die '已取消'
}

preflight() {
    is_root || die '测试需要 root'
    grep -Fzxq xiaomi,sheng "$sys/firmware/devicetree/base/compatible" || die '仅支持 xiaomi,sheng'
    exec 9>"$run/sheng-suspend-diag.lock"
    flock -n 9 || die '另一个诊断正在运行'
    rtc_name=$(cat "$rtc/name")
    rtc_driver=$(readlink "$rtc/device/driver")
    check_rtc
    confirm_test
}

check_autosleep() {
    if [[ -e $power/autosleep ]]; then
        [[ $(cat "$power/autosleep") == off ]] || die 'autosleep 未关闭'
    fi
}

run_test() {
    local state=freeze now existing event
    [[ -w $power/pm_test ]] || die '缺少可写 pm_test，检查 CONFIG_PM_DEBUG 和 CONFIG_PM_SLEEP_DEBUG'
    [[ $(selected "$power/pm_test") == none ]] || die 'pm_test 已被占用或无法识别'
    grep -qw "$level" "$power/pm_test" || die '内核不支持该级别'
    check_autosleep
    delay=$(cat "$sys/module/suspend/parameters/pm_test_delay")
    [[ $delay =~ ^([1-9]|10)$ ]] || die '仅接受 1 到 10 秒的 pm_test_delay'
    old_mode=$(selected "$power/mem_sleep")
    grep -qw "$mode" "$power/mem_sleep" || die "内核未提供 $mode"
    if [[ $mode == deep ]]; then state=mem; fi
    [[ -w $power/state ]] || die 'state 不可写'
    grep -qw "$state" "$power/state" || die "不支持 $state"
    check_rtc
    existing=$(cat "$rtc/wakealarm")
    [[ -z $existing ]] || die '已有 RTC 闹钟，停止并保留'
    printf 'mode=%s level=%s state=%s delay=%s rtc=%s original=%s\n' \
        "$mode" "$level" "$state" "$delay" "$rtc" "$old_mode" > "$out/result"
    printf 'rtc_name=%s\nrtc_driver=%s\n' "$rtc_name" "$rtc_driver" >> "$out/result"
    sync -f "$out"

    alarm='' instance='' changed_test=0 changed_mode=0
    trap finish EXIT
    exit_on_signal
    if (( trace )); then
        instance=$(mktemp -d "$sys/kernel/tracing/instances/sheng-pm.XXXXXXXX")
        for event in suspend_resume device_pm_callback_start device_pm_callback_end \
                     wakeup_source_activate wakeup_source_deactivate; do
            put "$instance/events/power/$event/enable" 1
        done
        put "$instance/tracing_on" 1
    fi

    [[ $(selected "$power/pm_test") == none && $(selected "$power/mem_sleep") == "$old_mode" ]] ||
        die 'PM 设置已变化'
    changed_test=1
    put "$power/pm_test" "$level"
    if [[ $mode == deep && $old_mode != deep ]]; then
        changed_mode=1
        put "$power/mem_sleep" deep
    fi
    now=$(cat "$rtc/since_epoch")
    [[ $now =~ ^[1-9][0-9]{0,9}$ ]] || die 'RTC 时间无效'
    # 写入成功才持有这个闹钟。信号到来时先记录所有权再清理。
    local interrupted=0
    trap 'interrupted=1' INT TERM HUP QUIT
    put "$rtc/wakealarm" "$((now + 30))"
    alarm=$((now + 30))
    exit_on_signal
    (( interrupted == 0 )) || die '设置 RTC 时收到中断'
    printf 'alarm=%s\n' "$alarm" >> "$out/result"
    check_rtc
    check_autosleep
    [[ $(cat "$sys/module/suspend/parameters/pm_test_delay") == "$delay" ]] || die '测试时长已变化'
    now=$(cat "$rtc/since_epoch")
    [[ $now =~ ^[1-9][0-9]{0,9}$ && $(cat "$rtc/wakealarm") == "$alarm" ]] || die 'RTC 保护未生效'
    (( now + delay + 5 < alarm )) || die 'RTC 剩余时间不足'
    [[ $state == freeze || $(selected "$power/mem_sleep") == deep ]] || die 'deep 未生效'
    read -r started _ < "$proc/uptime"
    [[ $(selected "$power/pm_test") == "$level" ]] || die 'pm_test 回读不符，拒绝写 state'
    put "$power/state" "$state"
    read -r stopped _ < "$proc/uptime"
    printf 'state_write=ok start=%s stop=%s\n' "$started" "$stopped" >> "$out/result"
}

main() {
    level='' mode=s2idle rtc='' trace=0
    case ${1:-} in
        -h|--help) usage; return ;;
        ''|--collect) (( $# <= 1 )) || die '采集模式不接受测试参数' ;;
        --test)
            level=${2:-}
            case $level in
                freezer|devices|platform|processors|core) ;;
                *) die '必须指定一档有效的 pm_test，禁止 none' ;;
            esac
            shift 2
            while (( $# )); do
                case $1 in
                    --mode) mode=${2:?缺少模式}; shift 2 ;;
                    --rtc) rtc=${2:?缺少 RTC}; shift 2 ;;
                    --trace) trace=1; shift ;;
                    *) die "未知参数 $1" ;;
                esac
            done
            [[ $rtc =~ ^rtc[0-9]+$ ]] || die 'RTC 应为 rtcN'
            [[ $mode == s2idle || $mode == deep ]] || die '模式应为 s2idle 或 deep'
            if [[ $mode == s2idle && ( $level == processors || $level == core ) ]]; then
                die 's2idle 只支持 freezer、devices、platform'
            fi
            ;;
        *) usage >&2; exit 2 ;;
    esac
    power=$sys/power
    rtc=$sys/class/rtc/$rtc
    if [[ -n $level ]]; then preflight; fi
    out=$(mktemp -d "$logbase/sheng-suspend.XXXXXXXX")
    printf '诊断目录 %s\n' "$out"
    snapshot "$out/before" || die '关键采集不完整，检查权限、debugfs 和 suspend_stats'
    if [[ -n $level ]]; then run_test; fi
}

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then main "$@"; fi
