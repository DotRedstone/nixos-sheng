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
cp -r "$tmp/repo" "$tmp/base"
git diff --binary "$base" "$head" >"$tmp/live.diff"
git -C "$tmp/repo" apply --check "$tmp/live.diff"
git -C "$tmp/repo" apply "$tmp/live.diff"
cmp nixos/flake.lock "$tmp/repo/nixos/flake.lock"
flake="path:$tmp/repo?dir=nixos"

# 检查实际求值后的选项，不能仅从 profile 文本推断 mkForce 的结果。
profiles() {
    nix eval --offline --no-write-lock-file --json "$1#nixosConfigurations" --apply '
  systems: builtins.mapAttrs (name: s: let
    c = s.config;
    root = c.mobile.generatedFilesystems.rootfs;
    tune = c.systemd.services.sheng-rootfs-tune.serviceConfig.ExecStart;
  in {
    kernel = c.mobile.boot.stage-1.kernel.package.drvPath;
    rev = c.mobile.boot.stage-1.kernel.package.src.rev;
    bootargs = builtins.concatStringsSep " " c.boot.kernelParams;
    resize = c.fileSystems."/".autoResize;
    shell = s.pkgs.runtimeShell;
    tool = toString s.pkgs.e2fsprogs + "/bin/tune2fs";
    tuneEnabled = c.systemd.services.sheng-rootfs-tune.enable;
    tuneTargets = c.systemd.services.sheng-rootfs-tune.wantedBy;
    tuneCommands = builtins.filter (k: builtins.match "Exec.*" k != null)
      (builtins.attrNames c.systemd.services.sheng-rootfs-tune.serviceConfig);
    users = builtins.mapAttrs (_: u: {
      inherit (u) isNormalUser extraGroups;
      empty = u.initialHashedPassword == "" || u.hashedPassword == "" || u.password == "";
    }) c.users.users;
    sudo = c.security.sudo.enable;
    ssh = c.services.openssh.enable;
    adb = c.mobile.adbd.enable;
    device = c.fileSystems."/".device;
    inherit (root) label location;
    uuid = root.ext4.partitionID;
    tuning = tune.drvPath;
    sleep = c.systemd.sleep.settings.Sleep.AllowSuspend;
    auto = c.services.displayManager.autoLogin.user;
    liveUser = c.users.users ? live;
    login = c.services.displayManager.autoLogin.enable;
    wheel = c.security.sudo.wheelNeedsPassword;
    sync = c.services.sheng-uboot-efi.enable || c.systemd.services.sheng-mark-boot-successful.enable;
    menu = c.mobile.boot.stage-1.bootConfig.sheng_generation_menu.enable;
    persist = c.fileSystems."/mnt/vendor/persist".options;
  } // s.pkgs.lib.optionalAttrs (name == "sheng-live") {
    emptyPassword = c.users.users.live.initialHashedPassword == "";
    efi = c.system.build.shengLiveEfi.drvPath;
  }) systems'
}
profiles "path:$tmp/base?dir=nixos" >"$tmp/before"
profiles "$flake" >"$tmp/profiles"

check_profiles() {
    jq -e --slurpfile before "$tmp/before" '
  del(."sheng-live") == $before[0] and
  keys == ["sheng","sheng-live","sheng-minimal","sheng-stage2"] and
  all(to_entries[];
    (.key == "sheng-live") as $live |
    (if $live then "linux-live" else "linux" end) as $part |
    .value |
    .kernel == "/nix/store/4c4rgf0704cvbhmdpil056ringjmlbqq-linux-7.3.0.drv" and
    .rev == "125eb0c0bfb52e1ce3e15c1b8c976031fba09501" and .sleep == "no" and
    .device == ("/dev/disk/by-partlabel/" + $part) and .label == $part and
    .resize and .tuneEnabled and .tuneTargets == ["multi-user.target"] and
    .tuneCommands == ["ExecStart"] and
    ([.bootargs | scan("[^[:space:]]+") | gsub("\""; "") | select(startswith("root="))]) == [("root=PARTLABEL=" + $part)] and .liveUser == $live and
    if $live then
      .location == "/sheng-live.img" and .uuid == "8fe20c31-5c24-4cef-a8eb-fbdcd6c98ffa" and
      .users.live.isNormalUser and (.users.live.extraGroups | index("wheel") != null) and
      .sudo and .auto == "live" and .login and .emptyPassword and (.wheel|not) and
      (.ssh|not) and (.adb|not) and (.sync|not) and (.menu|not) and
      (.persist|sort) == ["noatime","noload","ro"] and (.efi|endswith(".drv"))
    else .auto != "live" and .location == "/rootfs.img" and
      .uuid == "ee8d3593-59b1-480e-a3b6-4fefb17ee7d8" end)' "$1" >/dev/null
}
check_profiles "$tmp/profiles"
for change in '.sheng.login |= not' '.sheng.auto = "changed"' '.sheng.wheel |= not' \
    '.sheng.users = {}' '.sheng.tuning = "changed"' '."sheng-live".tuneCommands += ["ExecStartPost"]' \
    '."sheng-live".bootargs += " quiet root=PARTLABEL=linux"'; do
    jq "$change" "$tmp/profiles" >"$tmp/bad"
    if check_profiles "$tmp/bad"; then echo "Missed change: $change" >&2; exit 1; fi
done

# 校验当前固定模板的全部有效行。既不执行派生脚本，也不把注释当作命令。
for name in sheng sheng-minimal sheng-stage2 sheng-live; do
    drv=$(jq -er --arg name "$name" '.[$name].tuning' "$tmp/profiles")
    nix derivation show --offline "$drv" | jq -er '.derivations[].env.text' >"$tmp/tune"
    python3 -I -B - "$tmp" "$name" <<'PYTHON'
import json
import sys
from pathlib import Path

root, name = Path(sys.argv[1]), sys.argv[2]
profile = json.loads((root / "profiles").read_text())[name]
device = profile["device"]
command = f'{profile["tool"]} -c 12 -i 14d {device}'


def valid(text):
    lines = text.splitlines()
    return lines[0] == "#!" + profile["shell"] and [
        line.strip() for line in lines[1:] if line.strip() and not line.lstrip().startswith("#")
    ] == [
        "set -eu", f"if [ ! -b {device} ]; then",
        f'echo "Root device {device} is unavailable" >&2', "exit 1", "fi", command
    ]


text = (root / "tune").read_text()
if not valid(text):
    raise SystemExit(f"{name}: unexpected rootfs tuning script")
for bad in ["# " + command, "# " + command + "\n" + command.replace(device, "/dev/disk/by-label/linux"),
            command + "\n" + command, command + "; touch file", command.replace("-c 12", "-c 0")]:
    if valid(text.replace(command, bad)):
        raise SystemExit(f"{name}: accepted invalid tuning script")
PYTHON
done
efi=$(jq -er '."sheng-live".efi' "$tmp/profiles")
nix derivation show --offline "$efi" | jq -er '.derivations[].env.buildCommand' >"$tmp/efi"
args=$(jq -r '."sheng-live".bootargs | @sh' "$tmp/profiles")
expected="fdtput -t s \"\$out/sheng.dtb\" /chosen bootargs $args"
[[ $(sed -n 's/^[[:space:]]*\(fdtput .*\/chosen bootargs .*\)$/\1/p' "$tmp/efi") == "$expected" ]]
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
