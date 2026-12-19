#!/usr/bin/env python3
"""Record selected Sheng boot evidence without changing the boot state."""

import argparse
import hashlib
import json
import os
import re
import secrets
import shlex
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path


SCRIPTS = Path(__file__).resolve().parent
BOOT_B_LIMIT = 192 * 1024 * 1024
SHA256 = r"[0-9a-f]{64}"
KERNEL_STORE = r"/nix/store/[0-9a-z]{32}-linux-[A-Za-z0-9._+-]+"
PAYLOAD = r"/EFI/NixOS/sheng-([A-Za-z0-9._+-]+)-[0-9a-f]{16}"
ENTRY = r"nixos-sheng-[A-Za-z0-9._+-]+\.conf"
PARTUUID = r"(?:[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}|[0-9a-f]{8}-[0-9a-f]{2})"


class ProbeError(Exception):
    pass


def run(argv, label, *, timeout=15, binary=False):
    env = {**os.environ, "LC_ALL": "C"}
    env.pop("ANDROID_SERIAL", None)
    try:
        return subprocess.run(argv, stdin=subprocess.DEVNULL, capture_output=True, text=not binary,
                              encoding=None if binary else "utf-8", errors=None if binary else "replace",
                              timeout=timeout, env=env)
    except FileNotFoundError:
        raise ProbeError(f"{label}: tool unavailable") from None
    except subprocess.TimeoutExpired:
        raise ProbeError(f"{label}: timed out") from None


def serial(value):
    if not re.fullmatch(r"[A-Za-z0-9_:\[\].][A-Za-z0-9_:\[\].%-]*", value):
        raise argparse.ArgumentTypeError("expected an explicit ADB/Fastboot selector")
    return value


def commit(value):
    if not re.fullmatch(r"[0-9a-f]{40}", value):
        raise argparse.ArgumentTypeError("expected a full lowercase Git SHA")
    return value


def file_identity(path, *, size_limit=None):
    if not path.is_file():
        raise ProbeError("candidate: expected a regular image file")
    with path.open("rb") as image:
        before = os.fstat(image.fileno())
        if not before.st_size:
            raise ProbeError("candidate: image is empty")
        if size_limit is not None and before.st_size > size_limit:
            raise ProbeError("candidate: image exceeds the boot_b read limit (192 MiB)")
        digest = hashlib.file_digest(image, "sha256").hexdigest()
        after = os.fstat(image.fileno())
    if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
        raise ProbeError("candidate: image changed while checksumming")
    return {"bytes": before.st_size, "sha256": digest}


def record_file(args, evidence):
    evidence["image"] = file_identity(args.image)
    evidence["declared_commit"] = args.commit


def manifest_records(contents):
    records = {}
    for line in contents.splitlines():
        match = re.fullmatch(rf"({SHA256}) [ *]((?:EFI|loader)/[A-Za-z0-9._+/-]+)", line)
        if not match or any(part in ("", ".", "..") for part in match[2].split("/")) or match[2] in records:
            raise ProbeError("ESP: invalid or duplicated manifest path")
        records[match[2]] = match[1]
    return records


def payload_files(payload):
    return {"manager": "EFI/BOOT/BOOTAA64.EFI", **{
        name: f"{payload}/{name}" for name in ("linux", "initrd", "sm8550-xiaomi-sheng.dtb", "kernel.store-path")
    }}


def payload_hashes(records, payload):
    return {name: records[path] for name, path in payload_files(payload).items()}


def verify_artifacts(args, evidence):
    esp = args.esp_dir / "sheng-uboot-efi-esp/esp"
    manifest = esp / "manifest.sha256"
    if manifest.is_symlink() or not manifest.is_file():
        raise ProbeError("ESP artifact: manifest absent or not a regular file")
    records = manifest_records(manifest.read_text())
    result = run(["bash", str(SCRIPTS / "sheng-verify-efi-artifacts.sh"),
                  str(args.boot_dir.absolute()), str(args.esp_dir.absolute()), args.commit],
                 "boot/ESP artifact verification", timeout=120)
    if result.returncode:
        errors = {"source revisions must both equal": "source revision mismatch",
                  "boot image SHA-256 mismatch": "boot image SHA-256 mismatch",
                  "ESP manifest SHA-256 mismatch": "ESP manifest SHA-256 mismatch",
                  "ESP payload SHA-256 mismatch": "ESP payload SHA-256 mismatch"}
        status = next((message for marker, message in errors.items() if marker in result.stderr),
                      "check artifact layout, revisions and checksums")
        raise ProbeError(f"boot/ESP artifact verification: {status}")
    verified = dict(line.split(": ", 1) for line in result.stdout.splitlines() if ": " in line)
    entry = verified.get("Entry", "")
    kernel = verified.get("Kernel", "")
    boot_hash = verified.get("Boot SHA-256", "")
    manifest_hash = verified.get("ESP manifest SHA-256", "")
    if not (re.fullmatch(ENTRY, entry) and re.fullmatch(KERNEL_STORE, kernel)
            and re.fullmatch(SHA256, boot_hash) and re.fullmatch(SHA256, manifest_hash)):
        raise ProbeError("boot/ESP artifact verification: missing expected verifier fields")
    payload = f"EFI/NixOS/sheng-{entry.removeprefix('nixos-sheng-').removesuffix('.conf')}"
    required = {"loader/loader.conf", "loader/entries.srel", f"loader/entries/{entry}",
                *payload_files(payload).values()}
    if not required <= records.keys():
        raise ProbeError("ESP artifact: manifest omits files required for boot")
    evidence.update(verified_commit=args.commit, boot_b_sha256=boot_hash,
                    esp_manifest_sha256=manifest_hash, kernel_store=kernel, esp_entry=entry,
                    esp_payload_sha256=payload_hashes(records, payload))
    if args.rootfs is None:
        return
    directory = args.rootfs.parent
    if (directory / "rootfs.source-revision").read_text().strip() != args.commit:
        raise ProbeError("rootfs artifact: source revision mismatch")
    if (directory / "rootfs.kernel.store-path").read_text().strip() != kernel:
        raise ProbeError("rootfs artifact: kernel closure differs from ESP")
    records = (directory / "rootfs.sha256").read_text().splitlines()
    pattern = rf"({SHA256}) [ *]{re.escape(args.rootfs.name)}"
    matches = [match[1] for line in records if (match := re.fullmatch(pattern, line))]
    if len(matches) != 1:
        raise ProbeError("rootfs artifact: expected one checksum for the selected image")
    identity = file_identity(args.rootfs)
    if identity["sha256"] != matches[0]:
        raise ProbeError("rootfs artifact: SHA-256 mismatch")
    evidence["rootfs"] = identity


def adb_ready(selector):
    target = ["adb", "-s", selector]
    result = run([*target, "get-state"], "ADB")
    if result.returncode or result.stdout.strip() != "device":
        detail = (result.stdout + result.stderr).lower()
        state = next((s for s in ("unauthorized", "offline", "multiple") if s in detail),
                     "not connected or cannot be opened")
        raise ProbeError(f"ADB: selected device {state}")
    return target


def adb_exec_out(target, argv, label, timeout):
    # 旧版 adbd 不传回远端退出码。逐次标记首尾，远端子 shell 的
    # 退出码在外层收尾，即使命令失败或主动退出也可区分于传输中断。
    marker = f"SHENG_PREFLIGHT_{secrets.token_hex(16)}"
    start = f"{marker}_BEGIN"
    end = f"{marker}_END"
    command = (f"printf '%s\\n' {start}; ( {shlex.join(argv)} ); rc=$?; "
               f"printf '\\n%s=%s\\n' {end} \"$rc\"")
    result = run([*target, "exec-out", command], f"{label} via ADB exec-out", timeout=timeout, binary=True)
    if result.returncode or result.stderr:
        raise ProbeError(f"{label}: ADB exec-out transport failed")
    prefix = f"{start}\n".encode()
    body, separator, status = result.stdout.removeprefix(prefix).partition(f"\n{end}=".encode())
    match = re.fullmatch(rb"(0|[1-9][0-9]{0,2})\n", status)
    if (not result.stdout.startswith(prefix) or not separator or marker.encode() in body
            or not match or int(match[1]) > 255):
        raise ProbeError(f"{label}: ADB exec-out response incomplete or malformed")
    try:
        output = body.decode("utf-8")
    except UnicodeDecodeError:
        raise ProbeError(f"{label}: ADB exec-out output is not UTF-8") from None
    return subprocess.CompletedProcess(argv, int(match[1]), output, "")


def shell_reader(target):
    if not target:
        def local(*argv, label, timeout=15):
            return run(argv, label, timeout=timeout)
        return local

    probe = run([*target, "shell", "-T", "printf %s SHENG_SHELL_OK"], "ADB shell capability")
    diagnostics = (probe.stderr + "\n" + probe.stdout).lower().splitlines()
    if probe.returncode and "error: device only supports allocating a pty" in diagnostics:
        def legacy(*argv, label, timeout=15):
            return adb_exec_out(target, argv, label, timeout)
        return legacy
    if probe.returncode or probe.stderr or probe.stdout != "SHENG_SHELL_OK":
        raise ProbeError("ADB: could not verify shell -T transport")

    def shell(*argv, label, timeout=15):
        return run([*target, "shell", "-T", shlex.join(argv)], label, timeout=timeout)
    return shell


def collect_android(args, evidence):
    shell = shell_reader(adb_ready(args.adb_serial))
    evidence["operator_selected_path"] = args.path
    fields = (("ro.product.device", "device", {"sheng"}),
              ("ro.boot.slot_suffix", "android_reported_slot", {"_a", "_b"}),
              ("sys.boot_completed", "boot_completed", {"0", "1"}))
    for prop, field, allowed in fields:
        result = shell("getprop", prop, label="Android property query")
        value = result.stdout.strip()
        if result.returncode or value not in allowed:
            evidence["issues"].append(f"Android: {prop} missing or unexpected")
            if field == "device":
                return
            continue
        evidence[field] = value.removeprefix("_")
    if evidence.get("android_reported_slot") not in (None, "a"):
        evidence["issues"].append("Android: expected A userspace")
    if evidence.get("boot_completed") == "0":
        evidence["issues"].append("Android: boot incomplete")


def collect_abl(args, evidence):
    target = ["fastboot", "-s", args.fastboot_serial]
    evidence["operator_selected_point"] = args.point

    def getvar(key):
        result = run([*target, "getvar", key], "Fastboot getvar")
        if result.returncode:
            return None
        pattern = rf"(?:\(bootloader\)\s*)?{re.escape(key)}:\s*(\S+)"
        values = {match[1] for line in (result.stdout + "\n" + result.stderr).splitlines()
                  if (match := re.fullmatch(pattern, line.strip()))}
        return values.pop() if len(values) == 1 else None

    mode = getvar("is-userspace")
    if mode != "no":
        detail = "fastbootd; sample at the bootloader" if mode == "yes" else (
            "could not confirm bootloader Fastboot; check the selector, connection and is-userspace support")
        raise ProbeError(f"Fastboot: {detail}")
    evidence["fastboot_mode"] = "bootloader"
    if getvar("product") != "sheng":
        raise ProbeError("Fastboot: product missing or not sheng")
    evidence["device"] = "sheng"
    slot = getvar("current-slot")
    if slot in ("a", "b"):
        evidence["abl_active_slot"] = slot
    else:
        evidence["issues"].append("Fastboot: current-slot missing or unrecognized")
    optional = {"slot-successful:b": r"yes|no", "slot-unbootable:b": r"yes|no",
                "slot-retry-count:b": r"[0-9]{1,3}", "partition-size:boot_b": r"0x[0-9a-fA-F]{1,16}"}
    evidence["boot_b_getvars"] = {}
    for key, pattern in optional.items():
        value = getvar(key)
        evidence["boot_b_getvars"][key] = value if value and re.fullmatch(pattern, value) else None


def linux_root(shell, expected, evidence):
    result = shell("findmnt", "-knro", "MAJ:MIN,FSTYPE", "--mountpoint", "/", label="root mount")
    match = re.fullmatch(r"([0-9]+:[0-9]+) ([a-z0-9._-]+)", result.stdout.strip())
    if result.returncode or not match:
        raise ProbeError("root: cannot identify a unique mount (findmnt required)")
    block = f"/dev/block/{match[1]}"
    root = {"major_minor": match[1], "filesystem": match[2]}
    evidence["root"] = root
    identity = shell("lsblk", "-dnro", "PARTUUID", block, label="root partition identity")
    partuuid = identity.stdout.strip().lower()
    if not identity.returncode and re.fullmatch(PARTUUID, partuuid):
        root["partuuid_sha256"] = hashlib.sha256(partuuid.encode()).hexdigest()
    transport = shell("lsblk", "-snro", "TRAN", block, label="root disk transport")
    transports = set(transport.stdout.split()) if not transport.returncode else set()
    root["transport"] = "usb" if transports == {"usb"} else "unknown"
    internal = shell("test", block, "-ef", "/dev/disk/by-partlabel/linux", label="internal root")
    root["matches_linux_partlabel"] = internal.returncode == 0
    if expected:
        if "partuuid_sha256" not in root:
            raise ProbeError("root: direct partition PARTUUID unavailable (overlay, mapper or missing lsblk data)")
        root["expected_partuuid_match"] = partuuid == expected
        if not root["expected_partuuid_match"] or root["transport"] != "usb":
            raise ProbeError("root: expected USB partition identity or transport did not match")


def boot_b_readback(shell, image, evidence):
    identity = file_identity(image, size_limit=BOOT_B_LIMIT)
    # 限定 GPT 名称、块设备类型和读取长度。远端只返回哈希。
    probe = '''set -o pipefail
dev=/dev/disk/by-partlabel/boot_b
test -b "$dev" || exit 3
size=$(blockdev --getsize64 "$dev") || exit 4
test "$size" -ge "$1" || exit 5
head -c "$1" -- "$dev" | sha256sum
'''
    result = shell("bash", "-c", probe, "boot-b-prefix", str(identity["bytes"]),
                   label="boot_b prefix", timeout=120)
    match = re.fullmatch(rf"({SHA256})  -", result.stdout.strip())
    if result.returncode or not match:
        detail = {3: "boot_b block device missing", 4: "cannot read capacity (check privileges and blockdev)",
                  5: "candidate larger than the partition"}.get(result.returncode, "read failed (check privileges and tools)")
        raise ProbeError(f"boot_b prefix: {detail}")
    evidence["boot_b_prefix"] = {**identity, "readback_sha256": match[1]}
    if match[1] != identity["sha256"]:
        raise ProbeError("boot_b prefix: SHA-256 mismatch")


def esp_diagnostics(lines):
    # 只接受锁内 status 的数值，避免将目录名或其他设备输出抄入报告。
    space = [line for line in lines if line.startswith("ESP space:")]
    stages = [line for line in lines if line.startswith("ESP staging:")]
    if not space and not stages:
        return {"warnings": ["ESP: installed sheng-efi has no space or staging diagnostics"]}
    size = re.fullmatch(r"ESP space: available_bytes=([0-9]+) budget_bytes=([1-9][0-9]*)", space[0]) if space else None
    count = re.fullmatch(r"ESP staging: orphans=([0-9]+) skipped=([0-9]+)", stages[0]) if stages else None
    if len(space) != 1 or len(stages) != 1 or not size or not count:
        raise ProbeError("ESP: malformed or repeated space/staging diagnostics")
    available, budget = map(int, size.groups())
    orphans, skipped = map(int, count.groups())
    warnings = []
    if available < budget:
        warnings.append("ESP: low free space for another payload of the current size")
    if orphans:
        warnings.append("ESP: orphan staging directories detected")
    if skipped:
        warnings.append("ESP: unverified staging paths preserved")
    return {"available_bytes": available, "budget_bytes": budget, "orphan_stages": orphans,
            "skipped_stages": skipped, "warnings": warnings}


def esp_status(shell, evidence):
    # 通过内核挂载表确认 FAT 层已存在，避免为预检触发 /boot automount。
    mounts = shell("findmnt", "-knro", "TARGET,FSTYPE", label="ESP mount table")
    if mounts.returncode or "/boot vfat" not in mounts.stdout.splitlines():
        raise ProbeError("ESP: /boot has no mounted vfat layer (or findmnt unavailable)")
    manifest = shell("cat", "/boot/manifest.sha256", label="ESP manifest")
    if manifest.returncode:
        raise ProbeError("ESP: cannot read the mounted manifest")
    records = manifest_records(manifest.stdout)
    result = shell("sheng-efi", "status", label="sheng-efi status", timeout=120)
    if result.returncode == 127:
        raise ProbeError("ESP: sheng-efi unavailable on the running system")
    if result.returncode:
        raise ProbeError("ESP: sheng-efi status failed (check availability, root privileges and manifest)")
    lines = result.stdout.splitlines()
    checked_files = sum(line.endswith(": OK") for line in lines)
    if not checked_files or lines.count("Entries:") != 1:
        raise ProbeError("ESP: sheng-efi status output missing manifest or entry information")

    def indented(header):
        values = []
        for line in lines[lines.index(header) + 1:]:
            if not line.startswith("  "):
                break
            values.append(line.strip())
        return values

    entries = [name for name in indented("Entries:") if re.fullmatch(ENTRY, name)]
    # 旧版在 Entries 后分行打印 default，新版在清单校验前打印单行。
    headers = [line for line in lines if line.startswith("Default:")]
    if len(headers) != 1:
        raise ProbeError("ESP: missing or repeated default entry")
    defaults = indented("Default:") if headers[0] == "Default:" else [headers[0].removeprefix("Default: ")]
    if len(defaults) != 1 or defaults[0] not in entries:
        raise ProbeError("ESP: invalid Sheng default entry")
    default = defaults[0]
    esp = {"manifest_files_checked": checked_files, "entries": entries, "default": default,
           **esp_diagnostics(lines)}
    evidence["esp"] = esp
    default_file = f"loader/entries/{default}"
    fields = shell("awk", '$1 == "linux" || $1 == "initrd" || $1 == "devicetree" { print $1, $2 }',
                   f"/boot/{default_file}", label="ESP default entry")
    paths = fields.stdout.splitlines()
    payloads = [line.removeprefix("linux ").removesuffix("/linux") for line in paths
                if line.startswith("linux ") and line.endswith("/linux")]
    if fields.returncode or len(payloads) != 1 or not (version := re.fullmatch(PAYLOAD, payloads[0])):
        raise ProbeError("ESP: default entry has no recognizable immutable payload")
    payload = payloads[0]
    expected = {f"linux {payload}/linux", f"initrd {payload}/initrd",
                f"devicetree {payload}/sm8550-xiaomi-sheng.dtb"}
    if len(paths) != len(expected) or set(paths) != expected:
        raise ProbeError("ESP: default entry points to mixed payloads")
    required = {default_file, "loader/loader.conf", *payload_files(payload[1:]).values()}
    if not {f"{name}: OK" for name in required} <= set(lines):
        raise ProbeError("ESP: manifest does not cover the active default payload")
    if not required <= records.keys():
        raise ProbeError("ESP: manifest does not list the active default payload")
    esp["payload_sha256"] = payload_hashes(records, payload[1:])
    esp["manifest_sha256"] = hashlib.sha256(manifest.stdout.encode()).hexdigest()
    expected_kernel = shell("cat", f"/boot{payload}/kernel.store-path", label="ESP kernel closure")
    kernel = expected_kernel.stdout.strip()
    if expected_kernel.returncode or not re.fullmatch(KERNEL_STORE, kernel):
        raise ProbeError("ESP: default payload has no valid kernel closure record")
    esp["kernel_store"] = kernel
    esp["release_matches_running"] = version[1] == evidence.get("kernel_release")
    esp["kernel_matches"] = {}
    systems = {"booted": "/run/booted-system", "current": "/run/current-system"}
    generation = re.fullmatch(r"nixos-sheng-generation-([0-9]+)\.conf", default)
    if generation:
        profile = f"/nix/var/nix/profiles/system-{generation[1]}-link"
        option = shell("awk", '$1 == "options" { for (i=2; i<=NF; i++) if ($i ~ /^mobile-nixos[.]generation=/) print $i }',
                       f"/boot/{default_file}", label="ESP generation selector")
        if option.returncode or option.stdout.strip() != f"mobile-nixos.generation={profile}":
            raise ProbeError("ESP: default entry does not select the named generation")
        systems["esp_default_generation"] = profile
    for label, path in systems.items():
        result = shell("readlink", "-e", f"{path}/kernel", label="NixOS kernel closure")
        path_kernel = result.stdout.strip().rsplit("/", 1)[0]
        known = not result.returncode and re.fullmatch(KERNEL_STORE, path_kernel)
        esp["kernel_matches"][label] = path_kernel == kernel if known else None
    checked = shell("cat", "/boot/manifest.sha256", label="ESP manifest recheck")
    if checked.returncode or checked.stdout != manifest.stdout:
        raise ProbeError("ESP: manifest changed during the sample")
    if not (esp["release_matches_running"] and all(esp["kernel_matches"].values())):
        raise ProbeError("ESP: kernel release or NixOS closure mismatch/unavailable")


def collect_linux(args, evidence):
    try:
        identity_probe = (SCRIPTS / "sheng-boot-identity.sh").read_text(encoding="utf-8")
    except (OSError, UnicodeError):
        raise ProbeError("Linux boot identity: cannot read the local helper script") from None
    if not identity_probe.strip():
        raise ProbeError("Linux boot identity: local helper script is empty")
    shell = shell_reader(adb_ready(args.adb_serial) if args.adb_serial else None)
    result = shell("sh", "-c", identity_probe, label="Linux boot identity")
    if result.returncode == 3:
        raise ProbeError("Linux: Sheng device tree identity unavailable")
    if result.returncode:
        raise ProbeError(f"Linux boot identity: helper failed (status {result.returncode})")
    if result.stderr or (result.stdout and not result.stdout.endswith("\n")):
        raise ProbeError("Linux boot identity: unexpected helper output")
    fields = {"device": "sheng", "kernel_release": r"[0-9][A-Za-z0-9.+_-]{0,63}",
              "slot": r"[ab]", "efi_runtime": r"yes|no", "requested_generation": r"[0-9]+"}
    values = {key: [] for key in fields}
    for line in result.stdout.splitlines():
        key, separator, value = line.partition("=")
        if not separator or key not in fields or not re.fullmatch(fields[key], value):
            raise ProbeError("Linux boot identity: unexpected helper output")
        values[key].append(value)
    if any(len(values[key]) != 1 for key in ("device", "kernel_release", "efi_runtime")):
        raise ProbeError("Linux boot identity: missing or repeated required fields")
    for key, entries in values.items():
        evidence[key] = entries[0] if len(set(entries)) == 1 else None
    steps = [(linux_root, (shell, args.expected_usb_partuuid, evidence))]
    if args.boot_b is not None:
        steps.append((boot_b_readback, (shell, args.boot_b, evidence)))
    if args.esp:
        steps.append((esp_status, (shell, evidence)))
    for probe, inputs in steps:
        try:
            probe(*inputs)
        except ProbeError as error:
            evidence["issues"].append(str(error))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest="sample", required=True)
    image = modes.add_parser("file", help="hash a local candidate or rollback image")
    image.add_argument("--commit", type=commit)
    image.add_argument("image", type=Path)
    image.set_defaults(collect=record_file)
    artifacts = modes.add_parser("artifacts", help="verify paired CI boot/ESP (and optional rootfs)")
    artifacts.add_argument("--commit", required=True, type=commit)
    artifacts.add_argument("--boot-dir", required=True, type=Path)
    artifacts.add_argument("--esp-dir", required=True, type=Path)
    artifacts.add_argument("--rootfs", type=Path, metavar="IMAGE")
    artifacts.set_defaults(collect=verify_artifacts)
    abl = modes.add_parser("abl", help="sample an independently reached bootloader Fastboot")
    abl.add_argument("--fastboot-serial", required=True, type=serial)
    abl.add_argument("--point", required=True, choices=("before", "after", "rollback"))
    abl.set_defaults(collect=collect_abl)
    android = modes.add_parser("android", help="sample Android userspace over ADB")
    android.add_argument("--adb-serial", required=True, type=serial)
    android.add_argument("--path", required=True, choices=("native-a", "uboot-direct-a"))
    android.set_defaults(collect=collect_android)
    linux = modes.add_parser("linux", help="sample a running Sheng Linux system")
    connection = linux.add_mutually_exclusive_group(required=True)
    connection.add_argument("--adb-serial", type=serial)
    connection.add_argument("--local", action="store_true")
    linux.add_argument("--boot-b", type=Path, metavar="IMAGE")
    linux.add_argument("--esp", action="store_true", help="check an already mounted Sheng ESP and NixOS kernels")
    linux.add_argument("--expected-usb-partuuid", type=str.lower)
    linux.set_defaults(collect=collect_linux)
    args = parser.parse_args()
    if args.sample == "linux" and args.expected_usb_partuuid and not re.fullmatch(PARTUUID, args.expected_usb_partuuid):
        linux.error("invalid expected USB root PARTUUID")
    evidence = {"sample": args.sample, "captured_at_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
                "issues": []}
    try:
        args.collect(args, evidence)
    except ProbeError as error:
        evidence["issues"].append(str(error))
    except (OSError, ValueError):
        evidence["issues"].append("cannot open/read input or start tool (check layout and permissions)")
    print(json.dumps(evidence, indent=2))
    return int(bool(evidence["issues"]))


if __name__ == "__main__":
    sys.exit(main())
