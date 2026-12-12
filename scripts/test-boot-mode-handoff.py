#!/usr/bin/env python3
"""Run the real Ruby stage-1 decision and shell generator across a /run move."""
from pathlib import Path
import importlib.util
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
from unittest.mock import patch

guard, generator, detector = map(Path, sys.argv[1:4])
menu, minimal_console = map(Path, sys.argv[4:6])
spec = importlib.util.spec_from_file_location("charging", detector)
charging = importlib.util.module_from_spec(spec)
spec.loader.exec_module(charging)

with tempfile.TemporaryDirectory() as temporary:
    root = Path(temporary)
    persistent = root / "var/lib/sheng-offline-charging"
    persistent.mkdir(parents=True)
    marker = persistent / "force-normal-once"
    cmdline = root / "cmdline"
    bootconfig = root / "bootconfig"
    bootconfig.write_text("")
    shell = shutil.which("bash")
    open_path = os.open
    painter = root / "painter"
    painter.write_text(f'''#!{shell}
case "$1" in
  --stop) printf '%s' stop > "$2" ;;
  --details) printf '%s\\n' details > "$2.disabled" ;;
  *) exit 1 ;;
esac
''')
    painter.chmod(0o700)

    def run_minimal_console(run):
        control = run / "sheng-boot-ui"
        post_boot = minimal_console.read_text().replace("@painter@", shlex.quote(str(painter)))
        post_boot = post_boot.replace("@control@", shlex.quote(str(control)))
        # NixOS stage-2 init runs postBootCommands before the generator with
        # coreutils and util-linux, without grep on PATH. No tool is needed
        # for this hook beyond the painter invoked by its absolute path.
        subprocess.run([shell, "-e", "-c", post_boot], env={"PATH": ""}, check=True)
        return control

    def open_test_tty(path, *args):
        return open_path(os.devnull if path == "/dev/tty2" else path, *args)

    def generate(run, reason="bootinfo.pureason=0x10"):
        cmdline.write_text(reason)
        script = generator.read_text().replace("/run/", str(run) + "/")
        script = script.replace("/var/lib/sheng-offline-charging/", str(persistent) + "/")
        script = script.replace("@detect@ detect", f"{sys.executable} {detector.resolve()} detect {cmdline} {bootconfig}")
        for name in ("mv", "mkdir", "ln"):
            script = script.replace(f"@{name}@", shutil.which(name))
        output = run / "generator.early"
        # systemd discards generator output and reruns it on daemon-reload.
        if output.exists():
            shutil.rmtree(output)
        output.mkdir()
        subprocess.run(["sh", "-eu", "-c", script, "generator", str(run), str(output)], check=True)
        return (output / "default.target").is_symlink()

    def stage1(run):
        subprocess.run(["ruby", "-e", '''
require "logger"
$logger = Logger.new(File::NULL)
Configuration = {}
module System
  def self.cmdline; ["bootinfo.pureason=0x10"]; end
end
load ARGV[0]
ShengEarlyChargeGuard.define_singleton_method(:normal_reboot_marker_path) { ARGV[1] }
ShengEarlyChargeGuard.define_singleton_method(:boot_mode_path) { ARGV[2] }
mode = ShengEarlyChargeGuard.charger_mode? ? "charger" : "normal"
ShengEarlyChargeGuard.commit_boot_mode(mode)
# A second decision cannot reverse this boot, and an I/O failure must surface.
begin
  ShengEarlyChargeGuard.commit_boot_mode(mode == "normal" ? "charger" : "normal")
  abort "committed boot decision changed"
rescue RuntimeError
end
''', str(guard), str(marker), str(run / "sheng-boot-ui.mode")], check=True)

    for normal in (True, False):
        run = root / "initrd-run"
        run.mkdir()
        if normal:
            marker.write_text("normal-reboot\n")
        stage1(run)
        moved = root / "stage2-run"
        run.rename(moved)
        control = run_minimal_console(moved)
        assert Path(f"{control}.disabled").exists() == normal, "minimal boot console vetoed charging"
        assert generate(moved) == (not normal)
        marker.unlink(missing_ok=True)  # basic.target cleanup
        assert generate(moved) == (not normal), "daemon-reload reversed stage-1 decision"
        charging.BOOT_MODE_PATH = str(moved / "sheng-boot-ui.mode")
        assert charging.main([str(detector), "is-charger"]) == int(normal)
        charging.BOOT_CONTROL = str(control)
        if not normal:
            with (
                patch.object(charging.os, "open", open_test_tty),
                patch.object(charging.fcntl, "ioctl"),
                patch.object(charging.signal, "signal"),
                patch.object(charging, "monitor_loop", return_value=0) as loop,
            ):
                assert charging.monitor() == 0
                loop.assert_called_once()
        shutil.rmtree(moved)

    # Run the real SwitchRoot selection method: a saved manual choice must
    # override USB-only PON even when a legacy reboot omitted the marker.
    for selection_mode in ("pending", "charger", "efi"):
        run = root / "selection-run"
        run.mkdir()
        subprocess.run(["ruby", "-e", '''
require "logger"
$logger = Logger.new(File::NULL)
Configuration = {}
module System
  def self.cmdline; [ARGV[4] == "efi" ? "bootinfo.pureason=0x80" : "bootinfo.pureason=0x10"]; end
end
module Tasks
  class SwitchRoot
    NixOSGeneration = Struct.new(:path)
    def default_selection_path; "default"; end
    def will_kexec?; false; end
  end
  class Splash
    def self.instance; new; end
    def quit(*args); end
  end
end
module ShengBootAnimation
  def self.stop; end
  def self.start(*args); $animation = true; end
end
module ShengHeadlessGenerationMenu
  def self.efi_boot?; ARGV[4] == "efi"; end
  def self.efi_generation; :chosen; end
  def self.consume_pending_selection(root)
    abort "EFI boot consumed an old stage-1 selection" if efi_boot?
    ARGV[4] == "pending" ? :chosen : nil
  end
  def self.choose(*args); abort "unexpected menu"; end
end
load ARGV[0]
ShengEarlyChargeGuard.define_singleton_method(:normal_reboot_marker_path) { ARGV[1] }
ShengEarlyChargeGuard.define_singleton_method(:boot_mode_path) { ARGV[2] }
ShengEarlyChargeGuard.define_singleton_method(:wait_if_critical) {}
ShengEarlyChargeGuard.define_singleton_method(:prepare_offline_charging_handoff) { $handoff = true }
source = File.read(ARGV[3])
eval(source[source.rindex("class Tasks::SwitchRoot")..-1], TOPLEVEL_BINDING, ARGV[3])
selection = Tasks::SwitchRoot.new.selected_generation
if ARGV[4] == "pending" || ARGV[4] == "efi"
  abort "saved choice entered charging" unless selection == :chosen && $animation && !$handoff
else
  abort "charger played boot animation" unless selection.path == "default" && $handoff && !$animation
end
''', str(guard), str(marker), str(run / "sheng-boot-ui.mode"), str(menu),
                        selection_mode], check=True)
        expect_charger = selection_mode == "charger"
        reason = "bootinfo.pureason=0x10" if expect_charger else "bootinfo.pureason=0x80"
        assert generate(run, reason) == expect_charger
        shutil.rmtree(run)

    # Old initrd / generator fallback: override consumption must not cause a
    # later daemon-reload or system switch to choose charger mode.
    for override in ("marker", "normal", "done", "power-key", "none"):
        run = root / "fallback-run"
        run.mkdir()
        if override == "marker":
            marker.write_text("normal-reboot\n")
        elif override in ("normal", "done"):
            (run / f"sheng-boot-ui.{override}").touch()
        reason = "bootinfo.pureason=0x90" if override == "power-key" else "bootinfo.pureason=0x10"
        expected = override == "none"
        assert generate(run, reason) == expected
        marker.unlink(missing_ok=True)
        assert generate(run) == expected
        shutil.rmtree(run)

    # A diagnostic request winning the lock between the initial check and
    # acquisition must not have its console replaced by the battery monitor.
    charging.BOOT_CONTROL = str(root / "ownership")
    charging.BOOT_MODE_PATH = str(root / "charger.mode")
    Path(charging.BOOT_MODE_PATH).write_text("charger\n")
    original_lockf = charging.fcntl.lockf
    original_open = charging.os.open

    def diagnostic_wins(*args):
        original_lockf(*args)
        Path(charging.BOOT_CONTROL + ".disabled").touch()

    def no_display_open(path, *args):
        assert path != "/dev/tty2", "charging stole the diagnostic console"
        return original_open(path, *args)

    with patch.object(charging.fcntl, "lockf", diagnostic_wins), patch.object(charging.os, "open", no_display_open):
        assert charging.monitor() == 0
    Path(charging.BOOT_CONTROL + ".disabled").unlink()

    # A monitor accidentally started in a normal boot must leave the display alone.
    charging.BOOT_MODE_PATH = str(root / "normal.mode")
    Path(charging.BOOT_MODE_PATH).write_text("normal\n")
    charging.charging_display_owner = lambda: (_ for _ in ()).throw(AssertionError("opened display"))
    assert charging.monitor() == 0

print("stage-1 -> moved /run -> stage-2 -> daemon-reload boot-mode tests passed")
