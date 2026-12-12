# ---
# Module: Sheng USB Live Media
# Description: Pairs the Sheng USB Live rootfs with its matching EFI payload.
# Scope: Package
# ---

{ coreutils
, lib
, packer
, rootPartUUID
, rootfs
, runCommand
, shengLiveEfi
, sourceRevision
, systemd
}:

let
  bundle = runCommand "sheng-usb-live-bundle" { nativeBuildInputs = [ coreutils ]; } ''
    mkdir "$out"
    cd "$out"
    ln -s ${systemd}/lib/systemd/boot/efi/systemd-bootaa64.efi bootaa64.efi
    ln -s ${shengLiveEfi}/{linux.efi,initrd,sheng.dtb} .
    ln -s ${rootfs}/sheng-live.img rootfs.img
    printf '%s\n' ${lib.escapeShellArg sourceRevision} > source-revision.txt
    printf '%s\n' ${lib.escapeShellArg rootPartUUID} > root-partuuid.txt
    sha256sum bootaa64.efi linux.efi initrd sheng.dtb rootfs.img > sha256sums.txt
  '';
in
{
  inherit bundle;

  image = runCommand "sheng-usb-live-image" { nativeBuildInputs = [ packer ]; } ''
    build-arm64-live-media \
      --bundle ${bundle} --output "$TMPDIR/sheng-usb-live" \
      --source-revision "$(cat ${bundle}/source-revision.txt)" \
      --root-partuuid "$(cat ${bundle}/root-partuuid.txt)" \
      --root-name linux-live-usb --dtb-name sheng.dtb --embedded-payload /boot/sheng-live
    mv "$TMPDIR/sheng-usb-live" "$out"
  '';
}
