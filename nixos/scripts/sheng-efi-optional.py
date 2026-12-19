"""在共享 ESP 锁内校验可选应用并准备发布清单，实际写入由 sheng-efi.sh 完成。"""

import base64
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

APP = re.compile(r"EFI/sheng/[A-Za-z0-9][A-Za-z0-9._-]*\.efi")
ENTRY = re.compile(r"loader/entries/sheng-[A-Za-z0-9][A-Za-z0-9._-]*\.conf")


def check(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest() if data is not None else None


def checked_path(root, name):
    check(APP.fullmatch(name) or ENTRY.fullmatch(name), f"Invalid optional path: {name}")
    path = root / name
    check(not (path.is_symlink() or path.parent.is_symlink() or path.parent.parent.is_symlink()),
          f"Symbolic link in {name}")
    if path.parent.exists():
        for other in path.parent.iterdir():
            check(other.name == path.name or other.name.casefold() != path.name.casefold(),
                  f"FAT name collision: {name}")
    return path


def check_image(data):
    check(data[:2] == b"MZ" and len(data) >= 64, "Invalid EFI image")
    pe = struct.unpack_from("<I", data, 60)[0]
    check(64 <= pe <= len(data) - 94 and data[pe:pe+6] == b"PE\0\0\x64\xaa"
          and data[pe+24:pe+26] == b"\x0b\x02" and data[pe+92:pe+94] == b"\x0a\0",
          "Expected an ARM64 PE32+ EFI application")


def entry_target(data):
    fields = {}
    for line in data.decode().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        key, value = line.split(None, 1)
        check(key in {"title", "version", "sort-key", "architecture", "efi"}
              and key not in fields and "\0" not in value, "Invalid or duplicate BLS directive")
        fields[key] = value
    target = fields.get("efi", "")
    check(fields.get("architecture") == "aa64" and target.startswith("/")
          and APP.fullmatch(target[1:]), "Expected an aa64 entry under /EFI/sheng/")
    return target[1:]


def package(source):
    files = {}
    for item in source.rglob("*"):
        check(not item.is_symlink(), "Symbolic link in optional package")
        if item.is_dir() or item == source / "manifest.sha256":
            continue
        name = item.relative_to(source).as_posix()
        check(checked_path(source, name).is_file(), f"Not a regular file: {name}")
        files[name] = item.read_bytes()
    # 由实际文件集合生成清单，绝不把包内提供的路径交给校验工具读取。
    expected = sorted(f"{digest(data)}  {name}" for name, data in files.items())
    manifest = source / "manifest.sha256"
    check(manifest.is_file() and sorted(manifest.read_text().splitlines()) == expected,
          "Optional package manifest mismatch")
    check(any(APP.fullmatch(name) for name in files), "Missing EFI application")
    for name, data in files.items():
        if APP.fullmatch(name):
            check_image(data)
        else:
            check(entry_target(data) in files, "Missing BLS target")
    return files


def referenced(esp, name, changes):
    # 同一应用可能被社区条目引用，按 FAT 语义处理大小写和路径分隔符。
    for entry in (esp / "loader/entries").iterdir():
        if entry.suffix.lower() != ".conf":
            continue
        key = entry.relative_to(esp).as_posix()
        data = changes[key] if key in changes else entry.read_bytes()
        for line in (data or b"").decode(errors="replace").splitlines():
            parts = line.lower().split()
            if len(parts) >= 2 and parts[0] == "efi":
                path = Path(parts[1].replace("\\", "/").lstrip("/"))
                if path.as_posix() == name.lower():
                    return True
    return False


def removal(esp, filename):
    if filename.endswith(".conf"):
        entry = f"loader/entries/{filename}"
        target = entry_target(checked_path(esp, entry).read_bytes())
        changes = {entry: None}
        if not referenced(esp, target, changes):
            changes[target] = None
        return changes
    name = f"EFI/sheng/{filename}"
    check(checked_path(esp, name).is_file(), "Application not found")
    return {name: None}


def restore_plan(esp, records, interrupted):
    check(isinstance(records, dict) and records, "Missing optional backup records")
    changes = {}
    for name, record in records.items():
        path = checked_path(esp, name)
        old = record["data"]
        data = base64.b64decode(old, validate=True) if old is not None else None
        check(digest(data) == record["before"], f"Corrupt backup: {name}")
        allowed = {record["after"]}
        if interrupted:
            # FAT 替换中断后目标可能尚未出现，或已恢复到旧内容。
            allowed.update((record["before"], None))
        current = path.read_bytes() if path.exists() else None
        check(digest(current) in allowed, f"File changed after optional update: {name}")
        changes[name] = data
    return changes


def prepare(esp, state, stage, command, argument=None):
    pending = state / "optional-pending"
    previous = state / "optional-previous"
    interrupted = pending.exists()
    restoring = command == "rollback-optional"
    baseline = None
    if restoring:
        journal = json.loads((pending if interrupted else previous).read_bytes())
        # 旧版快照只有文件记录，恢复仍需 ESP 上完整的清单。
        if interrupted:
            baseline = journal.get("manifest")
        changes_backup = journal.get("files", journal)
        changes = restore_plan(esp, changes_backup, interrupted)
    elif command == "install-optional":
        source = Path(argument).resolve(strict=True)
        check(source.is_dir() and not source.is_relative_to(esp.resolve()),
              "Use a separate optional EFI package")
        changes = package(source)
    elif command == "remove-optional":
        changes = removal(esp, argument)
    else:
        raise ValueError("Unknown optional EFI operation")

    # 中断后只放行本事务涉及的差异，防止重建清单时掩盖其他文件的损坏。
    def unchanged(lines):
        return sorted(line for line in lines
                      if not (interrupted and line.partition("  ")[2] in changes))

    if baseline is None:
        baseline = (esp / "manifest.sha256").read_text().splitlines()
    actual = (stage / "actual.sha256").read_text().splitlines()
    check(unchanged(baseline) == unchanged(actual),
          "ESP manifest mismatch outside the optional transaction")
    snapshot = {}
    for name, data in changes.items():
        path = checked_path(esp, name)
        current = path.read_bytes() if path.exists() else None
        if not restoring and current == data:
            continue
        if data is None and APP.fullmatch(name):
            check(not referenced(esp, name, changes), f"Application still referenced: {name}")
        snapshot[name] = {
            "before": digest(current), "after": digest(data),
            "data": base64.b64encode(current).decode() if current is not None else None,
        }
        if data is not None:
            (stage / path.name).write_bytes(data)

    # 发布先应用后条目，删除先条目后应用。无变化重装保留上一份快照。
    def order(name):
        if changes[name] is None:
            return 2 if ENTRY.fullmatch(name) else 3
        return 0 if APP.fullmatch(name) else 1

    with (stage / "plan").open("w") as plan:
        for name in sorted(snapshot, key=order):
            print(snapshot[name]["after"] or "remove", name, file=plan)
    if not snapshot:
        return
    if not interrupted:
        # 正常回退前可能已同步过世代，按本次事务开始时的清单保护无关文件。
        temp = state / "optional-new"
        temp.write_text(json.dumps({"files": changes_backup if restoring else snapshot,
                                    "manifest": baseline}))
        if restoring:
            temp.replace(previous)
            previous.replace(pending)
        else:
            temp.replace(pending)


if __name__ == "__main__":
    try:
        prepare(*map(Path, sys.argv[1:4]), *sys.argv[4:])
    except (OSError, ValueError, KeyError, TypeError) as error:
        sys.exit(f"Optional EFI update: {error}")
