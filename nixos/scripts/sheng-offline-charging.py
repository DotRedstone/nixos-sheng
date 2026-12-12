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
TRACK = (41, 38, 55)
OUTLINE = (246, 241, 252)
ACCENT = (207, 189, 242)
FULL = ACCENT
LOW = (238, 186, 96)
CRITICAL = (232, 105, 105)
TERMINAL = (98, 89, 118)
PERCENT = (193, 180, 212)
BOLT_DARK = (52, 39, 71)
BATTERY_BODY = (90, 101, 262, 170)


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


def add_rect(operations, x, y, width, height, color):
    if width <= 0 or height <= 0:
        return
    operations.append((int(x), int(y), int(width), int(height), *color, 0))


def charge_color(capacity):
    if capacity is None:
        return OUTLINE
    if capacity <= 10:
        return CRITICAL
    if capacity <= 25:
        return LOW
    return ACCENT


@functools.lru_cache(maxsize=4)
def build_framebuffer_commands(width, height, capacity):
    # Pillow and the font are only loaded for the screen, never by the boot
    # generator's charger detection path.
    from PIL import Image, ImageChops, ImageDraw, ImageFont

    if capacity is not None:
        capacity = max(0, min(100, capacity))
    scale = min(width / 440, height / 440, 3.0)
    supersample = 2
    size = max(1, round(360 * scale))
    factor = size * supersample / 360
    canvas = Image.new("RGB", (size * supersample, size * supersample), BG)
    draw = ImageDraw.Draw(canvas)

    def box(bounds):
        return tuple(round(value * factor) for value in bounds)

    body_left, top, right, bottom = BATTERY_BODY
    body = Image.new("L", canvas.size)
    ImageDraw.Draw(body).rounded_rectangle(box(BATTERY_BODY), radius=round(27 * factor), fill=255)
    canvas.paste(TRACK, (0, 0), body)
    draw.rounded_rectangle(box((265, 124, 272, 148)), radius=round(3 * factor), fill=TERMINAL)

    fill = None
    if capacity:
        fill = body
        if capacity < 100:
            # The curve stays centred on the measured level. Near empty and
            # full, reduce its amplitude so the visible fill remains monotonic.
            edge = body_left + (right - body_left) * capacity / 100
            amplitude = min(10, (edge - body_left) / 2, (right - edge) / 2)
            curve = [box((edge + amplitude * math.cos(math.pi * y / (bottom - top)), top + y))
                     for y in range(bottom - top + 1)]
            fill = Image.new("L", canvas.size)
            ImageDraw.Draw(fill).polygon([box((body_left, top)), *curve, box((body_left, bottom))], fill=255)
            fill = ImageChops.multiply(fill, body)
        canvas.paste(charge_color(capacity), (0, 0), fill)

    # Contrast follows the charge boundary through the bolt itself.
    bolt = Image.new("L", canvas.size)
    ImageDraw.Draw(bolt).polygon([box(point) for point in
                                 ((178, 120), (167, 138), (174, 138), (173, 150), (185, 131), (177, 131))], fill=255)
    canvas.paste(OUTLINE, (0, 0), bolt)
    if fill is not None:
        canvas.paste(BOLT_DARK, (0, 0), ImageChops.multiply(bolt, fill))

    font_path = os.environ.get("SHENG_CHARGING_FONT", FONT_PATH)
    number_font = ImageFont.truetype(font_path, max(1, round(50 * factor)))
    percent_font = ImageFont.truetype(font_path, max(1, round(21 * factor)))
    label = "--" if capacity is None else str(capacity)
    number_width = draw.textlength(label, font=number_font)
    percent_width = draw.textlength("%", font=percent_font)
    gap = round(6 * factor)
    left = (canvas.width - number_width - gap - percent_width) / 2
    baseline = round(242 * factor)
    draw.text((left, baseline), label, font=number_font, fill=OUTLINE, anchor="ls")
    draw.text((left + number_width + gap, baseline - round(5 * factor)), "%",
              font=percent_font, fill=PERCENT, anchor="ls")

    canvas = canvas.resize((size, size), Image.Resampling.LANCZOS)
    # Bound edge colors and merge equal vertical runs to stay within SFB1's
    # 10,000-rectangle limit while retaining antialiased curves and type.
    palette_colors = [BG]
    for color in (TRACK, OUTLINE, ACCENT, LOW, CRITICAL, TERMINAL, PERCENT, BOLT_DARK):
        palette_colors.extend(tuple(round(c * level / 8) for c in color)
                              for level in range(1, 9))
    palette = Image.new("P", (1, 1))
    palette.putpalette([c for color in palette_colors for c in color]
                       + [0] * (768 - 3 * len(palette_colors)))
    canvas = canvas.quantize(palette=palette, dither=Image.Dither.NONE).convert("RGB")
    pixels = canvas.load()
    origin_x, origin_y = (width - size) // 2, (height - size) // 2
    operations = []
    add_rect(operations, 0, 0, width, height, BG)
    active = {}
    for y in range(size):
        current = {}
        x = 0
        while x < size:
            color = pixels[x, y]
            end = x + 1
            while end < size and pixels[end, y] == color:
                end += 1
            if color != BG:
                key = (x, end - x, color)
                current[key] = active.pop(key, (y, 0))
                first, length = current[key]
                current[key] = (first, length + 1)
            x = end
        for (x, length, color), (first, rows) in active.items():
            add_rect(operations, origin_x + x, origin_y + first, length, rows, color)
        active = current
    for (x, length, color), (first, rows) in active.items():
        add_rect(operations, origin_x + x, origin_y + first, length, rows, color)
    if len(operations) > 10000:
        raise ValueError("charging frame exceeds the native painter limit")
    return b"SFB1" + b"".join(RECTANGLE.pack(*op) for op in operations)


@functools.lru_cache(maxsize=64)
def build_animation_commands(width, height, capacity, frame):
    """Repaint only the real fill and bolt; never clear or wake the panel."""
    if capacity is None or not 0 < capacity < 100:
        return b""
    data = build_framebuffer_commands(width, height, capacity)
    size = max(1, round(360 * min(width / 440, height / 440, 3.0)))
    factor = size / 360
    ox, oy = (width - size) // 2, (height - size) // 2
    phase = (frame % ANIMATION_FRAMES) / ANIMATION_FRAMES
    fill_color = charge_color(capacity)
    body_left, top, right, bottom = BATTERY_BODY
    operations = []
    for offset in range(4, len(data), RECTANGLE.size):
        x, y, w, h, r, g, b, _ = RECTANGLE.unpack_from(data, offset)
        # Keep the percentage, silhouette, rounded antialiasing and true fill
        # boundary fixed. Interior bands carry a soft, periodic highlight.
        inside = (x >= ox + (body_left - 1) * factor and x + w <= ox + (right + 1) * factor
                  and y >= oy + (top - 1) * factor and y + h <= oy + (bottom + 1) * factor)
        if not inside:
            continue
        if (r, g, b) == fill_color:
            step = max(1, round(2 * factor))
            for left in range(x, x + w, step):
                band_width = min(step, x + w - left)
                position = ((left + band_width / 2 - ox) / factor - body_left) / (right - body_left)
                light = ((1 + math.cos(2 * math.pi * (phase - position))) / 2) ** 8
                tint = tuple(round(c + (255 - c) * .24 * light) for c in fill_color)
                add_rect(operations, left, y, band_width, h, tint)
        elif (r, g, b) in (OUTLINE, BOLT_DARK):
            breath = .76 + .24 * (1 - math.cos(2 * math.pi * phase)) / 2
            backdrop = TRACK if (r, g, b) == OUTLINE else fill_color
            tint = tuple(round(base + (channel - base) * breath)
                         for base, channel in zip(backdrop, (r, g, b)))
            add_rect(operations, x, y, w, h, tint)
    if len(operations) > 10000:
        raise ValueError("charging animation exceeds the native painter limit")
    return b"SFB1" + b"".join(RECTANGLE.pack(*op) for op in operations)


class Display:
    def __init__(self):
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

    def render(self, capacity):
        geometry = framebuffer_geometry()
        if geometry is None or not os.path.exists("/dev/fb0"):
            return False
        was_visible = self.visible
        if not was_visible:
            # Paint the first frame while the panel is still blank. Unblanking
            # before the painter ran exposed one frame of the boot console.
            self.blank()
        commands = build_framebuffer_commands(*geometry, capacity)
        painted = self.paint(commands)
        if painted:
            self.animation_active = False
            self.last_animation_at = None
            if not was_visible:
                self.unblank()
        return painted

    def animate(self, capacity, online, now):
        if not self.visible:
            return False
        if not online or capacity is None or not 0 < capacity < 100:
            if self.animation_active:
                return self.render(capacity)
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
    display.render(last_capacity)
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
                display.render(capacity)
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
                            display.render(last_capacity)
                            visible_until = time.monotonic() + DISPLAY_SECONDS
                        else:
                            last_capacity = battery_capacity()
                            display.render(last_capacity)
                            visible_until = time.monotonic() + DISPLAY_SECONDS
        else:
            time.sleep(0.1)

        if pressed_at is not None and time.monotonic() - pressed_at >= HOLD_SECONDS:
            if start_normal_boot(display):
                return 0
            pressed_at = None
            last_capacity = battery_capacity()
            display.render(last_capacity)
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
