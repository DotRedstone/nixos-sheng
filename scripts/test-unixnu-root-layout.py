#!/usr/bin/env python3
"""在内存 GPT 上比较原版 ShengUfs 和临时改名的根定位逻辑，不接触块设备。"""

import argparse
import hashlib
from pathlib import Path
import shlex
import struct
import subprocess
from tempfile import TemporaryDirectory
import zlib


# 只向解析器提供主表和两个合成的候选首块。禁止访问其他 LBA。
HARNESS = r"""
#define OPENSSL_SUPPRESS_DEPRECATED
#include <openssl/sha.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cassert>
#include "RootDiagnostics.h"
static UfsRootDiagnostics gRootDiagnostic;
constexpr unsigned kDataMax = 131072;
constexpr int kIOReturnSuccess = 0;
static uint8_t disk[4][4096];
static uint64_t last;
static int hostRead4k(uint8_t lun, uint64_t lba, uint32_t count, void *buf)
{
    assert(!lun && count == 1);
    assert(lba == 1 || lba == 2 || lba == 8 || lba == 64);
    last = lba;
    memcpy(buf, disk[lba == 64 ? 3 : lba == 8 ? 2 : lba - 1], 4096);
    return 0;
}
#include "RootLayout.h"
int main()
{
    assert(fread(disk, 1, sizeof(disk), stdin) == sizeof(disk));
    RootLayout root = {};
    const char *why = nullptr;
    bool found = findRootLayout(&root, &why);
    printf("%llu %d %u\n", (unsigned long long)last, int(found), root.windows);
}
"""


def fixture(label="unixnu", *, extra="", end=95, bad_crc=False, corrupt=False):
    parts = [("userdata", 8, 39), ("linux", 40, 63), ("linux-boot", 96, 111), (label, 64, end)]
    if extra:
        parts.append((extra, 112, 119))
    entries = bytearray(4096)
    for i, (name, first, last) in enumerate(parts):
        struct.pack_into("<16s16sQQQ72s", entries, i * 128, b"type", bytes([i + 1]),
                         first, last, 0, name.encode("utf-16le"))
    header = bytearray(4096)
    struct.pack_into("<8sIIIIQQQQ16sQIII", header, 0, b"EFI PART", 0x10000, 92, 0, 0,
                     1, 127, 6, 121, b"synthetic", 2, 32, 128, zlib.crc32(entries))
    struct.pack_into("<I", header, 16, zlib.crc32(header[:92]) ^ bad_crc)
    manifest = bytearray(4096)
    struct.pack_into("<8sIIQ32sQQII", manifest, 0, b"SHNGROOT", 1, 1, 8192, b"OS", 4096, 4096, 512, 1)
    manifest[4064:] = hashlib.sha256(manifest[:4064]).digest()
    manifest[4064] ^= corrupt
    return header + entries + bytes(4096) + manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path, help="本地 ShengUfs af14068 源码目录")
    args = parser.parse_args()
    source = (args.driver / "RootLayout.h").read_text()
    old = 'static const char wanted[] = "userdata";'
    if source.count(old) != 1:
        parser.error("上游定位代码已变化，请重新审计")
    flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "libcrypto"], text=True))
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        test = root / "check"
        (root / "test.cpp").write_text(HARNESS)
        for variant in ("userdata", "unixnu"):
            (root / "RootLayout.h").write_text(source.replace(old, old.replace("userdata", variant)))
            subprocess.run(["c++", "-std=c++17", "-I", args.driver, root / "test.cpp", "-o", test, *flags],
                           check=True)

            def check(data, expected):
                result = subprocess.check_output([test], input=data)
                assert tuple(map(int, result.split())) == expected, (variant, result, expected)

            if variant == "userdata":
                check(fixture(), (8, 1, 0))
            else:
                check(fixture(), (64, 1, 1))
                check(fixture(corrupt=True), (64, 1, 0))
                check(fixture("other"), (2, 0, 0))
                check(fixture("unixnu2"), (2, 0, 0))
                check(fixture(extra="unixnu"), (2, 0, 0))
                check(fixture(end=96), (2, 0, 0))
                check(fixture(bad_crc=True), (1, 0, 0))
            print("PASS", variant)


if __name__ == "__main__":
    main()
