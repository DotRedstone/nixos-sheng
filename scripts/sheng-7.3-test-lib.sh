#!/usr/bin/env bash
# 两个离线测试共用的源码与编译环境。由调用方管理临时目录的生命周期。
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_OPTIONAL_LOCKS=0

# 固定审计起点，防止三个 profile 同时漂移仍然通过。
base=65a5910b3d61b4540fa70e9a3f4d4486fcd91410
lock=$(git show "$base:nixos/flake.lock" | jq -ce '.nodes.shengKernelSrc.locked')
rev=$(jq -er .rev <<<"$lock")
[[ $rev == 125eb0c0bfb52e1ce3e15c1b8c976031fba09501 ]]
jq -e --argjson lock "$lock" '.nodes.shengKernelSrc.locked == $lock' nixos/flake.lock >/dev/null
kernel=$(nix eval --offline --no-write-lock-file --json \
    ./nixos#nixosConfigurations.sheng-minimal.config.mobile.boot.stage-1.kernel.package \
    --apply 'k: { inherit (k) drvPath; src = toString k.src; inherit (k.src) rev; }')
src=$(jq -er .src <<<"$kernel")
[[ $src == /nix/store/* && -f $src/Makefile && $(jq -er .rev <<<"$kernel") == "$rev" ]]
[[ $(jq -er .drvPath <<<"$kernel") == /nix/store/4c4rgf0704cvbhmdpil056ringjmlbqq-linux-7.3.0.drv ]]
nix path-info --offline --json --json-format 1 "$src" | \
    jq -e --arg src "$src" --argjson lock "$lock" '.[$src].narHash == $lock.narHash' >/dev/null

if ! command -v clang >/dev/null || ! command -v llvm-ar >/dev/null || ! command -v ld.lld >/dev/null; then
    native=$(nix eval --offline --no-write-lock-file --impure --raw ./nixos#nixosConfigurations.sheng-minimal \
        --apply 's: let p = import s.pkgs.path { system = builtins.currentSystem; };
          in p.lib.makeBinPath (with p.llvmPackages_21; [ clang-unwrapped lld llvm ])')
    export PATH="$native:$PATH"
fi

prepare_tree() {
    local tmp=$1 patch
    shift
    tree=$tmp/src
    out=$tmp/build
    mkdir "$tree" "$out"
    printf 'Kernel source: %s\n' "$src"
    clang --version | head -n1
    for patch in "$@"; do
        [[ $(grep '^Base:' "$patch") == "Base: linux-sheng $rev" ]] || {
            echo "Unexpected Base in $patch" >&2
            exit 1
        }
        git -C "$src" apply --check --whitespace=error-all "$patch"
    done
    # 仅复制待写文件和祖先目录。其余目录链接到不可变源码，Kbuild 输出另存。
    python3 -I -B - "$src" "$tree" "$@" <<'PY'
from pathlib import Path
from shutil import copyfile
import sys
src, tree, *patches = map(Path, sys.argv[1:])
for patch in patches:
    for line in patch.read_text().splitlines():
        if line.startswith("+++ b/"):
            name = line[6:]
            if not (src / name).resolve().is_relative_to(src):
                raise ValueError(name)
            (tree / name).parent.mkdir(parents=True, exist_ok=True)
            if (src / name).is_file():
                copyfile(src / name, tree / name)


def link_rest(directory):
    for child in directory.iterdir():
        dest = tree / child.relative_to(src)
        if not dest.exists():
            dest.symlink_to(child)
        elif dest.is_dir():
            link_rest(child)


link_rest(src)
PY
}

configure_kernel() {
    cp nixos/hardware/xiaomi-sheng/kernel/config.aarch64 "$out/.config"
    kmake olddefconfig
}

kmake() {
    make -s -j"${JOBS:-6}" -C "$tree" O="$out" ARCH=arm64 LLVM=1 HOSTCC=gcc "$@"
}

dtb=arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dtb
build_dtb() {
    rm -f "$out/$dtb"
    kmake qcom/sm8550-xiaomi-sheng.dtb
}

check_objects() {
    local obj
    local -a files=("$@")
    (( ${#files[@]} > 0 ))
    rm -f -- "${files[@]/#/$out/}"
    kmake "${files[@]}"
    for obj in "${files[@]}"; do
        readelf -h "$out/$obj" | grep -Eq 'Machine: +AArch64'
        echo "AArch64 $obj"
    done
}

check_fpc() {
    local node=/fingerprint_fpc prop
    local -a gpio
    grep -qx 'CONFIG_INPUT_FPC1552=y' "$out/.config"
    [[ $(fdtget "$out/$dtb" "$node" compatible) == fpc,fpc1020 ]]
    [[ $(fdtget -tu "$out/$dtb" "$node" interrupts) == '40 1' ]]
    for prop in irq-gpios reset-gpios; do
        read -ra gpio <<<"$(fdtget -tu "$out/$dtb" "$node" "$prop")"
        [[ ${#gpio[@]} == 3 && ${gpio[0]} != 0 && ${gpio[2]} == 0 ]]
        if [[ $prop == irq-gpios ]]; then
            [[ ${gpio[1]} == 40 ]]
        else
            [[ ${gpio[1]} == 41 ]]
        fi
    done
    fdtget -p "$out/$dtb" "$node" | grep -Fxq wakeup-source
    echo 'FPC DTB and config verified'
}

check_host_c() {
    local binary=$1
    shift
    gcc -pthread -std=gnu11 -Wall -Werror -O1 -g -fno-omit-frame-pointer -no-pie \
        -fsanitize=address,undefined -fno-sanitize-recover=all "$@" -o "$binary"
    ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 timeout 30s "$binary"
}
