#!/usr/bin/env bash
# 求值实际配置。在临时目录重建控制台相关单元、别名和依赖，不提交启动作业。
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
# shellcheck disable=SC2016 # ${n} 由 Nix 展开。
nix eval --offline --impure --no-write-lock-file --json ./nixos#nixosConfigurations --apply '
  systems: builtins.mapAttrs (_: s: let
    c = s.config;
    sys = c.systemd;
    native = import s.pkgs.path { system = builtins.currentSystem; };
    names = builtins.attrNames (builtins.removeAttrs sys.units sys.suppressedSystemUnits);
  in {
    units = builtins.mapAttrs (_: u: {
      inherit (u) aliases enable text wantedBy requiredBy upheldBy overrideStrategy;
    }) (builtins.removeAttrs sys.units sys.suppressedSystemUnits);
    dbus = native.dbus.name;
    host = native.systemd.outPath;
    dir = c.environment.etc."systemd/system".source.drvPath;
    version = sys.package.version;
    params = c.boot.kernelParams;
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
    .kernel == "/nix/store/4c4rgf0704cvbhmdpil056ringjmlbqq-linux-7.3.0.drv" and
    (.params | contains(["console=tty3","console=ttyMSM0,115200n8"])) and
    .units["serial-getty@.service"].enable and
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

python3 -I -B - "$tmp/profiles" "$tmp" <<'PY'
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from graphlib import TopologicalSorter

profiles, work = map(Path, sys.argv[1:])
for name, data in json.loads(profiles.read_text()).items():
    host = Path(data["host"])
    tool = Path(os.getenv("SYSTEMD_ANALYZE", host / "bin/systemd-analyze")).resolve()
    release = subprocess.check_output([tool, "--version"], text=True).splitlines()[0]
    if data["version"] not in release or tool != (host / "bin/systemd-analyze").resolve():
        sys.exit(f"需要 Nixpkgs 同版本宿主机 systemd，发现 {release} {tool}")
    units = data["units"]
    directory = work / name
    directory.mkdir()
    desc = json.loads(subprocess.check_output(["nix", "derivation", "show", data["dir"]]))
    drv, = desc["derivations"].values()
    cmd = drv["env"]["buildCommand"]
    upstream = host / "example/systemd/system"
    # 读取已求值的 NixOS 选择清单，不执行派生的构建命令。
    selected, wants = re.findall(r"^for i in (.+?); do\n  fn=.+?/example/systemd/system/\$i$", cmd, re.M)
    for unit in selected.split():
        source = upstream / unit
        assert source.is_file(), source
        if source.is_symlink():
            (directory / unit).symlink_to(source.resolve().name)
        else:
            (directory / unit).write_bytes(source.read_bytes())
    for group in wants.split():
        for entry in (upstream / group).iterdir():
            if (directory / entry.name).is_file():
                (directory / group).mkdir(exist_ok=True)
                (directory / group / entry.name).symlink_to("../" + entry.name)

    # BusName= 强依赖 dbus.socket。仅使用本地已缓存、同版且内容一致的套接字单元。
    sockets = {p.read_bytes() for p in Path("/nix/store").glob(
        f'*-{data["dbus"]}/etc/systemd/system/dbus.socket')}
    if len(sockets) != 1:
        sys.exit("缺少唯一的同版 dbus.socket")
    (directory / "dbus.socket").write_bytes(sockets.pop())
    aliases = {a: unit for unit, cfg in units.items() for a in cfg["aliases"]}
    # 仅叠加本次事务涉及的 Nix 单元，完整的显式排序关系另查。
    related = re.compile(r"autovt|getty|kmscon|logind|display-manager|multi-user|graphical|"
                         r"user-sessions|rescue|emergency|sheng-boot|sheng-minimal-boot")
    for unit, cfg in units.items():
        if not related.search(unit):
            continue
        dest = directory / unit
        if not cfg["enable"]:
            dest.unlink(missing_ok=True)
            dest.symlink_to("/dev/null")
        else:
            if cfg["overrideStrategy"] == "asDropin" or dest.exists():
                dest = directory / (unit + ".d") / "overrides.conf"
                dest.parent.mkdir(exist_ok=True)
            dest.write_text(cfg["text"])
        for alias in cfg["aliases"]:
            (directory / alias).unlink(missing_ok=True)
            (directory / alias).symlink_to(unit)
        for key, suffix in [("wantedBy", ".wants"), ("requiredBy", ".requires"), ("upheldBy", ".upholds")]:
            for parent in cfg[key]:
                group = directory / (parent + suffix)
                group.mkdir(exist_ok=True)
                dest = group / unit
                dest.unlink(missing_ok=True)
                dest.symlink_to("../" + unit)

    # 补查不在本次启动事务内的声明式排序边。
    graph = TopologicalSorter()
    for unit, cfg in units.items():
        if cfg["enable"]:
            for order, names in re.findall(r"^(Before|After)=(.*)$", cfg["text"], re.M):
                for peer in names.split():
                    peer = aliases.get(peer, peer)
                    if units.get(peer, {}).get("enable"):
                        graph.add(unit, peer) if order == "After" else graph.add(peer, unit)
    tuple(graph.static_order())

    env = dict(os.environ, LC_ALL="C", SYSTEMD_UNIT_PATH=str(directory))
    env.pop("NOTIFY_SOCKET", None)
    def verify(target, level):
        run = subprocess.run([tool, "verify", "--generators=no", "--man=no", target], text=True,
                             env=dict(env, SYSTEMD_LOG_LEVEL=level), capture_output=True)
        return run.returncode, run.stdout + run.stderr

    if not data["dm"]:
        old = directory / "autovt@tty1.service"
        old.unlink()
        _, before = verify("getty.target", "debug")
        assert re.search("autovt@tty1.service: Cannot add dependency job.*File exists", before), before[-1500:]
        old.symlink_to("/dev/null")

    # credential 输入覆盖串口生成路径，不读取分析机的串口作为目标控制台。
    cred = directory / "credentials"
    cred.mkdir()
    (cred / "getty.ttys.serial").write_text("ttyMSM0\n")
    generator = host / "lib/systemd/system-generators/systemd-getty-generator"
    generated = subprocess.run([generator, directory, directory, directory], check=True, text=True,
                               capture_output=True, env=dict(env, SYSTEMD_LOG_LEVEL="warning",
                               SYSTEMD_GETTY_AUTO="credential", CREDENTIALS_DIRECTORY=str(cred)))
    for line in (generated.stdout + generated.stderr).splitlines():
        if line != "Failed to read $SYSTEMD_GETTY_AUTO in PID 1's environment, ignoring: Permission denied":
            sys.exit(line)
        print("宿主机 PID 1 环境不可读，串口仅验证 credential 路径。")
    serial = directory / "getty.target.wants/serial-getty@ttyMSM0.service"
    assert serial.readlink().name == "serial-getty@.service"
    serial.unlink()
    serial.symlink_to("../serial-getty@.service")
    for unit in ("getty.target", "serial-getty@.service", "systemd-logind.service"):
        assert (directory / unit).is_file() and (directory / (unit + ".d/overrides.conf")).is_file(), unit

    def check(target, expected=()):
        status, log = verify(target, "warning")
        if status or log.strip():
            sys.exit(f"{name} {target} {status}\n{log}")
        status, log = verify(target, "debug")
        if status or re.search(r"ordering cycle|File exists|failed to load properly|Installed new job .*@tty[12]\.service/start", log, re.I):
            sys.exit(log)
        for unit in expected:
            if f"Installed new job {unit}/start" not in log:
                sys.exit(f"{name} {target} 缺少 {unit}\n{log}")
        return log

    console = check("getty.target", ["serial-getty@ttyMSM0.service"])
    assert not re.search(r"Installed new job .*@tty3\.service/start", console)
    boot = check("graphical.target" if data["dm"] else "multi-user.target",
                 ["display-manager.service"] if data["dm"] else [])
    assert not re.search(r"Installed new job .*@tty3\.service/start", boot)
    check("rescue.target", ["rescue.service"])
    check("emergency.target", ["emergency.service"])
    # 只在独立事务请求别名，不能据此推断冷启动会显示 tty3 登录提示。
    (directory / "explicit.target").write_text("[Unit]\nWants=autovt@tty3.service systemd-logind.service\n")
    check("explicit.target", [aliases["autovt@.service"].replace("@.", "@tty3."), "systemd-logind.service"])
    if not data["dm"]:
        # 弱依赖或可打破的环未必改变退出码，反向验证告警和环的可见性。
        (directory / "bad.target").write_text("[Unit]\nInvalidOption=yes\n")
        assert "InvalidOption" in verify("bad.target", "warning")[1]
        (directory / "loop-a.target").write_text("[Unit]\nWants=loop-b.target\nAfter=loop-b.target\n")
        (directory / "loop-b.target").write_text("[Unit]\nAfter=loop-a.target\n")
        assert "ordering cycle" in verify("loop-a.target", "debug")[1].lower()
    print(name, release, "VT transactions passed")
PY
