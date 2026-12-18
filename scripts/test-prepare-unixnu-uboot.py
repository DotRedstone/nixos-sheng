#!/usr/bin/env python3
"""仅用合成镜像测试探针转换边界。"""

import gzip
import hashlib
import json
from pathlib import Path
import runpy
import struct
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch


tool = runpy.run_path(str(Path(__file__).with_name("prepare-unixnu-uboot.py")))
split = tool["split_image"]


def bootimg(image, tree):
    kernel = gzip.compress(image, mtime=0) + tree
    data = bytearray(4096)
    data[:8] = b"ANDROID!"
    struct.pack_into("<10I", data, 8, len(kernel), 0x8000, 0, 0, 0, 0, 0x1E00000, 4096, 0, 0)
    data.extend(kernel)
    data.extend(bytes(-len(data) % 4096))
    return data


class Conversion(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tree = subprocess.check_output(["dtc", "-I", "dts", "-O", "dtb"],
                                           input=b'/dts-v1/; / { compatible = "xiaomi,sheng", "qcom,sm8550"; };')
        image = bytearray(0x3000c0)
        struct.pack_into("<3Q", image, 8, 0xA7100000, len(image), 0)
        image[56:60] = b"ARM\x64"
        struct.pack_into("<Q4s", image, 0xc0 + 32, 0x300000, b"_FVH")
        cls.image = bytes(image)
        cls.boot = bootimg(image, cls.tree)
        cls.digest = hashlib.sha256(image[:0xc0]).hexdigest()

    def setUp(self):
        # 不随仓库分发 BootShim。实际指令摘要由 sandbox 用上游公开汇编复验。
        override = patch.dict(split.__globals__, SHIM_SHA256=self.digest)
        override.start()
        self.addCleanup(override.stop)

    def test_only_changes_two_fields(self):
        out, tree, rd = split(self.boot)
        expected = bytearray(self.image)
        struct.pack_into("<Q", expected, 8, 0)
        struct.pack_into("<Q", expected, 24, 8)
        self.assertEqual((out, tree, rd), (expected, self.tree, b""))
        with self.assertRaises(ValueError):
            split(bootimg(out, tree))

    def test_files(self):
        with TemporaryDirectory() as name:
            base = Path(name)
            source, out = base / "boot.img", base / "out"
            source.write_bytes(self.boot)
            report = json.loads(tool["prepare"](source, out))
            digest = hashlib.sha256((out / "UNIXNU-UEFI.bin").read_bytes())
            self.assertEqual((out / "UNIXNU-UEFI.sha256").read_bytes(), digest.digest())
            self.assertEqual(report["files"]["UNIXNU-UEFI.bin"]["sha256"], digest.hexdigest())
            self.assertFalse((out / "NEXT.ENV").exists())
            with self.assertRaises(FileExistsError):
                tool["prepare"](source, out)
            self.assertEqual(source.read_bytes(), self.boot)

    def test_bad_android_or_gzip(self):
        for offset in (0, 8, 12, 16, 24, 32, 36, 40, 4096, -1):
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                bad = self.boot.copy()
                bad[offset] ^= 1
                split(bad)
        for bad in (b"", self.boot[:-1], self.boot + bytes(4096),
                    bootimg(self.image + bytes(4096), self.tree)):
            with self.assertRaises(ValueError):
                split(bad)

    def test_bad_shim_or_fv(self):
        for offset in (0, 8, 16, 24, 56, 76, 0xc0 + 32, 0xc0 + 40):
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                bad = bytearray(self.image)
                bad[offset] ^= 1
                split(bootimg(bad, self.tree))

    def test_bad_tree(self):
        for tree in (b"", self.tree[:-1], self.tree * 2, gzip.compress(b"") + self.tree,
                     self.tree[:8] + bytes(len(self.tree) - 8),
                     self.tree.replace(b"sheng", b"other")):
            with self.assertRaises(ValueError):
                split(bootimg(self.image, tree))


if __name__ == "__main__":
    unittest.main()
