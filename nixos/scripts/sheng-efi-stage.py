"""在 sheng-efi 已持有的 ESP 锁内识别中断遗留的两种暂存树。"""

from contextlib import ExitStack
import fcntl
import os
from pathlib import Path
import re
import stat
import sys


LEGACY = re.compile(r"\.sheng-efi-stage-([0-9]+\.[0-9]+\.[0-9]+-[0-9a-f]{16})-([1-9][0-9]{0,6})")
CURRENT = re.compile(r"\.sheng-efi-stage\.[A-Za-z0-9]{8}")
DIRECTORY = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
OPTIONAL = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]*\.efi|sheng-[A-Za-z0-9][A-Za-z0-9._-]*\.conf")


def layout(legacy):
    version = re.escape(legacy[1]) if legacy else r"[A-Za-z0-9._-]+"
    prefix = "" if legacy else "esp/"
    payload = rf"EFI/NixOS/sheng-{version}"
    directories = prefix + rf"(EFI|EFI/BOOT|EFI/NixOS|{payload}|loader|loader/entries)"
    files = prefix + (rf"(EFI/BOOT/BOOTAA64\.EFI|{payload}/(linux|initrd|sm8550-xiaomi-sheng\.dtb|kernel\.store-path)"
                      rf"|loader/(entries\.srel|loader\.conf|entries/nixos-sheng-{version}\.conf))")
    if not legacy:
        directories += r"|esp|generations"
        files += (r"|generations/nixos-sheng-generation-[0-9]+\.conf|actual\.sha256|supplied\.sha256"
                  r"|protected|plan|manager\.efi|manager\.previous|loader\.previous|(entry|default|base)\.conf")
    return re.compile(directories), re.compile(files + r"|manifest\.sha256")


def referenced(esp, name):
    # 社区 BLS 可能指向非标准位置。清单或入口引用的目录留给维护者检查。
    loader = esp / "loader"
    entries = loader / "entries"
    if loader.is_symlink() or entries.is_symlink():
        return True
    paths = [esp / "manifest.sha256", loader / "loader.conf", loader / "loader.conf.previous"]
    if entries.is_dir():
        paths.extend(p for p in entries.iterdir() if p.suffix.lower() == ".conf")
    for path in paths:
        if path.is_symlink():
            return True
        if path.exists() and (not path.is_file() or name.encode().lower() in path.read_bytes().lower()):
            return True
    return False


def mount_id(fd):
    # 同一文件系统上的绑定挂载具有相同的 st_dev，不能据此判定仍在暂存树中。
    for line in Path(f"/proc/self/fdinfo/{fd}").read_text().splitlines():
        if line.startswith("mnt_id:"):
            return int(line.split()[1])
    sys.exit("Cannot identify ESP mount.")


def inspect(root, name, legacy, clean):
    # 先验证整棵树，再通过原目录描述符逐项删除。不能对仅有前缀匹配的目录递归删除。
    if not stat.S_ISDIR(os.stat(name, dir_fd=root, follow_symlinks=False).st_mode):
        return False
    directories, files = layout(legacy)
    mount = mount_id(root)
    plan = []
    with ExitStack() as stack:
        def visit(parent, child, path):
            fd = os.open(child, DIRECTORY, dir_fd=parent)
            stack.callback(os.close, fd)
            if mount_id(fd) != mount:
                return False
            names = os.listdir(fd)
            optional = not legacy and not path and "actual.sha256" in names
            for item in names:
                rel = path + item
                info = os.stat(item, dir_fd=fd, follow_symlinks=False)
                if stat.S_ISDIR(info.st_mode) and directories.fullmatch(rel):
                    if not visit(fd, item, rel + "/"):
                        return False
                elif (stat.S_ISREG(info.st_mode) and info.st_nlink == 1
                      and (files.fullmatch(rel) or (optional and OPTIONAL.fullmatch(item)))):
                    plan.append((os.unlink, item, fd))
                else:
                    return False
            plan.append((os.rmdir, child, parent))
            return True

        if not visit(root, name, ""):
            return False
        if clean:
            for remove, item, parent in plan:
                remove(item, dir_fd=parent)
        return True


def main(esp, mode):
    with ExitStack() as stack:
        root = os.open(esp, DIRECTORY)
        stack.callback(os.close, root)
        lock = os.stat(".sheng-efi-generations.lock", dir_fd=root, follow_symlinks=False)
        if mode not in ("status", "clean") or not os.path.samestat(os.fstat(9), lock):
            sys.exit("Invalid ESP staging operation or lock.")
        fcntl.flock(9, fcntl.LOCK_EX | fcntl.LOCK_NB)
        found = skipped = 0
        for name in os.listdir(root):
            legacy = LEGACY.fullmatch(name)
            if not legacy and not CURRENT.fullmatch(name):
                continue
            if ((legacy and Path("/proc", legacy[2]).exists()) or referenced(Path(esp), name)
                    or not inspect(root, name, legacy, mode == "clean")):
                skipped += 1
            else:
                found += 1
        if mode == "status":
            print(f"ESP staging: orphans={found} skipped={skipped}")
            if found:
                print("Warning: orphan EFI staging directories detected.", file=sys.stderr)
        elif found:
            print(f"Removed {found} orphan EFI staging directories.", file=sys.stderr)
        if skipped:
            print(f"Warning: preserved {skipped} unverified EFI staging paths.", file=sys.stderr)


if __name__ == "__main__":
    try:
        main(*sys.argv[1:])
    except OSError as error:
        sys.exit(f"Cannot inspect or clean EFI staging (errno {error.errno}).")
