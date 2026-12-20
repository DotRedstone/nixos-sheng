#!/usr/bin/env bash
# 单次只读采样或离线核算。不启动播放器，不控制电源，不定时轮询。
set -euo pipefail
exec python3 -I -B - "$@" <<'PY'
import argparse
import errno
import json
import math
import os
import re
import stat
from contextlib import ExitStack, contextmanager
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


BOARD = {"id": "XiaomiPad6SPro", "compatible": "qcom,sm8550-sndcard", "model": "Xiaomi-Pad6SPro"}


class Source:
    def __init__(self, root):
        self.root = root
        if root:
            require(root.resolve(strict=True) != Path("/") and not root.is_symlink(),
                    "快照须为独立目录")

    @contextmanager
    def opened(self, path, flags):
        # 离线时逐段固定目录描述符。仅接受快照内相对链接，绝不跟随检查后的新链接。
        with ExitStack() as stack:
            def acquire(name, mode, parent=None):
                fd = os.open(name, mode | os.O_NONBLOCK, dir_fd=parent)
                stack.callback(os.close, fd)
                return fd

            if not self.root:
                yield acquire(Path("/") / path, flags)
                return
            dirs = [acquire(self.root, os.O_DIRECTORY | os.O_NOFOLLOW)]
            parts = list(path.parts)
            links = 0
            while parts:
                part = parts.pop(0)
                if part == "..":
                    require(len(dirs) > 1, "软链接越过快照根目录")
                    dirs.pop()
                    continue
                try:
                    target = Path(os.readlink(part, dir_fd=dirs[-1]))
                except OSError as exc:
                    if exc.errno != errno.EINVAL:
                        raise
                    mode = os.O_DIRECTORY if parts else flags
                    fd = acquire(part, mode | os.O_NOFOLLOW, dirs[-1])
                    if parts:
                        dirs.append(fd)
                    else:
                        yield fd
                        return
                else:
                    links += 1
                    require(not target.is_absolute() and links <= 40, "快照链接为绝对路径或成环")
                    parts[:0] = target.parts
            yield dirs[-1]

    def read(self, path, optional=False):
        try:
            with self.opened(path, os.O_RDONLY) as fd, os.fdopen(fd, closefd=False) as stream:
                return stream.read().strip()
        except OSError as exc:
            if not optional or exc.errno not in (errno.ENOENT, errno.ENODATA):
                raise
            return None

    def entries(self, path, pattern):
        with self.opened(path, os.O_DIRECTORY) as fd:
            return [path / n for n in sorted(os.listdir(fd)) if re.fullmatch(pattern, n)]

    def identity(self, path):
        with self.opened(path, os.O_DIRECTORY) as fd:
            st = os.fstat(fd)
            return st.st_dev, st.st_ino

    def standby(self, node):
        prop = "cirrus,low-pwr-mode-standby"
        try:
            with self.opened(node / prop, os.O_RDONLY) as fd:
                require(stat.S_ISREG(os.fstat(fd).st_mode), "待机属性类型错误")
                return True
        except FileNotFoundError:
            # 目录消失和悬空链接都不能证明属性在采样时不存在。
            require(not self.entries(node, re.escape(prop)), "待机属性链接已失效")
            return False


def amplifiers(fs):
    amps, identities = {}, {}
    driver = fs.identity(Path("sys/bus/i2c/drivers/cs35l43"))
    for dev in fs.entries(Path("sys/bus/i2c/devices"), r"[0-9]+-004[012]"):
        node = dev / "of_node"
        if "cirrus,cs35l43" not in (fs.read(node / "compatible", True) or "").split("\0"):
            continue
        key = fs.read(node / "sound-name-prefix").rstrip("\0")
        require(key not in amps and ADDRESSES.get(key) == dev.name,
                f"功放前缀重复或总线地址错误，{key} @ {dev.name}")
        identities[key] = (fs.identity(dev), fs.identity(node), fs.identity(dev / "driver"))
        require(identities[key][-1] == driver, "功放未绑定 cs35l43")
        amps[key] = {
            "address": dev.name,
            "standby": fs.standby(node),
            "runtime": fs.read(dev / "power/runtime_status", True),
            "suspended_ms": fs.read(dev / "power/runtime_suspended_time", True),
        }
    require(amps.keys() == ADDRESSES.keys(), "未识别完整六路功放")
    flags = {key: a["standby"] for key, a in amps.items()}
    if fs.root:
        manifest = json.loads(fs.read(Path("standby.json")))
        require(manifest.keys() == flags.keys() and all(manifest[k] is v for k, v in flags.items()),
                "快照与采集端六路属性清单不符")
    return amps, (identities, flags)


def pcm_status(fs):
    base = Path("proc/asound")
    pcm, boards = {}, []
    for card in fs.entries(base, r"card[0-9]+"):
        if fs.read(card / "id") == BOARD["id"]:
            syscard = Path("sys/class/sound") / card.name
            node = syscard / "device/of_node"
            require(fs.read(syscard / "id") == BOARD["id"]
                    and BOARD["compatible"] in fs.read(node / "compatible").split("\0")
                    and fs.read(node / "model").rstrip("\0") == BOARD["model"]
                    and fs.identity(node) == fs.identity(Path("sys/firmware/devicetree/base/sound")),
                    "缺少板载声卡设备树证据")
            boards.append(dict(BOARD, card=card.name))
        for device in fs.entries(card, r"pcm[0-9]+p"):
            streams = fs.entries(device, r"sub[0-9]+")
            require(streams, "播放子流不可见")
            for sub in streams:
                line = fs.read(sub / "status").partition("\n")[0]
                pcm[str(sub.relative_to(base))] = line.removeprefix("state: ").strip()
    require(len(boards) == 1, "未找到唯一板载声卡")
    return pcm, boards[0]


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
    card = row["board"]["card"]
    require(re.fullmatch(r"card[0-9]+", card) and row["board"] == dict(BOARD, card=card),
            "板载声卡标识无效")
    require(all(re.fullmatch(r"card[0-9]+/pcm[0-9]+p/sub[0-9]+", p) for p in pcm),
            "播放子流路径无效")
    speakers = {p.split("/")[0] for p in pcm if "/pcm0p/" in p}
    require(speakers == {card} and f"{card}/pcm0p/sub0" in pcm, "板载 PCM 0 缺失或冲突")
    active = [p for p, state in pcm.items() if state != "closed"]
    if row["phase"] == "playback":
        require(len(active) == 1 and "/pcm0p/" in active[0] and pcm[active[0]] == "RUNNING",
                "未观察到单独的扬声器 PCM 0 RUNNING")
    else:
        require(not active, "播放 PCM 未关闭")


def sample(args):
    fs = Source(args.root)
    root = Path(".")
    require("xiaomi,sheng" in fs.read(root / "sys/firmware/devicetree/base/compatible").split("\0"),
            "仅支持 xiaomi,sheng")
    bat = root / "sys/class/power_supply/qcom-battmgr-bat"
    require(fs.read(bat / "type") == "Battery" and fs.read(bat / "status") == "Discharging",
            "未确认电池放电")
    amps, observed = amplifiers(fs)
    pcm, board = pcm_status(fs)
    row = dict(variant=args.variant, phase=args.phase, boot=fs.read(root / "proc/sys/kernel/random/boot_id"),
               amps=amps, pcm=pcm, board=board)
    if args.root:
        # 离线目录使用采集时的时钟，禁止混用分析机的当前时间。
        row["t"], row["mono"] = map(float, fs.read(root / "clocks").split())
    else:
        row["t"], row["mono"] = time.clock_gettime(time.CLOCK_BOOTTIME), time.monotonic()
    for name in ("charge_counter", "current_now", "voltage_now", "power_now", "temp", "capacity"):
        value = fs.read(bat / name, name in ("charge_counter", "power_now"))
        row[name] = None if value is None else int(value)
    row["status"] = fs.read(bat / "status")
    require(amplifiers(fs)[1] == observed, "采样期间功放设备、绑定或属性变化")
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
        require(r["board"] == a["board"] and r["pcm"].keys() == a["pcm"].keys(), "PCM 拓扑发生变化")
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
    return dict(variant=a["variant"], boot=a["boot"], board=a["board"], seconds=dt, mean_discharge_mA=mean,
                soc_points_per_hour=3600 * soc_drop / dt if soc_drop else None,
                start_SOC=a["capacity"], temp_C=[r["temp"] / 10 for r in (a, b)],
                pcm_recovery="running_then_closed" if len(rows) == 4 else "unobserved")


def compare(files):
    require(len(files) in (2, 4), "按 A1 B1 或 A1 B1 B2 A2 顺序提供独立启动的文件")
    results = [window(path) for path in files]
    require("".join(r["variant"] for r in results) == "ABBA"[:len(files)]
            and len({r["boot"] for r in results}) == len(files), "版本顺序错误或重复使用同一次启动")
    require(all(r["board"] == results[0]["board"] for r in results), "跨启动板载卡标识或卡号变化")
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
snap.add_argument("--root", type=Path, help="离线镜像目录，须含 sys、proc、standby.json 和 clocks（boottime monotonic 秒）")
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
