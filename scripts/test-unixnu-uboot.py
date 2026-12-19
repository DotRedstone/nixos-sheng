#!/usr/bin/env python3
"""在 sandbox64 运行 direct 固件中的 Hush 命令、sheng_handoff 和 GPT/FAT 操作。"""

import argparse
import hashlib
import os
from pathlib import Path
import re
import runpy
import struct
import subprocess
from tempfile import TemporaryDirectory


KEYS = ("preboot", "sheng_dispatch_next", "sheng_consume_next", "sheng_read_next",
        "sheng_clear_next", "sheng_stage_next", "efi_handle_oneshot", "boot_unixnu_uefi", "unixnu_load",
        "bootcmd", "sheng_boot_entry", "sheng_boot_ui", "boot_linux_fallback",
        "button_cmd_0", "button_cmd_0_name")
NEXT = "::/SHENG/NEXT.ENV"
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
    memory@80000000 { device_type = "memory"; reg = <0 0x80000000 0 0x40000000>; };
    reserved-memory {
        #address-cells = <2>;
        #size-cells = <2>;
        ranges;
        splash_region@b8000000 { reg = <0 0xb8000000 0 0x2b00000>; };
        spare@90000000 { reg = <0 0x90000000 0 0x100000>; };
    };
};
"""


def run(*cmd, **kwargs):
    return subprocess.run(cmd, check=True, capture_output=True, **kwargs).stdout


def environment(path):
    data = path.read_bytes()
    if data.startswith(b"ANDROID!"):
        assert struct.unpack_from("<I", data, 40)[0] == 4
        data = data[4096:4096 + struct.unpack_from("<I", data, 8)[0]]
    env = {}
    for key in KEYS:
        values = [item.split(b"=", 1)[1] for item in data.split(b"\0")
                  if item.startswith(key.encode() + b"=")]
        assert len(values) == 1, key
        env[key] = values[0].decode().replace("scsi scan", "true").replace(" scsi ", " host ")
    return env


def disk(path, request, image, digest, ui=b"EFI", esp=True, label="linux-boot"):
    with path.open("wb") as stream:
        stream.truncate(66 * 1024**2)
    kind = "uefi" if esp else "linux"
    layout = f'label: gpt\n\nstart=2048,size=131072,type={kind},name="{label}"\n'
    run("sfdisk", "--quiet", path, input=layout.encode())
    fat = f"{path}@@1048576"
    run("mformat", "-i", fat, "-F", "-T", "131072", "::")
    run("mmd", "-i", fat, "::/SHENG")
    run("mmd", "-i", fat, "::/EFI", "::/EFI/sheng", "::/EFI/BOOT")
    for name, content in (("::/EFI/sheng/sheng-boot-ui.efi", ui),
                          ("::/EFI/BOOT/BOOTAA64.EFI", b"manager"), (NEXT, request), ("::/SHENG/UNIXNU-UEFI.bin", image),
                          ("::/SHENG/UNIXNU-UEFI.sha256", digest)):
        if content is not None:
            run("mcopy", "-i", fat, "-", name, input=content)
    return fat


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="direct u-boot.bin 或 v4 包")
    parser.add_argument("sandbox", type=Path, help="含 sheng_handoff 的 sandbox64 u-boot")
    parser.add_argument("shim", type=Path, help="公开 BootShim.S 编译的原始 192 字节头")
    args = parser.parse_args()
    compiled = environment(args.firmware)
    assert compiled["button_cmd_0_name"] == "Volume Down"
    assert compiled["button_cmd_0"] == "run menucmd"
    assert compiled["bootcmd"] == "run sheng_boot_entry"
    sandbox = args.sandbox.resolve()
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
                 reuse=False, readback=True):
            # 复用镜像时仍启动全新的 sandbox 进程，保留 FAT 而丢弃所有易失变量。
            fat = f"{medium}@@1048576" if reuse else disk(medium, request, blob, sha, ui, esp)
            env = dict(compiled)
            # 仅替换硬件接口和不可返回的调用。验证消费顺序及实际 FDT 副本。
            env.update(scriptaddr="4000000", serial_gadget="true", android_console_visible="true",
                       android_console_quiet="true", bootargs="stale", sheng_next="unixnu",
                       android_release_usb="echo ROUTE_RELEASE" if release else "false",
                       kernel_addr_r="5000000", menucmd="echo ROUTE_MENU", boot_linux="echo ROUTE_LINUX",
                       boot_android_a="echo ROUTE_ANDROID", sheng_charger_boot=str(int(charger)))
            env["preboot"] = env["preboot"].replace('button "Volume Down"', "true" if maintenance else "false")
            env["boot_linux_fallback"] = env["boot_linux_fallback"].replace(
                "bootefi ${kernel_addr_r}", "echo ROUTE_LEGACY")
            env["sheng_boot_ui"] = env["sheng_boot_ui"].replace(
                "bootefi ${kernel_addr_r}", "run mock_ui")
            env["mock_ui"] = "echo ROUTE_UI; bootefi hello"
            if clear:
                env["sheng_clear_next"] = clear + " && " + env["sheng_clear_next"].split(" && ", 2)[2]
            tree.write_bytes(b"")
            if dts:
                tree.write_bytes(run("dtc", "-q", "-I", "dts", "-O", "dtb", input=dts.encode()))
                env["prevbl_fdt_addr"] = "3000000"
            env["mock_booti"] = (
                'test -z "${bootargs}${sheng_next}" && test "${fdt_high}" = 0xffffffffffffffff && '
                'fatsize host 0:1 /SHENG/NEXT.ENV && itest.q ${filesize} -eq 0 && '
                f'host save hostfs - b4000000 {root}/copy.dtb 1fd000 && '
                f'host save hostfs - 3000000 {root}/source.dtb {tree.stat().st_size:x} && echo ROUTE_BOOTI')
            env["boot_unixnu_uefi"] = env["boot_unixnu_uefi"].replace("booti 0xa8000000 - 0xb4000000", "run mock_booti")
            env["boot_unixnu_uefi"] = env["boot_unixnu_uefi"].replace("reset;", "echo ROUTE_RETURN;")
            env["sheng_stage_next"] = env["sheng_stage_next"].replace(
                "reset;", "echo ROUTE_RESET; exit;" if reset else "echo ROUTE_RESET;")
            if not readback:
                env["sheng_stage_next"] = env["sheng_stage_next"].replace("run sheng_read_next", "false")
            script.write_text("".join(f"{k}={v}\n" for k, v in env.items()))
            commands = [f"host bind 0 {medium}", f"host bind 1 {other}",
                        f"host load hostfs - 4000000 {script}", "env import -t 4000000 ${filesize}"]
            if dts:
                commands.append(f"host load hostfs - 3000000 {tree}")
            commands.extend([before, "run preboot"])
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
            process = subprocess.run([sandbox, "-D", "-c", "; ".join(commands)], cwd=sandbox.parent,
                                     env={**os.environ, "LC_ALL": "C"}, stdin=subprocess.DEVNULL,
                                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=15)
            log = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", process.stdout.decode(errors="replace"))
            observed = re.findall(r"(?m)^ROUTE_([A-Z_]+)", log)
            assert process.returncode == 0 and "TEST_END" in log and "Unknown command" not in log, log
            if target:
                assert log.count("Hello, world!") == 2, log
            assert observed == expected, (name, expected, observed, log)
            assert run("mtype", "-i", fat, NEXT) == remaining, (name, log)
            if "BOOTI" in expected:
                assert (root / "source.dtb").read_bytes() == tree.read_bytes()
                copy = root / "copy.dtb"
                assert run("fdtget", "-ts", copy, "/chosen", "bootargs") == b"\n"
                assert b"initrd" not in run("fdtget", "-p", copy, "/chosen")
                assert run("fdtget", "-tx", copy, "/memory@80000000", "reg") == b"0 80000000 0 40000000\n"
            print("PASS", name, flush=True)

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
        case("top-level UI returns Android", b"", ["UI", "RESET"], entry=True, target="android-a", remaining=ANDROID)
        case("Android on next boot", None, ["ANDROID"], reuse=True)
        case("explicit UI", b"sheng_next=boot-ui\n", ["UI", "LINUX"], entry=True)
        case("missing UI retains text menu", b"", ["MENU", "LINUX"], entry=True, ui=None)
        case("oversized UI", b"", ["MENU", "LINUX"], entry=True, ui=bytes(0x400001))
        case("maintenance overrides pending target", UNIXNU, ["MENU"], entry=True, maintenance=True)
        case("maintenance without request", b"", ["MENU"], entry=True, maintenance=True)
        case("wrong GPT type disables writes", UNIXNU, ["MENU", "LINUX"], entry=True, esp=False, remaining=UNIXNU)
        case("charger skips UI and keeps request", UNIXNU, ["LEGACY"], entry=True, charger=True, remaining=UNIXNU)
        case("failed clear skips UI", UNIXNU, ["LEGACY"], entry=True, clear="false", remaining=UNIXNU)
        case("EFI stages exact UniXNU request", None, ["RESET"], target="unixnu", remaining=UNIXNU)
        case("UTF-16 EFI request", b"", ["RESET"], target="unixnu".encode("utf-16le"), remaining=UNIXNU)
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
        case("source header crosses RAM end", UNIXNU, [], before="setenv prevbl_fdt_addr bffffff8")
        case("source wraps", UNIXNU, [], before="setenv prevbl_fdt_addr fffffffffffffff8")
        case("source body crosses RAM end", UNIXNU, [],
             before="cp.b 3000000 bfffffc0 40; setenv prevbl_fdt_addr bfffffc0")
        case("source too large", UNIXNU, [], before="mw.b 3000004 01 1")
        case("truncated source", UNIXNU, [], before="mw.l 3000004 0 1")
        case("empty memory", UNIXNU, [], dts=DTS.replace("0x40000000", "0"))
        case("wrong splash", UNIXNU, [], dts=DTS.replace("0xb8000000", "0xb7000000"))
        case("missing ranges", UNIXNU, [], dts=DTS.replace("ranges;", ""))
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
