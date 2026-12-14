#!/usr/bin/env python3
"""Host regression tests for minimal KMSCON physical power-key wake."""

import importlib.util
import os
import pathlib
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
SCRIPT_PATH = ROOT / "nixos/scripts/sheng-kmscon-wake.py"

spec = importlib.util.spec_from_file_location("sheng_kmscon_wake", SCRIPT_PATH)
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)


class ShengKmsconWakeTest(unittest.TestCase):
    def test_uinput_setup_struct_matches_linux_ioctl_size(self):
        packed = mod.pack_uinput_setup()
        self.assertEqual(len(packed), 92)
        # _IOW('U', 3, 92) == 0x405c5503
        self.assertEqual(mod.UI_DEV_SETUP, 0x405C5503)

    def test_keyboard_capability_set_triggers_udev_keyboard_id(self):
        self.assertIn(mod.KEY_LEFTSHIFT, mod.KEYBOARD_CAP_KEYS)
        self.assertIn(28, mod.KEYBOARD_CAP_KEYS)  # KEY_ENTER
        self.assertGreaterEqual(len(mod.KEYBOARD_CAP_KEYS), 30)

    def test_power_key_down_emits_shift_wake_with_debounce(self):
        emitted = []
        with tempfile.TemporaryDirectory() as tmp:
            mode_file = pathlib.Path(tmp) / "mode"
            mode_file.write_text("normal\n", encoding="ascii")

            chunk = (
                mod.pack_input_event(mod.EV_KEY, 115, 1, 1.0)            # KEY_VOLUMEUP -> ignore
                + mod.pack_input_event(mod.EV_KEY, mod.KEY_POWER, 0, 1.0) # release -> ignore
                + mod.pack_input_event(mod.EV_KEY, mod.KEY_POWER, 1, 1.0) # press -> wake
            )
            last = mod.process_event_chunk(
                chunk, None, 10.0, lambda: emitted.append(10.0), str(mode_file)
            )
            self.assertEqual(emitted, [10.0])
            self.assertEqual(last, 10.0)

            # Immediate duplicate within debounce window is suppressed.
            dup = mod.pack_input_event(mod.EV_KEY, mod.KEY_POWER, 1, 1.05)
            last = mod.process_event_chunk(
                dup, last, 10.05, lambda: emitted.append(10.05), str(mode_file)
            )
            self.assertEqual(emitted, [10.0])

            # After debounce window, another press wakes again.
            last = mod.process_event_chunk(
                dup, last, 10.5, lambda: emitted.append(10.5), str(mode_file)
            )
            self.assertEqual(emitted, [10.0, 10.5])

    def test_charger_mode_never_emits_wake(self):
        emitted = []
        with tempfile.TemporaryDirectory() as tmp:
            mode_file = pathlib.Path(tmp) / "mode"
            mode_file.write_text("charger\n", encoding="ascii")
            press = mod.pack_input_event(mod.EV_KEY, mod.KEY_POWER, 1, 1.0)
            mod.process_event_chunk(
                press, None, 20.0, lambda: emitted.append(20.0), str(mode_file)
            )
            self.assertEqual(emitted, [])

    def test_emit_wake_shift_writes_down_sync_up_sync(self):
        r_fd, w_fd = os.pipe()
        try:
            mod.emit_wake_shift(w_fd, sleep_fn=lambda _s: None)
            os.close(w_fd)
            w_fd = None
            raw = os.read(r_fd, mod.EVENT.size * 8)
            self.assertEqual(len(raw), mod.EVENT.size * 4)
            events = [
                mod.EVENT.unpack_from(raw, i * mod.EVENT.size)[2:]
                for i in range(4)
            ]
            self.assertEqual(
                events,
                [
                    (mod.EV_KEY, mod.KEY_LEFTSHIFT, 1),
                    (mod.EV_SYN, mod.SYN_REPORT, 0),
                    (mod.EV_KEY, mod.KEY_LEFTSHIFT, 0),
                    (mod.EV_SYN, mod.SYN_REPORT, 0),
                ],
            )
        finally:
            if w_fd is not None:
                os.close(w_fd)
            os.close(r_fd)


if __name__ == "__main__":
    unittest.main()
