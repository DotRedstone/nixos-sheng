#!/usr/bin/env bash
# 仅用临时目录模拟 sysfs、procfs、tracefs 和内核日志，不调用宿主机 PM 接口。
set -euo pipefail
cd "$(dirname "$0")"
bash -n sheng-suspend-diag.sh
# shellcheck source=scripts/sheng-suspend-diag.sh
source ./sheng-suspend-diag.sh
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
sys=$tmp/sys proc=$tmp/proc run=$tmp/run logbase=$tmp/logs
pm=$sys/power
clock=$sys/class/rtc/rtc0
mkdir -p "$proc/sys/kernel/random" "$run" "$logbase" "$pm/suspend_stats" \
    "$sys/firmware/devicetree/base" "$sys/kernel/debug" "$clock/device/power" \
    "$sys/module/suspend/parameters" "$sys/kernel/tracing/instances"
echo IRQ > "$proc/interrupts"
echo wake > "$sys/kernel/debug/wakeup_sources"
echo 'freeze mem' > "$pm/state"
echo 5 > "$sys/module/suspend/parameters/pm_test_delay"
echo off > "$pm/autosleep"
for path in fail failed_freeze failed_prepare failed_suspend{,_late,_noirq} failed_resume{,_early,_noirq}; do
    echo 0 > "$pm/suspend_stats/$path"
done

is_root() { [[ $scenario != nonroot ]]; }
dmesg() { printf 'line one\nline two\n'; }
put() {
    [[ $1 == "$sys/"* ]] || exit 99
    printf '%s %s\n' "${1#"$sys"/}" "$2" >> "$tmp/writes"
    case $1 in
        "$pm/pm_test"|"$pm/mem_sleep")
            if [[ $scenario == bad-test && $2 == devices ]]; then return 0; fi
            echo "[$2]" > "$1"
            ;;
        "$clock/wakealarm")
            if [[ $2 == 0 ]]; then
                : > "$1"
            elif [[ $scenario == no-alarm ]]; then
                return 1
            elif [[ $scenario == replaced ]]; then
                echo 999 > "$1"
            else
                echo "$2" > "$1"
                if [[ $scenario == alarm-signal ]]; then kill -TERM "$BASHPID"; fi
            fi
            ;;
        "$pm/state")
            [[ $(selected "$pm/pm_test") == "$level" && $(cat "$clock/wakealarm") == 130 ]] || exit 99
            case $scenario in
                io-error) return 1 ;;
                signal) kill -TERM "$BASHPID" ;;
                resume-error) echo 1 > "$pm/suspend_stats/failed_resume_early" ;;
            esac
            echo 8 > "$pm/suspend_stats/success"
            ;;
        "$sys/kernel/tracing/instances/"*)
            # tracefs 实例自动生成的控制文件在此由桩函数模拟。
            if [[ $1 == */tracing_on ]]; then echo trace > "${1%/*}/trace"; fi
            ;;
        *) exit 99 ;;
    esac
}
rmdir() {
    [[ $1 == "$sys/kernel/tracing/instances/sheng-pm."* ]] || exit 99
    rm -f "$1/trace"
    command rmdir "$1"
}

check() {
    local scenario=$1 expected=$2 rc output
    shift 2
    printf 'xiaomi,sheng\0qcom,sm8550\0' > "$sys/firmware/devicetree/base/compatible"
    echo '[none] core processors platform devices freezer' > "$pm/pm_test"
    echo '[s2idle] deep' > "$pm/mem_sleep"
    echo 7 > "$pm/suspend_stats/success"
    echo 0 > "$pm/suspend_stats/failed_resume_early"
    echo enabled > "$clock/device/power/wakeup"
    echo 100 > "$clock/since_epoch"
    : > "$clock/wakealarm"
    : > "$tmp/writes"
    case $scenario in
        existing) echo 111 > "$clock/wakealarm" ;;
        disabled) echo disabled > "$clock/device/power/wakeup" ;;
        nonsheng) echo other > "$sys/firmware/devicetree/base/compatible" ;;
        busy) echo 'none [core]' > "$pm/pm_test" ;;
        stock) rm "$pm/pm_test" ;;
        idle-only) echo '[s2idle]' > "$pm/mem_sleep" ;;
    esac
    # 条件语句中的函数会忽略 errexit，改在独立子 shell 记录实际退出状态。
    set +e
    ( set -e; main "$@" ) > "$tmp/log" 2>&1
    rc=$?
    set -e
    if [[ $rc != "$expected" ]]; then
        cat "$tmp/log" "$tmp/writes" >&2
        die "$scenario 预期退出码 $expected，实际 $rc"
    fi
    output=$(sed -n 's/^诊断目录 //p' "$tmp/log")
    case $scenario in
        collect)
            [[ ! -s $tmp/writes && ! -e $output/after ]]
            cmp "$output/before/dmesg" <(dmesg)
            ;;
        success|io-error|signal|resume-error)
            [[ $(grep -c '^power/state ' "$tmp/writes") == 1 ]]
            if [[ $* == *deep* ]]; then
                grep -qx 'power/state mem' "$tmp/writes"
                grep -qx 'power/mem_sleep deep' "$tmp/writes"
            else
                grep -qx 'power/state freeze' "$tmp/writes"
            fi
            if [[ $* == *--trace* ]]; then
                grep -qx trace "$output/trace"
                [[ -z $(ls -A "$sys/kernel/tracing/instances") ]]
            fi
            cmp "$output/after/dmesg" <(dmesg)
            cmp "$output/after/wakeup_sources" "$sys/kernel/debug/wakeup_sources"
            grep -qx "exit=$rc" "$output/result"
            ;;
        bad-test|no-alarm|replaced|alarm-signal)
            if grep -q '^power/state ' "$tmp/writes"; then die "$scenario 误写 state"; fi ;;
        *) [[ ! -s $tmp/writes ]] ;;
    esac
    case $scenario in
        existing) [[ $(cat "$clock/wakealarm") == 111 ]] ;;
        replaced) [[ $(cat "$clock/wakealarm") == 999 ]] ;;
        *) [[ ! -s $clock/wakealarm ]] ;;
    esac
    [[ $(selected "$pm/mem_sleep") == s2idle ]]
    case $scenario in
        busy) [[ $(selected "$pm/pm_test") == core ]] ;;
        stock) [[ ! -e $pm/pm_test ]] ;;
        *) [[ $(selected "$pm/pm_test") == none ]] ;;
    esac
}

check collect 0
check invalid 1 --test none
check invalid 1 --test platform --rtc ../rtc0
check invalid 1 --test processors
check invalid 1 --test core --mode s2idle
check idle-only 1 --test core --mode deep
for scenario in nonroot nonsheng stock busy disabled existing no-alarm replaced bad-test alarm-signal; do
    check "$scenario" 1 --test devices
done
check success 0 --test freezer
check success 0 --test devices --trace
check success 0 --test platform
check success 0 --test processors --mode deep
check success 0 --test core --mode deep
check io-error 1 --test platform --mode deep
check resume-error 1 --test platform --mode deep
check signal 143 --test core --mode deep
echo 'sheng suspend mock tests passed'
