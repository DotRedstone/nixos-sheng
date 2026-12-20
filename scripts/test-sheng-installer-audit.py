#!/usr/bin/env python3
"""从本地固定提交复核 #62。只用内存分区表和临时普通文件。"""

import os
import runpy
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

REPO = Path(__file__).resolve().parents[1]
ORIGINAL = "455fbb9813f642de2ed178613090eec013729590"
GEOMETRY = "26ac02d1487d7139c56bb5eefed21621746c8d93"
RESUME = "a77c4d8178b4dc64353bfe4a8bf6801a7e18c797"


def extract(directory, rev, name):
    path = directory / name
    path.write_bytes(subprocess.check_output(
        ["git", "show", f"{rev}:scripts/{name}"], cwd=REPO,
        env=dict(os.environ, GIT_NO_LAZY_FETCH="1", GIT_NO_REPLACE_OBJECTS="1"),
    ))
    return path


class GuardTests(unittest.TestCase):
    def test_layout_and_recheck(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for rev in (ORIGINAL, GEOMETRY, RESUME):
                module = runpy.run_path(str(extract(root, rev, "sheng-installer.py")))
                select = module["select_targets"]
                fixture = runpy.run_path(str(extract(root, RESUME, "test-sheng-installer.py")))

                def disks():
                    table = fixture["disks"]()
                    table[0]["size"] = 1024**3
                    for n, part in enumerate(table[1:]):
                        part["start"] = 2048 + n * 262144
                    return table

                device = Mock()
                replies = {("cat", module["MARKER"]): "sheng", ("id", "-u"): "0",
                           ("cat", "/proc/swaps"): "Filename"}
                device.shell.side_effect = lambda *args: replies.get(args, "")
                preview = select(disks())
                for case, index, changes in (
                    ("normal", 3, {}),
                    ("overlap", 3, {"start": disks()[2]["start"]}),
                    ("read-only", 4, {"ro": True}),
                    ("alias", 4, {"partuuid": disks()[3]["partuuid"]}),
                    ("bounds", 4, {"start": 2097152}),
                    ("unaligned", 3, {"start": 526337}),
                    ("moved", 3, {"start": 526344}),
                ):
                    with self.subTest(rev=rev, case=case):
                        current = disks()
                        current[index].update(changes)
                        device.layout.side_effect = lambda: select(current)
                        guard = module["Device"].guard
                        if rev == ORIGINAL or case in ("normal", "moved"):
                            guard(device, select(current))
                        else:
                            with self.assertRaises(ValueError):
                                select(current)
                        # 已存在的重复 UUID 与预览后发生的 UUID 变化是两条路径。
                        if case == "normal" or (rev == ORIGINAL and case != "alias"):
                            guard(device, preview)
                        else:
                            with self.assertRaises(ValueError):
                                guard(device, preview)

    def test_interrupted_images(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name in ("sheng-installer.py", "sheng-rootfs-image.sh", "sheng-check-linux-efi-entry.py"):
                extract(root, RESUME, name)
            fixture = runpy.run_path(str(extract(root, RESUME, "test-sheng-installer.py")))
            # 只运行文件镜像的中断/续装测试，拒绝外部设备命令。
            popen = subprocess.Popen

            def local_only(args, *pos, **kw):
                self.assertIn(args[0], {"bash", "debugfs", "mkfs.ext4", "mkfs.fat", "fsck.fat",
                                        "mcopy", "mmd", "mdir", "mtype"})
                self.assertFalse(any(str(arg).startswith("/dev/") for arg in args))
                return popen(args, *pos, **kw)

            with patch.object(subprocess, "Popen", local_only):
                for name in ("test_rootfs_interruption_leaves_esp_untouched_until_resume",
                             "test_resume_after_corrupt_esp_retains_original_backup"):
                    with self.subTest(name=name):
                        fixture["InstallerTests"](name).debug()


if __name__ == "__main__":
    unittest.main()
