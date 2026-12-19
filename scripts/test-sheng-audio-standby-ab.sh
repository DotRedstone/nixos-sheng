#!/usr/bin/env bash
# 只用合成目录和 JSONL。每次 sample 均显式传递 --root。
set -euo pipefail
cd "$(dirname "$0")"
bash -n sheng-audio-standby-ab.sh
exec python3 -I -B - <<'PY'
import json
import os
from contextlib import redirect_stdout
from io import StringIO
from types import SimpleNamespace
from unittest.mock import patch
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory

tmp = TemporaryDirectory()
root = Path(tmp.name)
bat = root / "sys/class/power_supply/qcom-battmgr-bat"
pcm = root / "proc/asound/card0"
speaker = pcm / "pcm0p/sub0/status"
headphones = pcm / "pcm1p/sub0/status"
boot = root / "proc/sys/kernel/random/boot_id"
manifest = root / "standby.json"
syscard = root / "sys/class/sound/card0"
sound = root / "sys/firmware/devicetree/base/sound"
driver = root / "sys/bus/i2c/drivers/cs35l43"
driver.mkdir(parents=True)


def put(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(str(data))


def call(*args, fail=False):
    result = run(["./sheng-audio-standby-ab.sh", *args], capture_output=True, text=True)
    if result.returncode != int(fail) or "Traceback" in result.stderr:
        raise AssertionError((args, result.stdout, result.stderr))
    if result.stdout:
        return json.loads(result.stdout)


def sample(version="A", phase="start", **kw):
    return call("sample", version, phase, "--root", root, **kw)


def fixture(version, name, phase, t, charge, state="closed"):
    put(boot, name)
    put(root / "clocks", f"{t} {t-1}")
    put(bat / "charge_counter", charge)
    put(bat / "capacity", 70 if phase == "start" else 69)
    put(speaker, state)
    return sample(version, phase)


def save(name, rows):
    path = root / f"{name}.jsonl"
    put(path, "".join(json.dumps(row) + "\n" for row in rows))
    return path


put(root / "sys/firmware/devicetree/base/compatible", "xiaomi,sheng\0qcom,sm8550\0")
for key, value in dict(type="Battery", status="Discharging", current_now=-100000,
                       voltage_now=3800000, temp=270).items():
    put(bat / key, value)
put(pcm / "id", "XiaomiPad6SPro")
put(syscard / "id", "XiaomiPad6SPro")
put(sound / "model", "Xiaomi-Pad6SPro\0")
put(sound / "compatible", "qcom,sm8550-sndcard\0qcom,sm8450-sndcard\0")
(syscard / "device").mkdir()
(syscard / "device/of_node").symlink_to(os.path.relpath(sound, syscard / "device"))
put(headphones, "closed")
flags = []
bus = root / "sys/bus/i2c/devices"
put(bus / "0-0042/of_node/compatible", "fcs,fsa4480\0")
addresses = dict(TRL="5-0040", TLH="5-0041", TLL="5-0042",
                 BLH="1-0040", BLL="1-0041", BRL="1-0042")
for key, address in addresses.items():
    dev = bus / address
    node = dev / "of_node"
    put(node / "compatible", "cirrus,cs35l43\0")
    put(node / "sound-name-prefix", key + "\0")
    flags.append(node / "cirrus,low-pwr-mode-standby")
    put(dev / "power/runtime_status", "suspended")
    put(dev / "power/runtime_suspended_time", 1500)
    (dev / "driver").symlink_to(os.path.relpath(driver, dev))

paths = []
for name in ("A1", "B1", "B2", "A2"):
    version = name[0]
    put(manifest, json.dumps(dict.fromkeys(addresses, version == "B")))
    for flag in flags:
        if version == "B":
            put(flag, "\0\0\0\0")  # 属性存在即选 B，即使值为 0
        else:
            flag.unlink(missing_ok=True)
    dq = 25000 if version == "A" else 20000
    rows = [fixture(version, name, "start", 10, -100),
            fixture(version, name, "end", 910, -100-dq),
            fixture(version, name, "playback", 920, -100-dq, "state: RUNNING\nowner_pid: 1"),
            fixture(version, name, "recovery", 940, -100-dq)]
    assert rows[0]["instant_mW_from_IV"] == 380 and rows[0]["power_now"] is None
    assert {k: v["address"] for k, v in rows[0]["amps"].items()} == addresses
    paths.append(save(name, rows))

assert call("window", paths[0])["mean_discharge_mA"] == 100
summary = call("compare", *paths)
assert [p["mean_discharge_mA"] for p in summary["B_minus_A"]] == [-20, -20]
assert all(w["pcm_recovery"] == "running_then_closed" for w in summary["windows"])
call("compare", *paths[:2])
call("compare", *paths[:2][::-1], fail=True)
call("compare", paths[0], paths[1], paths[1], paths[0], fail=True)
a, b = rows[:2]
for address in ("0-0042", "5-0042", None):
    amp = dict(b["amps"]["BRL"])
    if address is None:
        del amp["address"]
    else:
        amp["address"] = address
    bad = dict(b, amps=dict(b["amps"], BRL=amp))
    call("window", save("bad", [a, bad]), fail=True)
for change in (dict(boot="other"), dict(mono=900), dict(t=8), dict(current_now=1),
               dict(charge_counter=-100), dict(charge_counter=100), dict(phase="start"),
               dict(status="Charging"), dict(variant="B"), dict(pcm={}), dict(t=float("nan"))):
    call("window", save("bad", [a, dict(b, **change)]), fail=True)
for change in (dict(temp=300), dict(capacity=74), dict(t=100, mono=99)):
    call("compare", save("bad", [dict(a, **change), b]), paths[1], fail=True)
coarse = call("window", save("coarse", [a, dict(b, charge_counter=None)]))
assert coarse["mean_discharge_mA"] is None and coarse["soc_points_per_hour"] == 4
assert coarse["pcm_recovery"] == "unobserved"
put(bat / "power_now", 380000)
(bat / "charge_counter").unlink()
assert sample()["power_now"] == 380000
# 缺失或悬空的属性不能被当作经过确认的 A。
manifest.unlink()
sample(fail=True)
put(manifest, json.dumps(dict.fromkeys(addresses, True)))
sample(fail=True)
put(manifest, json.dumps(dict.fromkeys(addresses, False)))
flags[0].symlink_to("gone")
sample(fail=True)
flags[0].unlink()
flags[0].mkdir()
sample(fail=True)
flags[0].rmdir()

# 每个逃逸链接的目标都实际存在，合法路径仍可从快照内访问。
with TemporaryDirectory() as other:
    for path in (root / "sys", root / "proc", dev / "driver", node / "compatible",
                 root / "clocks", manifest, speaker, bat / "power_now", syscard / "device/of_node"):
        saved = path.with_name(path.name + ".real")
        outside = Path(other) / "pointer"
        path.rename(saved)
        outside.symlink_to(saved.resolve())
        path.symlink_to(os.path.relpath(outside, path.parent))
        sample(fail=True)
        path.unlink()
        path.symlink_to(outside)
        sample(fail=True)
        path.unlink()
        saved.rename(path)
        outside.unlink()
sample()

# 在实际函数的两次检查之间替换节点，避免依赖时序和后台任务。
ns = {}
code = Path("sheng-audio-standby-ab.sh").read_text().split("<<'PY'\n", 1)[1].split("cli = argparse")[0]
exec(compile(code, "audio", "exec"), ns)
source = ns["Source"]
args = SimpleNamespace(root=root, variant="A", phase="start")
with patch.object(ns["os"], "listdir", side_effect=PermissionError):
    try:
        ns["pcm_status"](source(root))
    except PermissionError:
        pass
    else:
        raise AssertionError("声卡不可枚举应拒绝")
for target in (dev, node, dev / "driver", node / "sound-name-prefix"):
    saved = target.with_name(target.name + ".gone")
    def disappear(fs, observed):
        if observed == node.relative_to(root) and not saved.exists():
            target.rename(saved)
        return original(fs, observed)

    original = source.standby
    with patch.object(source, "standby", disappear), redirect_stdout(StringIO()) as output:
        try:
            ns["sample"](args)
        except (OSError, ValueError):
            assert not output.getvalue()
        else:
            raise AssertionError("采样中途掉线应拒绝")
    saved.rename(target)
sample()

# 另一张卡独占 PCM 0、同名非板载声卡、子流缺失和跨启动卡号变化。
put(pcm / "id", "USB")
sample(fail=True)
put(pcm / "id", "XiaomiPad6SPro")
put(syscard / "id", "USB")
sample(fail=True)
put(syscard / "id", "XiaomiPad6SPro")
put(sound / "compatible", "usb,audio\0")
sample(fail=True)
put(sound / "compatible", "qcom,sm8550-sndcard\0qcom,sm8450-sndcard\0")
speaker.rename(root / "hidden")
sample(fail=True)
(root / "hidden").rename(speaker)
other = pcm.parent / "card9"
put(other / "id", "USB")
(pcm / "pcm0p").rename(other / "pcm0p")
sample(fail=True)
(other / "pcm0p").rename(pcm / "pcm0p")
for change in (dict(board={}), dict(board=dict(b["board"], id="USB")),
               dict(pcm={"card9/pcm0p/sub0": "closed"}),
               dict(pcm={"card0/pcm0p/sub0": "closed", "bogus/pcm0p/sub1": "closed"})):
    call("window", save("bad", [a, dict(b, **change)]), fail=True)
missing = [dict(r, pcm={"card9/pcm0p/sub0": r["pcm"]["card0/pcm0p/sub0"]}) for r in rows]
for r in missing:
    r.pop("board")
call("window", save("missing", missing), fail=True)
changed = [dict(r, board=dict(r["board"], card="card9"),
                pcm={k.replace("card0/", "card9/"): v for k, v in r["pcm"].items()}) for r in rows]
call("window", save("renumbered", changed))
call("compare", save("renumbered", changed), paths[1], fail=True)

# 地址低字节仍正确时，跨总线互换、适配器改号和额外同型功放均应失败。
left = bus / "1-0040/of_node/sound-name-prefix"
right = bus / "5-0040/of_node/sound-name-prefix"
put(left, "TRL\0")
put(right, "BLH\0")
sample(fail=True)
put(left, "BLH\0")
put(right, "TRL\0")
dev.rename(bus / "7-0042")
sample(fail=True)
(bus / "7-0042").rename(dev)
put(bus / "0-0042/of_node/compatible", "cirrus,cs35l43\0")
put(bus / "0-0042/of_node/sound-name-prefix", "BRL\0")
sample(fail=True)
put(bus / "0-0042/of_node/compatible", "fcs,fsa4480\0")
for path, value in ((bat / "status", "Charging"), (bat / "current_now", "invalid"),
                    (speaker, "state: RUNNING"), (node / "sound-name-prefix", "TLL\0"),
                    (node / "compatible", "other\0"), (boot, "")):
    old = path.read_text()
    put(path, value)
    sample(fail=True)
    put(path, old)
put(headphones, "state: RUNNING")
sample(phase="playback", fail=True)
put(headphones, "closed")
put(speaker, "state: XRUN")
assert "XRUN" in sample(phase="playback", fail=True)["pcm"].values()
put(speaker, "closed")
sample("B", fail=True)
put(flags[0], "")
sample(fail=True)
flags[0].unlink()
(dev / "driver").unlink()
sample(fail=True)
tmp.cleanup()
print("sheng audio standby mock tests passed")
PY
