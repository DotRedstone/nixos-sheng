# ---
# Module: Sheng UEFI M0 Probe Package
# Description: Builds the read-only M0 UEFI hardware probe binary (sheng-efi-probe.efi) for GOP, touch, button, and ResetSystem diagnostics.
# Scope: Package
# Notes:
# - Read-only probe deployed under /EFI/sheng/sheng-efi-probe.efi; never replaces /EFI/BOOT/BOOTAA64.EFI.
# - Never invokes SetMode() or ClearScreen().
# ---
{
  callPackage,
}:
let
  mkShengEfiApp = callPackage ./mk-sheng-efi-app.nix { };
in
mkShengEfiApp {
  pname = "sheng-efi-probe";
  version = "0.1.0";
  efiFileName = "sheng-efi-probe.efi";
  sources = [
    ./sheng-efi-apps/src/efi_util.c
    ./sheng-efi-apps/src/sheng_input.c
    ./sheng-efi-apps/src/sheng_efi_probe.c
  ];
  extraCheck = ''
    python3 -c '
import pathlib, sys
data = pathlib.Path(sys.argv[1]).read_bytes()
assert "Sheng UEFI Probe".encode("utf-16le") in data, "missing M0 probe banner"
assert "AbsolutePointer".encode("utf-16le") in data, "missing touch probe section"
assert "ResetSystem".encode("utf-16le") in data, "missing ResetSystem capability section"
' "$efi_out"
  '';
}
