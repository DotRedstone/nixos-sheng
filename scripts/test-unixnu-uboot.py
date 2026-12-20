#!/usr/bin/env python3
"""在 sandbox64 运行 Preview 和 Direct 的 Hush 命令、sheng_handoff 和 GPT/FAT 操作。"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import shlex
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import zlib


KEYS = ("preboot", "sheng_dispatch_next", "sheng_consume_next", "sheng_read_next",
        "sheng_clear_next", "sheng_owned_next", "efi_handle_oneshot",
        "bootcmd", "sheng_load_efi", "sheng_load_legacy", "boot_linux_fallback",
        "button_cmd_0", "button_cmd_0_name")
PREVIEW = ("sheng_stage_next", "sheng_loader_quiet", "sheng_boot_entry",
            "sheng_boot_ui", "boot_unixnu_uefi", "unixnu_load",
           "sheng_recovery_entries", "bootmenu_4", "unixnu_fdt")
NEXT = "::/SHENG/NEXT.ENV"
REPORT = "::/SHENG/UXFDT.TXT"
DIAG = b"sheng_next=unixnu-fdt\n"
UNIXNU = b"sheng_next=unixnu\n"
ANDROID = b"sheng_next=android-a\n"
DTS = """
/dts-v1/;
/ {
    #address-cells = <2>;
    #size-cells = <2>;
    chosen {
        bootargs = "stale";
        linux,initrd-start = <0 0x84000000>;
        linux,initrd-end = <0 0x85000000>;
    };
    memory@80000000 { device_type = "memory"; reg = <0 0x80000000 0 0x47cc0000>; };
    reserved-memory {
        #address-cells = <2>;
        #size-cells = <2>;
        ranges;
        splash_region@b8000000 { reg = <0 0xb8000000 0 0x2b00000>; };
        spare@90000000 { reg = <0 0x90000000 0 0x100000>; };
    };
};
"""

# 复现现场记录的保留区形状，不含原树、设备标识或实际内存内容。
PSTORE = """ramoops@0xa7000000 {
    compatible = "ramoops"; reg = <0 0xa7000000 0 0x400000>;
    console-size = <0x200000>; pmsg-size = <0x200000>;
};"""
POOL = """qseecom_region {
    size = <0 0x4000000>; alignment = <0 0x400000>;
    alloc-ranges = <0 0 0 0xffffffff>;
};"""
PLACEHOLDERS = """
    xbl_dt_log_merged@81a00000 { no-map; };
    trust_ui_vm_region@f3800000 { no-map; };
    oem_vm_region@f7c00000 { compatible = "shared-dma-pool"; reusable; alignment = <0 0x400000>; };
    ramoops_region { compatible = "ramoops"; alloc-ranges = <0 0 0xffffffff 0xffffffff>; };
    demura_region_0 { reg = <0 0 0 0>; };
    demura_region_1 { reg = <0 0 0 0>; };
    linux,cma { size = <0 0x30000000>; };
"""
ABL = DTS.replace("0x47cc0000>", "0x47cc0000>, <0 0xd8800000 0 0>").replace(
    "ranges;", "ranges;\n" + PSTORE + POOL + PLACEHOLDERS)
RD_ABL = ABL.replace("0x47cc0000>", "0x57000000>").replace(
    "ranges;", "ranges; rmtfs@ccd00000 { reg = <0 0xccd00000 0 0x280000>; no-map; };", 1)
RD_PATH = "::/SHENG/UNIXNU-INITRD.img"
RD_END = {176: 0xcad00000, 208: 0xccd00000}


def run(*cmd, **kwargs):
    return subprocess.run(cmd, check=True, capture_output=True, **kwargs).stdout


def reservations(path):
    """dtc 和本版 booti 均将保留表放在结构块前。按记录读取，严格核对终止项。"""
    raw = path.read_bytes()
    magic, total, structure, _, offset = struct.unpack_from(">5I", raw)
    assert magic == 0xd00dfeed and 40 <= offset < structure <= total <= len(raw) and not offset % 8
    entries = []
    while offset + 16 <= structure:
        start, size = struct.unpack_from(">QQ", raw, offset)
        if (start, size) == (0, 0):
            return entries
        assert size and start + size < 1 << 64
        entries.append((start, size))
        offset += 16
    raise AssertionError("FDT 保留表缺少完整的 (0,0) 终止项")


def check_final_tree(name, source, copy, mib):
    # 逐属性读取，避免把空属性、单 cell 地址或残留的另一半地址当作正确交接。
    props = run("fdtget", "-p", copy, "/chosen").splitlines()
    chosen = {key.decode(): bytes(int(b, 16) for b in
              run("fdtget", "-tbx", copy, "/chosen", key).split()) for key in props}
    assert len(chosen) == len(props) and chosen["bootargs"] == b"\0"
    # board/sandbox/sandbox.c:ft_board_setup 在 fdt_initrd 前追加固定的测试保留项。
    expected = reservations(source) + [(0xd02000, 0x4000)]
    fields = {}
    if mib:
        fields = {"linux,initrd-start": 0xbfd00000, "linux,initrd-end": RD_END[mib]}
        expected.append((0xbfd00000, mib * 1024**2))
    addresses = {k: v for k, v in chosen.items() if k.startswith("linux,initrd-")}
    assert addresses == {k: struct.pack(">Q", v) for k, v in fields.items()}, addresses
    actual = reservations(copy)
    assert actual == expected, (name, actual, expected)
    # 仅留布局证据，避免打印其他 /chosen 属性的内容。
    print("FDT", json.dumps(dict(case=name, mib=mib, bootargs="empty", source_unchanged=True,
                                 initrd={k: hex(v) for k, v in fields.items()},
                                 memreserve=[(hex(a), hex(n)) for a, n in actual], terminator=[0, 0])))


def environment(path, preview=True):
    data = path.read_bytes()
    if data.startswith(b"ANDROID!"):
        assert struct.unpack_from("<I", data, 40)[0] == 4
        data = data[4096:4096 + struct.unpack_from("<I", data, 8)[0]]
    env = {}
    for key in KEYS + PREVIEW + (() if preview else ("sheng_stage_android_next", "sheng_decode_next")):
        values = [item.split(b"=", 1)[1] for item in data.split(b"\0")
                  if item.startswith(key.encode() + b"=")]
        if not preview and key in PREVIEW:
            assert not values, key
            continue
        assert len(values) == 1, key
        env[key] = values[0].decode().replace("scsi scan", "true").replace(" scsi ", " host ")
    return env


def disk(path, request, image, digest, ui=b"EFI", esp=True, label="linux-boot", sector=512, mib=64):
    with path.open("wb") as stream:
        stream.truncate((mib + 2) * 1024**2)
    kind = "uefi" if esp else "linux"
    # FAT 固定 512 字节扇区，独立改变块设备的逻辑扇区大小。
    start, size = 1048576 // sector, (mib << 20) // sector
    layout = f'label: gpt\n\nstart={start},size={size},type={kind},name="{label}"\n'
    run("sfdisk", "--quiet", "--sector-size", str(sector), path, input=layout.encode())
    fat = f"{path}@@1048576"
    run("mformat", "-i", fat, "-F", "-T", str(mib * 2048), "::")
    run("mmd", "-i", fat, "::/SHENG")
    run("mmd", "-i", fat, "::/EFI", "::/EFI/sheng", "::/EFI/BOOT")
    for name, content in (("::/EFI/sheng/sheng-boot-ui.efi", ui),
                          ("::/EFI/BOOT/BOOTAA64.EFI", b"manager"), (NEXT, request), ("::/SHENG/UNIXNU-UEFI.bin", image),
                          ("::/SHENG/UNIXNU-UEFI.sha256", digest)):
        if content is not None:
            run("mcopy", "-i", fat, "-", name, input=content)
    return fat


def damage_gpt(path, fault):
    """修改合成盘表项并重算两级 CRC，让几何错误独立于 CRC 错误被检查。"""
    with path.open("r+b") as f:
        for pos in (512, path.stat().st_size - 512):
            f.seek(pos)
            header = bytearray(f.read(512))
            lba, count, size = struct.unpack_from("<QII", header, 72)
            assert size == 128 and count >= 2
            f.seek(lba * 512)
            table = bytearray(f.read(count * size))
            if fault in ("overlap", "duplicate name", "duplicate UUID"):
                entry = table[:size]
                if fault != "duplicate UUID":
                    entry[16] ^= 1
                if fault != "duplicate name":
                    entry[56:] = "userdata".encode("utf-16le").ljust(72, b"\0")
                start = 2048 if fault == "overlap" else 64
                struct.pack_into("<QQ", entry, 32, start, start + 511)
                table[size:2*size] = entry
            elif fault == "null PARTUUID":
                table[16:32] = bytes(16)
            elif fault == "outside usable range":
                struct.pack_into("<Q", table, 40, path.stat().st_size // 512 - 1)
            elif fault == "backup mismatch" and pos != 512:
                table[16] ^= 1
            f.seek(lba * 512)
            f.write(table)
            struct.pack_into("<I", header, 88, zlib.crc32(table))
            struct.pack_into("<I", header, 16, 0)
            crc = zlib.crc32(header[:92])
            if fault == "both CRCs" or (fault == "backup CRC" and pos != 512):
                crc ^= 1
            struct.pack_into("<I", header, 16, crc)
            f.seek(pos)
            f.write(header)


def ufs_table(path, count, fault="", system=False):
    """合成 4K LUN，保留 4 块表空间。系统盘 ESP 在第 31 项，另一盘 boot_b 在第 44 项。"""
    with path.open("r+b") as f:
        last = path.stat().st_size // 4096 - 1
        f.seek(4096)
        header = bytearray(f.read(4096))
        f.seek(8192)
        original = bytearray(f.read(128))
        table = bytearray(128 * count)

        def put(index, name, start, end):
            entry = original.copy()
            entry[0] ^= 1  # 普通数据分区
            entry[16] ^= index
            struct.pack_into("<QQ", entry, 32, start, end)
            entry[56:] = name.encode("utf-16le").ljust(72, b"\0")
            table[128 * (index - 1):128 * index] = entry

        for i in range(1, 31 if system else 44):
            put(i, f"data{i}", i + 5, i + 5)
        if system:
            table[30*128:31*128] = original
        offset = 43 * 128
        if count >= 44:
            put(43, "other_a" if fault == "orphan" else "boot_a", 50, 59)
            put(44, "persist" if fault == "other name" else "boot_b", 60, 80)
            if fault == "hidden suffix":
                table[offset + 72] = 1
            if fault == "unused":
                table[offset:offset + 16] = bytes(16)
            if fault == "other ESP":
                table[0] ^= 1  # 恢复第 1 项的 ESP 类型，名称仍为 data1
            table[42 * 128 + 54] = 0x3b if fault == "set_active" else 0x2f
            table[offset + 54] = 0x3f if fault == "set_active" else 0x27
        if fault == "second ESP":
            table[:128] = original
        if fault == "overlap":
            struct.pack_into("<Q", table, offset + 32, 48)
        if fault == "bounds":
            struct.pack_into("<Q", table, offset + 40, last - 4)
        for backup in (False, True):
            data = table.copy()
            if backup and fault:
                if fault == "set_active":
                    data[42 * 128 + 54] = 0x2f
                    data[offset + 54] = 0x2f
                elif fault != "crc only":
                    data[offset + 54] = 0x2f
                if fault in ("LBA", "GUID", "other byte"):
                    data[offset + {"LBA": 40, "GUID": 16, "other byte": 55}[fault]] ^= 1
                if fault == "mirror name":
                    data[56:128] = "linux-boot".encode("utf-16le").ljust(72, b"\0")
            lba = last - 4 if backup else 2
            f.seek(lba * 4096)
            f.write(data)
            crc = zlib.crc32(data)
            if (backup and fault in ("stale", "set_active", "crc only")) or (not backup and fault == "primary CRC"):
                crc ^= 1
            struct.pack_into("<QQQQ", header, 24, last if backup else 1, 1 if backup else last, 6, last - 5)
            struct.pack_into("<QIII", header, 72, lba, count, 128, crc)
            struct.pack_into("<I", header, 16, 0)
            struct.pack_into("<I", header, 16, zlib.crc32(header[:92]) ^ int(backup and fault == "header"))
            f.seek((last if backup else 1) * 4096)
            f.write(header)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="Preview u-boot.bin 或 v4 包")
    parser.add_argument("--direct", type=Path, help="同时验证文本 Direct V4 包")
    parser.add_argument("--payload-firmware", type=Path, help="同时验证载荷版 Preview 命令")
    parser.add_argument("sandbox", type=Path, help="含 sheng_handoff 的 sandbox64 u-boot")
    parser.add_argument("shim", type=Path, help="公开 BootShim.S 编译的原始 192 字节头")
    args = parser.parse_args()
    compiled = environment(args.firmware)
    direct = environment(args.direct, preview=False) if args.direct else None
    if direct:
        assert direct["bootcmd"] == "run menucmd; run boot_linux; reset"
    assert compiled["button_cmd_0_name"] == "Volume Down"
    assert compiled["button_cmd_0"] == "run menucmd"
    assert compiled["bootcmd"] == "run sheng_boot_entry"
    assert "=run sheng_recovery_entries;" in compiled["bootmenu_4"]
    sandbox = args.sandbox.resolve()
    payload_env = environment(args.payload_firmware) if args.payload_firmware else compiled
    print("ARGV", shlex.join(sys.orig_argv))
    print("V4 commands only; sandbox64 executes synthetic FD fixtures")
    if not args.payload_firmware:
        print("No payload firmware supplied, reusing Preview commands")
    for path in (args.firmware, args.payload_firmware, args.direct, args.shim, sandbox,
                 sandbox.with_name("u-boot.dtb"), sandbox.with_name("u-boot-old-fd"),
                 *(sandbox.with_name(f"u-boot-initrd-{mib}") for mib in RD_END),
                 *(sandbox.with_name(f"fixture-{mib}.img") for mib in RD_END)):
        if path:
            with path.open("rb") as stream:
                print("SHA256", hashlib.file_digest(stream, "sha256").hexdigest(), path)
    converter = runpy.run_path(str(Path(__file__).with_name("prepare-unixnu-uboot.py")))
    shim = bytearray(args.shim.read_bytes())
    assert hashlib.sha256(shim).hexdigest() == converter["SHIM_SHA256"]
    struct.pack_into("<QQQ", shim, 8, 0, 0x3000c0, 8)
    fixtures = runpy.run_path(str(Path(__file__).with_name("test-prepare-unixnu-uboot.py")))
    image = bytes(shim) + fixtures["synthetic_fv"]()
    digest = hashlib.sha256(image).digest()

    with TemporaryDirectory(prefix="unixnu-test-") as temp:
        root = Path(temp)
        medium, tree, script = root / "test.img", root / "abl.dtb", root / "env.txt"
        other = root / "other.img"
        untouched = disk(other, UNIXNU, None, None, label="other-esp")
        original = hashlib.sha256(other.read_bytes()).digest()

        def case(name, request, expected, *, blob=image, sha=digest, dts=DTS, target=None,
                 remaining=b"", charger=False, clear=None, release=True, reset=True, before="true",
                 attrs="-bs", entry=False, maintenance=False, ui=b"EFI", esp=True,
                 reuse=False, readback=True, fault=None, gpt=None, text=False, sector=512, ufs=None,
                 report=None, rd=None, mib=208, reject_layout=False):
            # 复用镜像时仍启动全新的 sandbox 进程，保留 FAT 而丢弃所有易失变量。
            pinned = rd is not None and rd not in ("empty", "stray")
            rd_sandbox = sandbox.with_name("u-boot-old-fd" if rd == "old FD" else f"u-boot-initrd-{mib}")
            fixture = sandbox.with_name(f"fixture-{mib}.img")
            if pinned and rd != "old FD":
                blob = bytes(shim) + fixtures["synthetic_fv"](reserve=True)
                sha = hashlib.sha256(blob).digest()
            fat = f"{medium}@@1048576" if reuse else disk(
                medium, request, blob, sha, ui, esp, sector=sector, mib=240 if pinned else 64)
            if rd in ("ok", "old FD", "corrupt", "fake BPB", "short", "oversized"):
                source = fixture
                if rd not in ("ok", "old FD"):
                    source = root / "bad.img"
                    run("cp", "--sparse=always", fixture, source)
                    with source.open("r+b") as stream:
                        if rd == "corrupt":
                            stream.seek(-1, 2)
                            stream.write(b"X")
                        elif rd == "fake BPB":
                            stream.seek(32)
                            stream.write(struct.pack("<I", 1))
                        else:
                            stream.truncate(fixture.stat().st_size + (512 if rd == "oversized" else -512))
                run("mcopy", "-i", fat, source, RD_PATH)
            if rd in ("empty", "stray", "zero"):
                run("mcopy", "-i", fat, "-", RD_PATH, input=b"X" if rd == "stray" else b"")
            if rd == "directory":
                run("mmd", "-i", fat, RD_PATH)
            second = other
            if ufs is not None:
                second = root / "ufs.img"
                disk(second, None, None, None, esp=ufs in ("second ESP", "other ESP"), sector=4096)
                esp_fault = {"ESP slot": "stale", "ESP CRC": "crc only"}.get(ufs, "")
                ufs_table(medium, 96 if esp_fault else 32, esp_fault, True)
                ufs_table(second, 95 if ufs == "unaligned" else 96, "" if esp_fault else ufs)
                second_hash = hashlib.sha256(second.read_bytes()).digest()
                first_hash = hashlib.sha256(medium.read_bytes()).digest()
            if gpt:
                if gpt in ("duplicate device", "damaged second GPT"):
                    second = root / "duplicate.img"
                    disk(second, ANDROID, None, None)
                    if gpt == "damaged second GPT":
                        damage_gpt(second, "both CRCs")
                else:
                    damage_gpt(medium, gpt)
                snapshots = [hashlib.sha256(path.read_bytes()).digest() for path in (medium, second)]
            if fault == "directory":
                run("mmd", "-i", fat, NEXT)
            if fault == "old log":
                run("mcopy", "-i", fat, "-", REPORT, input=b"preserve")
            if fault == "log directory":
                run("mmd", "-i", fat, REPORT)
            if fault == "large loader":
                run("mcopy", "-o", "-i", fat, "-", "::/EFI/BOOT/BOOTAA64.EFI", input=bytes(0x400001))
            if fault == "unreadable":
                # SHENG 指向分区外的簇。实际 FAT 遍历必须报告读错，不能解释为文件不存在。
                with medium.open("r+b") as f:
                    data = f.read()
                    entry = data.index(b"SHENG      \x10", 1048576)
                    f.seek(entry + 20)
                    f.write(b"\x03\x00")
                snapshot = hashlib.sha256(medium.read_bytes()).digest()
            env = dict(direct if text else payload_env if pinned else compiled)
            # 仅替换硬件接口和不可返回的调用。验证消费顺序及实际 FDT 副本。
            env.update(sheng_loader_quiet="true", scriptaddr="4000000", serial_gadget="true", android_console_visible="true",
                       android_console_quiet="true", bootargs="stale", sheng_next="unixnu",
                       android_release_usb="echo ROUTE_RELEASE" if release else "false",
                       kernel_addr_r="5000000", menucmd="echo ROUTE_MENU", boot_linux="echo ROUTE_LINUX",
                       boot_android_a="echo ROUTE_ANDROID", sheng_charger_boot=str(int(charger)))
            env["preboot"] = env["preboot"].replace('button "Volume Down"', "true" if maintenance else "false")
            env["boot_linux_fallback"] = env["boot_linux_fallback"].replace(
                "bootefi ${kernel_addr_r}", "echo ROUTE_LEGACY")
            if not text:
                env["sheng_boot_ui"] = env["sheng_boot_ui"].replace(
                    "bootefi ${kernel_addr_r}", "run mock_ui")
                env["sheng_recovery_entries"] = env["sheng_recovery_entries"].replace(
                    "bootefi ${kernel_addr_r}", "echo ROUTE_RECOVERY")
            if fault == "recovery":
                env["menucmd"] = "run sheng_recovery_entries"
            if fault == "scan":
                env["preboot"] = env["preboot"].replace("true && sheng_esp select", "false && sheng_esp select")
            env["mock_ui"] = "echo ROUTE_UI; bootefi hello"
            if clear:
                env["sheng_clear_next"] = clear + " && " + env["sheng_clear_next"].split(" && ", 2)[2]
            tree.write_bytes(b"")
            # sandbox host save 仅覆盖写入长度，不会截去上一棵较大树的尾部。
            for saved in ("observed.dtb", "source.dtb", "copy.dtb"):
                (root / saved).unlink(missing_ok=True)
            if dts:
                tree.write_bytes(run("dtc", "-q", "-I", "dts", "-O", "dtb", input=dts.encode()))
                env["prevbl_fdt_addr"] = "3000000"
            booti = "booti 0xa8000000 ${unixnu_ramdisk} 0xb4000000"
            # 各尺寸都执行真实 booti，只有最终进入内核的动作由 sandbox 返回。
            arg = f"0xbfd00000:{mib * 1024**2:#x}" if pinned else "-"
            env["verify_booti"] = (
                'test -z "${bootargs}${sheng_next}" && test "${fdt_high}" = 0xffffffffffffffff && '
                'test "${initrd_high}" = 0xffffffffffffffff && '
                'fatsize host ${android_esp_dev}:${android_esp_part} /SHENG/NEXT.ENV && '
                'itest.q ${filesize} -eq 0 && '
                f'test "${{unixnu_ramdisk}}" = {arg} && {booti} && '
                f'host save hostfs - b4000000 {root}/copy.dtb 200000 && '
                f'host save hostfs - 3000000 {root}/source.dtb {tree.stat().st_size:x} && echo ROUTE_BOOTI')
            if not text:
                env["boot_unixnu_uefi"] = env["boot_unixnu_uefi"].replace(
                    booti, "run verify_booti").replace("reset;", "echo ROUTE_RETURN;")
            stage = "sheng_stage_android_next" if text else "sheng_stage_next"
            if text:
                env["bootcmd"] = env["bootcmd"].removesuffix("; reset")
            env[stage] = env[stage].replace(
                "reset;", "echo ROUTE_RESET; exit;" if reset else "echo ROUTE_RESET;")
            if not readback:
                env[stage] = env[stage].replace("run sheng_owned_next", "false", 1)
            if fault == "pending":
                env["sheng_consume_next"] = env["sheng_consume_next"].replace("sheng_handoff pending", "false")
            if fault == "read":
                env["sheng_read_next"] = "false"
            if fault == "clear readback":
                env["sheng_clear_next"] = env["sheng_clear_next"].replace("sheng_esp pending", "false")
            if fault == "write":
                env[stage] = re.sub("fatwrite [^;]+;", "false;", env[stage])
                env["sheng_clear_next"] = "echo ROUTE_UNOWNED"
            if fault == "changed":
                env[stage] = env[stage].replace(
                    "setenv sheng_expected ${sheng_next}", "setenv sheng_expected android-a")
            if fault == "power":
                env[stage] = env[stage].replace(
                    "if run sheng_owned_next;", "echo ROUTE_POWER; exit; if run sheng_owned_next;")
            script.write_text("".join(f"{k}={v}\n" for k, v in env.items()))
            commands = [f"host bind 0 {medium} {sector}", f"host bind 1 {second} {4096 if ufs is not None else 512}",
                        f"host load hostfs - 4000000 {script}", "env import -t 4000000 ${filesize}"]
            if dts:
                commands.append(f"host load hostfs - 3000000 {tree}")
            if fault == "busy":
                commands.append(f"host load hostfs - a7100000 {tree}")
            if fault == "heap busy":
                commands.append(f"host load hostfs - bac00000 {tree}")
            if rd == "busy":
                commands.append(f"host load hostfs - cccff000 {tree}")
            untouched_rd = pinned and (reject_layout or rd not in ("ok", "corrupt", "fake BPB"))
            if untouched_rd:
                commands.append("mw.l bfd00000 55667788 1")
            commands.extend(["mw.l b4000000 decafbad 1", before])
            if request == DIAG or reject_layout:
                commands.extend(["mw.l a7100000 c001f00d 1", "mw.l a8000000 31415926 1"])
            commands.append("run preboot")
            if request == DIAG or reject_layout:
                commands.append("itest.l *0xa7100000 -eq 0xc001f00d && itest.l *0xa8000000 -eq 0x31415926 && echo NO_PROBE")
                if dts:
                    commands.append(f"host save hostfs - 3000000 {root}/observed.dtb {tree.stat().st_size:x}")
            check_copy = (request == DIAG or reject_layout or rd in ("blocked", "busy") or
                          (not rd and (dts != DTS or before != "true" or fault == "busy"))) and "BOOTI" not in expected
            if untouched_rd:
                commands.append("itest.l *0xbfd00000 -eq 0x55667788 && echo RD_INTACT")
            if check_copy:
                commands.append("itest.l *0xb4000000 -eq 0xdecafbad && echo COPY_INTACT")
            if fault == "other write":
                commands.append("fatwrite host 1:1 4000000 /SHENG/NEXT.ENV 0 && echo ROUTE_UNOWNED")
            if fault == "handles":
                commands.append("efidebug dh")
            if target:
                data = target.encode() if isinstance(target, str) else target
                commands.extend([f"setenv -e {attrs} -guid f14997e2-2327-432f-9f1c-115399fbe7a7 "
                                 f"ShengOneShotTarget =H{data.hex()}",
                                 "run bootcmd" if entry else "bootefi hello; run efi_handle_oneshot",
                                 "bootefi hello"])
            elif entry:
                commands.append("run bootcmd")
            commands.extend(['if test -n "${sheng_next}${sheng_oneshot_target}"; then echo ROUTE_STALE; fi',
                             "echo TEST_END"])
            process = subprocess.run([rd_sandbox if pinned else sandbox, "-d", "u-boot.dtb", "-c", "; ".join(commands)], cwd=sandbox.parent,
                                     env={**os.environ, "LC_ALL": "C"}, stdin=subprocess.DEVNULL,
                                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120 if pinned else 30)
            log = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", process.stdout.decode(errors="replace"))
            observed = re.findall(r"(?m)^ROUTE_([A-Z_]+)", log)
            assert process.returncode == 0 and "TEST_END" in log and "Unknown command" not in log, log
            if target:
                assert log.count("Hello, world!") == 2, log
            assert observed == expected, (name, expected, observed, log)
            if rd == "old FD":
                assert "FD lacks paired DXE Heap and Sheng Initrd descriptors" in log, log
            if untouched_rd:
                assert "RD_INTACT" in log, (name, log)
            if fault == "handles":
                # host bind 触发 POST_PROBE 时尚未 select。检查变量服务看到的实际句柄。
                count = 0 if gpt else 1
                assert log.count("Simple File System") == log.count("EFI System Partition") == count, log
                if count:
                    handle = log.split("(host-0.blk:1)", 1)[-1].replace("\r", "").split("\n\n", 1)[0]
                    assert "EFI System Partition" in handle and "Simple File System" in handle, log
            if check_copy:
                assert "COPY_INTACT" in log, (name, log)
            if request == DIAG or reject_layout:
                assert "NO_PROBE" in log and "entering booti" not in log, log
                if dts:
                    assert (root / "observed.dtb").read_bytes() == tree.read_bytes()
            if request == DIAG:
                if report:
                    data = run("mtype", "-i", fat, REPORT)
                    assert data.endswith(b"END UXFDT\n") and b"bootargs" not in data and b"stale" not in data
                    assert "UXFDT.TXT saved" in log and all(x in data for x in report), (data, log)
                    for line in data.decode().splitlines():
                        if line.startswith(("HEAP", "INITRD", "layout=")) or "BLOCK" in line:
                            print("UXFDT", name, line)
                elif fault == "old log":
                    assert run("mtype", "-i", fat, REPORT) == b"preserve"
                elif fault == "log directory":
                    assert re.search(rb"UXFDT\s+TXT\s+<DIR>", run("mdir", "-i", fat, "::/SHENG"))
                else:
                    assert b"UXFDT" not in run("mdir", "-i", fat, "::/SHENG")
            if gpt:
                assert [hashlib.sha256(path.read_bytes()).digest() for path in (medium, second)] == snapshots
            if ufs is not None:
                assert hashlib.sha256(second.read_bytes()).digest() == second_hash
                if remaining:
                    assert hashlib.sha256(medium.read_bytes()).digest() == first_hash
            if fault == "directory":
                assert re.search(rb"NEXT\s+ENV\s+<DIR>", run("mdir", "-i", fat, "::/SHENG"))
            elif fault == "unreadable":
                assert hashlib.sha256(medium.read_bytes()).digest() == snapshot
            else:
                assert run("mtype", "-i", fat, NEXT) == remaining, (name, log)
            if "BOOTI" in expected:
                assert log.count("sandbox: continuing") == 1, log
                assert (root / "source.dtb").read_bytes() == tree.read_bytes()
                copy = root / "copy.dtb"
                check_final_tree(name, tree, copy, mib if pinned else 0)
                for prop in ("/memory@80000000", "/reserved-memory/splash_region@b8000000"):
                    assert run("fdtget", "-tx", copy, prop, "reg") == run("fdtget", "-tx", tree, prop, "reg")
                if PSTORE in dts:
                    assert run("fdtget", "-tx", copy, "/reserved-memory/ramoops@0xa7000000", "reg") == b"0 a7000000 0 400000\n"
            print("PASS", name, f"rc={process.returncode}", flush=True)

        # 预置五项，保证新增 initrd 远在保留表前 64 字节之外。splash、堆、
        # 整个载荷保留窗及 RMTFS 首尾相邻，空版则使 /memory 恰止于堆尾。
        extra = "".join(f"/memreserve/ {0x82000000 + i * 0x100000:#x} 4096; " for i in range(5))
        for mib in (0, 176, 208):
            layout = RD_ABL if mib else ABL
            case(f"{mib} MiB through booti", UNIXNU, ["RELEASE", "BOOTI", "RETURN"],
                 dts=layout.replace("/dts-v1/;", "/dts-v1/; " + extra), sector=4096, ufs="stale",
                 rd="ok" if mib else "empty", mib=mib, entry=True)
            bounds = ((b"HEAP bab00000..bfd00000", f"INITRD bfd00000..{RD_END[mib]:x} reserve-end=ccd00000".encode(),
                       b"HEAP=PASS INITRD=PASS") if mib else
                      (b"HEAP bab00000..c7cc0000", b"INITRD none", b"HEAP=PASS INITRD=NONE"))
            case(f"{mib} MiB layout without load", DIAG, ["LEGACY"], entry=True,
                 dts=layout, rd="missing" if mib else None, mib=mib, report=(*bounds, b"layout=PASS"))

        def reject_window(name, layout, *reasons, mib=208, **opts):
            # 同一冲突分别用纯诊断和完整的、摘要正确的配套卷验证。后者必须在
            # FDT 副本、Image 和载荷首字被改写之前返回，不能借缺文件回退。
            case("diagnose " + name, DIAG, ["LEGACY"], dts=layout, entry=True, mib=mib,
                 rd="missing" if mib else None, report=(*reasons, b"layout=BLOCK"), **opts)
            case("refuse " + name, UNIXNU, ["LEGACY"], dts=layout, entry=True, mib=mib,
                 rd="ok" if mib else "empty", reject_layout=True, **opts)

        def reg(layout, start, size=1):
            return layout.replace("0x90000000 0 0x100000", f"{start:#x} 0 {size:#x}")

        for mib, layout, end in ((0, ABL, 0xc7cc0000), (208, RD_ABL, 0xbfd00000)):
            label = f"{mib} MiB heap"
            reject_window(label + " last byte", reg(layout, end - 1), b"HEAP=BLOCK",
                          f"reg {end - 1:x} +1 BLOCK".encode(), mib=mib)
            reject_window(label + " memreserve", layout.replace(
                "/dts-v1/;", "/dts-v1/; /memreserve/ 0xbab00000 4096;"),
                b"memreserve bab00000 +1000 BLOCK", b"HEAP=BLOCK", mib=mib)
            reject_window(label + " LMB", layout, b"LMB used bac00000", b"HEAP=BLOCK",
                          b"RAM/LMB BLOCK", mib=mib, fault="heap busy")
            reject_window(label + " source tree", layout, b"BLOCK source overlap", b"HEAP=BLOCK",
                          mib=mib, before="cp.b 3000000 bab00000 1000; setenv prevbl_fdt_addr bab00000")
        reject_window("DRAM bank ends inside heap", ABL, b"bank 0 +c7cbffff", b"HEAP=BLOCK",
                      b"RAM/LMB BLOCK", mib=0, before="test_short_bank")
        reject_window("empty heap lacks memory", ABL.replace("0x47cc0000", "0x47cbffff"),
                      b"HEAP=0 INITRD=1", b"HEAP=BLOCK", mib=0)
        # 独立覆盖整卷，恰好缺少堆的最后一个字节。
        reject_window("payload heap lacks memory",
                      RD_ABL.replace("0x57000000>", "0x3fcfffff>, <0 0xbfd00000 0 0xd000000>"),
                      b"HEAP=0 INITRD=1", b"HEAP=BLOCK INITRD=UNVERIFIED")
        reject_window("heap and initrd crossing", reg(RD_ABL, 0xbfc00001, 0x100000),
                      b"HEAP=BLOCK INITRD=BLOCK")
        reject_window("initrd first byte", reg(RD_ABL, 0xbfd00000),
                      b"reg bfd00000 +1 BLOCK", b"HEAP=UNVERIFIED INITRD=BLOCK")
        reject_window("176 MiB reserved tail", reg(RD_ABL, 0xcad00000),
                      b"reg cad00000 +1 BLOCK", b"INITRD=BLOCK", mib=176)
        reject_window("initrd last byte", reg(RD_ABL, 0xcccfffff),
                      b"reg cccfffff +1 BLOCK", b"INITRD=BLOCK")
        case("initrd LMB collision", DIAG, ["LEGACY"], entry=True, rd="busy",
             dts=RD_ABL, report=(b"RAM/LMB BLOCK", b"layout=BLOCK"))
        for fault in ("old FD", "missing", "directory", "zero", "short", "oversized", "fake BPB", "corrupt", "busy"):
            case("payload refuses " + fault, UNIXNU, ["LEGACY"], dts=RD_ABL, entry=True, rd=fault)
        for desc, layout in (
            ("short bank", ABL),
            ("memreserve", RD_ABL.replace("/dts-v1/;", "/dts-v1/; /memreserve/ 0xbfd00000 4096;")),
            ("secure pool", RD_ABL.replace("0 0 0 0xffffffff", "0 0xbfd00000 0 0xd000000")),
        ):
            case("initrd refuses " + desc, UNIXNU, ["LEGACY"], dts=layout, entry=True, rd="blocked")
        case("initrd refuses source overlap", UNIXNU, ["LEGACY"], entry=True, dts=RD_ABL, rd="blocked",
             before="cp.b 3000000 c0000000 1000; setenv prevbl_fdt_addr c0000000")
        case("zero-byte probe retained", UNIXNU, ["RELEASE", "BOOTI", "RETURN"], rd="empty")
        case("probe refuses unbound payload", UNIXNU, ["LEGACY"], rd="stray", entry=True)

        evidence = (b"prevbl_fdt_addr=3000000", b"LMB used", b"layout=PASS", b"dynamic",
                    b"PERSISTENT_LOG_OVERWRITE", b"demura_region_0", b"placeholder")
        case("diagnose live ABL on UFS", DIAG, ["LEGACY"], dts=ABL, sector=4096, ufs="stale",
             entry=True, report=evidence)
        case("diagnostic never replays", None, ["UI", "LINUX"], reuse=True, sector=4096, entry=True)
        case("diagnose without probe", DIAG, ["LEGACY"], dts=ABL, blob=None, sha=None, entry=True, report=evidence)
        case("diagnose missing source", DIAG, ["LEGACY"], dts=None, entry=True,
             report=(b"BLOCK source header", b"layout=BLOCK"))
        case("diagnose LMB collision", DIAG, ["LEGACY"], dts=ABL, entry=True, fault="busy",
             report=(b"RAM/LMB BLOCK", b"layout=BLOCK", b"ramoops@0xa7000000"))
        case("diagnose reserved collision", DIAG, ["LEGACY"], entry=True,
             dts=ABL.replace("0x90000000", "0xa7500000"), report=(b"reg a7500000", b"layout=BLOCK"))
        case("diagnose blocked by maintenance", DIAG, ["MENU"], entry=True, maintenance=True)
        case("diagnose blocked by charger", DIAG, ["LEGACY"], entry=True, charger=True, remaining=DIAG)
        case("diagnose blocked by failed clear", DIAG, ["LEGACY"], entry=True, clear="false", remaining=DIAG)
        case("diagnose blocked by CRC only", DIAG, ["MENU", "LINUX"], entry=True,
             sector=4096, ufs="crc only", remaining=DIAG)
        case("diagnose blocked by duplicate ESP", DIAG, ["MENU", "LINUX"], entry=True,
             gpt="duplicate device", remaining=DIAG)
        case("diagnose preserves prior report", DIAG, ["LEGACY"], entry=True, fault="old log")
        case("diagnose preserves directory", DIAG, ["LEGACY"], entry=True, fault="log directory")
        case("diagnose refuses oversized fallback", DIAG, [], entry=True, dts=ABL,
             report=evidence, fault="large loader")
        case("diagnostic has no EFI route", b"", [], target="unixnu-fdt")
        case("diagnostic refuses NUL", DIAG + b"\0", ["LEGACY"], entry=True)
        case("diagnostic refuses extra target", DIAG + UNIXNU, ["LEGACY"], entry=True)
        if direct:
            case("Direct consumes diagnostic without logging", DIAG, ["MENU", "LINUX"], text=True, entry=True)
        case("ABL dynamic and exact pstore", UNIXNU, ["RELEASE", "BOOTI", "RETURN"], dts=ABL)
        case("ABL handoff on UFS ESP 31", UNIXNU, ["RELEASE", "BOOTI", "RETURN"],
             dts=ABL, entry=True, sector=4096, ufs="stale")
        case("LMB cannot be waived by pstore", UNIXNU, [], dts=ABL, fault="busy")
        case("pstore memreserve still rejected", UNIXNU, [],
             dts=ABL.replace("/dts-v1/;", "/dts-v1/; /memreserve/ 0xa7000000 0x400000;"))
        for desc, value in (
            ("alignment", "reusable; alignment = <0 0x200000>;"),
            ("empty", ""),
            ("no-map", "no-map; reusable; alignment = <0 0x400000>;"),
            ("flag", "reusable = <1>; alignment = <0 0x400000>;"),
            ("fixed", "reg = <0 0xa7100000 0 0x1000>;"),
        ):
            case("reject OEM VM " + desc, UNIXNU, [],
                 dts=ABL.replace("reusable; alignment = <0 0x400000>;", value))
        for name, bad in (
            ("unknown empty", "unknown {};"),
            ("unknown dynamic", "unknown { size = <0 0x1000>; };"),
            ("dynamic zero", "sp_region { size = <0 0>; };"),
            ("dynamic short", "sp_region { size = <0x1000>; };"),
            ("dynamic alignment", POOL.replace("0x400000>", "0x300000>")),
            ("pool truncated", POOL.replace("0 0 0 0xffffffff", "0 0 0")),
            ("pool wraps", POOL.replace("0 0 0 0xffffffff", "0xffffffff 0xfffff000 0 0x1000")),
            ("pool pinned to FD", POOL.replace("0x4000000", "0x1000").replace("0 0 0 0xffffffff", "0 0xa8000000 0 0x1000")),
            ("bad demura", "demura_region_0 { reg = <0 0xa7100000 0 0>; };"),
            ("wrong name", PSTORE.replace("ramoops@", "tz@")),
            ("wrong compatible", PSTORE.replace('"ramoops"', '"qcom,hyp", "ramoops"')),
            ("short pstore", PSTORE.replace("0x400000>", "0x300000>")),
            ("shifted pstore", PSTORE.replace("0 0xa7000000", "0 0xa7100000")),
            ("pstore no-map", PSTORE.replace("reg =", "no-map; reg =")),
            ("pstore multiple", PSTORE.replace("0x400000>", "0x400000>, <0 0x90000000 0 0x1000>")),
            ("duplicate pstore", PSTORE + PSTORE.replace("@0x", "@")),
        ):
            case("reject " + name, UNIXNU, [], dts=DTS.replace("ranges;", "ranges;" + bad))
        for name in ("tz", "hyp", "pil", "qseecom_region", "framebuffer", "unknown"):
            case("pstore plus " + name, UNIXNU, [],
                 dts=ABL.replace("spare@90000000", name + "@a7100000").replace("0x90000000", "0xa7100000"))
        for mirror in ("", "slot", "stale", "set_active"):
            case("UFS 32/96 " + (mirror or "equal"), ANDROID, ["ANDROID"], sector=4096, ufs=mirror)
        for bad in ("ESP slot", "ESP CRC", "other ESP", "unaligned", "primary CRC", "header", "GUID", "LBA",
                    "crc only", "orphan", "hidden suffix", "unused",
                    "other name", "other byte", "mirror name", "second ESP", "overlap", "bounds"):
            case("UFS reject " + bad, ANDROID, [], remaining=ANDROID, sector=4096, ufs=bad)
        case("4K ESP stages", b"", ["RESET"], sector=4096, target="unixnu", remaining=UNIXNU)
        case("4K ESP consumes", None, ["RELEASE", "BOOTI", "RETURN"], sector=4096, reuse=True)
        case("recovery independent of UI", UNIXNU, ["RECOVERY"], maintenance=True, entry=True, fault="recovery")
        case("unreadable marker directory", UNIXNU, ["LEGACY"], entry=True, fault="unreadable")
        case("failed SCSI scan", UNIXNU, ["MENU", "LINUX"], entry=True, fault="scan", remaining=UNIXNU)
        case("refuse other FAT writes", b"", [], fault="other write")
        case("EFI publishes only verified ESP", b"", [], fault="handles")
        case("EFI withholds ambiguous ESP", UNIXNU, [], fault="handles", gpt="duplicate device", remaining=UNIXNU)
        case("top-level UI returns UniXNU", b"", ["UI", "RESET"], entry=True, target="unixnu", remaining=UNIXNU)
        case("same ESP on next boot", None, ["RELEASE", "BOOTI", "RETURN"], reuse=True, entry=True)
        case("third boot cannot replay", None, ["UI", "LINUX"], reuse=True, entry=True)
        case("stage without payload", b"", ["UI", "RESET"], entry=True, blob=None,
             target="unixnu", remaining=UNIXNU)
        case("probe removed before preboot", None, ["LEGACY"], reuse=True, entry=True)
        case("missing probe cannot loop", None, ["UI", "LINUX"], reuse=True, entry=True)
        case("stage readback failed", b"", ["UI", "LEGACY"], entry=True, target="unixnu", readback=False)
        case("unconsumed Android marker preserved", ANDROID, ["LEGACY"], target="unixnu",
             clear="false", remaining=ANDROID)
        for fault in ("pending", "read"):
            case("first " + fault + " fails with existing request", ANDROID, ["LEGACY"],
                 target="unixnu", fault=fault, remaining=ANDROID)
        case("write failure never clears", b"", ["LEGACY"], target="unixnu", fault="write")
        case("different owner never cleared", b"", ["LEGACY"], target="unixnu", fault="changed", remaining=UNIXNU)
        case("power loss after marker write", b"", ["POWER"], target="unixnu", fault="power", remaining=UNIXNU)
        case("restart after write", None, ["RELEASE", "BOOTI", "RETURN"], entry=True, reuse=True)
        case("no replay after recovery", None, ["UI", "LINUX"], entry=True, reuse=True)
        case("clear readback failed", UNIXNU, ["LEGACY"], fault="clear readback", entry=True)
        case("restart after unconfirmed clear", None, ["UI", "LINUX"], entry=True, reuse=True)
        case("marker is a directory", None, ["LEGACY"], fault="directory", entry=True)
        if direct:
            case("Direct text entry", b"", ["MENU", "LINUX"], text=True, entry=True)
            case("Direct rejects UniXNU variable", b"", [], text=True, target="unixnu")
            case("Direct consumes unsupported marker safely", UNIXNU, ["MENU", "LINUX"], text=True, entry=True)
            case("Direct Android remains available", ANDROID, ["ANDROID"], text=True)
            case("Direct charger bypass", UNIXNU, ["LEGACY"], text=True, entry=True, charger=True, remaining=UNIXNU)
        case("top-level UI returns Android", b"", ["UI", "RESET"], entry=True, target="android-a", remaining=ANDROID)
        case("Android on next boot", None, ["ANDROID"], reuse=True)
        case("explicit UI", b"sheng_next=boot-ui\n", ["UI", "LINUX"], entry=True)
        case("missing UI retains text menu", b"", ["MENU", "LINUX"], entry=True, ui=None)
        case("oversized UI", b"", ["MENU", "LINUX"], entry=True, ui=bytes(0x400001))
        case("maintenance overrides pending target", UNIXNU, ["MENU"], entry=True, maintenance=True)
        case("maintenance without request", b"", ["MENU"], entry=True, maintenance=True)
        case("wrong GPT type disables writes", UNIXNU, ["MENU", "LINUX"], entry=True, esp=False, remaining=UNIXNU)
        for fault in ("overlap", "duplicate name", "duplicate UUID", "null PARTUUID",
                      "outside usable range", "backup mismatch", "backup CRC", "duplicate device", "damaged second GPT"):
            case("refuse GPT " + fault, UNIXNU, ["MENU", "LINUX"], gpt=fault, entry=True, remaining=UNIXNU)
        case("charger skips UI and keeps request", UNIXNU, ["LEGACY"], entry=True, charger=True, remaining=UNIXNU)
        case("failed clear skips UI", UNIXNU, ["LEGACY"], entry=True, clear="false", remaining=UNIXNU)
        case("EFI stages exact UniXNU request", None, ["RESET"], target="unixnu", remaining=UNIXNU)
        case("UTF-16 EFI request", b"", ["RESET"], target="unixnu".encode("utf-16le"), remaining=UNIXNU)
        for mode in ("fastboot", "recovery"):
            case("no unverified reset " + mode, b"", [], target=mode)
            case("reject runtime " + mode, b"", [], target=mode, attrs="-bs -rt")
        case("reject runtime request", b"", [], target="unixnu", attrs="-bs -rt")
        case("reject invalid EFI suffix", b"", [], target=b"unixnu\0extra")
        case("preboot releases ACM before booti", UNIXNU, ["RELEASE", "BOOTI", "RETURN"])
        case("empty marker, stale environment", b"", [])
        case("charger bypass", UNIXNU, ["LEGACY"], charger=True, remaining=UNIXNU, target="unixnu")
        case("reset unexpectedly returns", None, ["RESET", "LEGACY"], target="unixnu", reset=False)
        case("EFI stages Android", None, ["RESET"], target="android-a", remaining=ANDROID)
        case("Android shim", ANDROID, ["ANDROID"])
        case("legacy Android export", ANDROID + b"\0", ["ANDROID"])
        for suffix in (b"\0", b"bootcmd=echo ROUTE_BAD\n", UNIXNU, b"x" * 256):
            case(f"invalid suffix {len(suffix)}", UNIXNU + suffix, [])
        case("unknown target", b"sheng_next=shell\n", [])
        case("FAT write error", UNIXNU, [], clear="false", remaining=UNIXNU)
        case("FAT false success", UNIXNU, [], clear="true", remaining=UNIXNU)
        case("no ABL tree", UNIXNU, [], dts=None)
        case("source header crosses RAM end", UNIXNU, [], before="setenv prevbl_fdt_addr dffffff8")
        case("source wraps", UNIXNU, [], before="setenv prevbl_fdt_addr fffffffffffffff8")
        case("source body crosses RAM end", UNIXNU, [],
             before="cp.b 3000000 dfffffc0 40; setenv prevbl_fdt_addr dfffffc0")
        case("source too large", UNIXNU, [], before="mw.b 3000004 01 1")
        case("truncated source", UNIXNU, [], before="mw.l 3000004 0 1")
        case("header only", UNIXNU, [], before="mw.l 3000004 28000000 1")
        case("empty memory", UNIXNU, [], dts=DTS.replace("0x47cc0000", "0"))
        case("wrong splash", UNIXNU, [], dts=DTS.replace("0xb8000000", "0xb7000000"))
        case("missing ranges", UNIXNU, [], dts=DTS.replace("ranges;", ""))
        case("partial ranges", UNIXNU, [], dts=DTS.replace("ranges;", "ranges = [01];"))
        case("implicit root cells", UNIXNU, [], dts=DTS.replace("#address-cells = <2>;", "", 1))
        case("implicit reservation cells", UNIXNU, [], dts=DTS.replace("        #address-cells = <2>;", ""))
        case("invalid size cells", UNIXNU, [], dts=DTS.replace("        #size-cells = <2>;", "        #size-cells = <1>;"))
        case("empty reservation reg", UNIXNU, [], dts=DTS.replace("reg = <0 0x90000000 0 0x100000>", "reg"))
        case("ambiguous reservation", UNIXNU, [], dts=DTS.replace("spare@90000000 {", "spare@90000000 { size = <0 4096>;"))
        case("reservation wraps", UNIXNU, [], dts=DTS.replace("0 0x90000000", "0xffffffff 0xfffff000"))
        case("reserved SEC heap", UNIXNU, [], dts=DTS.replace("/dts-v1/;", "/dts-v1/; /memreserve/ 0xa7500000 4096;"))
        case("translated reservation", UNIXNU, [], dts=DTS.replace("ranges;",
             "ranges = <0 0x90000000 0 0xa7100000 0 0x100000>, <0 0xb8000000 0 0xb8000000 0 0x2b00000>;"))
        case("dynamic reservation", UNIXNU, [],
             dts=DTS.replace("reg = <0 0x90000000 0 0x100000>", "size = <0 0x100000>"))
        case("zero reservation", UNIXNU, [], dts=DTS.replace("0x100000>", "0>"))
        case("bad reservation cells", UNIXNU, [], dts=DTS.replace("0x90000000 0 0x100000", "0x90000000 0"))
        for start in ("0xa7100000", "0xa8000000", "0xb4000000"):
            case("reservation " + start, UNIXNU, [], dts=DTS.replace("0x90000000", start))
        case("after EFI init", UNIXNU, [], before="efidebug boot dump")
        case("missing payload", UNIXNU, ["LEGACY"], entry=True, blob=None)
        case("truncated payload", UNIXNU, ["LEGACY"], entry=True, blob=image[:-1])
        case("oversized payload", UNIXNU, ["LEGACY"], entry=True, blob=image + b"x")
        case("extra digest byte", UNIXNU, ["LEGACY"], entry=True, sha=digest + b"x")
        case("missing checksum", UNIXNU, ["LEGACY"], entry=True, sha=None)
        case("wrong checksum", UNIXNU, ["LEGACY"], entry=True, sha=bytes(32))
        bad = bytes(shim) + bytes(0x300000)
        case("wrong FV header", UNIXNU, ["LEGACY"], entry=True, blob=bad, sha=hashlib.sha256(bad).digest())
        bad = image[:-1] + bytes([image[-1] ^ 1])
        case("modified FD body with matching sidecar", UNIXNU, ["LEGACY"], entry=True,
             blob=bad, sha=hashlib.sha256(bad).digest())
        for offset in (48, 50, 55, 56, 60, 64, 68):
            fv = fixtures["synthetic_fv"](offset if offset != 50 else None)
            if offset == 50:
                fv[50] ^= 1
            bad = bytes(shim) + fv
            case(f"bad FV field {offset} with matching digest", UNIXNU, ["LEGACY"], entry=True,
                 blob=bad, sha=hashlib.sha256(bad).digest())
        bad = bytes(len(image))
        case("wrong shim despite matching checksum", UNIXNU, ["LEGACY"], entry=True,
             blob=bad, sha=hashlib.sha256(bad).digest())
        case("ACM release fails", UNIXNU, ["LEGACY"], entry=True, release=False)
        assert run("mtype", "-i", untouched, NEXT) == UNIXNU
        assert hashlib.sha256(other.read_bytes()).digest() == original


if __name__ == "__main__":
    main()
