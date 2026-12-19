# ---
# Module: Sheng UEFI M2 Graphical Boot UI Package
# Description: 构建含预栅格化 Inter 字体与图标的深色 Material 3 EFI 引导菜单。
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
}:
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
    ${assetPython}/bin/python3 ${./sheng-efi-apps/tools}/build_ui_assets.py \
      ${buildPackages.inter}/share/fonts/truetype/Inter.ttc \
      "$work/gen-include/sheng_ui_assets.h"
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
    ${if unixnu then ''
    # 5dc6ae5 的原生分辨率双系统基线，覆盖主画面、方向键焦点与世代页。
    (cd "$work" && sha256sum -c - <<'EOF'
67f69c208fe36f0d6312bb0bd016732f895c1992a5a82e7c33407d73f2239d85  main.ppm
e04e95ff3314ef63b607037983c36ad8a4d1667f6f60e41db8d45f0f8c9edc06  android.ppm
77f21b1eeb7841f8587ae5d187226d64e744b0a5e33a40174dd743a066ee7165  generations.ppm
EOF
    )
    "$work/preview" "$work/three.ppm" "$work/focus.ppm" "$work/versions.ppm" 3048 2032 --unixnu "$work/press.ppm"
    mkdir -p "$preview"
    ${assetPython}/bin/python3 - "$work" "$preview" <<'PY'
from pathlib import Path
import sys
from PIL import Image
work, output = map(Path, sys.argv[1:])
for name in ("main", "three", "focus", "press"):
    with Image.open(work / f"{name}.ppm") as frame:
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

    # Assert zero FP/NEON instructions in generated AArch64 disassembly.
    if cut -f2- "$work/disasm.txt" | grep -Eq '\b(v[0-9]+\.|q[0-9]+|d[0-9]+|s[0-9]+|fmov|fadd|fmul)\b'; then
      echo "Unexpected FP/NEON instruction in sheng-boot-ui.efi" >&2
      exit 1
    fi

    # Assert required UEFI handoff contracts and UI strings are present.
    python3 -c '
import pathlib, sys
data = pathlib.Path(sys.argv[1]).read_bytes()
assert "ShengOneShotTarget".encode("utf-16le") in data, "missing ShengOneShotTarget variable name"
assert "LoaderEntryOneShot".encode("utf-16le") in data, "missing LoaderEntryOneShot variable name"
assert "\\EFI\\BOOT\\BOOTAA64.EFI".encode("utf-16le") in data, "missing BOOTAA64.EFI chainload path"
assert b"sheng_next=android-a\n" in data, "missing nested NEXT.ENV Android A fallback payload"
assert b"Android" in data and b"NixOS" in data, "missing launch action"
assert b"Generations" in data, "missing generation menu"
' "$efi_out"
  '';
}
