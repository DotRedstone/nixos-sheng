# U-Boot 一级图形入口单次预览

`shengUbootUiPreviewBootimg` 是独立的 `boot_b` 实验镜像。平时沿用 U-Boot 文本菜单和 EFI Boot Manager。只有已选定的 UFS SCSI `linux-boot` 分区上的 `/SHENG/NEXT.ENV` 请求 `sheng_next=boot-ui`，才直接加载同分区的 `/EFI/sheng/sheng-boot-ui.efi`。EFI 应用由图形界面分支单独提供。

## 构建与离线检查

```sh
mkdir -p out
nix build ./nixos#packages.x86_64-linux.shengUbootUiPreviewBootimg \
  --no-write-lock-file --max-jobs 1 --cores 4 -o out/sheng-uboot-ui-preview.img
sha256sum out/sheng-uboot-ui-preview.img
python3 -B scripts/test-sheng-uboot-ui-entry.py out/sheng-uboot-ui-preview.img /path/to/sandbox64/u-boot
```

使用 `nixos/flake.lock` 固定的 U-Boot 源码，在 x86_64 主机用 `sandbox64_defconfig` 构建 `u-boot`、同目录的 `u-boot.dtb` 及随构建生成的 `lib/efi_loader/helloworld.efi`。测试依赖 Python 3、`sfdisk` 与 mtools。脚本从最终 v4 镜像提取命令，在临时 GPT/FAT32 镜像上运行真实的 U-Boot 文件读写和命令分支，并执行一个 sandbox EFI 应用。EFI 交接目标、实体键触发的菜单、重启与 Android 启动通过替身验证。

```sh
make sandbox64_defconfig
scripts/config --disable LTO --disable SANDBOX_SDL --disable TOOLS_MKEFICAPSULE \
  --enable HUSH_PARSER --enable CMD_PART --enable CMD_FAT --enable FAT_WRITE \
  --enable CMD_IMPORTENV --enable CMD_EXPORTENV --enable CMD_ITEST --enable BOOTEFI_HELLO_COMPILE
make olddefconfig
make NO_PYTHON=1 CONFIG_PYLIBFDT= -j3 u-boot u-boot.dtb
```

实验沿用原 v4 候选的 ABL 封装配置。启用实验时只需配套的 B 槽启动镜像及 ESP 上的可选应用。核对适用条件、配套分区和恢复备份后，再按 [RC 指南](uboot-dualboot-rc_zh.md) 安排设备测试。已有 `linux` rootfs、`dtbo_b`、`vendor_boot_b` 和 Android A 分区继续使用。

## 从 NixOS 请求一次预览

先核对预览 EFI 应用的来源、架构和 SHA-256。确认 NixOS 通过 B 槽启动，且 `/boot` 是可写的 `linux-boot` FAT ESP。若 ESP 已有可用的 `/EFI/sheng/sheng-boot-ui.efi`，先校验并复用。初次安装时，将应用分支 `shengBootUi` 构建产物中 `EFI/sheng/sheng-boot-ui.efi` 的实际路径作为下一段脚本的第一个参数。命令以 root 身份运行，`/EFI/BOOT/BOOTAA64.EFI` 继续保留为已验证的系统引导器。

```bash
sudo bash -s -- /path/to/shengBootUi/EFI/sheng/sheng-boot-ui.efi <<'SH'
set -euo pipefail
esp=$(readlink -f /dev/disk/by-partlabel/linux-boot)
test -b "$esp"
test "$(findmnt -n -t vfat -o SOURCE --mountpoint /boot)" = "$esp"
test -s /boot/EFI/BOOT/BOOTAA64.EFI
install -d /boot/EFI/sheng /boot/SHENG
app=/boot/EFI/sheng/sheng-boot-ui.efi
if test -e "$app"; then
    cmp "$1" "$app"
else
    tmp=$(mktemp /boot/EFI/sheng/.preview.XXXXXX)
    trap 'rm -f "$tmp"' EXIT
    cp "$1" "$tmp"
    cmp "$1" "$tmp"
    mv -T "$tmp" "$app"
    trap - EXIT
fi
sha256sum "$app" /boot/EFI/BOOT/BOOTAA64.EFI

request=/boot/SHENG/NEXT.ENV
test ! -s "$request"
tmp=$(mktemp /boot/SHENG/.next.XXXXXX)
trap 'rm -f "$tmp"' EXIT
printf 'sheng_next=boot-ui\n' > "$tmp"
test ! -s "$request"
mv -T "$tmp" "$request"
sync -f /boot
cmp "$request" <(printf 'sheng_next=boot-ui\n')
trap - EXIT
SH
```

核对哈希和请求后执行 `sudo systemctl reboot`。返回 NixOS 后，用 `sudo stat -c '%s %n' /boot/SHENG/NEXT.ENV` 确认大小为 `0`，再重启一次确认恢复默认菜单。存在非空请求时，先核对其内容与所属测试再处理，避免覆盖待运行的 Android 或触控请求。

## 设备验收与回退

| 场景 | 预期 |
| --- | --- |
| 无请求 | 文本菜单之后沿用 `bootefi bootmgr` 对 `BootNext` 和 `BootOrder` 的处理。需要回退时使用现有 `BOOTAA64.EFI`。显式图形请求先于 Boot Manager，预览入口本身不消费 `BootNext`。 |
| 有请求且按住 Volume Down | 进入原救援菜单。按键处理可以覆盖 `bootcmd`，已消费的预览请求不会进入图形界面。ABL 的 fastboot 入口仍由 ABL 管理。 |
| 有请求的关机插线充电 | 原充电绕过直接走 `BOOTAA64.EFI`，跳过图形预览与触控初始化。请求保留到下一次正常启动。 |
| EFI 文件缺失、为空、加载失败或无动作返回 | 当前请求已消费，进入原文本菜单与默认路径。可用唯一的临时备份名移开 EFI 文件来测试缺失，再恢复原路径和哈希。 |
| 格式无效或超过 256 字节 | 不执行请求。若成功截断，回到 NixOS 后文件大小为 `0`。 |
| 截断或确认失败 | U-Boot 输出 `Failed to clear /SHENG/NEXT.ENV` 并进入原路径。修复 ESP 写入问题前手动核查并取消该请求，文件仍可能保留原内容。 |
| EFI 返回 `linux-fallback` | 直接尝试 `BOOTAA64.EFI`。该引导器若返回同一目标，结束此次交接，继续原文本菜单流程。 |
| EFI 返回 `menu` | 进入原文本菜单一次。此时选择 Android A 经一次落盘重启交接，避免在 EFI 初始化后的同次启动使用 Android 内存窗口。 |
| EFI 返回 `android-a` | 写入 `sheng_next=android-a` 并重启一次。下一轮先消费请求，然后用既有 Android A 接口启动。后续正常开机应恢复默认路径。 |

设备验收还需检查冷启动、关机充电恢复、屏幕与触控点按、实际 EFI 交接、Android A 完整启动和实体键恢复。预览无法退出时，先经 ABL 恢复已知可启动且已校验 SHA-256 的 `boot_b`。回到 NixOS 后，核实挂载点和请求内容再移除实验 EFI 文件及尚未消费的预览请求。需要诊断 ESP 错误时，卸载后先运行只读 `fsck.vfat -n`。

## 提升为一级默认的前置条件

本镜像只支持单次请求。若另设默认入口选项，先明确启动优先级并做设备验收。ABL 恢复和充电绕过保有最高优先级，实体键救援能避开图形入口，明确的一次性请求和固件 `BootNext` 能继续选择原有目标。持久选项应显式开启，只允许使用选定的 `linux-boot` 和固定路径。验证图形入口在缺失、返回、卡死或触控不可用时能够回到原 `BootOrder` 与系统引导器，并验证关闭选项、按键救援和冷恢复。登记 BLS 条目或改写 `BOOTAA64.EFI` 会扩大启动范围，需要各自的验收。
