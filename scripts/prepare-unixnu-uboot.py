#!/usr/bin/env python3
"""离线拆分 sheng UniXNU v0，独立绑定 FD 与可选 FAT32 载荷，不生成启动请求。"""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib


PAGE = 4096
FD_BASE = 0xA7100000
FD_SIZE = 0x300000
SHIM_SIZE = 0xC0
IMAGE_SIZE = SHIM_SIZE + FD_SIZE
MAX_BOOT = 8 * 1024 * 1024
RD_BASE = 0xBFD00000
RD_CAP = 208 * 1024 * 1024
MAX_INPUT = MAX_BOOT + RD_CAP
# uefi-sheng 66421cb BootShim.S，固定入口、复制长度和指令中的 FD_BASE。
SHIM_SHA256 = "f7ee5e091c70ece86710bcc99256974a66b41134b5b07d77ceea2cfa9f758d16"
OUTPUTS = ("UNIXNU-UEFI.bin", "UNIXNU-UEFI.dtb", "UNIXNU-INITRD.img")


def check_tree(tree):
    if (not 40 <= len(tree) <= 2**20 or tree[:4] != b"\xd0\x0d\xfe\xed"
            or struct.unpack_from(">I", tree, 4)[0] != len(tree)):
        raise ValueError("gzip 后缺少单棵完整设备树")
    # 附带树只供离线审计。交接时必须另取 ABL 实际传入的树。
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "appended.dtb"
        path.write_bytes(tree)
        try:
            subprocess.run(["dtc", "-q", "-I", "dtb", "-O", "dtb", path],
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, check=True)
            raw = subprocess.check_output(
                ["fdtget", "-tbx", path, "/", "compatible"], stderr=subprocess.PIPE)
        except subprocess.CalledProcessError as exc:
            raise ValueError("设备树结构或 compatible 无效") from exc
        # 字符串输出会把 NUL 和字符串内的空格都变成分隔符。
        compatible = bytes(int(item, 16) for item in raw.split())
        if compatible != b"xiaomi,sheng\0qcom,sm8550\0":
            raise ValueError("设备树不是 sheng")


def check_payload(fd, rd, pin):
    if not rd:
        if pin is not None:
            raise ValueError("已指定 initrd 摘要，不能退回空探针")
        return
    if not 32 * 1024**2 <= len(rd) <= RD_CAP or len(rd) % 512:
        raise ValueError("initrd 须为 32..208 MiB 且按 512 字节对齐")
    if hashlib.sha256(rd).hexdigest() != pin:
        raise ValueError("initrd 与独立构建记录中的 SHA-256 不符")
    # 旧 FD 将此窗口发布为可分配内存，不能用 FDT 保留表替代 SEC 描述符。
    layout = (struct.pack("<32sQQ5I4x", b"DXE Heap", 0xbab00000, 0x5200000, 1, 0, 0x703c07, 7, 1)
              + struct.pack("<32sQQ5I4x", b"Sheng Initrd", RD_BASE, RD_CAP, 1, 5, 0x703c07, 0, 1))
    pos = fd.find(layout)
    if pos < 0 or pos % 8:
        raise ValueError("FD 未为 initrd 保留 sheng SEC 窗口")
    sector, cluster, reserved, fats, root, total16 = struct.unpack_from("<HBHBHH", rd, 11)
    total, table = struct.unpack_from("<II", rd, 32)
    if (rd[0] not in (0xeb, 0xe9) or rd[510:512] != b"\x55\xaa" or rd[82:90] != b"FAT32   " or sector != 512
            or not cluster or cluster & (cluster - 1) or not reserved or fats not in (1, 2)
            or root or total16 or rd[22:24] != b"\0\0" or total != len(rd) // sector
            or not table or reserved + fats * table >= total):
        raise ValueError("FAT32 BPB 与 initrd 长度或格式不符")
    clusters = (total - reserved - fats * table) // cluster
    if clusters < 65525 or table * sector // 4 < clusters + 2:
        raise ValueError("FAT32 簇数或分配表长度无效")


def split_image(data, fd_sha256, initrd_sha256=None, payload_file=None):
    if not PAGE <= len(data) <= MAX_INPUT or data[:8] != b"ANDROID!":
        raise ValueError("输入不是受支持大小的 Android boot 镜像")
    size, addr, rd, _, second, _, tags, page, version, _ = struct.unpack_from("<10I", data, 8)
    if (version, page, addr, tags) != (0, PAGE, 0x8000, 0x1E00000) or second:
        raise ValueError("只接受 sheng v0，无 second stage")
    end = PAGE + size
    start = (end + PAGE - 1) // PAGE * PAGE
    if (not size or start > MAX_BOOT or rd > RD_CAP
            or len(data) != start + (rd + PAGE - 1) // PAGE * PAGE
            or any(data[end:start]) or any(data[start + rd:])):
        raise ValueError("内核、ramdisk 长度、页填充或镜像尾部无效")
    if rd and payload_file is not None:
        raise ValueError("内嵌 ramdisk 与外部 payload 不能同时指定")

    decoder = zlib.decompressobj(16 + zlib.MAX_WBITS)
    try:
        payload = decoder.decompress(data[PAGE:end], IMAGE_SIZE + 1)
    except zlib.error as exc:
        raise ValueError("BootShim gzip 校验失败") from exc
    if not decoder.eof or len(payload) != IMAGE_SIZE:
        raise ValueError("gzip 不完整或解压长度不符")
    if (payload[56:60] != b"ARM\x64" or
            struct.unpack_from("<3Q", payload, 8) != (FD_BASE, IMAGE_SIZE, 0)):
        raise ValueError("原始 ARM64 Image 头不匹配或已经转换")
    if hashlib.sha256(payload[:SHIM_SIZE]).hexdigest() != SHIM_SHA256:
        raise ValueError("BootShim 指令与已审计版本不匹配")
    fd = payload[SHIM_SIZE:]
    # 与 sheng_handoff fv 同步，仅接受 sheng.fdf 的单组 4 KiB 块映射。
    if (struct.unpack_from("<Q4s", fd, 32) != (FD_SIZE, b"_FVH")
            or struct.unpack_from("<H5xB4I", fd, 48) != (72, 2, FD_SIZE // PAGE, PAGE, 0, 0)
            or sum(struct.unpack_from("<36H", fd)) & 0xffff):
        raise ValueError("固件卷头、块映射或校验和不匹配")
    if hashlib.sha256(fd).hexdigest() != fd_sha256:
        raise ValueError("完整 FD 与独立构建记录中的 SHA-256 不符")
    check_tree(decoder.unused_data)

    # 只修改 booti 的定位规则，入口仍由 ADR 找到紧随其后的固件卷。
    image = bytearray(payload)
    struct.pack_into("<Q", image, 8, 0)
    struct.pack_into("<Q", image, 24, 8)
    initrd = data[start:start + rd] if payload_file is None else payload_file
    check_payload(fd, initrd, initrd_sha256)
    return bytes(image), decoder.unused_data, initrd


def read_bounded(path, limit):
    if not path.is_file() or path.stat().st_size > limit:
        raise ValueError("输入必须是限长的本地普通文件")
    with path.open("rb") as stream:
        return stream.read(limit + 1)


def prepare(source, output, fd_sha256, initrd_sha256=None, payload=None):
    data = read_bounded(source, MAX_INPUT)
    external = read_bounded(payload, RD_CAP) if payload is not None else None
    if external == b"":
        raise ValueError("外部 payload 不能为空")
    parts = split_image(data, fd_sha256, initrd_sha256, external)
    files = dict(zip(OUTPUTS, parts))
    files["UNIXNU-UEFI.sha256"] = hashlib.sha256(parts[0]).digest()
    report = {
        "bootimg_sha256": hashlib.sha256(data).hexdigest(),
        "fd_sha256": hashlib.sha256(parts[0][SHIM_SIZE:]).hexdigest(),
        "fd_base": hex(FD_BASE), "fd_size": FD_SIZE, "shim_size": SHIM_SIZE,
        "load_address": "0xa8000000", "text_offset": 0, "flags": 8,
        "files": {},
    }
    if parts[2]:
        report.update(initrd_start=hex(RD_BASE), initrd_end=hex(RD_BASE + len(parts[2])),
                      initrd_sha256=initrd_sha256, initrd_bytes=len(parts[2]))
    # 新目录防止误覆写旧产物、输入文件或目录中的符号链接。
    output.mkdir(mode=0o700, parents=True, exist_ok=False)
    for name, content in files.items():
        with (output / name).open("xb") as stream:
            stream.write(content)
        report["files"][name] = {"bytes": len(content), "sha256": hashlib.sha256(content).hexdigest()}
    summary = json.dumps(report, indent=2)
    (output / "unixnu-uboot.json").write_text(summary + "\n", encoding="utf-8")
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bootimg", type=Path)
    parser.add_argument("output_dir", type=Path, help="新的本地输出目录")
    parser.add_argument("--fd-sha256", required=True, help="独立可信构建清单中 3 MiB FD 的小写 SHA-256")
    parser.add_argument("--initrd-sha256", help="非空载荷必须提供独立可信清单中 FAT32 卷的小写 SHA-256")
    parser.add_argument("--payload", type=Path, help="仅当 v0 无内嵌 ramdisk 时，指定单独的 payload.img")
    args = parser.parse_args()
    try:
        print(prepare(args.bootimg, args.output_dir, args.fd_sha256, args.initrd_sha256, args.payload))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
