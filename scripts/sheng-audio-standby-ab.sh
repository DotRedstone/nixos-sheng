#!/usr/bin/env bash
# 单次只读采样或离线核算。不启动播放器，不控制电源，不定时轮询。
set -euo pipefail
exec python3 -I -B - "$@" <<'PY'
import argparse
import errno
import json
import math
from pathlib import Path
import sys
import time

# Linux 7.3 实测适配器号与 DTS 的 i2c8、i2c5 标签不同。重新枚举后须复核映射。
ADDRESSES = {"BLH": "1-0040", "BLL": "1-0041", "BRL": "1-0042",
             "TRL": "5-0040", "TLH": "5-0041", "TLL": "5-0042"}
PHASES = ["start", "end", "playback", "recovery"]


def require(ok, message):
    if not ok:
        raise ValueError(message)


def read(path, optional=False):
    try:
        return path.read_text().strip()
    except OSError as exc:
        if not optional or exc.errno not in (errno.ENOENT, errno.ENODATA):
            raise
        return None


def amplifiers(root):
    amps = {}
    for dev in sorted((root / "sys/bus/i2c/devices").glob("*-004[012]")):
        node = dev / "of_node"
        if "cirrus,cs35l43" not in (read(node / "compatible", True) or "").split("\0"):
            continue
        key = read(node / "sound-name-prefix").rstrip("\0")
        require(key not in amps and ADDRESSES.get(key) == dev.name,
                f"功放前缀重复或总线地址错误，{key} @ {dev.name}")
        require((dev / "driver").resolve(strict=True).name == "cs35l43", "功放未绑定 cs35l43")
        try:
            (node / "cirrus,low-pwr-mode-standby").stat()
            standby = True
        except FileNotFoundError:
            standby = False
        amps[key] = {
            "address": dev.name,
            "standby": standby,
            "runtime": read(dev / "power/runtime_status", True),
            "suspended_ms": read(dev / "power/runtime_suspended_time", True),
        }
    require(amps.keys() == ADDRESSES.keys(), "未识别完整六路功放")
    return amps


def pcm_status(root):
    base = root / "proc/asound"
    pcm = {}
    for path in sorted(base.glob("card[0-9]*/pcm*p/sub*/status")):
        line = read(path).partition("\n")[0]
        pcm[str(path.parent.relative_to(base))] = line.removeprefix("state: ").strip()
    return pcm


def validate(row):
    require({k: a.get("address") for k, a in row["amps"].items()} == ADDRESSES,
            "六路功放总线地址缺失或不匹配，须重新采样")
    require(row["variant"] in ("A", "B")
            and all(a["standby"] is (row["variant"] == "B") for a in row["amps"].values()),
            "六路待机属性混杂或不符合 A/B 标签")
    require(row["boot"] and row["status"] == "Discharging", "缺少启动标识或电池未放电")
    require(all(math.isfinite(row[k]) and row[k] >= 0 for k in ("t", "mono")), "无效时钟")
    for name in ("current_now", "voltage_now", "capacity", "temp", "charge_counter", "power_now"):
        if name in ("charge_counter", "power_now") and row[name] is None:
            continue
        require(type(row[name]) is int, f"{name} 不是整数")
    require(row["voltage_now"] > 0 and 0 <= row["capacity"] <= 100, "电压或 SOC 异常")
    # sheng UCM 的内置扬声器使用 PCM 0。多卡时禁止把其他卡的活动误认成恢复。
    pcm = row["pcm"]
    speakers = {p.split("/")[0] for p in pcm if "/pcm0p/" in p}
    require(len(speakers) == 1, "缺少可唯一识别的播放 PCM 0")
    active = [p for p, state in pcm.items() if state != "closed"]
    if row["phase"] == "playback":
        require(len(active) == 1 and "/pcm0p/" in active[0] and pcm[active[0]] == "RUNNING",
                "未观察到单独的扬声器 PCM 0 RUNNING")
    else:
        require(not active, "播放 PCM 未关闭")


def sample(args):
    root = args.root or Path("/")
    require("xiaomi,sheng" in read(root / "sys/firmware/devicetree/base/compatible").split("\0"),
            "仅支持 xiaomi,sheng")
    bat = root / "sys/class/power_supply/qcom-battmgr-bat"
    require(read(bat / "type") == "Battery" and read(bat / "status") == "Discharging",
            "未确认电池放电")
    row = dict(variant=args.variant, phase=args.phase, boot=read(root / "proc/sys/kernel/random/boot_id"),
               amps=amplifiers(root), pcm=pcm_status(root))
    if args.root:
        # 离线目录使用采集时的时钟，禁止混用分析机的当前时间。
        row["t"], row["mono"] = map(float, read(root / "clocks").split())
    else:
        row["t"], row["mono"] = time.clock_gettime(time.CLOCK_BOOTTIME), time.monotonic()
    for name in ("charge_counter", "current_now", "voltage_now", "power_now", "temp", "capacity"):
        value = read(bat / name, name in ("charge_counter", "power_now"))
        row[name] = None if value is None else int(value)
    row["status"] = read(bat / "status")
    row["instant_mW_from_IV"] = abs(row["current_now"] * row["voltage_now"]) / 1e9
    # 保留 XRUN 等失败现场，所有离线核算会再次验证原始行。
    print(json.dumps(row, allow_nan=False))
    validate(row)


def window(path):
    rows = [json.loads(line) for line in path.read_text().splitlines() if line.strip()]
    require([r["phase"] for r in rows] in (PHASES[:2], PHASES), "需要 start、end，可追加 playback、recovery")
    a, b = rows[:2]
    for r in rows:
        validate(r)
        require(r["boot"] == a["boot"] and r["variant"] == a["variant"], "跨启动或混合版本")
        require(r["pcm"].keys() == a["pcm"].keys(), "PCM 拓扑发生变化")
    for left, right in zip(rows, rows[1:]):
        dt = right["t"] - left["t"]
        awake = right["mono"] - left["mono"]
        require(dt > 0 and awake > 0 and abs(dt - awake) <= 1, "时序异常或发生过系统睡眠")
    dt = b["t"] - a["t"]
    require(a["current_now"] * b["current_now"] > 0, "电流为零或符号发生变化")
    soc_drop = a["capacity"] - b["capacity"]
    require(soc_drop >= 0, "放电期间 SOC 上升")
    mean = None
    if None not in (a["charge_counter"], b["charge_counter"]):
        dq = a["charge_counter"] - b["charge_counter"]
        require(dq > 0, "电量计数不动或方向异常")
        mean = 3.6 * dq / dt
    return dict(variant=a["variant"], boot=a["boot"], seconds=dt, mean_discharge_mA=mean,
                soc_points_per_hour=3600 * soc_drop / dt if soc_drop else None,
                start_SOC=a["capacity"], temp_C=[r["temp"] / 10 for r in (a, b)],
                pcm_recovery="running_then_closed" if len(rows) == 4 else "unobserved")


def compare(files):
    require(len(files) in (2, 4), "按 A1 B1 或 A1 B1 B2 A2 顺序提供独立启动的文件")
    results = [window(path) for path in files]
    require("".join(r["variant"] for r in results) == "ABBA"[:len(files)]
            and len({r["boot"] for r in results}) == len(files), "版本顺序错误或重复使用同一次启动")
    pairs = []
    for i, j in [(0, 1), (3, 2)][:len(files)//2]:
        a, b = results[i], results[j]
        require(abs(a["start_SOC"] - b["start_SOC"]) <= 3
                and abs(a["temp_C"][0] - b["temp_C"][0]) <= 1, "起始 SOC 或温度不匹配")
        require(abs(a["seconds"] - b["seconds"]) <= 0.05 * min(a["seconds"], b["seconds"]),
                "配对时长相差超过 5%")
        delta = {}
        for key in ("mean_discharge_mA", "soc_points_per_hour"):
            delta[key] = None if None in (a[key], b[key]) else b[key] - a[key]
        pairs.append(delta)
    return dict(windows=results, B_minus_A=pairs)


cli = argparse.ArgumentParser(prog="sheng-audio-standby-ab.sh", description="六路 CS35L43 单点采集与离线核算")
commands = cli.add_subparsers(dest="action", required=True)
snap = commands.add_parser("sample", help="仅采一行 JSON，播放由操作者控制")
snap.add_argument("variant", choices=["A", "B"])
snap.add_argument("phase", choices=PHASES)
snap.add_argument("--root", type=Path, help="离线镜像目录，须含 sys、proc 和 clocks（boottime monotonic 秒）")
commands.add_parser("window", help="核算单次启动").add_argument("file", type=Path)
commands.add_parser("compare", help="比较 A1 B1 [B2 A2]").add_argument("files", nargs="+", type=Path)
args = cli.parse_args()
try:
    if args.action == "sample":
        sample(args)
    else:
        print(json.dumps(window(args.file) if args.action == "window" else compare(args.files), allow_nan=False))
except (OSError, ValueError, KeyError, AttributeError, TypeError, OverflowError) as error:
    sys.exit(f"停止采样或核算，{error}")
PY
