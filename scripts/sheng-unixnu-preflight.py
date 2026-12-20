#!/usr/bin/env python3
"""只读检查 sheng 上游包，在新的宿主目录生成绑定清单与 ESP 文件。"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy
import struct
import subprocess
import tempfile
import tomllib


convert = runpy.run_path(str(Path(__file__).with_name("prepare-unixnu-uboot.py")))
MIB = 1 << 20
SIZES = (176 * MIB, 208 * MIB)
ESP_MIB = 1021
ESP_LBAS = (63745024, 64006911)
PIN = re.compile("[0-9a-f]{64}")
MANIFEST = "package.manifest.json"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def unique(items):
    obj = dict(items)
    if len(obj) != len(items):
        raise ValueError("manifest 存在重复键")
    return obj


def read(root, name, limit):
    path = root / name
    if path.is_symlink() or path.parent.is_symlink():
        raise ValueError(f"{name} 不接受符号链接")
    data = convert["read_bounded"](path, limit)
    if not data or len(data) > limit:
        raise ValueError(f"{name} 为空或长度越界")
    return data


def verify_record(outputs, name, data):
    record = outputs.get(name)
    if (not isinstance(record, dict) or type(record.get("bytes")) is not int
            or record["bytes"] != len(data) or record.get("sha256") != digest(data)):
        raise ValueError(f"{name} 与 manifest 不符")


def budget(size, free, used, slots):
    # 这两个快照均为估算值，不从宿主块设备推断平板布局。
    if slots != 32 or not 31 <= used <= slots:
        raise ValueError("sda GPT 必须符合 32 项且已使用 31 或 32 项的布局")
    if size not in SIZES or not 0 <= free <= ESP_MIB:
        raise ValueError("payload 须为 176/208 MiB，ESP 可用空间须在 0..1021 MiB")
    # 每个文件按 64 KiB 进位。另计 4 MiB EFI 上限和 1 MiB 目录余量，不抵扣旧文件。
    required = sum((n + 65535) // 65536 * 65536
                   for n in (size, convert["IMAGE_SIZE"], 32)) + 5 * MIB
    if free * MIB < required:
        raise ValueError("ESP 空间不足，禁止覆盖或自动清理旧世代")
    return {"label": "linux-boot", "partition": "sda31", "lba_bytes": 4096,
            "inclusive_lbas": ESP_LBAS, "filesystem_mib": ESP_MIB, "free_mib_input": free,
            "required_bytes": required, "remaining_bytes": free * MIB - required,
            "scenario_remaining_bytes": {str(n): n * MIB - required for n in (327, 700)},
            "type_guid": "c12a7328-f81f-11d2-ba4b-00a0c93ec93b", "live_verified": False,
            "sda_gpt": {"used": used, "capacity": slots, "remaining": slots - used, "new": 0}}


def check_map(image):
    # split_image 已核对 Heap/Initrd。进一步核对同一张 SEC 表两侧，排除旧 gap 并存。
    fd = image[convert["SHIM_SIZE"]:]
    names = [b"Kernel", b"DXE Heap", b"Sheng Initrd", b"DRAM gap 0xCCF80000",
             b"DRAM gap 0xE671D000", b"DRAM bank 1 low", b"DRAM bank 1 high"]
    areas = [(0xa8000000, 0x10000000), (0xbab00000, 0x5200000), (0xbfd00000, 0xd000000),
             (0xccf80000, 0xb080000), (0xe671d000, 0x190e3000),
             (0x880000000, 0x3b300000), (0x8c0000000, 0x140000000)]
    entries = b"".join(struct.pack("<32sQQ5I4x", name, base, length, 1, 5 if i in (0, 2) else 0,
                                   0x703c07, 0 if i in (0, 2) else 7, 1)
                       for i, (name, (base, length)) in enumerate(zip(names, areas)))
    if (fd.find(entries) < 0 or fd.find(entries) % 8 or fd.count(entries) != 1 or b"DRAM gap 0xC7CC0000\0" in fd
            or any(fd.count(n.ljust(32, b"\0")) != 1 for n in names[1:3])):
        raise ValueError("FD SEC MemoryMap 缺失、冲突或版本不匹配")
    return {n.decode(): [hex(base), hex(base + length)] for n, (base, length) in zip(names, areas)}


def fat_file(path, name, limit):
    with subprocess.Popen(["mtype", "-i", path, "::/EFI/UniXNU/" + name],
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) as proc:
        data = proc.stdout.read(limit + 1)
        if len(data) > limit:
            proc.kill()
            raise ValueError(f"卷内 {name} 超长")
        if proc.wait() or not data:
            raise ValueError(f"卷内 {name} 缺失或不可读")
        return data


def check_volume(path, rd, command_bytes):
    # mformat 在裸卷写入从 LBA 0 开始、长度向上取整到柱面的 FAT32 兼容项。
    # 这不是磁盘分区表。只接受单一同卷别名或全零表，拒绝另一个地址空间。
    track, heads = struct.unpack_from("<HH", rd, 24)
    cylinder = track * heads
    sectors = len(rd) // 512
    start, count = struct.unpack_from("<II", rd, 454)
    alias = (rd[446] in (0, 128) and rd[450] in (11, 12) and not start and not any(rd[462:510])
             and 1 <= track <= 63 and 1 <= heads <= 255
             and count in (sectors, (sectors + cylinder - 1) // cylinder * cylinder))
    if (any(rd[pos:pos+8] == b"EFI PART" for pos in (512, 4096, len(rd)-512, len(rd)-4096))
            or (any(rd[446:510]) and not alias) or any(rd[28:32])):
        raise ValueError("只允许裸 FAT32 卷，不接受 GPT/MBR 或非零隐藏扇区")
    if subprocess.run(["fsck.fat", "-n", path], stdout=subprocess.DEVNULL,
                      stderr=subprocess.DEVNULL, timeout=60).returncode:
        raise ValueError("FAT32 文件系统一致性检查失败")
    config = tomllib.loads(fat_file(path, "unixnu.toml", 65536).decode())
    boot, entries = config.get("boot"), config.get("entry")
    if (type(config.get("version")) is not int or config["version"] != 1
            or not isinstance(boot, dict) or boot.get("default") != "xnu"
            or not isinstance(entries, list) or not all(isinstance(e, dict) for e in entries)
            or config.get("driver") or config.get("kits") != {"autoload": False}):
        raise ValueError("需要 firmware loader 和默认 xnu 配置")
    xnu = [e for e in entries if e.get("id") == "xnu"]
    if (len(xnu) != 1 or xnu[0].get("type") != "xnu" or "confirm" in xnu[0]
            or xnu[0].get("path") != "Payloads/kernel.macho"):
        raise ValueError("默认 xnu 项缺失、重复或需要确认")
    args = xnu[0].get("args", "")
    if (not isinstance(args, str) or not args.isascii() or len(args) != command_bytes
            or not re.fullmatch(r"[A-Za-z0-9_.=,/ -]*", args) or "sheng-data-reset" in args):
        raise ValueError("默认启动参数与 manifest 不符或包含重置指令")
    kernel = fat_file(path, "Payloads/kernel.macho", len(rd))
    if len(kernel) < 32 or struct.unpack_from("<II", kernel) != (0xfeedfacf, 0x100000c):
        raise ValueError("卷内内核缺少 ARM64 Mach-O 头")
    adt = fat_file(path, "Payloads/kernel.macho.adt", len(rd))
    if "initrd" in xnu[0]:
        if xnu[0]["initrd"] != "Payloads/scratch-data.img":
            raise ValueError("不支持的卷内 initrd 路径")
        fat_file(path, "Payloads/scratch-data.img", len(rd))
    return {"payload_kernel_sha256": digest(kernel), "adt_sha256": digest(adt),
            "other_entries": len(entries) - 1,
            "storage_options": sorted({arg.partition("=")[0] for arg in args.split()
                                       if arg.startswith(("native-", "sheng-data-", "root="))})}


def package(root, output, fd_pin, rd_pin, free=327, used=31, slots=32, manifest_pin=None):
    if root.is_symlink() or not root.is_dir() or root.resolve() in output.resolve().parents:
        raise ValueError("需要独立的本地输入目录和包外输出目录")
    if output.exists() or output.is_symlink():
        raise ValueError("拒绝覆盖已有输出")
    raw = read(root, MANIFEST, MIB)
    if manifest_pin is not None and digest(raw) != manifest_pin:
        raise ValueError("manifest 与独立摘要不符")
    manifest = json.loads(raw.decode(), object_pairs_hook=unique)
    if not isinstance(manifest, dict) or manifest.get("device") != "sheng":
        raise ValueError("manifest 设备必须为 sheng")
    length = manifest.get("kernel_command_line_bytes")
    outputs = manifest.get("outputs")
    if type(length) is not int or not 0 <= length < 1000 or not isinstance(outputs, dict):
        raise ValueError("无效的 manifest 参数长度或 outputs")
    if "kernel.macho" in outputs:
        kernel = outputs["kernel.macho"]
        if (not isinstance(kernel, dict) or type(kernel.get("bytes")) is not int
                or not 0 < kernel["bytes"] <= max(SIZES)
                or not isinstance(kernel.get("sha256"), str) or not PIN.fullmatch(kernel["sha256"])):
            raise ValueError("manifest 中原内核记录无效")
    if not PIN.fullmatch(fd_pin) or not PIN.fullmatch(rd_pin):
        raise ValueError("需要独立的 FD 与 initrd SHA-256")
    source = read(root, "boot/boot.img", convert["MAX_INPUT"])
    payload = read(root, "payload/payload.img", max(SIZES))
    esp = budget(len(payload), free, used, slots)
    verify_record(outputs, "boot.img", source)
    verify_record(outputs, "payload.img", payload)
    if digest(payload) != rd_pin:
        raise ValueError("payload 与独立摘要不符")
    # 上游可能在写卷时打补丁。单独提供的原内核才与 manifest 的 kernel.macho 对比。
    original = root / "kernel/kernel.macho"
    if original.parent.is_symlink() or original.is_symlink():
        raise ValueError("不接受原内核符号链接")
    check_original = original.exists()
    if check_original:
        verify_record(outputs, "kernel.macho", read(root, "kernel/kernel.macho", max(SIZES)))
    embedded = len(source) >= 20 and bool(struct.unpack_from("<I", source, 16)[0])
    image, _, rd = convert["split_image"](source, fd_pin, rd_pin, None if embedded else payload)
    if rd != payload:
        raise ValueError("boot.img 内嵌卷与外部卷不一致")
    memory = check_map(image)
    files = {"esp/SHENG/UNIXNU-INITRD.img": rd, "esp/SHENG/UNIXNU-UEFI.bin": image,
             "esp/SHENG/UNIXNU-UEFI.sha256": hashlib.sha256(image).digest()}
    report = {"schema": 1, "device": "sheng", "status": "HOLD_FOR_STORAGE_REVIEW",
              "boot_sha256": digest(source), "manifest_sha256": digest(raw),
              "manifest_pinned": manifest_pin is not None, "embedded": embedded,
              "original_kernel_checked": check_original, "memory_map": memory, "esp": esp,
              "uboot_override": {"unixnuFdSha256": fd_pin, "unixnuInitrdSha256": rd_pin,
                                 "unixnuInitrdSize": len(rd)},
              "files": {name: {"bytes": len(data), "sha256": digest(data)} for name, data in files.items()}}
    # 用同一份已核对的字节检查 FAT 并交付，避免二次打开输入产生不一致。
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp) / "stage"
        (stage / "esp/SHENG").mkdir(parents=True)
        for name, data in files.items():
            (stage / name).write_bytes(data)
        report["volume"] = check_volume(stage / "esp/SHENG/UNIXNU-INITRD.img", rd, length)
        deployment = (json.dumps(report, indent=2, sort_keys=True) + "\n").encode()
        (stage / "deployment.json").write_bytes(deployment)
        files["deployment.json"] = deployment
        (stage / "SHA256SUMS").write_text("".join(f"{digest(v)}  {k}\n" for k, v in sorted(files.items())))
        output.mkdir(mode=0o700)
        try:
            stage.rename(output)
        except OSError:
            output.rmdir()
            raise
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("output", type=Path, help="新目录，父目录需存在")
    parser.add_argument("--fd-sha256", required=True)
    parser.add_argument("--initrd-sha256", required=True)
    parser.add_argument("--manifest-sha256")
    parser.add_argument("--esp-free-mib", type=int, default=327)
    parser.add_argument("--gpt-used", type=int, default=31)
    parser.add_argument("--gpt-entries", type=int, default=32)
    args = parser.parse_args()
    try:
        result = package(args.directory, args.output, args.fd_sha256, args.initrd_sha256,
                         args.esp_free_mib, args.gpt_used, args.gpt_entries, args.manifest_sha256)
    except (OSError, ValueError, subprocess.SubprocessError, RecursionError) as exc:
        parser.error(str(exc))
    print(result["status"], args.output / "deployment.json")


if __name__ == "__main__":
    main()
