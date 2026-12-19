#!/usr/bin/env bash
# 求值实际配置。只在临时目录重建单元名字、别名、屏蔽和依赖，不连接 PID 1。
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
# shellcheck disable=SC2016 # ${n} 由 Nix 展开。
nix eval --offline --no-write-lock-file --json ./nixos#nixosConfigurations --apply '
  systems: builtins.mapAttrs (_: s: let
    c = s.config;
    sys = c.systemd;
    names = builtins.attrNames (builtins.removeAttrs sys.units sys.suppressedSystemUnits);
  in {
    kernel = c.mobile.boot.stage-1.kernel.package.drvPath;
    console = c.mobile.boot.defaultConsole;
    sleep = sys.sleep.settings.Sleep.AllowSuspend;
    kms = c.services.kmscon.enable;
    dm = c.services.displayManager.enable;
    templates = builtins.filter (n: sys.units.${n}.enable &&
      builtins.elem "autovt@.service" sys.units.${n}.aliases) names;
    masks = builtins.filter (n: builtins.match "(autovt|getty|kmsconvt)@tty[123]\\.service" n != null &&
      !sys.units.${n}.enable) names;
    wants = sys.targets.getty.wants;
    conflicts = sys.services.display-manager.conflicts or [];
  }) systems' >"$tmp/profiles"
jq -e '
  keys == ["sheng","sheng-minimal","sheng-stage2"] and
  ([.[].kernel] | unique | length == 1) and
  all(to_entries[];
    .key as $name | .value |
    .console == "tty3" and .sleep == "no" and
    .masks == ["autovt@tty1.service","autovt@tty2.service",
               "getty@tty1.service","getty@tty2.service","kmsconvt@tty1.service","kmsconvt@tty2.service"] and
    if $name == "sheng-minimal" then
      .kms and (.dm | not) and .templates == ["kmsconvt@.service"] and
      (.wants | contains(["autovt@tty1.service","kmsconvt@tty1.service"]))
    else
      .dm and (.kms | not) and .templates == ["getty@.service"] and
      (.conflicts | contains(["autovt@tty1.service"]))
    end)' "$tmp/profiles" >/dev/null || { cat "$tmp/profiles"; exit 1; }
jq -r 'to_entries[] | "\(.key) \(.value.kernel)"' "$tmp/profiles"

tool=${SYSTEMD_ANALYZE:-systemd-analyze}
version=$("$tool" --version | head -n1)
echo "$version"
for name in sheng-minimal sheng sheng-stage2; do
    mkdir "$tmp/$name"
    cd "$tmp/$name"
    jq --arg name "$name" '.[$name]' ../profiles >profile
    template=$(jq -r '.templates[0]' profile)
    printf '[Unit]\nDefaultDependencies=no\n[Service]\nExecStart=/bin/sh -c true\n' >"$template"
    ln -s "$template" autovt@.service
    printf '[Unit]\nDefaultDependencies=no\nWants=%s\n' "$(jq -r '.wants | join(" ")' profile)" >shengcheck.target
    export SYSTEMD_UNIT_PATH="$PWD" SYSTEMD_LOG_LEVEL=debug LC_ALL=C
    while read -r unit; do
        [[ $unit == autovt@* ]] || ln -s /dev/null "$unit"
    done < <(jq -r '.masks[]' profile)
    # 弱依赖加载失败时 verify 仍可能成功，必须检查事务日志。
    if [[ $name == sheng-minimal && $version == *260.1* ]]; then
        "$tool" verify --generators=no --man=no shengcheck.target >before 2>&1
        grep -q 'autovt@tty1.service: Cannot add dependency job.*File exists' before || { cat before; exit 1; }
    fi
    while read -r unit; do
        ln -s /dev/null "$unit"
    done < <(jq -r '.masks[] | select(startswith("autovt@"))' profile)
    printf 'Wants=autovt@tty1.service autovt@tty2.service\nRequires=autovt@tty3.service\n' >>shengcheck.target
    if ! "$tool" verify --generators=no --man=no shengcheck.target >after 2>&1 ||
       grep -Eq 'File exists|failed to load properly|Installed new job .*@tty[12]\.service/start' after ||
       ! grep -Eq 'Installed new job .*@tty3\.service/start' after; then
        cat after
        exit 1
    fi
done
echo 'sheng console VT tests passed'
