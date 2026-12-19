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
}:
let
  mkShengEfiApp = callPackage ./mk-sheng-efi-app.nix { };
  assetPython = buildPackages.python3.withPackages (ps: [ ps.pillow ps.fonttools ]);
in
mkShengEfiApp {
  pname = "sheng-boot-ui";
  version = "0.2.0";
  efiFileName = "sheng-boot-ui.efi";
  sources = [
    ./sheng-efi-apps/src/sheng_input.c
    ./sheng-efi-apps/src/sheng_bls.c
    ./sheng-efi-apps/src/sheng_gfx.c
    ./sheng-efi-apps/src/sheng_ui.c
    ./sheng-efi-apps/src/sheng_boot_ui.c
  ];
  extraNativeBuildInputs = [ assetPython ];
  preBuild = ''
    ${assetPython}/bin/python3 ${./sheng-efi-apps/tools}/build_ui_assets.py \
      ${buildPackages.inter}/share/fonts/truetype/Inter.ttc \
      "$work/gen-include/sheng_ui_assets.h"
  '';
  extraCheck = ''
    srcdir=${./sheng-efi-apps}
    hostcc=${buildPackages.stdenv.cc}/bin/cc
    flags=(-std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar -fno-builtin
           "-I$work/gen-include" "-I$srcdir/include")
    painters=("$srcdir"/src/{sheng_ui,sheng_gfx,sheng_bls}.c)
    boot=("$srcdir"/src/{sheng_input,sheng_boot_ui}.c)
    "$hostcc" "''${flags[@]}" "$srcdir/tools/preview_boot_ui.c" "''${painters[@]}" -o "$work/preview"
    "$work/preview" "$work/main.ppm" "$work/android.ppm" "$work/generations.ppm"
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
