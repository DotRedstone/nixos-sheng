# ---
# Module: ARM64 Live Media
# Description: Provides a host-native packer for regular-file GPT Live media.
# Scope: Package
# ---

{ coreutils
, dosfstools
, dtc
, e2fsprogs
, gptfdisk
, gzip
, libarchive
, mtools
, python3
, util-linux
, writeShellApplication
}:

writeShellApplication {
  name = "build-arm64-live-media";
  runtimeInputs = [
    coreutils dosfstools dtc e2fsprogs gptfdisk gzip libarchive mtools python3 util-linux
  ];
  text = ''
    exec python3 ${../../scripts/build-arm64-live-media.py} "$@"
  '';
}
