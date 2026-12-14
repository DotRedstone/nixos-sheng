#!@python@

import fcntl
import glob
import os
import select
import signal
import struct
import sys
import time

# [Constants]
BOOT_MODE_PATH = "/run/sheng-boot-ui.mode"
UINPUT_PATH = "/dev/uinput"
PREFERRED_POWER_KEY_PATH = (
    "/dev/input/by-path/"
    "platform-c400000.spmi-platform-c400000.spmi:pmic@0:pon@1300:pwrkey-event"
)

EVENT = struct.Struct("llHHI")
UINPUT_SETUP = struct.Struct("<HHHH80sI")

EV_SYN = 0x00
EV_KEY = 0x01
SYN_REPORT = 0x00

KEY_LEFTSHIFT = 42
KEY_POWER = 116

# Advertise a standard alphanumeric key set so udev input_id tags this virtual
# device with ID_INPUT_KEYBOARD=1 and kmscon uterm_input attaches to it.
KEYBOARD_CAP_KEYS = (
    list(range(2, 12))      # KEY_1 .. KEY_0
    + list(range(16, 26))   # KEY_Q .. KEY_P
    + list(range(30, 39))   # KEY_A .. KEY_L
    + list(range(44, 51))   # KEY_Z .. KEY_M
    + [28, 42, 57]          # KEY_ENTER, KEY_LEFTSHIFT, KEY_SPACE
)

UI_DEV_CREATE = 0x5501
UI_DEV_DESTROY = 0x5502
UI_DEV_SETUP = 0x405C5503
UI_SET_EVBIT = 0x40045564
UI_SET_KEYBIT = 0x40045565

BUS_VIRTUAL = 0x06
DEBOUNCE_SECONDS = 0.2
WAKE_HOLD_SECONDS = 0.02


def read_text(path):
    try:
        with open(path, "r", encoding="ascii") as handle:
            return handle.read().strip()
    except OSError:
        return ""


def charger_mode_active(boot_mode_path=BOOT_MODE_PATH):
    return read_text(boot_mode_path) == "charger"


def discover_power_key_paths():
    candidates = [PREFERRED_POWER_KEY_PATH]
    candidates.extend(sorted(glob.glob("/dev/input/by-path/*pwrkey-event")))
    for name_path in sorted(glob.glob("/sys/class/input/event*/device/name")):
        name = read_text(name_path).lower()
        if "pwrkey" not in name and "power key" not in name:
            continue
        event = os.path.basename(os.path.dirname(os.path.dirname(name_path)))
        candidates.append(os.path.join("/dev/input", event))
    return list(dict.fromkeys(candidates))


def open_power_key():
    for path in discover_power_key_paths():
        try:
            return os.open(path, os.O_RDONLY | os.O_NONBLOCK)
        except OSError:
            pass
    return None


def pack_uinput_setup(name=b"sheng-kmscon-wake"):
    return UINPUT_SETUP.pack(BUS_VIRTUAL, 0x1D6B, 0x0104, 1, name[:79], 0)


def pack_input_event(ev_type, code, value, now=None):
    if now is None:
        now = time.time()
    sec = int(now)
    usec = int((now - sec) * 1_000_000)
    return EVENT.pack(sec, usec, ev_type, code, value)


def create_virtual_keyboard(uinput_path=UINPUT_PATH):
    fd = os.open(uinput_path, os.O_WRONLY | os.O_NONBLOCK)
    try:
        fcntl.ioctl(fd, UI_SET_EVBIT, EV_SYN)
        fcntl.ioctl(fd, UI_SET_EVBIT, EV_KEY)
        for key in KEYBOARD_CAP_KEYS:
            fcntl.ioctl(fd, UI_SET_KEYBIT, key)
        fcntl.ioctl(fd, UI_DEV_SETUP, pack_uinput_setup())
        fcntl.ioctl(fd, UI_DEV_CREATE)
        return fd
    except Exception:
        os.close(fd)
        raise


def destroy_virtual_keyboard(fd):
    if fd is None:
        return
    try:
        fcntl.ioctl(fd, UI_DEV_DESTROY)
    except OSError:
        pass
    try:
        os.close(fd)
    except OSError:
        pass


def emit_wake_shift(uinput_fd, sleep_fn=time.sleep):
    # KEY_LEFTSHIFT wakes KMSCON DPMS without typing any character into the VT.
    os.write(uinput_fd, pack_input_event(EV_KEY, KEY_LEFTSHIFT, 1))
    os.write(uinput_fd, pack_input_event(EV_SYN, SYN_REPORT, 0))
    if WAKE_HOLD_SECONDS > 0:
        sleep_fn(WAKE_HOLD_SECONDS)
    os.write(uinput_fd, pack_input_event(EV_KEY, KEY_LEFTSHIFT, 0))
    os.write(uinput_fd, pack_input_event(EV_SYN, SYN_REPORT, 0))


def process_event_chunk(data, last_wake_at, now, emit_fn, boot_mode_path=BOOT_MODE_PATH):
    for offset in range(0, len(data) - EVENT.size + 1, EVENT.size):
        _, _, ev_type, code, value = EVENT.unpack_from(data, offset)
        if ev_type != EV_KEY or code != KEY_POWER or value != 1:
            continue
        if charger_mode_active(boot_mode_path):
            continue
        if last_wake_at is not None and now - last_wake_at < DEBOUNCE_SECONDS:
            continue
        emit_fn()
        last_wake_at = now
    return last_wake_at


def main():
    if charger_mode_active():
        return 0

    running = True

    def stop(_signum, _frame):
        nonlocal running
        running = False

    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)

    uinput_fd = None
    power_fd = None
    last_wake_at = None

    try:
        while running and uinput_fd is None:
            if charger_mode_active():
                return 0
            try:
                uinput_fd = create_virtual_keyboard()
            except OSError:
                time.sleep(0.5)

        while running:
            if charger_mode_active():
                return 0
            if power_fd is None:
                power_fd = open_power_key()
                if power_fd is None:
                    time.sleep(0.5)
                    continue

            readable, _, _ = select.select([power_fd], [], [], 1.0)
            if not readable:
                continue
            try:
                data = os.read(power_fd, EVENT.size * 16)
            except OSError:
                os.close(power_fd)
                power_fd = None
                continue
            if not data:
                os.close(power_fd)
                power_fd = None
                continue

            now = time.monotonic()
            last_wake_at = process_event_chunk(
                data,
                last_wake_at,
                now,
                lambda: emit_wake_shift(uinput_fd),
            )
    finally:
        if power_fd is not None:
            try:
                os.close(power_fd)
            except OSError:
                pass
        destroy_virtual_keyboard(uinput_fd)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
