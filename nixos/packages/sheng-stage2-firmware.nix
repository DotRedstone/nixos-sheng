# ---
# Module: Sheng Stage-2 Firmware
# Description: Replaces the WCN7850 runtime firmware pair in the Sheng firmware tree
# Scope: System
# ---

{ fetchurl, runCommand, sheng-firmware }:

let
  revision = "6fb33265936075ee1bb5a31786a4fe1b30fdd001";
  wifiPath = "ath12k/WCN7850/hw2.0";
  fetchWifiFirmware = name: hash: fetchurl {
    inherit name hash;
    urls = [
      "https://gitlab.com/kernel-firmware/linux-firmware/-/raw/${revision}/${wifiPath}/${name}"
      "https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/${wifiPath}/${name}?id=${revision}"
    ];
  };
  amss = fetchWifiFirmware "amss.bin" "sha256-Q6rf09+IfyfedAICc67khLrGox3VMGj5G68qmwlNamg=";
  m3 = fetchWifiFirmware "m3.bin" "sha256-DnL0Tffe/Caf6S3Ool1NQJBGwEt31BxRDFKHmz38EFU=";
in
runCommand "sheng-stage2-firmware" { inherit (sheng-firmware) meta; } ''
  mkdir -p "$out/lib"
  cp -a ${sheng-firmware}/lib/firmware "$out/lib/"

  # 使用已通过 A/B 的 c7-00108 组合，保留设备的 board-2.bin 和 Notice.txt。
  # 安装普通文件，供 NixOS 压缩和 Mobile NixOS 镜像打包使用。
  wifi="$out/lib/firmware/${wifiPath}"
  chmod u+w "$wifi"
  install -m0444 ${amss} "$wifi/amss.bin"
  install -m0444 ${m3} "$wifi/m3.bin"
''
