#!/usr/bin/env python3
"""合成上游目录、裸 FAT32 与 SEC 描述符。仅在测试进程替换合成 shim 的摘要。"""

import json
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch


here = Path(__file__).parent
tool = runpy.run_path(str(here / "sheng-unixnu-preflight.py"))
fixture = runpy.run_path(str(here / "test-prepare-unixnu-uboot.py"))
digest = tool["digest"]
MIB = tool["MIB"]
ARGS = "-v native-ufs-root=1"
CONFIG = f"""version = 1
[boot]
timeout = 3
default = "xnu"
[kits]
autoload = false
[[entry]]
id = "xnu"
type = "xnu"
path = "Payloads/kernel.macho"
args = "{ARGS}"
"""


def make_volume(path, mib, config=CONFIG):
    subprocess.run(["mformat", "-C", "-F", "-v", "SHENGESP", "-N", "53484e47",
                    "-T", str(mib * 2048), "-i", path, "::"], check=True)
    subprocess.run(["mmd", "-i", path, "::EFI", "::EFI/UniXNU", "::EFI/UniXNU/Payloads"], check=True)
    put(path, "unixnu.toml", config.encode())
    put(path, "Payloads/kernel.macho", struct.pack("<II24x", 0xfeedfacf, 0x100000c))
    put(path, "Payloads/kernel.macho.adt", b"synthetic-adt")


def put(path, name, data):
    subprocess.run(["mcopy", "-o", "-i", path, "-", "::EFI/UniXNU/" + name], input=data, check=True)


def firmware():
    fd = fixture["synthetic_fv"](reserve=True)
    for offset, name, base, size in [
            (184, b"Kernel", 0xa8000000, 0x10000000),
            (400, b"DRAM gap 0xCCF80000", 0xccf80000, 0xb080000),
            (472, b"DRAM gap 0xE671D000", 0xe671d000, 0x190e3000),
            (544, b"DRAM bank 1 low", 0x880000000, 0x3b300000),
            (616, b"DRAM bank 1 high", 0x8c0000000, 0x140000000)]:
        kernel = offset == 184
        struct.pack_into("<32sQQ5I4x", fd, offset, name, base, size, 1,
                         5 if kernel else 0, 0x703c07, 0 if kernel else 7, 1)
    return fd


def record(data):
    return {"bytes": len(data), "sha256": digest(data)}


class Preflight(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "source"
        self.output = self.root.parent / "new"
        self.boot = self.root / "boot/boot.img"
        self.rd = self.root / "payload/payload.img"
        self.manifest = self.root / "package.manifest.json"
        for f in (self.boot, self.rd):
            f.parent.mkdir(parents=True)
        self.shim = bytearray(192)
        struct.pack_into("<3Q", self.shim, 8, 0xa7100000, 0x3000c0, 0)
        self.shim[56:60] = b"ARM\x64"
        self.enterContext(patch.dict(tool["convert"]["split_image"].__globals__,
                                     SHIM_SHA256=digest(self.shim)))
        self.tree = subprocess.check_output(["dtc", "-I", "dts", "-O", "dtb"],
                                            input=b'/dts-v1/; / { compatible = "xiaomi,sheng","qcom,sm8550"; };')
        self.fd = firmware()

    def inputs(self, mib=176, embedded=False):
        make_volume(self.rd, mib)
        self.boot.write_bytes(fixture["bootimg"](self.shim + self.fd, self.tree,
                                                self.rd.read_bytes() if embedded else b""))
        self.refresh()

    def refresh(self):
        self.records = {"boot.img": record(self.boot.read_bytes()), "payload.img": record(self.rd.read_bytes()),
                        "kernel.macho": record(b"original")}
        self.meta = {"device": "sheng", "kernel_command_line_bytes": len(ARGS), "outputs": self.records}
        self.save()

    def save(self):
        self.manifest.write_text(json.dumps(self.meta))

    def package(self, fd=None, rd=None, **options):
        return tool["package"](self.root, self.output, fd or digest(self.fd),
                               rd or self.records["payload.img"]["sha256"], **options)

    def reject(self, pattern, **kwargs):
        with self.assertRaisesRegex(ValueError, pattern):
            self.package(**kwargs)
        self.assertFalse(self.output.exists())

    def success(self, mib, embedded):
        self.inputs(mib, embedded)
        if embedded:
            (self.root / "kernel").mkdir()
            (self.root / "kernel/kernel.macho").write_bytes(b"original")
        self.package(manifest_pin=digest(self.manifest.read_bytes()))
        subprocess.run(["sha256sum", "-c", "--quiet", "SHA256SUMS"], cwd=self.output, check=True)
        report = json.loads((self.output / "deployment.json").read_text())
        self.assertEqual(report["status"], "HOLD_FOR_STORAGE_REVIEW")
        self.assertEqual(report["volume"]["storage_options"], ["native-ufs-root"])
        self.assertEqual(report["original_kernel_checked"], embedded)
        self.assertEqual(report["embedded"], embedded)
        self.assertEqual(report["uboot_override"], {"unixnuFdSha256": digest(self.fd),
                         "unixnuInitrdSha256": digest(self.rd.read_bytes()), "unixnuInitrdSize": mib * MIB})
        self.assertEqual(report["esp"]["sda_gpt"]["remaining"], 1)
        self.assertEqual(report["esp"]["sda_gpt"]["new"], 0)
        self.assertEqual(report["memory_map"]["Sheng Initrd"], ["0xbfd00000", "0xccd00000"])
        folder = self.output / "esp/SHENG"
        self.assertEqual((folder / "UNIXNU-UEFI.sha256").read_bytes(),
                         bytes.fromhex(digest((folder / "UNIXNU-UEFI.bin").read_bytes())))
        self.assertEqual(len(list(folder.iterdir())), 3)
        self.assertFalse((folder / "NEXT.ENV").exists())
        with self.assertRaisesRegex(ValueError, "覆盖"):
            self.package()

    def test_176_external(self):
        self.success(176, False)

    def test_208_embedded(self):
        self.success(208, True)

    def test_budget(self):
        for mib in (176, 208):
            plan = tool["budget"](mib * MIB, 327, 31, 32)
            self.assertEqual(plan["required_bytes"], (mib + 8) * MIB + 131072)
            self.assertEqual(plan["scenario_remaining_bytes"]["700"], plan["remaining_bytes"] + 373*MIB)
            self.assertEqual(tool["budget"](mib * MIB, 700, 32, 32)["sda_gpt"]["remaining"], 0)
        for mib, free, used, count in [(175, 327, 31, 32), (209, 327, 31, 32), (208, 216, 31, 32),
                                        (208, 1022, 31, 32), (208, 327, 33, 32), (208, 327, 31, 128)]:
            with self.subTest(mib=mib, free=free, count=count), self.assertRaises(ValueError):
                tool["budget"](mib * MIB, free, used, count)

    def test_map(self):
        for offset in (184, 256, 328, 400, 616):
            fd = firmware()
            fd[offset + 32] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                tool["check_map"](self.shim + fd)
        self.fd[1024:1096] = self.fd[256:328]
        with self.assertRaises(ValueError):
            tool["check_map"](self.shim + self.fd)

    def test_old_fd(self):
        self.fd = fixture["synthetic_fv"]()
        self.inputs()
        self.reject("SEC")

    def test_metadata(self):
        self.inputs()
        self.reject("manifest", manifest_pin="0"*64)
        self.reject("独立摘要", rd="0"*64)
        self.reject("完整 FD", fd="0"*64)
        for key, value in [("device", "other"), ("kernel_command_line_bytes", 1000), ("outputs", [])]:
            with patch.dict(self.meta, {key: value}):
                self.save()
                self.reject("manifest")
        for name, key, value in [("payload.img", "bytes", 1), ("boot.img", "sha256", "0"*64),
                                 ("kernel.macho", "sha256", None)]:
            with patch.dict(self.records[name], {key: value}):
                self.save()
                self.reject("manifest")
        self.manifest.write_text('{"device":"sheng","device":"other"}')
        self.reject("重复")

    def test_input_paths(self):
        self.inputs()
        self.boot.unlink()
        self.reject("普通文件")
        self.boot.symlink_to(self.rd)
        self.reject("符号链接")
        self.output = self.root / "new"
        self.reject("包外")

    def test_changed_embedded(self):
        self.inputs(embedded=True)
        put(self.rd, "Payloads/kernel.macho.adt", b"changed")
        self.refresh()
        self.reject("initrd")

    def test_fat(self):
        self.inputs()
        for pos, value, reason in [(512, b"EFI PART", "GPT"), (454, b"\x01", "MBR"),
                                   (28, b"\x01", "隐藏"), (11, b"\x00\x10", "BPB")]:
            with self.rd.open("r+b") as stream:
                stream.seek(pos)
                prev = stream.read(len(value))
                stream.seek(pos)
                stream.write(value)
            self.refresh()
            self.reject(reason)
            with self.rd.open("r+b") as stream:
                stream.seek(pos)
                stream.write(prev)

    def test_original_and_manifest(self):
        self.inputs()
        (self.root / "kernel").mkdir()
        (self.root / "kernel/kernel.macho").write_bytes(b"mismatch")
        self.reject("kernel.macho")

    def test_missing_volume_member(self):
        self.inputs()
        subprocess.run(["mdel", "-i", self.rd, "::EFI/UniXNU/Payloads/kernel.macho.adt"], check=True)
        self.refresh()
        self.reject("kernel.macho.adt")

    def test_config_and_kernel(self):
        self.inputs()
        for cfg in (CONFIG.replace('default = "xnu"', 'default = "install"'), CONFIG + 'confirm = "x"\n',
                    CONFIG.replace("kernel.macho", "../outside"), CONFIG.replace(ARGS, "sheng-data-reset=1")):
            put(self.rd, "unixnu.toml", cfg.encode())
            with self.assertRaises(ValueError):
                tool["check_volume"](self.rd, self.rd.read_bytes(), len(ARGS))
        put(self.rd, "unixnu.toml", CONFIG.encode())
        put(self.rd, "Payloads/kernel.macho", b"invalid")
        self.refresh()
        self.reject("Mach-O")


if __name__ == "__main__":
    unittest.main()
