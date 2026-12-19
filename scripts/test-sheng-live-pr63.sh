#!/usr/bin/env bash
# 只使用本地 PR 快照和当前提交。不会挂载文件系统、运行调优脚本或写设备。
set -euo pipefail
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_OPTIONAL_LOCKS=0
cd "$(dirname "$0")/.."
base=2bcde2e9d066b4cf3792b0042e3db683829185b2
head=b111cf9d9376a877924a78c39ecb1bf4c4dc7431
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir "$tmp/repo"
git merge-base --is-ancestor "$base" "$head"
git diff --exit-code "$base" "$head" -- nixos/flake.lock
git archive HEAD | tar -x -C "$tmp/repo"
git diff --binary "$base" "$head" >"$tmp/live.diff"
git -C "$tmp/repo" apply --check "$tmp/live.diff"
git -C "$tmp/repo" apply "$tmp/live.diff"
cmp nixos/flake.lock "$tmp/repo/nixos/flake.lock"
flake="path:$tmp/repo?dir=nixos"

# 检查实际求值后的选项，不能仅从 profile 文本推断 mkForce 的结果。
nix eval --offline --no-write-lock-file --json "$flake#nixosConfigurations" --apply '
  systems: builtins.mapAttrs (name: s: let
    c = s.config;
    root = c.mobile.generatedFilesystems.rootfs;
    tune = c.systemd.services.sheng-rootfs-tune.serviceConfig.ExecStart;
  in {
    kernel = c.mobile.boot.stage-1.kernel.package.drvPath;
    rev = c.mobile.boot.stage-1.kernel.package.src.rev;
    rootArgs = builtins.filter (v: builtins.match "root=.*" v != null) c.boot.kernelParams;
    device = c.fileSystems."/".device;
    inherit (root) label location;
    uuid = root.ext4.partitionID;
    tuning = tune.drvPath;
    sleep = c.systemd.sleep.settings.Sleep.AllowSuspend;
    auto = c.services.displayManager.autoLogin.user;
    liveUser = c.users.users ? live;
  } // s.pkgs.lib.optionalAttrs (name == "sheng-live") {
    login = c.services.displayManager.autoLogin.enable;
    emptyPassword = c.users.users.live.initialHashedPassword == "";
    wheel = c.security.sudo.wheelNeedsPassword;
    remote = c.services.openssh.enable || c.mobile.adbd.enable;
    sync = c.services.sheng-uboot-efi.enable || c.systemd.services.sheng-mark-boot-successful.enable;
    menu = c.mobile.boot.stage-1.bootConfig.sheng_generation_menu.enable;
    persist = c.fileSystems."/mnt/vendor/persist".options;
    efi = c.system.build.shengLiveEfi.drvPath;
  }) systems' >"$tmp/profiles"

jq -e '
  keys == ["sheng","sheng-live","sheng-minimal","sheng-stage2"] and
  all(to_entries[];
    (.key == "sheng-live") as $live |
    (if $live then "linux-live" else "linux" end) as $part |
    .value |
    .kernel == "/nix/store/4c4rgf0704cvbhmdpil056ringjmlbqq-linux-7.3.0.drv" and
    .rev == "125eb0c0bfb52e1ce3e15c1b8c976031fba09501" and .sleep == "no" and
    .device == ("/dev/disk/by-partlabel/" + $part) and .label == $part and
    .rootArgs == [("root=PARTLABEL=" + $part)] and .liveUser == $live and
    if $live then
      .location == "/sheng-live.img" and .uuid == "8fe20c31-5c24-4cef-a8eb-fbdcd6c98ffa" and
      .auto == "live" and .login and .emptyPassword and (.wheel|not) and
      (.remote|not) and (.sync|not) and (.menu|not) and
      (.persist|sort) == ["noatime","noload","ro"] and (.efi|endswith(".drv"))
    else .auto != "live" and .location == "/rootfs.img" and
      .uuid == "ee8d3593-59b1-480e-a3b6-4fefb17ee7d8" end)' "$tmp/profiles" >/dev/null

# 从实际脚本派生读取 tune2fs 的参数，避免只检查上游检查项是否能求值。
for name in sheng sheng-minimal sheng-stage2 sheng-live; do
    partition=linux
    if [[ $name == sheng-live ]]; then partition=linux-live; fi
    drv=$(jq -er --arg name "$name" '.[$name].tuning' "$tmp/profiles")
    nix derivation show --offline "$drv" | jq -er '.derivations[].env.text' >"$tmp/tune"
    grep -Fq "tune2fs -c 12 -i 14d /dev/disk/by-partlabel/$partition" "$tmp/tune"
    [[ $(grep -oE '/dev/disk/by-partlabel/[a-zA-Z0-9_-]+' "$tmp/tune" | sort -u) == "/dev/disk/by-partlabel/$partition" ]]
done
for attr in checks.aarch64-linux.{shengLiveConfig,shengLiveSystem} packages.aarch64-linux.shengLiveImage; do
    nix eval --offline --no-write-lock-file --raw "$flake#$attr.drvPath"
    echo
done
if ! command -v fakeroot >/dev/null; then
    native=$(nix eval --impure --offline --no-write-lock-file --raw "$flake#nixosConfigurations.sheng-live" \
        --apply 's: (import s.pkgs.path { system = builtins.currentSystem; }).fakeroot.outPath')
    export PATH="$native/bin:$PATH"
fi
bash "$tmp/repo/scripts/test-sheng-rootfs-image.sh"
cmp nixos/flake.lock "$tmp/repo/nixos/flake.lock"
echo 'PR #63 offline evaluation and synthetic ext4 checks passed'
