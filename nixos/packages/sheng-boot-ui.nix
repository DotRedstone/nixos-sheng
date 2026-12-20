# ---
# Module: Sheng UEFI MD3 Expressive Harmony Boot UI Package
# Description: 构建含预栅格化 Inter 字体与图标的 Harmony EFI 引导菜单。
# Scope: Package
# Notes:
# - Bakes Inter.ttc 8-bit coverage masks and 4x supersampled interface icons at build time with zero runtime dependencies.
# - Deployed under /EFI/sheng/sheng-boot-ui.efi with manifest.sha256; never replaces /EFI/BOOT/BOOTAA64.EFI.
# - Never invokes SetMode(), ClearScreen(), or ConOut->OutputString(); enforces pure integer AArch64 codegen (zero FP/NEON) and non-recursive memcpy/memset.
# ---
{
  buildPackages,
  callPackage,
  unixnu ? false,
  theme ? "dusk",
}:
assert builtins.elem theme [ "dusk" "mist" "steel" ];
let
  mkShengEfiApp = callPackage ./mk-sheng-efi-app.nix { };
  # 将可选适配器限定在显式构建的应用内，标准 EFI 沿用原始源码。
  srcdir = if unixnu then buildPackages.applyPatches {
    name = "sheng-efi-apps-unixnu";
    src = ./sheng-efi-apps;
    patches = [ ../patches/unixnu/0002-sheng-optional-efi.patch ];
  } else ./sheng-efi-apps;
  assetPython = buildPackages.python3.withPackages (ps: [ ps.pillow ps.fonttools ]);
in
mkShengEfiApp {
  pname = "sheng-boot-ui";
  version = "0.2.0";
  efiFileName = "sheng-boot-ui.efi";
  includeDirs = [ (srcdir + "/include") ];
  extraOutputs = if unixnu then [ "preview" ] else [ ];
  sources = [
    (srcdir + "/src/sheng_input.c")
    (srcdir + "/src/sheng_bls.c")
    (srcdir + "/src/sheng_gfx.c")
    (srcdir + "/src/sheng_ui.c")
    (srcdir + "/src/sheng_boot_ui.c")
  ];
  extraNativeBuildInputs = [ assetPython ];
  preBuild = ''
    ${assetPython}/bin/python3 ${srcdir}/tools/build_ui_assets.py \
      ${buildPackages.inter}/share/fonts/truetype/Inter.ttc \
      "$work/gen-include/sheng_ui_assets.h" "${theme}"
  '';
  extraCheck = ''
    srcdir=${srcdir}
    hostcc=${buildPackages.stdenv.cc}/bin/cc
    flags=(-std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar -fno-builtin
           "-I$work/gen-include" "-I$srcdir/include")
    painters=("$srcdir"/src/{sheng_ui,sheng_gfx,sheng_bls}.c)
    boot=("$srcdir"/src/{sheng_input,sheng_boot_ui}.c)
    "$hostcc" "''${flags[@]}" "$srcdir/tools/preview_boot_ui.c" "''${painters[@]}" -o "$work/preview"
    "$work/preview" "$work/main.ppm" "$work/android.ppm" "$work/generations.ppm"
    for scenario in one four five six eight; do
      "$work/preview" "$work/$scenario.ppm" - - 3048 2032 "--$scenario"
    done
    ${if unixnu then ''
    "$work/preview" - - "$work/generations.ppm" 3048 2032 --harmony - 1 \
      "$work/fastboot.ppm" "$work/recovery.ppm" "$work/restart.ppm" "$work/power-off.ppm" "$work/launch.ppm"
    "$work/preview" "$work/three.ppm" "$work/focus.ppm" "$work/versions.ppm" 3048 2032 --unixnu "$work/press.ppm"
    mkdir -p "$preview"
    ${assetPython}/bin/python3 - "$work" "$preview" <<'PY'
from pathlib import Path
import hashlib
import sys
from PIL import Image
work, output = map(Path, sys.argv[1:])
# 原生分辨率 Harmony 基线只比较 RGB 字节，避免 PNG 编码差异。
baseline = {
    "main": "ed66b82ac4122ba4853ce7bd6c5b22afd9de7616030345f249aaea9d9b123a8e",
    "three": "84c378d6a1463aa805c693a7c8a7348ceec00effca4e7f47215c03b3604f81d2",
    "focus": "8b08268d73a2022db690bcf56de00c83554774342d26cee7bdcb51b592b07e7d",
    "generations": "8f3a5e4de1651b6e43bb5af8c8414dba286354aebb8f1fac1906ec9e92f8035a",
}
for name in ("one", "main", "three", "four", "five", "six", "eight", "focus", "press",
             "generations", "fastboot", "recovery", "restart", "power-off", "launch"):
    with Image.open(work / f"{name}.ppm") as frame:
        assert frame.size == (3048, 2032)
        if "${theme}" == "dusk" and name in baseline:
            assert hashlib.sha256(frame.tobytes()).hexdigest() == baseline[name], name
        frame.save(output / f"boot-ui-{name}.png")
PY
    '' else ""}
    "$work/preview" "$work/main.ppm" "$work/android.ppm" "$work/generations.ppm" 640 360 --long-catalog
    "$work/preview" "$work/community.ppm" - - 640 360 --debian-android
    "$hostcc" "''${flags[@]}" "$srcdir/tools/test_boot_ui.c" "''${painters[@]}" "''${boot[@]}" \
      -Wl,--wrap=sheng_input_wait_ex,--wrap=sheng_ui_build_cards,--wrap=sheng_bls_load_catalog_from_esp \
      -o "$work/input-check"
    "$work/input-check"
    "$hostcc" "''${flags[@]}" "$srcdir/tools/test_bls_catalog.c" "''${painters[@]}" "''${boot[@]}" -o "$work/bls-check"
    "$work/bls-check"

    test "$(stat -c %s "$efi_out")" -lt 4194304
    "$work/preview" - - - 360 640 --long-catalog - 12
    # Assert zero FP/NEON instructions in generated AArch64 disassembly.
    python3 - "$work/disasm.txt" <<'PYTHON'
import re
import sys
from pathlib import Path
insns = re.findall(r"(?m)^\s*[0-9a-f]+:\s+[0-9a-f]{8}\s+(.+)$", Path(sys.argv[1]).read_text())
assert insns, "no AArch64 instructions decoded"
bad = [x for x in insns if re.search(r"^f[a-z]+\b|\b[vqdshb][0-9]+\b", x)]
assert not bad, f"Unexpected FP/NEON instructions: {bad[:5]}"
print(f"{len(insns)} AArch64 instructions, 0 FP/NEON")
PYTHON
    # Assert required UEFI handoff contracts and UI strings are present.
    python3 -c '
import pathlib, sys
data = pathlib.Path(sys.argv[1]).read_bytes()
assert "ShengOneShotTarget".encode("utf-16le") in data, "missing ShengOneShotTarget variable name"
assert "LoaderEntryOneShot".encode("utf-16le") in data, "missing LoaderEntryOneShot variable name"
assert "\\EFI\\BOOT\\BOOTAA64.EFI".encode("utf-16le") in data, "missing BOOTAA64.EFI chainload path"
assert b"sheng_next=android-a\n" in data, "missing nested NEXT.ENV Android A fallback payload"
assert b"Android" in data and b"NixOS" in data, "missing launch action"
assert b"Generation " in data and b"Default" in data, "missing generation menu"
for label in (b"Fastboot", b"Recovery", b"Restart", b"Power Off", b"Cancel", b"Confirm"):
    assert label in data, label
' "$efi_out"
  '';
}
