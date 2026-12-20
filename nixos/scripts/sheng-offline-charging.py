#!@python@

import glob
import contextlib
import fcntl
import functools
import math
import os
import re
import select
import signal
import struct
import subprocess
import sys
import tempfile
import time


SYSTEMCTL = "@systemctl@"
FRAMEBUFFER_PAINTER = "@framebufferPainter@"
FRAMEBUFFER_COMMAND_PATH = "/run/sheng-offline-charging.fbops"
NORMAL_REBOOT_MARKER_PATH = "/var/lib/sheng-offline-charging/force-normal-once"
FONT_PATH = "@chargingFont@"
BOOT_CONTROL = "/run/sheng-boot-ui"
BOOT_MODE_PATH = BOOT_CONTROL + ".mode"

EVENT = struct.Struct("llHHI")
RECTANGLE = struct.Struct("<HHHHBBBB")
EV_KEY = 1
KEY_POWER = 116
HOLD_SECONDS = 2.0
DISPLAY_SECONDS = 8.0
ANIMATION_FPS = 10
ANIMATION_FRAMES = 32
MINIMUM_BOOT_CAPACITY = 5
POWER_DISCOVERY_GRACE_SECONDS = 30.0
DISCONNECT_SECONDS = 10.0
PREFERRED_POWER_KEY_PATH = (
    "/dev/input/by-path/"
    "platform-c400000.spmi-platform-c400000.spmi:pmic@0:pon@1300:pwrkey-event"
)

BG = (0, 0, 0)
INNER = (9, 19, 24)
NUMBER = (242, 249, 250)


def read_text(path):
    try:
        with open(path, "r", encoding="ascii") as handle:
            return handle.read().strip()
    except OSError:
        return ""


def write_text(path, value):
    try:
        with open(path, "w", encoding="ascii") as handle:
            handle.write(value)
        return True
    except OSError:
        return False


def cmdline_value(cmdline, key):
    prefix = key + "="
    for token in cmdline.split():
        if token.startswith(prefix):
            return token[len(prefix) :].strip('"')
    return ""


def bootconfig_value(bootconfig, key):
    match = re.search(
        rf"^\s*{re.escape(key)}\s*=\s*\"?([^\"\s]+)\"?\s*$",
        bootconfig,
        flags=re.MULTILINE,
    )
    return match.group(1) if match else ""


def parse_power_on_reason(value):
    try:
        return int(value, 0)
    except (TypeError, ValueError):
        return None


def charger_power_on_reason(value):
    reason = parse_power_on_reason(value)
    if reason is None:
        return False
    pon = reason & 0xFF
    usb_charger = bool(pon & (1 << 4))
    power_key = bool(pon & (1 << 7))
    return usb_charger and not power_key


def power_key_power_on_reason(value):
    reason = parse_power_on_reason(value)
    return reason is not None and bool((reason & 0xFF) & (1 << 7))


def detect_charger_boot(cmdline, bootconfig):
    force_normal = cmdline_value(cmdline, "androidboot.force_normal_boot")
    if not force_normal:
        force_normal = bootconfig_value(bootconfig, "androidboot.force_normal_boot")
    if force_normal == "1":
        return ""

    pureason = cmdline_value(cmdline, "bootinfo.pureason")
    if not pureason:
        pureason = bootconfig_value(bootconfig, "bootinfo.pureason")
    if power_key_power_on_reason(pureason):
        return ""

    mode = cmdline_value(cmdline, "androidboot.mode")
    if not mode:
        mode = bootconfig_value(bootconfig, "androidboot.mode")
    if mode.lower() == "charger":
        return "androidboot.mode=charger"

    if charger_power_on_reason(pureason):
        return f"bootinfo.pureason={pureason}"
    return ""


def detect_from_files(cmdline_path="/proc/cmdline", bootconfig_path="/proc/bootconfig"):
    return detect_charger_boot(read_text(cmdline_path), read_text(bootconfig_path))


def charger_selected():
    # Detection belongs to stage 1 / the generator. A monitor must never infer
    # permission to paint over a running system from a retained USB PON bit.
    return read_text(BOOT_MODE_PATH) == "charger"


def charger_display_allowed():
    if not charger_selected():
        print("Offline charging: display handoff skipped because charger mode is not selected.", flush=True)
        return False
    if os.path.exists(BOOT_CONTROL + ".disabled"):
        print("Offline charging: display handoff skipped because boot diagnostics are active.", flush=True)
        return False
    return True


@contextlib.contextmanager
def charging_display_owner():
    """Share the native loop's POSIX writer lock and graphics VT for our life."""
    lock = os.open(BOOT_CONTROL + ".lock", os.O_RDWR | os.O_CREAT, 0o600)
    tty = None
    try:
        fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        # Diagnostics may have won the lock after monitor()'s initial check.
        # Recheck under ownership before switching away from its console.
        if not charger_display_allowed():
            yield None
            return
        tty = os.open("/dev/tty2", os.O_RDWR | os.O_CLOEXEC)
        fcntl.ioctl(tty, 0x4B3A, 1)  # KDSETMODE, KD_GRAPHICS
        fcntl.ioctl(tty, 0x5606, 2)  # VT_ACTIVATE
        fcntl.ioctl(tty, 0x5607, 2)  # VT_WAITACTIVE
        yield tty
    finally:
        # Retain graphics mode until the next owner explicitly selects its VT.
        if tty is not None:
            os.close(tty)
        os.close(lock)


def charging_display_active(tty):
    state = bytearray(6)
    fcntl.ioctl(tty, 0x5603, state, True)  # VT_GETSTATE
    active, _, _ = struct.unpack("HHH", state)
    return charger_selected() and active == 2 and not os.path.exists(BOOT_CONTROL + ".disabled")


def battery_capacity():
    for path in glob.glob("/sys/class/power_supply/*"):
        if read_text(os.path.join(path, "type")) != "Battery":
            continue
        value = read_text(os.path.join(path, "capacity"))
        if value.isdigit():
            return max(0, min(100, int(value)))
    return None


def external_power_online():
    battery_is_charging = False
    for path in glob.glob("/sys/class/power_supply/*"):
        if read_text(os.path.join(path, "type")) == "Battery":
            if read_text(os.path.join(path, "status")) in ("Charging", "Full"):
                battery_is_charging = True
            continue
        if read_text(os.path.join(path, "online")) == "1":
            return True
    return battery_is_charging


def framebuffer_geometry():
    value = read_text("/sys/class/graphics/fb0/virtual_size")
    try:
        width, height = (int(part) for part in value.split(",", 1))
    except (TypeError, ValueError):
        return None
    if width <= 0 or height <= 0 or width > 65535 or height > 65535:
        return None
    return width, height


def colors(capacity, connected):
    # 每组依次为进度与徽章、轨道、图标。
    if not connected or capacity is None:
        return (190, 200, 214), (40, 46, 55), (29, 39, 51)
    if capacity <= 10:
        return (255, 121, 110), (65, 30, 36), (71, 11, 12)
    if capacity <= 25:
        return (255, 205, 109), (62, 48, 29), (65, 35, 0)
    accent = (108, 230, 177) if capacity == 100 else (105, 232, 194)
    return accent, (20, 53, 47), (3, 47, 37)


# Harmony bloom.svg 的一个花瓣，按 30° 旋转复用。坐标系为 48 × 48。
PETAL = (
    (47.9,24), (47.875,24.39), (47.802,24.777), (47.687,25.161), (47.536,25.539), (47.354,25.912),
    (47.146,26.278), (46.918,26.636), (46.674,26.985), (46.425,27.326), (46.181,27.66),
    (45.947,27.99), (45.728,28.318), (45.528,28.646), (45.353,28.977), (45.207,29.312),
    (45.096,29.653), (45.022,30.004), (44.981,30.367), (44.967,30.74), (44.976,31.124),
    (45.002,31.518), (45.04,31.921), (45.084,32.333), (45.129,32.752), (45.165,33.176),
    (45.184,33.601), (45.181,34.021), (45.153,34.435), (45.094,34.839), (45.002,35.228),
    (44.871,35.6),
)

# Material Symbols Rounded（MonetCraft Solid），Copyright 2026 Google LLC。
# https://www.apache.org/licenses/LICENSE-2.0
# 由 Harmony 的 48 × 48 路径按最大 0.08 单位误差折线化。
SYMBOLS = {
    "bolt": (
        (
            (17.4,32.35), (12.6,32.35), (11.42,32.17), (10.49,31.62), (9.8,30.7), (9.44,29.61),
            (9.49,28.52), (9.95,27.45), (26.7,1.6), (27.36,0.86), (28.25,0.42), (29.23,0.31),
            (30.18,0.5), (31.02,0.98), (31.7,1.7), (32.11,2.6), (32.15,3.6), (30.45,18.05),
            (36.2,18.05), (37.41,18.25), (38.36,18.84), (39.05,19.82), (39.39,20.98), (39.27,22.09),
            (38.7,23.15), (20.6,46.1), (19.91,46.76), (19.02,47.12), (18.06,47.19), (17.1,46.92),
            (16.27,46.39), (15.7,45.62), (15.41,44.72), (15.45,43.75),
        ),
    ),
    "check": (
        (
            (19.45,27.6), (33.5,13.55), (34.55,12.84), (35.8,12.6), (37.04,12.84), (38.08,13.55),
            (38.77,14.59), (39,15.82), (38.76,17.06), (38.05,18.1), (21.75,34.4), (20.71,35.11),
            (19.48,35.35), (18.24,35.11), (17.2,34.4), (10,27.25), (9.32,26.18), (9.07,24.95),
            (9.29,23.73), (10,22.68), (11.04,21.94), (12.25,21.7), (13.46,21.95), (14.5,22.7),
        ),
    ),
    # 按 SVG 的非零绕组规则合并插头与斜线交叠处，避免奇偶填充留下三角孔。
    "power_off": (
        (
            (19.7,43.05), (18.49,42.82), (17.48,42.15), (16.78,41.12), (16.55,39.85), (16.55,36.45),
            (11.7,31.6), (10.83,30.6), (10.22,29.5), (9.87,28.33), (9.75,27.1), (9.75,18.45),
            (9.99,16.81), (10.04,16.69), (5.3,11.95),
            (4.7,11.15), (4.5,10.25), (4.69,9.34), (5.25,8.5), (6.09,7.89), (7,7.67), (7.91,7.86),
            (8.75,8.45), (39.5,39.25), (40.09,40.04), (40.27,40.9), (40.07,41.77), (39.5,42.6),
            (38.66,43.24), (37.75,43.45), (36.84,43.25), (36,42.65), (31.75,38.4), (31.45,38.65),
            (31.45,39.85), (31.22,41.12), (30.52,42.15), (29.51,42.83), (28.3,43.05),
        ),
        (
            (37.1,31.75), (15.15,9.85), (15.15,8.15), (15.38,6.88), (16.07,5.85), (17.1,5.17),
            (18.32,4.95), (19.55,5.18), (20.57,5.85), (21.27,6.88), (21.5,8.15), (21.5,12.2),
            (26.5,12.2), (26.5,8.15), (26.73,6.88), (27.4,5.85), (28.41,5.17), (29.62,4.95),
            (30.86,5.18), (31.9,5.85), (32.61,6.88), (32.85,8.15),
            (32.85,12.27), (33.58,12.41), (35.08,13.03), (36.4,14.07), (37.43,15.41), (38.04,16.92),
            (38.25,18.6), (38.25,28.05), (38.12,29.24), (37.75,30.43), (37.15,31.54), (36.35,32.55),
        ),
    ),
    "battery_unknown": (
        (
            (33.55,29.3), (32.84,29.39), (32.23,29.65), (31.2,30.5), (30.43,31.1), (29.97,31.16),
            (29.45,31.05), (28.96,30.81), (28.6,30.38), (28.45,29.87), (28.6,29.4), (29.53,28.25),
            (30.73,27.4), (32.09,26.88), (33.55,26.7), (34.97,26.85), (36.22,27.31), (37.3,28.07),
            (38.13,29.07), (38.63,30.23), (38.8,31.55), (38.65,32.75), (38.15,33.8), (37.48,34.71),
            (36.67,35.52), (35.89,36.32), (35.3,37.15), (35.05,37.59), (35,38), (34.82,38.56),
            (34.48,39.02), (34.02,39.34), (33.5,39.45), (32.94,39.34), (32.48,39.02), (32.17,38.57),
            (32.1,38.05), (32.25,37.15), (32.6,36.3), (33.21,35.38), (34.05,34.6), (34.92,33.85),
            (35.65,33), (35.88,32.54), (36.15,31.55), (35.96,30.71), (35.38,29.98), (34.53,29.47),
        ),
        (
            (31.55,43.45), (31.69,42.68), (32.12,42.08), (32.76,41.68), (33.5,41.55), (34.24,41.68),
            (34.88,42.08), (35.31,42.67), (35.45,43.4), (35.31,44.16), (34.9,44.83), (34.27,45.29),
            (33.5,45.45), (32.73,45.29), (32.1,44.83), (31.69,44.17),
        ),
        (
            (15.7,45.45), (14.27,45.18), (13.07,44.35), (12.27,43.14), (12,41.7), (12,9.9),
            (12.27,8.46), (13.07,7.25), (14.27,6.43), (15.7,6.15), (19.25,6.15), (19.25,6.3),
            (19.52,4.86), (20.32,3.65), (21.54,2.83), (23.05,2.55), (24.95,2.55), (26.46,2.82),
            (27.68,3.65), (28.48,4.86), (28.75,6.3), (28.75,6.15), (32.3,6.15), (33.73,6.43),
            (34.92,7.25), (35.73,8.46), (36,9.9), (36,19.7), (35.84,20.6), (35.38,21.3),
            (34.64,21.74), (33.7,21.85), (30.97,22.13), (28.27,22.95), (25.78,24.26), (23.65,26),
            (21.92,28.11), (20.62,30.52), (19.82,33.18), (19.55,36), (19.62,37.51), (19.82,38.92),
            (20.6,41.55), (20.91,42.42), (20.92,43.28), (20.62,44.15), (20.1,44.87), (19.43,45.31),
            (18.6,45.45),
        ),
    ),
}


# 3 × 3 超采样。BOX 缩小后个位和十位分别给出两种颜色覆盖的子像素数。
FIRST, SECOND = 9, 90
RUN = re.compile(rb"([^\x00])\1*")


@functools.lru_cache(maxsize=32)
def coverage_table(background, first, second, levels):
    palette = []
    indices = []
    for i in range(SECOND + 1):
        b, a = divmod(i, 10)
        if a + b > 9:
            indices.append(0)
            continue
        a, b = round(a * levels / 9), round(b * levels / 9)
        color = tuple(round((base * (levels - a - b) + ca * a + cb * b) / levels)
                      for base, ca, cb in zip(background, first, second))
        if color not in palette:
            palette.append(color)
        indices.append(palette.index(color))
    return palette, indices + [0] * (256 - len(indices))


def raster(mask, x, y, background, first, second, levels):
    palette, indices = coverage_table(background, first, second, levels)
    width, height = mask.width // 3, mask.height // 3
    pixels = mask.reduce(3).point(indices).tobytes()
    # 在 C 正则引擎内跳过黑底和连续同色段，避免每帧遍历百万像素的 Python 循环。
    data = bytearray()
    active = {}
    for row in range(height):
        current = {}
        start = row * width
        for match in RUN.finditer(pixels, start, start + width):
            key = (x + match.start() - start, match.end() - match.start(), pixels[match.start()])
            current[key] = active.pop(key, row)
        for (left, length, index), top in active.items():
            data.extend(RECTANGLE.pack(left, y + top, length, row - top, *palette[index], 0))
        active = current
    for (left, length, index), top in active.items():
        data.extend(RECTANGLE.pack(left, y + top, length, height - top, *palette[index], 0))
    return bytes(data)


@functools.lru_cache(maxsize=4)
def center(size, x, y, capacity, accent):
    from PIL import Image, ImageDraw, ImageFont

    factor = 3 * size / 512
    disc = Image.new("L", (3 * size,) * 2)
    draw = ImageDraw.Draw(disc)
    draw.ellipse((53 * factor, 53 * factor, 459 * factor - 1, 459 * factor - 1), FIRST)
    data = raster(disc, x, y, BG, INNER, INNER, 2)
    label = Image.new("L", disc.size)
    draw = ImageDraw.Draw(label)
    draw.fontmode = "1"
    font_path = os.environ.get("SHENG_CHARGING_FONT", FONT_PATH)
    metrics = ImageFont.truetype(font_path, 2048, index=30)

    def word(text, cx, cy, em, fill, limit=2000):
        # Inter Display SemiBold。逐字放置以复现转曲稿的字距和基线。
        advances = [metrics.getlength(ch) / 2048 for ch in text]
        width = sum(advances) - .032 * (len(text) - 1)
        scale = min(em, limit / width) * factor
        font = metrics.font_variant(size=max(1, round(scale)))
        cursor = (256 + cx) * factor - width * scale / 2
        for ch, advance in zip(text, advances):
            draw.text((cursor, (256 + cy) * factor + .36 * scale), ch, font=font, fill=fill, anchor="ls")
            cursor += (advance - .032) * scale

    if capacity is None:
        word("?", 0, 53, 100, FIRST)
    else:
        value = str(capacity)
        word(value, -26, 53, 124, FIRST, 198)
        word("%", (39, 69, 95)[len(value) - 1] + 8, 71, 51, SECOND)
    return data + raster(label, x, y, INNER, NUMBER, accent, 3)


def badge(size, x, y, symbol, accent, ink, phase):
    from PIL import Image, ImageDraw

    factor = 3 * size / 512
    side = max(1, round(112 * size / 512))
    left, top = (size - side) // 2, round(177 * size / 512 - side / 2)
    cx, cy = 256 * factor - 3 * left, 177 * factor - 3 * top
    mask = Image.new("L", (3 * side,) * 2)
    draw = ImageDraw.Draw(mask)
    puff = 4 * math.sin(math.tau * phase)
    scale = factor * (102 + puff) / 48
    points = []
    for i in range(12):
        angle = math.tau * (i + phase) / 12
        c, s = math.cos(angle) * scale, math.sin(angle) * scale
        points.extend((cx + (u - 24) * c - (v - 24) * s,
                       cy + (u - 24) * s + (v - 24) * c) for u, v in PETAL)
    draw.polygon(points, FIRST)
    scale = factor * (68 + puff) / 48
    for path in SYMBOLS[symbol]:
        draw.polygon([(cx + (u - 24) * scale, cy + (v - 24) * scale) for u, v in path], SECOND)
    return raster(mask, x + left, y + top, INNER, accent, ink, 3)


def ring(size, capacity, connected, phase):
    from PIL import Image, ImageDraw

    mask = Image.new("L", (3 * size,) * 2)
    draw = ImageDraw.Draw(mask)
    factor = 3 * size / 512
    full = capacity == 100
    amplitude = (8 if full else 8.5) if connected and capacity is not None else 0

    def stroke(start, end, width, color):
        count = max(5, math.ceil(540 * (end - start)))
        outer, inner, ends = [], [], []
        r = width / 2
        for j in range(count + 1):
            a = start + (end - start) * j / count
            theta = math.tau * a
            wave = math.tau * (14 * a - 2 * phase)
            radius = 232 + amplitude * math.cos(wave)
            slope = -14 * amplitude * math.sin(wave)
            c, s = math.cos(theta), math.sin(theta)
            u, v = 256 + radius * s, 256 - radius * c
            # 沿曲线法线展开等宽描边，斜坡处也保持与 SVG 相同的厚度。
            k = r / math.hypot(radius, slope)
            dx, dy = k * (radius * s - slope * c), -k * (radius * c + slope * s)
            outer.append(((u + dx) * factor, (v + dy) * factor))
            inner.append(((u - dx) * factor, (v - dy) * factor))
            if j == 0 or j == count:
                ends.append((u, v))
        draw.polygon(outer + inner[::-1], color)
        for u, v in ends:
            draw.ellipse(((u - r) * factor, (v - r) * factor,
                          (u + r) * factor, (v + r) * factor), color)

    if capacity is None:
        for j in range(36):
            stroke(j / 36, (j + .41) / 36, 19, FIRST)
    else:
        stroke(0, 1, 29, SECOND if full else FIRST)
        if 0 < capacity < 100:
            stroke(0, min(capacity / 100, .97), 29, SECOND)
    return mask


def artwork_bounds(width, height):
    size = max(1, round(512 * min(width, height, 2032) / 1016))
    return size, (width - size) // 2, (height - size) // 2


@functools.lru_cache(maxsize=32)
def ring_commands(size, x, y, capacity, connected, phase):
    accent, track, _ = colors(capacity, connected)
    mask = ring(size, capacity, connected, phase)
    return raster(mask, x, y, BG, track, accent, 3)


@functools.lru_cache(maxsize=64)
def composition(width, height, capacity, connected, frame):
    size, x, y = artwork_bounds(width, height)
    phase = frame / ANIMATION_FRAMES
    accent, track, ink = colors(capacity, connected)
    symbol = ("power_off" if not connected else "battery_unknown" if capacity is None
              else "check" if capacity == 100 else "bolt")
    inside = center(size, x, y, capacity, accent) + badge(size, x, y, symbol, accent, ink, phase)
    # 每轮外圈走两个波峰，徽章转一瓣。复用半轮波形，首条指令留给清屏。
    data = inside + ring_commands(size, x, y, capacity, connected, phase % .5)
    if len(data) <= 9999 * RECTANGLE.size:
        return data
    mask = ring(size, capacity, connected, phase)
    for levels in (2, 1):
        data = inside + raster(mask, x, y, BG, track, accent, levels)
        if len(data) <= 9999 * RECTANGLE.size:
            return data
    raise ValueError("charging frame exceeds the native painter limit")


def build_framebuffer_commands(width, height, capacity, connected=True):
    if capacity is not None:
        capacity = max(0, min(100, capacity))
    return (b"SFB1" + RECTANGLE.pack(0, 0, width, height, *BG, 0)
            + composition(width, height, capacity, connected, 0))


def build_animation_commands(width, height, capacity, frame):
    if capacity is None or not 0 < capacity < 100:
        return b""
    # painter 离屏合成后一次写回。仅清除中央方块，任意跳帧也不会留下旧波峰。
    size, x, y = artwork_bounds(width, height)
    return (b"SFB1" + RECTANGLE.pack(x, y, size, size, *BG, 0)
            + composition(width, height, capacity, True, frame % ANIMATION_FRAMES))


class Display:
    def __init__(self):
        self.rendered_state = None
        self.saved_backlights = {}
        self.visible = False
        self.last_animation_at = None
        self.animation_active = False

    def capture_backlights(self):
        for path in glob.glob("/sys/class/backlight/*/brightness"):
            if path in self.saved_backlights:
                continue
            value = read_text(path)
            maximum = read_text(os.path.join(os.path.dirname(path), "max_brightness"))
            try:
                brightness = int(value)
                max_brightness = int(maximum)
            except ValueError:
                continue
            if brightness <= 0:
                brightness = max(1, max_brightness // 4)
            self.saved_backlights[path] = str(brightness)

    def unblank(self):
        self.capture_backlights()
        for path in glob.glob("/sys/class/graphics/fb*/blank"):
            write_text(path, "0\n")
        for path, value in self.saved_backlights.items():
            write_text(path, value + "\n")
        self.visible = True

    def blank(self):
        self.capture_backlights()
        for path in glob.glob("/sys/class/backlight/*/brightness"):
            write_text(path, "0\n")
        for path in glob.glob("/sys/class/graphics/fb*/blank"):
            write_text(path, "1\n")
        self.visible = False
        self.animation_active = False
        self.last_animation_at = None

    def render(self, capacity, connected=True):
        geometry = framebuffer_geometry()
        if geometry is None or not os.path.exists("/dev/fb0"):
            return False
        was_visible = self.visible
        if not was_visible:
            # Paint the first frame while the panel is still blank. Unblanking
            # before the painter ran exposed one frame of the boot console.
            self.blank()
        commands = build_framebuffer_commands(*geometry, capacity, connected)
        painted = self.paint(commands)
        if painted:
            self.rendered_state = (capacity, connected)
            self.animation_active = False
            self.last_animation_at = None
            if not was_visible:
                self.unblank()
        return painted

    def animate(self, capacity, online, now):
        if not self.visible:
            return False
        if not online or capacity is None or not 0 < capacity < 100:
            if self.animation_active or self.rendered_state != (capacity, online):
                return self.render(capacity, online)
            return False
        if self.last_animation_at is not None and now - self.last_animation_at < 1 / ANIMATION_FPS:
            return False
        geometry = framebuffer_geometry()
        if geometry is None:
            return False
        frame = int(now * ANIMATION_FPS) % ANIMATION_FRAMES
        commands = build_animation_commands(*geometry, capacity, frame)
        # No catch-up frames: input handling and display timeout take priority.
        self.last_animation_at = now
        painted = self.paint(commands)
        if painted:
            self.rendered_state = (capacity, online)
        self.animation_active = self.animation_active or painted
        return painted

    def paint(self, commands):
        try:
            with open(FRAMEBUFFER_COMMAND_PATH, "wb") as handle:
                handle.write(commands)
            result = subprocess.run(
                [FRAMEBUFFER_PAINTER, FRAMEBUFFER_COMMAND_PATH],
                check=False,
                timeout=5,
            )
            if result.returncode != 0:
                return False
            return True
        except (OSError, subprocess.TimeoutExpired):
            return False


def open_power_key():
    candidates = [PREFERRED_POWER_KEY_PATH]
    candidates.extend(glob.glob("/dev/input/by-path/*pwrkey-event"))
    for name_path in glob.glob("/sys/class/input/event*/device/name"):
        name = read_text(name_path).lower()
        if "pwrkey" not in name and "power key" not in name:
            continue
        event = os.path.basename(os.path.dirname(os.path.dirname(name_path)))
        candidates.append(os.path.join("/dev/input", event))
    for path in dict.fromkeys(candidates):
        try:
            return os.open(path, os.O_RDONLY | os.O_NONBLOCK)
        except OSError:
            pass
    return None


def normal_boot_allowed(capacity):
    return capacity is not None and capacity >= MINIMUM_BOOT_CAPACITY


def request_normal_reboot(path=NORMAL_REBOOT_MARKER_PATH):
    """Persist the one-shot stage-1 handoff before rebooting from charger mode."""
    directory = os.path.dirname(path)
    temporary = None
    try:
        os.makedirs(directory, mode=0o755, exist_ok=True)
        descriptor, temporary = tempfile.mkstemp(
            prefix=".force-normal-once.", dir=directory
        )
        with os.fdopen(descriptor, "w", encoding="ascii") as handle:
            handle.write("normal-reboot\n")
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(temporary, path)
        temporary = None
        directory_descriptor = os.open(directory, os.O_RDONLY)
        try:
            os.fsync(directory_descriptor)
        finally:
            os.close(directory_descriptor)
        return True
    except OSError as error:
        print(f"Offline charging: could not preserve normal boot request: {error}", flush=True)
        return False
    finally:
        if temporary is not None:
            try:
                os.unlink(temporary)
            except OSError:
                pass


def start_normal_boot(display):
    capacity = battery_capacity()
    if not normal_boot_allowed(capacity):
        shown_capacity = "unknown" if capacity is None else f"{capacity}%"
        print(
            "Offline charging: normal boot deferred at "
            f"{shown_capacity}; {MINIMUM_BOOT_CAPACITY}% is required.",
            flush=True,
        )
        return False

    if not request_normal_reboot():
        return False

    # A charger PON reason survives a warm reboot on this device.  Entering
    # graphical.target in the current manager skips stage 1, which in turn
    # skips the generation picker and native boot animation.  The marker is
    # consumed by stage 1 so this reboot follows the same full path as a
    # power-key boot while preserving the unchanged battery screen until then.
    print("Offline charging: power key held; restarting into the normal system.", flush=True)
    display.unblank()
    result = subprocess.run(
        [SYSTEMCTL, "--no-block", "reboot", "--force"],
        check=False,
    )
    if result.returncode == 0:
        return True
    print("Offline charging: failed to restart into the normal system.", flush=True)
    display.blank()
    return False


def monitor_loop(tty):
    reason = detect_from_files()
    print(f"Offline charging mode is active ({reason or 'generator-selected'}).", flush=True)
    print("Short-press power to show charge; hold power to boot normally.", flush=True)

    display = Display()
    # Open before first-frame composition so presses during font/raster loading
    # remain queued instead of being lost during the most visible pause.
    power_key = open_power_key()
    pressed_at = None
    offline_since = None
    ever_online = False
    last_report = 0.0
    last_capacity = None
    visible_until = time.monotonic() + DISPLAY_SECONDS
    started_at = time.monotonic()

    for _ in range(100):
        if framebuffer_geometry() is not None and battery_capacity() is not None:
            break
        time.sleep(0.1)
    last_capacity = battery_capacity()
    if not charging_display_active(tty):
        return 0
    display.render(last_capacity, external_power_online())
    visible_until = time.monotonic() + DISPLAY_SECONDS

    while True:
        if not charging_display_active(tty):
            return 0
        if power_key is None:
            power_key = open_power_key()

        now = time.monotonic()
        capacity = battery_capacity()
        online = external_power_online()
        if online:
            ever_online = True
            offline_since = None
        elif ever_online or now - started_at >= POWER_DISCOVERY_GRACE_SECONDS:
            if offline_since is None:
                offline_since = now
            elif now - offline_since >= DISCONNECT_SECONDS:
                print("Offline charging: charger disconnected; powering off.", flush=True)
                display.blank()
                subprocess.run([SYSTEMCTL, "poweroff"], check=False)
                time.sleep(60)

        if now - last_report >= 30:
            print(
                f"Offline charging: capacity={capacity}% external_power={online}",
                flush=True,
            )
            last_report = now

        if visible_until is not None and now < visible_until:
            if capacity != last_capacity or not display.visible:
                display.render(capacity, online)
                last_capacity = capacity
            display.animate(capacity, online, now)
        elif visible_until is not None and now >= visible_until:
            display.blank()
            visible_until = None

        if power_key is not None:
            readable, _, _ = select.select([power_key], [], [], 0.1)
            if readable:
                try:
                    data = os.read(power_key, EVENT.size * 16)
                except OSError:
                    os.close(power_key)
                    power_key = None
                    data = b""

                for offset in range(0, len(data) - EVENT.size + 1, EVENT.size):
                    _, _, event_type, code, value = EVENT.unpack_from(data, offset)
                    if event_type != EV_KEY or code != KEY_POWER:
                        continue
                    if value == 1:
                        pressed_at = time.monotonic()
                    elif value == 0 and pressed_at is not None:
                        held_for = time.monotonic() - pressed_at
                        pressed_at = None
                        if held_for >= HOLD_SECONDS:
                            if start_normal_boot(display):
                                return 0
                            last_capacity = battery_capacity()
                            display.render(last_capacity, online)
                            visible_until = time.monotonic() + DISPLAY_SECONDS
                        else:
                            last_capacity = battery_capacity()
                            display.render(last_capacity, online)
                            visible_until = time.monotonic() + DISPLAY_SECONDS
        else:
            time.sleep(0.1)

        if pressed_at is not None and time.monotonic() - pressed_at >= HOLD_SECONDS:
            if start_normal_boot(display):
                return 0
            pressed_at = None
            last_capacity = battery_capacity()
            display.render(last_capacity, online)
            visible_until = time.monotonic() + DISPLAY_SECONDS


def monitor():
    if not charger_display_allowed():
        return 0

    def stop(_signum, _frame):
        raise SystemExit(0)

    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    with charging_display_owner() as tty:
        return 0 if tty is None else monitor_loop(tty)


def main(argv):
    if len(argv) == 2 and argv[1] == "is-charger":
        return 0 if charger_selected() else 1
    if len(argv) >= 2 and argv[1] == "detect":
        cmdline_path = argv[2] if len(argv) >= 3 else "/proc/cmdline"
        bootconfig_path = argv[3] if len(argv) >= 4 else "/proc/bootconfig"
        reason = detect_from_files(cmdline_path, bootconfig_path)
        if reason:
            print(reason)
            return 0
        return 1
    if len(argv) == 1 or (len(argv) == 2 and argv[1] == "monitor"):
        return monitor()
    print(f"usage: {argv[0]} [detect [CMDLINE BOOTCONFIG] | monitor]", file=sys.stderr)
    return 2


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
