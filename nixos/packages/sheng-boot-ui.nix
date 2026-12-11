# ---
# Module: Sheng UEFI M2 Graphical Boot UI Package
# Description: Builds the high-DPI touch-friendly graphical UEFI boot shell (sheng-boot-ui.efi) with partial GOP Blt rendering.
# Scope: Package
# Notes:
# - Deployed under /EFI/sheng/sheng-boot-ui.efi with manifest.sha256; never replaces /EFI/BOOT/BOOTAA64.EFI.
# - Never invokes SetMode(), ClearScreen(), or ConOut->OutputString(); uses zero external runtime dependencies and pure integer math (zero FP/NEON).
# ---
{
  callPackage,
}:
let
  mkShengEfiApp = callPackage ./mk-sheng-efi-app.nix { };
in
mkShengEfiApp {
  pname = "sheng-boot-ui";
  version = "0.1.0";
  efiFileName = "sheng-boot-ui.efi";
  sources = [
    ./sheng-efi-apps/src/sheng_input.c
    ./sheng-efi-apps/src/sheng_bls.c
    ./sheng-efi-apps/src/sheng_gfx.c
    ./sheng-efi-apps/src/sheng_ui.c
    ./sheng-efi-apps/src/sheng_boot_ui.c
  ];
  extraCheck = ''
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
assert b"Sheng Boot" in data, "missing Sheng Boot UI heading"
' "$efi_out"
  '';
}
