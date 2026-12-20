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


def synthetic_fv(corrupt=None, reserve=False):
    # 仅模拟卷头，修改字段后重新计算校验和，分别验证结构与校验和约束。
    fv = bytearray(0x300000)
    struct.pack_into("<Q4s4xH5xB4I", fv, 32, len(fv), b"_FVH", 72, 2, 768, 4096, 0, 0)
    if reserve:
        struct.pack_into("<32sQQ5I4x", fv, 256, b"DXE Heap", 0xbab00000, 0x5200000, 1, 0, 0x703c07, 7, 1)
        struct.pack_into("<32sQQ5I4x", fv, 328, b"Sheng Initrd", 0xbfd00000, 0xd000000, 1, 5, 0x703c07, 0, 1)
    if corrupt is not None:
        fv[corrupt] ^= 1
    struct.pack_into("<H", fv, 50, -sum(struct.unpack_from("<36H", fv)) & 0xffff)
    return fv


FV_SHA256 = hashlib.sha256(synthetic_fv()).hexdigest()
RD_FV_SHA256 = hashlib.sha256(synthetic_fv(reserve=True)).hexdigest()


def split(data):
    return tool["split_image"](data, FV_SHA256)


def bootimg(image, tree, rd=b""):
    kernel = gzip.compress(image, mtime=0) + tree
    data = bytearray(4096)
    data[:8] = b"ANDROID!"
    struct.pack_into("<10I", data, 8, len(kernel), 0x8000, len(rd), 0, 0, 0, 0x1E00000, 4096, 0, 0)
    data.extend(kernel)
    data.extend(bytes(-len(data) % 4096))
    data.extend(rd)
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
        image[0xc0:] = synthetic_fv()
        cls.image = bytes(image)
        cls.boot = bootimg(image, cls.tree)
        cls.digest = hashlib.sha256(image[:0xc0]).hexdigest()
        cls.reserved = image[:0xc0] + synthetic_fv(reserve=True)
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "volume"
            subprocess.run(["mformat", "-C", "-F", "-T", "131072", "-i", path, "::"], check=True)
            cls.rd = path.read_bytes()
        cls.pin = hashlib.sha256(cls.rd).hexdigest()

    def setUp(self):
        # 不随仓库分发 BootShim。实际指令摘要由 sandbox 用上游公开汇编复验。
        override = patch.dict(tool["split_image"].__globals__, SHIM_SHA256=self.digest)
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
            report = json.loads(tool["prepare"](source, out, FV_SHA256))
            digest = hashlib.sha256((out / "UNIXNU-UEFI.bin").read_bytes())
            self.assertEqual((out / "UNIXNU-UEFI.sha256").read_bytes(), digest.digest())
            self.assertEqual(report["files"]["UNIXNU-UEFI.bin"]["sha256"], digest.hexdigest())
            self.assertFalse((out / "NEXT.ENV").exists())
            with self.assertRaises(FileExistsError):
                tool["prepare"](source, out, FV_SHA256)
            self.assertEqual(source.read_bytes(), self.boot)

    def test_embedded_and_external(self):
        data = bootimg(self.reserved, self.tree, self.rd)
        parts = tool["split_image"](data, RD_FV_SHA256, self.pin)
        self.assertEqual(parts[2], self.rd)
        with TemporaryDirectory() as name:
            root = Path(name)
            base, volume = root / "v0", root / "payload.img"
            base.write_bytes(bootimg(self.reserved, self.tree))
            volume.write_bytes(self.rd)
            result = json.loads(tool["prepare"](base, root / "out", RD_FV_SHA256, self.pin, volume))
            self.assertEqual(result["initrd_start"], "0xbfd00000")
            self.assertEqual(result["initrd_end"], "0xc3d00000")
            self.assertEqual((root / "out/UNIXNU-INITRD.img").read_bytes(), parts[2])
            for file in (root / "missing", root / "zero", root / "too-large"):
                if file.name != "missing":
                    with file.open("wb") as stream:
                        stream.truncate(0 if file.name == "zero" else tool["RD_CAP"] + 512)
                with self.assertRaises(ValueError):
                    tool["prepare"](base, root / "bad", RD_FV_SHA256, self.pin, file)
                self.assertFalse((root / "bad").exists())

    def test_payload_requires_both_pins_and_reserved_fd(self):
        data = bootimg(self.reserved, self.tree, self.rd)
        for pin in (None, "", "0" * 64):
            with self.assertRaisesRegex(ValueError, "独立构建"):
                tool["split_image"](data, RD_FV_SHA256, pin)
        with self.assertRaisesRegex(ValueError, "不能同时"):
            tool["split_image"](data, RD_FV_SHA256, self.pin, self.rd)
        with self.assertRaisesRegex(ValueError, "空探针"):
            tool["split_image"](self.boot, FV_SHA256, self.pin)
        with self.assertRaisesRegex(ValueError, "SEC"):
            tool["split_image"](self.boot, FV_SHA256, self.pin, self.rd)
        bad = self.reserved.copy()
        bad[0xc0 + 328 + 32] ^= 1
        with self.assertRaisesRegex(ValueError, "SEC"):
            tool["split_image"](bootimg(bad, self.tree), hashlib.sha256(bad[0xc0:]).hexdigest(),
                                self.pin, self.rd)

    def test_forged_length_and_bpb(self):
        data = bootimg(self.reserved, self.tree, self.rd)
        for length in (len(self.rd) - 1, len(self.rd) + 1, tool["RD_CAP"] + 512, 0xffffffff):
            struct.pack_into("<I", data, 16, length)
            with self.assertRaises(ValueError):
                tool["split_image"](data, RD_FV_SHA256, self.pin)
        for index in (11, 13, 19, 22, 32, 82, 510):
            bad = bytearray(self.rd)
            bad[index] ^= 1
            with self.assertRaisesRegex(ValueError, "FAT32"):
                tool["check_payload"](self.reserved[0xc0:], bad, hashlib.sha256(bad).hexdigest())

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
        for offset in (0, 8, 16, 24, 56, 76, 0xc0 + 32, 0xc0 + 40, 0xc0 + 50):
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                bad = bytearray(self.image)
                bad[offset] ^= 1
                split(bootimg(bad, self.tree))
        for offset in (48, 55, 56, 60, 64, 68):
            with self.subTest(fv=offset), self.assertRaises(ValueError):
                split(bootimg(self.image[:0xc0] + synthetic_fv(offset), self.tree))

    def test_pinned_volume(self):
        bad = bytearray(self.image)
        bad[-1] ^= 1
        with self.assertRaisesRegex(ValueError, "完整 FD"):
            split(bootimg(bad, self.tree))
        with self.assertRaisesRegex(ValueError, "完整 FD"):
            tool["split_image"](self.boot, "")
        for offset in (48, 55, 56, 60, 64, 68):
            fd = synthetic_fv(offset)
            with self.assertRaisesRegex(ValueError, "固件卷头"):
                tool["split_image"](bootimg(self.image[:0xc0] + fd, self.tree), hashlib.sha256(fd).hexdigest())

    def test_bad_tree(self):
        extra = subprocess.check_output(["dtc", "-I", "dts", "-O", "dtb"],
            input=b'/dts-v1/; / { compatible = "xiaomi,sheng", "qcom,sm8550", "extra"; };')
        for tree in (b"", self.tree[:-1], self.tree * 2, gzip.compress(b"") + self.tree,
                     extra,
                     self.tree[:8] + bytes(len(self.tree) - 8),
                     self.tree.replace(b"sheng", b"other"),
                     self.tree.replace(b"sheng\0qcom", b"sheng qcom"),
                     self.tree.replace(b"sm8550\0", b"sm8550x")):
            with self.assertRaises(ValueError):
                split(bootimg(self.image, tree))


if __name__ == "__main__":
    unittest.main()
