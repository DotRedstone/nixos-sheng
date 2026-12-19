#!/usr/bin/env python3

"""Run the device preflight against synthetic artifacts and transports."""

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from shlex import quote


SCRIPT = Path(__file__).with_name("sheng-device-preflight.py")
COMMIT = "1" * 40
KERNEL = f"/nix/store/{'2' * 32}-linux-7.3.0"
PAYLOAD_ID = "7.3.0-3333333333333333"
PAYLOAD = f"EFI/NixOS/sheng-{PAYLOAD_ID}"
BOOT_NAME = "sheng-u-boot-android-direct-v4-boot_b.img"
PARTUUID = "22222222-2222-4222-8222-222222222222"
SECRET = "FAKE_PRIVATE_SERIAL"
IMAGE = b"synthetic boot image\n"


def sha(data):
    return hashlib.sha256(data).hexdigest()


FAKE = '''
import json, os, shlex, subprocess, sys

name = os.path.basename(sys.argv[0])
args = sys.argv[1:]
assert args[:2] == ["-s", "FAKE_PRIVATE_SERIAL"]
assert "ANDROID_SERIAL" not in os.environ
with open(os.environ["FAKE_CALLS"], "a") as log:
    print(json.dumps([name, *args[2:]]), file=log)
if args[2:4] == ["shell", "-T"] and os.getenv("FAKE_LEGACY"):
    print("error: device only supports allocating a pty", file=sys.stderr)
    sys.exit(1)
legacy = args[2] == "exec-out"
if legacy:
    assert len(args) == 4
    prefix, opening, rest = args[3].partition("; ( ")
    payload, closing, footer = rest.rpartition(" ); rc=$?; ")
    assert opening and closing
    command = shlex.split(payload)
elif args[2:4] == ["shell", "-T"]:
    command = shlex.split(args[4])
    assert len(args) == 5
else:
    command = args[2:]
source = ""
if legacy or args[2:4] == ["shell", "-T"]:
    assert sys.stdin.read() == ""
    if command[:2] == ["bash", "-c"]:
        assert command[3:] == ["boot-b-prefix", "21"]
        source = command[2]
        assert 'dev=/dev/disk/by-partlabel/boot_b' in source
        assert 'test -b "$dev"' in source
        assert 'blockdev --getsize64 "$dev"' in source
        assert 'head -c "$1" -- "$dev" | sha256sum' in source
        command = ["boot-b-prefix"]
    elif command[:2] == ["sh", "-c"]:
        assert len(command) == 3 and "xiaomi,sheng" in command[2]
        assert "mktemp" not in command[2] and "collect_cpuidle" not in command[2]
        command = ["boot-identity"]
    elif command[0] == "awk":
        assert command[-1].startswith("/boot/loader/entries/nixos-sheng-")
        command = ["generation-option" if "mobile-nixos" in command[1] else "entry-fields"]
with open(os.environ["FAKE_RESPONSES"]) as source:
    responses = json.load(source)
key = " ".join([name, *command])
stdout, stderr, status = responses[key]
if legacy:
    pipe_failure = os.getenv("FAKE_PIPE_FAILURE") and command == ["boot-b-prefix"]
    if pipe_failure:
        source = shlex.split(payload)[2]
        source = source.replace('test -b "$dev"', 'true')
        source = source.replace('blockdev --getsize64 "$dev"', 'printf %s 21')
        source = source.replace('head -c "$1" -- "$dev"', "(printf 'synthetic boot image\\\\n'; exit 7)")
        operation = shlex.join(["bash", "-c", source, "boot-b-prefix", "21"])
    else:
        operation = "printf %s " + shlex.quote(stdout + stderr) + "; exit " + str(status)
    wrapped = f"{prefix}; ( {operation} ); rc=$?; {footer}"
    output = subprocess.check_output(["sh", "-c", wrapped])
    if pipe_failure:
        assert stdout.encode() in output and output.endswith(b"=7\\n")
    # exec-out 客户端本身成功，模拟丢字节或混入额外数据。
    if command == ["boot-identity"]:
        fault = os.getenv("FAKE_FRAME_FAULT")
        if fault == "truncated":
            output = output[:-1]
        elif fault == "extra-output":
            output += b"unexpected\\n"
        elif fault == "duplicate-frame":
            output += output
        elif fault == "invalid-status":
            output = output[:-2] + b"256\\n"
    sys.stdout.buffer.write(output)
    sys.exit(0)
sys.stdout.write(stdout)
sys.stderr.write(stderr)
sys.exit(status)
'''


class PreflightTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)
        fake = self.directory / "tool"
        fake.write_text(f"#!{sys.executable}\n{FAKE}")
        fake.chmod(0o755)
        for name in ("adb", "fastboot"):
            (self.directory / name).symlink_to(fake)
        self.calls = self.directory / "calls"
        self.response_file = self.directory / "responses.json"
        self.responses = {}
        self.env = {**os.environ, "PATH": str(self.directory) + os.pathsep + os.environ["PATH"],
                    "ANDROID_SERIAL": "another-device", "FAKE_CALLS": str(self.calls),
                    "FAKE_RESPONSES": str(self.response_file)}
        self.response("adb printf %s SHENG_SHELL_OK", "SHENG_SHELL_OK")

    def response(self, command, stdout="", stderr="", status=0):
        self.responses[command] = (stdout, stderr, status)

    def sample(self, *args, status=0, script=SCRIPT):
        self.response_file.write_text(json.dumps(self.responses))
        result = subprocess.run([sys.executable, "-B", str(script), *map(str, args)],
                                text=True, capture_output=True, env=self.env)
        self.assertEqual(result.returncode, status, (result.stdout, result.stderr))
        for value in (SECRET, "FAKE_PRIVATE_ACCOUNT", "private-cmdline", PARTUUID):
            self.assertNotIn(value, result.stdout + result.stderr)
        return json.loads(result.stdout)

    def android_fixture(self):
        self.response("adb get-state", "device\r\n")
        self.response("adb getprop ro.product.device", "sheng\n")
        self.response("adb getprop ro.boot.slot_suffix", "_a\n")
        self.response("adb getprop sys.boot_completed", "1\n")

    def linux_fixture(self):
        entry = "nixos-sheng-generation-42.conf"
        self.response("adb get-state", "device\n")
        self.response("adb boot-identity", "device=sheng\nefi_runtime=yes\n"
                      "kernel_release=7.3.0\nslot=b\nrequested_generation=42\n")
        self.response("adb findmnt -knro MAJ:MIN,FSTYPE --mountpoint /", "8:1 ext4\n")
        self.response("adb lsblk -dnro PARTUUID /dev/block/8:1", PARTUUID + "\n")
        self.response("adb lsblk -snro TRAN /dev/block/8:1", "\nusb\n")
        self.response("adb test /dev/block/8:1 -ef /dev/disk/by-partlabel/linux", status=1)
        self.response("adb boot-b-prefix", sha(IMAGE) + "  -\n")
        self.response("adb findmnt -knro TARGET,FSTYPE", "/ ext4\n/boot autofs\n/boot vfat\n")
        paths = ["EFI/BOOT/BOOTAA64.EFI", "loader/loader.conf", f"loader/entries/{entry}"]
        paths += [f"{PAYLOAD}/{name}" for name in ("linux", "initrd", "sm8550-xiaomi-sheng.dtb", "kernel.store-path")]
        self.response("adb cat /boot/manifest.sha256", "".join(f"{'3' * 64}  {path}\n" for path in paths))
        self.response("adb sheng-efi status", "ESP: /dev/mock vfat\n"
                      + "".join(f"{path}: OK\n" for path in paths)
                      + f"Entries:\n  {entry}\nDefault:\n  {entry}\n"
                      + "Last boot marked successful:\nFAKE_PRIVATE_ACCOUNT\n")
        self.response("adb entry-fields", f"linux /{PAYLOAD}/linux\ninitrd /{PAYLOAD}/initrd\n"
                      f"devicetree /{PAYLOAD}/sm8550-xiaomi-sheng.dtb\n")
        self.response("adb cat /boot/" + PAYLOAD + "/kernel.store-path", KERNEL + "\n")
        self.response("adb generation-option", "mobile-nixos.generation=/nix/var/nix/profiles/system-42-link\n")
        for system in ("/run/booted-system", "/run/current-system", "/nix/var/nix/profiles/system-42-link"):
            self.response(f"adb readlink -e {system}/kernel", KERNEL + "/Image\n")
        image = self.directory / "candidate.img"
        image.write_bytes(IMAGE)
        return image

    def artifact_fixture(self):
        boot_dir = self.directory / "boot"
        esp_dir = self.directory / "esp"
        boot_dir.mkdir()
        (boot_dir / BOOT_NAME).write_bytes(IMAGE)
        (boot_dir / (BOOT_NAME + ".sha256")).write_text(f"{sha(IMAGE)}  {BOOT_NAME}\n")
        (boot_dir / (BOOT_NAME + ".source-revision")).write_text(COMMIT + "\n")
        esp = esp_dir / "sheng-uboot-efi-esp/esp"
        entry = f"nixos-sheng-{PAYLOAD_ID}.conf"
        files = {"EFI/BOOT/BOOTAA64.EFI": "efi",
                 "loader/loader.conf": f"default {entry}\ntimeout 3\nconsole-mode keep\neditor no\n",
                 "loader/entries.srel": "type1\n", f"{PAYLOAD}/kernel.store-path": KERNEL + "\n",
                 f"loader/entries/{entry}": f"title NixOS Sheng ({PAYLOAD_ID})\nversion {PAYLOAD_ID}\n"
                 f"sort-key nixos-sheng\narchitecture aa64\nlinux /{PAYLOAD}/linux\ninitrd /{PAYLOAD}/initrd\n"
                 f"devicetree /{PAYLOAD}/sm8550-xiaomi-sheng.dtb\noptions private-cmdline\n"}
        files.update({f"{PAYLOAD}/{name}": name for name in ("initrd", "linux", "sm8550-xiaomi-sheng.dtb")})
        for path, contents in files.items():
            target = esp / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(contents)
        self.refresh_esp_manifest(esp)
        (esp_dir / "sheng-uboot-efi-esp.source-revision").write_text(COMMIT + "\n")
        rootfs = self.directory / "nixos-sheng-fake.img"
        rootfs.write_bytes(b"rootfs")
        (self.directory / "rootfs.source-revision").write_text(COMMIT + "\n")
        (self.directory / "rootfs.kernel.store-path").write_text(KERNEL + "\n")
        (self.directory / "rootfs.sha256").write_text(f"{sha(b'rootfs')}  {rootfs.name}\n")
        return ["artifacts", "--commit", COMMIT, "--boot-dir", boot_dir, "--esp-dir", esp_dir, "--rootfs", rootfs], esp

    def refresh_esp_manifest(self, esp):
        paths = sorted(p for tree in ("EFI", "loader") for p in (esp / tree).rglob("*") if p.is_file())
        manifest = "".join(f"{sha(p.read_bytes())}  {p.relative_to(esp)}\n" for p in paths)
        (esp / "manifest.sha256").write_text(manifest)
        (esp.parents[1] / "sheng-uboot-efi-esp.manifest.sha256").write_text(
            f"{sha(manifest.encode())}  out/sheng-uboot-efi-esp/esp/manifest.sha256\n")

    def test_artifact_contradictions_with_valid_checksums(self):
        args, esp = self.artifact_fixture()
        entry = esp / f"loader/entries/nixos-sheng-{PAYLOAD_ID}.conf"
        conf = esp / "loader/loader.conf"
        srel = esp / "loader/entries.srel"
        cases = [(conf, "default other.conf\n" + conf.read_text()),
                 (conf, conf.read_text() + "default other.conf\n"),
                 (conf, conf.read_text() * 2),
                 (srel, "type2\n"), (srel, "type1\nextra\n")]
        for key in ("linux", "initrd", "devicetree", "options", "efi"):
            cases.append((entry, entry.read_text() + f"{key} /other\n"))
        for path, contents in cases:
            with self.subTest(path=path.name, contents=contents.splitlines()[-1]):
                original = path.read_text()
                path.write_text(contents)
                self.refresh_esp_manifest(esp)
                self.assertIn("check artifact layout", self.sample(*args, status=1)["issues"][0])
                path.write_text(original)
        self.refresh_esp_manifest(esp)
        self.sample(*args)

    def test_artifact_extra_outer_records_and_top_level_content(self):
        args, esp = self.artifact_fixture()
        for path in (self.directory / "boot" / (BOOT_NAME + ".sha256"),
                     esp.parents[1] / "sheng-uboot-efi-esp.manifest.sha256"):
            original = path.read_bytes()
            for suffix in (original, b"\n", b"extra"):
                with self.subTest(path=path.name, length=len(suffix)):
                    path.write_bytes(original + suffix)
                    self.assertIn("SHA-256 mismatch", self.sample(*args, status=1)["issues"][0])
            path.write_bytes(original)
        for extra in (esp / ".hidden", esp / "SHENG", esp / "loader/entries/other.conf"):
            with self.subTest(extra=extra.name):
                extra.write_bytes(b"extra")
                self.refresh_esp_manifest(esp)
                self.sample(*args, status=1)
                extra.unlink()

    def test_artifact_verifier_and_rootfs_pair(self):
        args, _ = self.artifact_fixture()
        evidence = self.sample(*args)
        self.assertEqual(evidence["verified_commit"], COMMIT)
        self.assertEqual(evidence["boot_b_sha256"], sha(IMAGE))
        self.assertEqual(evidence["esp_payload_sha256"]["linux"], sha(b"linux"))
        (self.directory / "rootfs.kernel.store-path").write_text("different kernel\n")
        self.assertIn("kernel closure differs", self.sample(*args, status=1)["issues"][0])

    def test_artifact_payload_tamper_and_unsafe_manifest(self):
        args, esp = self.artifact_fixture()
        (esp / PAYLOAD / "linux").write_bytes(b"corruption")
        self.assertIn("ESP payload SHA-256 mismatch", self.sample(*args, status=1)["issues"][0])
        with (esp / "manifest.sha256").open("a") as manifest:
            manifest.write(f"{'2' * 64}  EFI/../../FAKE_PRIVATE_ACCOUNT\n")
        self.assertIn("manifest path", self.sample(*args, status=1)["issues"][0])

    def test_artifact_unlisted_file_and_split_revision(self):
        args, esp = self.artifact_fixture()
        extra = esp / "EFI/BOOT/extra.efi"
        extra.write_bytes(b"unlisted")
        self.assertIn("ESP payload SHA-256 mismatch", self.sample(*args, status=1)["issues"][0])
        extra.unlink()
        (esp.parents[1] / "sheng-uboot-efi-esp.source-revision").write_text(
            COMMIT[:20] + "\n" + COMMIT[20:] + "\n")
        self.assertIn("source revision mismatch", self.sample(*args, status=1)["issues"][0])

    def test_android_and_abl_report_distinct_slots(self):
        self.android_fixture()
        android = self.sample("android", "--adb-serial", SECRET, "--path", "uboot-direct-a")
        self.assertEqual(android["android_reported_slot"], "a")
        self.assertEqual(android["boot_completed"], "1")
        self.assertNotIn("abl_active_slot", android)
        for key, value in (("is-userspace", "no"), ("product", "sheng"), ("current-slot", "b"),
                           ("slot-successful:b", "yes"), ("slot-unbootable:b", "no"),
                           ("slot-retry-count:b", "6"), ("partition-size:boot_b", "0xc000000")):
            self.response(f"fastboot getvar {key}", stderr=f"(bootloader) {key}: {value}\n")
        abl = self.sample("abl", "--fastboot-serial", SECRET, "--point", "after")
        self.assertEqual(abl["abl_active_slot"], "b")
        self.assertNotIn("android_reported_slot", abl)

    def test_transport_errors_are_private_and_gate_device_queries(self):
        self.response("adb get-state", stderr=f"error: device {SECRET} unauthorized\n", status=1)
        self.assertIn("unauthorized", self.sample("android", "--adb-serial", SECRET,
                      "--path", "native-a", status=1)["issues"][0])
        self.response("fastboot getvar is-userspace", stderr="is-userspace: yes\n")
        self.assertIn("fastbootd", self.sample("abl", "--fastboot-serial", SECRET,
                      "--point", "before", status=1)["issues"][0])
        self.assertEqual([json.loads(line) for line in self.calls.read_text().splitlines()],
                         [["adb", "get-state"], ["fastboot", "getvar", "is-userspace"]])

    def test_linux_matches_usb_boot_prefix_and_generation(self):
        image = self.linux_fixture()
        evidence = self.sample("linux", "--adb-serial", SECRET, "--boot-b", image, "--esp",
                               "--expected-usb-partuuid", PARTUUID)
        self.assertEqual(evidence["boot_b_prefix"]["readback_sha256"], sha(IMAGE))
        self.assertEqual(evidence["root"]["transport"], "usb")
        self.assertTrue(evidence["root"]["expected_partuuid_match"])
        self.assertEqual(evidence["requested_generation"], "42")
        self.assertTrue(evidence["esp"]["kernel_matches"]["esp_default_generation"])
        self.assertEqual(evidence["esp"]["payload_sha256"]["linux"], "3" * 64)
        self.assertIn("no space or staging diagnostics", evidence["esp"]["warnings"][0])

    def test_esp_current_status_space_and_staging(self):
        self.linux_fixture()
        entry = "nixos-sheng-generation-42.conf"
        checks = self.responses["adb sheng-efi status"][0].split("Entries:")[0]
        for available, orphans, skipped in ((4096, 0, 0), (4095, 1, 2), (0, 0, 1), (8192, 1, 0)):
            with self.subTest(available=available, orphans=orphans, skipped=skipped):
                self.response("adb sheng-efi status",
                              f"Default: {entry}\nPrevious default: nixos-sheng-old.conf\n"
                              f"ESP staging: orphans={orphans} skipped={skipped}\n"
                              f"ESP space: available_bytes={available} budget_bytes=4096\n"
                              f"{checks}Entries:\n  {entry}\nOptional applications and entries:\n"
                              "  FAKE_PRIVATE_ACCOUNT\n")
                result = self.sample("linux", "--adb-serial", SECRET, "--esp")
                self.assertEqual(result["issues"], [])
                esp = result["esp"]
                self.assertEqual(esp["entries"], [entry])
                self.assertEqual(esp["available_bytes"], available)
                self.assertEqual(esp["budget_bytes"], 4096)
                self.assertEqual(esp["orphan_stages"], orphans)
                self.assertEqual(esp["skipped_stages"], skipped)
                warnings = " ".join(esp["warnings"])
                self.assertEqual("low free space" in warnings, available < 4096)
                self.assertEqual("orphan staging" in warnings, bool(orphans))
                self.assertEqual("unverified staging" in warnings, bool(skipped))

    def test_esp_rejects_incomplete_or_ambiguous_diagnostics(self):
        self.linux_fixture()
        original = self.responses["adb sheng-efi status"][0]
        space = "ESP space: available_bytes=1 budget_bytes=1\n"
        stages = "ESP staging: orphans=0 skipped=0\n"
        for extra in (space, stages, space * 2 + stages, space + stages * 2,
                      space + stages.replace("0", "-1"), space.replace("=1", "=FAKE_PRIVATE_ACCOUNT") + stages,
                      "Default: nixos-sheng-generation-42.conf\n"):
            with self.subTest(extra=extra):
                self.response("adb sheng-efi status", original + extra)
                result = self.sample("linux", "--adb-serial", SECRET, "--esp", status=1)
                self.assertRegex(result["issues"][0], "ESP: .*repeated")
                self.assertNotIn("esp", result)

    def test_linux_reports_mismatch_and_never_triggers_esp_automount(self):
        image = self.linux_fixture()
        self.response("adb boot-b-prefix", "0" * 64 + "  -\n")
        self.response("adb findmnt -knro TARGET,FSTYPE", "/ ext4\n/boot autofs\n")
        self.response("adb lsblk -snro TRAN /dev/block/8:1", "ufs\n")
        evidence = self.sample("linux", "--adb-serial", SECRET, "--boot-b", image, "--esp",
                               "--expected-usb-partuuid", PARTUUID, status=1)
        self.assertEqual(len(evidence["issues"]), 3)
        self.assertNotIn("sheng-efi", self.calls.read_text())
        self.assertNotIn("manifest.sha256", self.calls.read_text())

    def test_boot_b_size_cap_precedes_readback_and_closures_can_differ(self):
        image = self.linux_fixture()
        with image.open("r+b") as output:
            output.truncate(192 * 1024 * 1024 + 1)
        self.response("adb readlink -e /run/current-system/kernel", f"/nix/store/{'4' * 32}-linux-7.3.0/Image\n")
        evidence = self.sample("linux", "--adb-serial", SECRET, "--boot-b", image, "--esp", status=1)
        self.assertFalse(evidence["esp"]["kernel_matches"]["current"])
        self.assertIn("192 MiB", evidence["issues"][0])
        self.assertNotIn("boot-b-prefix", self.calls.read_text())

    def test_missing_explicit_target_and_missing_tool(self):
        result = subprocess.run([sys.executable, str(SCRIPT), "abl", "--point", "before"],
                                text=True, capture_output=True, env=self.env)
        self.assertEqual(result.returncode, 2)
        self.assertFalse(self.calls.exists())
        self.env["PATH"] = str(self.directory / "no-tools")
        evidence = self.sample("abl", "--fastboot-serial", SECRET, "--point", "before", status=1)
        self.assertIn("tool unavailable", evidence["issues"][0])

    def test_baseline_boot_identity_uses_only_selected_boot_fields(self):
        # 用合成的 proc/sys 内容运行真实 shell 分支，避免依赖本机启动方式。
        fixtures = {"/proc/device-tree/compatible": b"xiaomi,sheng\0qcom,sm8550\0",
                    "/proc/cmdline": b"serialno=FAKE_PRIVATE_SERIAL androidboot.slot_suffix=_b "
                    b"mobile-nixos.generation=/nix/var/nix/profiles/system-17-link\n",
                    "/proc/bootconfig": b'androidboot.slot_suffix = "_a"\n'}
        script = SCRIPT.with_name("sheng-boot-identity.sh").read_text()
        for index, (path, contents) in enumerate(fixtures.items()):
            fixture = self.directory / f"proc-{index}"
            fixture.write_bytes(contents)
            script = script.replace(path, quote(str(fixture)))
        script = script.replace("/sys/firmware/efi", quote(str(self.directory)))
        helper = self.directory / "sheng-boot-identity.sh"
        helper.write_text(script)
        baseline = self.directory / "collect-hardware-baseline.sh"
        shutil.copyfile(SCRIPT.with_name(baseline.name), baseline)
        result = subprocess.run(["sh", str(baseline), "--boot-identity"], text=True,
                                capture_output=True, env=self.env)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("device=sheng\n", result.stdout)
        self.assertIn("efi_runtime=yes\n", result.stdout)
        self.assertIn("requested_generation=17\n", result.stdout)
        self.assertIn("slot=b\n", result.stdout)
        self.assertIn("slot=a\n", result.stdout)
        self.assertNotIn(SECRET, result.stdout)

    def test_legacy_adb_uses_framed_exec_out_for_linux_and_android(self):
        self.env["FAKE_LEGACY"] = "1"
        image = self.linux_fixture()
        linux = self.sample("linux", "--adb-serial", SECRET, "--boot-b", image, "--esp")
        self.assertEqual(linux["boot_b_prefix"]["readback_sha256"], sha(IMAGE))
        self.assertFalse(linux["root"]["matches_linux_partlabel"])
        self.assertTrue(linux["esp"]["kernel_matches"]["booted"])
        self.android_fixture()
        android = self.sample("android", "--adb-serial", SECRET, "--path", "native-a")
        self.assertEqual(android["boot_completed"], "1")
        calls = [json.loads(line) for line in self.calls.read_text().splitlines()]
        self.assertEqual([call for call in calls if call[1] == "shell"],
                         [["adb", "shell", "-T", "printf %s SHENG_SHELL_OK"]] * 2)
        self.assertEqual(sum(call[1] == "exec-out" for call in calls), len(calls) - 4)

    def test_legacy_readback_checks_pipe_failure_with_matching_digest(self):
        self.env.update(FAKE_LEGACY="1", FAKE_PIPE_FAILURE="1")
        image = self.linux_fixture()
        evidence = self.sample("linux", "--adb-serial", SECRET, "--boot-b", image, status=1)
        self.assertIn("boot_b prefix: read failed", evidence["issues"][0])
        self.assertNotIn("boot_b_prefix", evidence)

    def test_legacy_rejects_truncated_or_malformed_frame(self):
        self.env["FAKE_LEGACY"] = "1"
        self.linux_fixture()
        for fault in ("truncated", "extra-output", "duplicate-frame", "invalid-status"):
            with self.subTest(fault=fault):
                self.env["FAKE_FRAME_FAULT"] = fault
                evidence = self.sample("linux", "--adb-serial", SECRET, status=1)
                self.assertIn("exec-out response incomplete or malformed", evidence["issues"][0])
                self.assertNotIn("device", evidence)

    def test_transport_error_is_not_reported_as_missing_device_tree(self):
        self.linux_fixture()
        self.response("adb printf %s SHENG_SHELL_OK", stderr=f"error: {SECRET} closed", status=1)
        evidence = self.sample("linux", "--adb-serial", SECRET, status=1)
        self.assertEqual(evidence["issues"], ["ADB: could not verify shell -T transport"])
        self.assertNotIn("exec-out", self.calls.read_text())

    def test_identity_missing_helper_and_failed_or_invalid_output(self):
        standalone = self.directory / SCRIPT.name
        shutil.copyfile(SCRIPT, standalone)
        evidence = self.sample("linux", "--adb-serial", SECRET, status=1, script=standalone)
        self.assertIn("cannot read the local helper", evidence["issues"][0])
        self.assertFalse(self.calls.exists())
        self.linux_fixture()
        for transport in ("modern", "legacy"):
            if transport == "legacy":
                self.env["FAKE_LEGACY"] = "1"
            for stdout, stderr, status, message in (
                ("", "", 3, "Sheng device tree identity unavailable"),
                ("device=sheng\n", "", 127, "helper failed (status 127)"),
                ("device=sheng\n", "", 0, "missing or repeated required fields"),
                ("device=sheng\nefi_runtime=no\nkernel_release=7.3.0", "", 0,
                 "unexpected helper output"),
                ("device=sheng\nefi_runtime=no\nkernel_release=7.3.0\n", "private-cmdline", 0,
                 "unexpected helper output"),
            ):
                with self.subTest(transport=transport, status=status, message=message):
                    self.response("adb boot-identity", stdout, stderr, status)
                    result = self.sample("linux", "--adb-serial", SECRET, status=1)
                    self.assertIn(message, result["issues"][0])

    def test_non_adb_linux_uses_shared_helper_locally(self):
        standalone = self.directory / SCRIPT.name
        shutil.copyfile(SCRIPT, standalone)
        (self.directory / "sheng-boot-identity.sh").write_text(
            "printf '%s\\n' device=sheng efi_runtime=no kernel_release=7.3.0\n")
        commands = {"findmnt": "printf '%s\\n' '0:1 tmpfs'", "lsblk": "exit 1", "test": "exit 1"}
        for name, command in commands.items():
            executable = self.directory / name
            executable.write_text(f"#!/bin/sh\n{command}\n")
            executable.chmod(0o755)
        evidence = self.sample("linux", "--local", script=standalone)
        self.assertEqual(evidence["device"], "sheng")
        self.assertEqual(evidence["root"]["filesystem"], "tmpfs")
        self.assertFalse(self.calls.exists())


if __name__ == "__main__":
    unittest.main()
