#!/usr/bin/env python3

import importlib.util
import math
import subprocess
import sys
import tempfile
import types
from pathlib import Path


def assert_true(condition, message):
    if not condition:
        raise AssertionError(message)


source = Path(sys.argv[1] if len(sys.argv) > 1 else "nixos/scripts/sheng-offline-charging.py")
painter = Path(sys.argv[2]) if len(sys.argv) > 2 else None
spec = importlib.util.spec_from_file_location("sheng_offline_charging", source)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

assert_true(
    module.detect_charger_boot("androidboot.mode=charger", "")
    == "androidboot.mode=charger",
    "cmdline charger mode was not detected",
)
assert_true(
    module.detect_charger_boot("", 'androidboot.mode = "charger"')
    == "androidboot.mode=charger",
    "bootconfig charger mode was not detected",
)
assert_true(
    module.detect_charger_boot(
        "androidboot.mode=charger androidboot.force_normal_boot=1", ""
    )
    == "",
    "force-normal boot did not override charger mode",
)
assert_true(
    module.detect_charger_boot("bootinfo.pureason=0x800011", "")
    == "bootinfo.pureason=0x800011",
    "sheng USB charger PON reason was not detected",
)
assert_true(
    module.detect_charger_boot("bootinfo.pureason=0x800091", "") == "",
    "power-key boot while connected was misdetected as charger mode",
)
assert_true(
    module.detect_charger_boot(
        "androidboot.mode=charger bootinfo.pureason=0x800091", ""
    )
    == "",
    "power-key PON reason did not override a stale charger mode",
)
assert_true(
    module.detect_charger_boot("bootinfo.pureason=broken", "") == "",
    "malformed PON reason was accepted",
)
assert_true(
    not module.normal_boot_allowed(None),
    "normal boot was allowed without a battery reading",
)
assert_true(
    not module.normal_boot_allowed(module.MINIMUM_BOOT_CAPACITY - 1),
    "normal boot was allowed below the safe charge threshold",
)
assert_true(
    module.normal_boot_allowed(module.MINIMUM_BOOT_CAPACITY),
    "normal boot was rejected at the safe charge threshold",
)

with tempfile.TemporaryDirectory() as directory:
    marker = Path(directory) / "force-normal-once"
    assert_true(
        module.request_normal_reboot(str(marker)),
        "normal reboot marker could not be written",
    )
    assert_true(
        marker.read_text(encoding="ascii") == "normal-reboot\n",
        "normal reboot marker content is invalid",
    )

events = []
original_capacity = module.battery_capacity
original_request = module.request_normal_reboot
original_run = module.subprocess.run
module.battery_capacity = lambda: module.MINIMUM_BOOT_CAPACITY
module.request_normal_reboot = lambda: events.append("marker") or True
module.subprocess.run = lambda command, **kwargs: (
    events.append(command) or types.SimpleNamespace(returncode=0)
)
display = types.SimpleNamespace(unblank=lambda: events.append("unblank"), blank=lambda: events.append("blank"))
try:
    assert_true(module.start_normal_boot(display), "normal reboot request failed")
    assert_true(
        events == [
            "marker",
            "unblank",
            [module.SYSTEMCTL, "--no-block", "reboot", "--force"],
        ],
        "charger power hold bypassed the stage-1 normal reboot path",
    )
finally:
    module.battery_capacity = original_capacity
    module.request_normal_reboot = original_request
    module.subprocess.run = original_run

with tempfile.TemporaryDirectory() as directory:
    cmdline = Path(directory) / "cmdline"
    bootconfig = Path(directory) / "bootconfig"
    cmdline.write_text("bootinfo.pureason=0x10\n", encoding="ascii")
    bootconfig.write_text("", encoding="ascii")
    assert_true(
        module.detect_from_files(str(cmdline), str(bootconfig)),
        "file-based detector rejected USB charger mode",
    )


def decode_commands(data):
    assert_true(data[:4] == b"SFB1", "framebuffer command magic is invalid")
    payload = data[4:]
    assert_true(
        len(payload) % module.RECTANGLE.size == 0,
        "framebuffer command payload is misaligned",
    )
    return [
        module.RECTANGLE.unpack_from(payload, offset)
        for offset in range(0, len(payload), module.RECTANGLE.size)
    ]


def check_commands(data, width, height, partial=False):
    ops = decode_commands(data)
    assert 0 < len(ops) <= 10000
    for x, y, w, h, *_, glyph in ops:
        assert not glyph and x < x + w <= width and y < y + h <= height
        if partial:
            assert x > 0 and y > 0 and x + w < width and y + h < height
    if not partial:
        assert ops[0] == (0, 0, width, height, 0, 0, 0, 0)
    return ops


def sample_ring(ops, angle, radius=232):
    x = round(1524 + 2 * radius * math.sin(math.tau * angle))
    y = round(1016 - 2 * radius * math.cos(math.tau * angle))
    return next(op[4:7] for op in reversed(ops)
                if op[0] <= x < op[0] + op[2] and op[1] <= y < op[1] + op[3])


critical = (255, 121, 110), (65, 30, 36), (71, 11, 12)
low = (255, 205, 109), (62, 48, 29), (65, 35, 0)
normal = (105, 232, 194), (20, 53, 47), (3, 47, 37)
full = (108, 230, 177), (20, 53, 47), (3, 47, 37)
neutral = (190, 200, 214), (40, 46, 55), (29, 39, 51)
for capacity, connected, palette in (
    (0, True, critical), (1, True, critical), (10, True, critical),
    (11, True, low), (25, True, low), (26, True, normal),
    (76, True, normal), (99, True, normal), (100, True, full),
    (None, True, neutral), (76, False, neutral), (100, False, neutral),
):
    ops = check_commands(module.build_framebuffer_commands(3048, 2032, capacity, connected), 3048, 2032)
    colors = {op[4:7] for op in ops}
    accent, track, ink = palette
    assert {accent, ink, (9, 19, 24), (242, 249, 250)} <= colors
    if capacity is None:
        for i in range(36):
            assert sample_ring(ops, (i + .2) / 36) == track
            assert sample_ring(ops, (i + .705) / 36) == (0, 0, 0)
    else:
        progress = 1 if capacity == 100 else min(.97, capacity / 100)
        if progress:
            assert sample_ring(ops, progress / 2) == accent
        if progress < 1:
            assert sample_ring(ops, (1 + progress) / 2) == track
        else:
            assert track not in colors
        # 波峰和波谷分别落在半个波长两侧，拔线时退回平滑圆环。
        for i in range(14):
            assert (sample_ring(ops, i / 14, 250) != (0, 0, 0)) == connected
            assert sample_ring(ops, (i + .5) / 14, 250) == (0, 0, 0)

assert module.ANIMATION_FPS == 10 and module.ANIMATION_FRAMES == 32
for width, height in ((3048, 2032), (2032, 3048), (1280, 720), (480, 800), (4096, 4096)):
    for capacity in (0, 1, 5, 20, 80, 100, None):
        check_commands(module.build_framebuffer_commands(width, height, capacity), width, height)
    for capacity in (0, 100, None):
        assert not module.build_animation_commands(width, height, capacity, 0)
    frames = [module.build_animation_commands(width, height, 67, frame) for frame in range(32)]
    assert len(set(frames)) == 32
    assert frames[0] == module.build_animation_commands(width, height, 67, 32)
    for frame in frames:
        check_commands(frame, width, height, partial=True)

with tempfile.TemporaryDirectory() as directory:
    events = []
    original_command_path = module.FRAMEBUFFER_COMMAND_PATH
    original_geometry = module.framebuffer_geometry
    original_exists = module.os.path.exists
    original_run = module.subprocess.run
    module.FRAMEBUFFER_COMMAND_PATH = str(Path(directory) / "display-order.fbops")
    module.framebuffer_geometry = lambda: (1280, 720)
    module.os.path.exists = lambda path: path == "/dev/fb0" or original_exists(path)
    module.subprocess.run = lambda *args, **kwargs: (
        events.append("paint") or types.SimpleNamespace(returncode=0)
    )
    display = module.Display()

    def fake_blank():
        events.append("blank")
        display.visible = False

    def fake_unblank():
        events.append("unblank")
        display.visible = True

    display.blank = fake_blank
    display.unblank = fake_unblank
    try:
        assert_true(display.render(100), "initial charging frame failed")
        assert_true(
            events == ["blank", "paint", "unblank"],
            "panel was unblanked before the first frame was painted",
        )
        events.clear()
        assert_true(display.render(100), "visible charging frame refresh failed")
        assert_true(
            events == ["paint"],
            "visible frame refresh unnecessarily blanked the panel",
        )
        events.clear()
        assert_true(display.animate(67, True, 10.0), "visible battery did not animate")
        assert_true(not display.animate(67, True, 10.01), "animation ignored its rate limit")
        assert_true(events == ["paint"], "animation toggled the backlight")
        events.clear()
        assert_true(display.animate(67, False, 10.2), "unplug did not restore the static frame")
        assert_true(not display.animation_active, "animation remained active without power")
        assert_true(events == ["paint"], "unplug unexpectedly blanked the display")
        display.animate(67, True, 11.0)
        events.clear()
        assert_true(display.animate(100, True, 11.2), "full battery did not restore its static frame")
        assert_true(not display.animate(100, True, 11.4), "full battery kept animating")
        assert_true(events == ["paint"], "full battery triggered more than one static repaint")
        assert display.animate(100, False, 11.6), "unplug after full did not change the icon"
        assert not display.animate(100, False, 11.8)
        assert Path(module.FRAMEBUFFER_COMMAND_PATH).read_bytes() == module.build_framebuffer_commands(
            1280, 720, 100, False)
        assert display.animate(100, True, 12.0), "replug did not restore the check mark"
        display.blank()
        events.clear()
        assert_true(not display.animate(67, True, 12.0), "animation woke the sleeping display")
        assert_true(not events, "animation wrote pixels while the panel was asleep")
    finally:
        module.FRAMEBUFFER_COMMAND_PATH = original_command_path
        module.framebuffer_geometry = original_geometry
        module.os.path.exists = original_exists
        module.subprocess.run = original_run

if painter is not None:
    with tempfile.TemporaryDirectory() as directory:
        width, height = 3048, 2032
        commands = Path(directory) / "offline-charging.fbops"
        framebuffer = Path(directory) / "offline-charging.raw"
        commands.write_bytes(module.build_framebuffer_commands(width, height, 67))
        framebuffer.write_bytes(bytes(width * height * 4))
        subprocess.run(
            [
                str(painter),
                "--file",
                str(framebuffer),
                str(width),
                str(height),
                str(width * 4),
                "32",
                str(commands),
            ],
            check=True,
            timeout=4,
        )
        assert_true(
            any(framebuffer.read_bytes()),
            "native framebuffer painter produced a blank charging UI",
        )
        base = framebuffer.read_bytes()
        for frame in (0, 8, 16, 31, 0):
            commands.write_bytes(module.build_animation_commands(width, height, 67, frame))
            subprocess.run([str(painter), "--file", str(framebuffer), str(width), str(height),
                            str(width * 4), "32", str(commands)], check=True, timeout=4)
            data = framebuffer.read_bytes()
            # 任意跳帧也不应改动数字或遗留上一帧的波形。
            for row in range(1016, 1250):
                start = (row * width + 1250) * 4
                assert data[start:start + 2200] == base[start:start + 2200]
            if frame == 0:
                assert data == base, "partial animation retained stale pixels after a loop"
            else:
                assert data != base, "native charging animation did not change any pixels"

print("offline charging detector and renderer tests passed")
