#!/usr/bin/env python3
"""Run the compiled Sheng boot environment in sandbox64 against GPT/FAT files."""

import argparse
import os
import re
import struct
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory


ENV_KEYS = (
    "preboot", "sheng_consume_next", "sheng_clear_next", "sheng_dispatch_next",
    "sheng_boot_entry", "sheng_boot_ui", "efi_handle_oneshot", "boot_linux",
    "boot_linux_fallback", "sheng_load_legacy", "sheng_loader_quiet", "sheng_recovery_entries",
    "menucmd", "bootcmd", "button_cmd_0",
    "sheng_stage_android_next",
)
UI_REQUEST = b"sheng_next=boot-ui\n"
OFFSET = 2048 * 512
NEXT = "::/SHENG/NEXT.ENV"


def run(*args, **kwargs):
    return subprocess.run(args, check=True, capture_output=True, **kwargs).stdout


def image_environment(path):
    data = path.read_bytes()
    assert data[:8] == b"ANDROID!" and struct.unpack_from("<I", data, 40)[0] == 4
    size = struct.unpack_from("<I", data, 8)[0]
    entries = data[4096:4096 + size].split(b"\0")
    commands = {}
    for key in ENV_KEYS:
        prefix = f"{key}=".encode()
        matches = [entry[len(prefix):] for entry in entries if entry.startswith(prefix)]
        assert len(matches) == 1, (key, matches)
        commands[key] = matches[0].decode()
    return commands


def fat_image(path, label, request, preview):
    with path.open("wb") as image:
        image.truncate(66 * 1024**2)
    partition = f'label: gpt\n\nstart=2048,size=131072,type=uefi,name="{label}"\n'
    run("sfdisk", "--quiet", path, input=partition.encode())
    fat = f"{path}@@{OFFSET}"
    run("mformat", "-i", fat, "-F", "-T", "131072", "::")
    for directory in ("SHENG", "EFI", "EFI/BOOT", "EFI/sheng"):
        run("mmd", "-i", fat, f"::/{directory}")
    run("mcopy", "-i", fat, "-", "::/EFI/BOOT/BOOTAA64.EFI", input=b"legacy EFI fixture")
    if request is not None:
        run("mcopy", "-i", fat, "-", NEXT, input=request)
    if preview is not None:
        run("mcopy", "-i", fat, "-", "::/EFI/sheng/sheng-boot-ui.efi", input=preview)
    return fat


def execute(sandbox, directory, image, second, compiled, *, charger=False, rescue=False,
            preview_target="", legacy_target="", bootmgr_ok=False, clear=None,
            real_preview=False, commands=None):
    # Execute the real hush functions and FAT/GPT commands. Stub the hardware
    # interfaces, EFI exit hook, UI rendering and reset at their call sites.
    env = dict(compiled)
    assert env["preboot"].count("run serial_gadget; scsi scan") == 1
    env["preboot"] = env["preboot"].replace("run serial_gadget; scsi scan", "true")
    for name in env:
        env[name] = env[name].replace(" scsi ", " host ")
    env["menucmd"] = env["menucmd"].replace("bootmenu 15", "echo ROUTE_MENU")
    env["menucmd"] = env["menucmd"].replace("vidconsole,serial,usbacm", "serial")
    if not real_preview:
        env["sheng_boot_ui"] = env["sheng_boot_ui"].replace("bootefi ${kernel_addr_r}", "run test_preview")
    env["boot_linux_fallback"] = env["boot_linux_fallback"].replace("bootefi ${kernel_addr_r}", "run test_legacy")
    env["sheng_recovery_entries"] = env["sheng_recovery_entries"].replace("bootefi ${kernel_addr_r}",
                                                                          "echo ROUTE_RECOVERY_ENTRIES")
    env["boot_linux"] = env["boot_linux"].replace("vidconsole,serial,usbacm", "serial")
    env["boot_linux"] = env["boot_linux"].replace("bootefi bootmgr", "run test_bootmgr")
    env["sheng_stage_android_next"] = env["sheng_stage_android_next"].replace("reset;", "echo ROUTE_ANDROID_RESET; exit;")
    env["sheng_dispatch_next"] = env["sheng_dispatch_next"].replace("sheng_touch_probe --", "echo ROUTE_TOUCH --")
    if clear is not None:
        env["sheng_clear_next"] = clear + " && " + env["sheng_clear_next"].split(" && ", 1)[1]

    consumed = (
        "fatsize host ${android_esp_dev}:${android_esp_part} /SHENG/NEXT.ENV && "
        "itest ${filesize} -eq 0 && test -z \"${sheng_next}\""
    )
    ready_for_ui = ("if fatsize host ${android_esp_dev}:${android_esp_part} /SHENG/NEXT.ENV; then "
                    'itest ${filesize} -eq 0; else true; fi && test -z "${sheng_next}"')
    env.update(
        android_console_visible="true",
        android_console_quiet="true",
        boot_android_a=f"{consumed} && echo ROUTE_ANDROID",
        sheng_charger_boot="1" if charger else "0",
        scriptaddr="0x4000000",
        kernel_addr_r="0x5000000",
        test_preview=f"{ready_for_ui} && echo ROUTE_PREVIEW; setenv sheng_oneshot_target {preview_target}",
        test_legacy=f"echo ROUTE_LEGACY; setenv sheng_oneshot_target {legacy_target}",
        test_bootmgr="echo ROUTE_BOOTMGR; " + ("true" if bootmgr_ok else "false"),
    )
    env_file = directory / "test.env"
    env_file.write_text("\n".join(f"{name}={value}" for name, value in env.items()) + "\n")
    sequence = [f'host bind 0 "{image}"']
    if second is not None:
        sequence.append(f'host bind 1 "{second}"')
    sequence += [f'host load hostfs - 0x4000000 "{env_file}"', "env import -t ${fileaddr} ${filesize}", "run preboot"]
    if commands is not None:
        sequence += commands
    elif not charger:
        if rescue:
            sequence.append("run button_cmd_0")
        sequence.append("run bootcmd")
    sequence.append('if test -n "${sheng_next}${sheng_oneshot_target}"; then echo ROUTE_STALE; fi')
    sequence.append("echo TEST_END")
    result = subprocess.run(
        [sandbox, "-D", "-c", "; ".join(sequence)], cwd=sandbox.parent, text=True,
        stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=15,
        env={**os.environ, "LC_ALL": "C"},
    )
    assert result.returncode == 0 and "TEST_END" in result.stdout, result.stdout
    assert "Unknown command" not in result.stdout, result.stdout
    # EFI 初始化会探测终端尺寸，去掉串口控制序列再读取路径标记。
    clean = re.sub(r"\x1b(?:\[[0-?]*[ -/]*[@-~]|[78])", "", result.stdout)
    return re.findall(r"(?m)^ROUTE_([A-Z_]+)\b", clean), clean


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("sandbox", type=Path, help="sandbox64 u-boot binary")
    args = parser.parse_args()
    hello = args.sandbox.parent / "lib/efi_loader/helloworld.efi"
    env = image_environment(args.image)
    quiet_value = env["sheng_loader_quiet"].split(" LoaderConfigTimeout =H", 1)[1]
    assert bytes.fromhex(quiet_value).decode("utf-16-le") == "menu-disabled\0"
    force_value = env["sheng_recovery_entries"].split(" =H", 1)[1].split(";", 1)[0]
    assert bytes.fromhex(force_value).decode("utf-16-le") == "menu-force\0"
    with TemporaryDirectory(prefix="sheng-boot-ui-test-") as temp:
        directory = Path(temp)
        disk = directory / "boot.img"
        alternate = directory / "other.img"
        fat_image(alternate, "linux-boot", UI_REQUEST, b"preview on another disk")
        normal = ["BOOTMGR", "LEGACY"]
        preview = ["PREVIEW", *normal]

        def case(name, request, expected, remaining=None, app=b"preview fixture", log_contains=None, **kwargs):
            fat = fat_image(disk, "linux-boot", request, app)
            observed, log = execute(args.sandbox.resolve(), directory, disk, alternate, env, **kwargs)
            assert observed == expected, (name, expected, observed, log)
            if request is not None:
                assert run("mtype", "-i", fat, NEXT) == (b"" if remaining is None else remaining), (name, log)
            if log_contains is not None:
                assert log_contains in log, (name, log)
            print(f"PASS {name}")

        case("regular boot launches UI before the text menu", None, preview)
        case("empty request still launches UI by default", b"", ["PREVIEW", "BOOTMGR"],
             bootmgr_ok=True)
        case("charger leaves request pending and ignores EFI return target", UI_REQUEST, ["LEGACY"],
             remaining=UI_REQUEST, charger=True, legacy_target="android-a")
        case("missing preview stays on selected ESP", None, normal, app=None)
        case("empty preview file", UI_REQUEST, normal, app=b"")
        case("preview returns successfully without an action", UI_REQUEST, preview)
        case("loader rejects invalid EFI image and resumes normal boot", UI_REQUEST, normal,
             real_preview=True, log_contains="No UEFI binary known")
        case("real EFI application launches by default and can return", None, normal,
             app=hello.read_bytes(), real_preview=True, log_contains="Hello, world!")
        case("request imports only sheng_next", UI_REQUEST + b"bootcmd=echo ROUTE_INJECTED\n", preview)
        case("unknown request", b"sheng_next=unknown\nbootcmd=echo ROUTE_INJECTED\n", normal)
        case("256-byte request stays within the bound", UI_REQUEST + b"#" * (255 - len(UI_REQUEST)) + b"\n", preview)
        case("oversized request with valid prefix", UI_REQUEST + b"#" * 256 + b"\n", normal)
        case("failed FAT truncation", UI_REQUEST, normal, remaining=UI_REQUEST, clear="false")
        case("truncation reported successful but size is unchanged", UI_REQUEST, normal,
             remaining=UI_REQUEST, clear="true")
        case("rescue key runs the legacy menu before default UI", None, ["MENU", "MENU"], rescue=True)
        case("rescue key overrides an explicit UI request", UI_REQUEST, ["MENU", "MENU"], rescue=True)
        case("maintenance menu can open standard entries explicitly", None, ["RECOVERY_ENTRIES"],
             commands=["run sheng_recovery_entries"])
        case("charger without a request skips default UI", None, ["LEGACY"], charger=True)
        case("LINUX goes directly to legacy EFI with no fallback recursion", UI_REQUEST,
             ["PREVIEW", "LEGACY", "BOOTMGR"],
             preview_target="linux-fallback", legacy_target="linux-fallback", bootmgr_ok=True)
        case("obsolete MENU request continues to quiet fallback", UI_REQUEST, preview, preview_target="menu")
        case("Android EFI return stages one reset", UI_REQUEST,
             ["PREVIEW", "ANDROID_RESET", *normal], remaining=b"sheng_next=android-a\n\0",
             preview_target="android-a")
        android_request = run("mtype", "-i", f"{disk}@@{OFFSET}", NEXT)
        case("staged Android request runs once before EFI", android_request, ["ANDROID", *normal])
        routes, log = execute(args.sandbox.resolve(), directory, disk, alternate, env)
        assert routes == preview, log
        print("PASS next normal boot does not repeat Android")
        for request in (b"sheng_next=touch-probe\n", b"sheng_next=touch-fw\n"):
            case(request.decode().strip(), request, ["TOUCH", "BOOTMGR", "LEGACY", *normal])
        assert run("mtype", "-i", f"{alternate}@@{OFFSET}", NEXT) == UI_REQUEST


if __name__ == "__main__":
    main()
