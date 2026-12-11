# ---
# Module: Sheng UEFI M1 Android A Shim Package
# Description: Builds the M1 Android A direct-boot UEFI shim (android-a.efi) and its optional BLS entry for sheng-efi management.
# Scope: Package
# Notes:
# - Stages /SHENG/NEXT.ENV with exact "sheng_next=android-a\n" bytes and invokes ResetSystem(EfiResetCold).
# - Installed under /EFI/sheng/android-a.efi with optional /loader/entries/sheng-android-a.conf; does not alter default boot or offline charging.
# ---
{
  callPackage,
}:
let
  mkShengEfiApp = callPackage ./mk-sheng-efi-app.nix { };
in
mkShengEfiApp {
  pname = "sheng-android-a-efi";
  version = "0.1.0";
  efiFileName = "android-a.efi";
  sources = [
    ./sheng-efi-apps/src/efi_util.c
    ./sheng-efi-apps/src/android_a_shim.c
  ];
  blsEntry = {
    fileName = "sheng-android-a.conf";
    text = ''
      title Android A (Direct)
      sort-key sheng-android-a
      architecture aa64
      efi /EFI/sheng/android-a.efi
    '';
  };
  extraCheck = ''
    # Confirm the exact NEXT.ENV payload contract is embedded in the shim image.
    python3 -c '
import pathlib, sys
data = pathlib.Path(sys.argv[1]).read_bytes()
assert b"sheng_next=android-a\n" in data, "missing exact sheng_next=android-a\\n payload"
assert "SHENG".encode("utf-16le") in data, "missing UTF-16LE SHENG directory string"
assert "NEXT.ENV".encode("utf-16le") in data, "missing UTF-16LE NEXT.ENV filename string"
' "$efi_out"
  '';
}
