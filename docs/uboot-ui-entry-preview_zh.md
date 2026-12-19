# U-Boot 一级图形入口

`shengUbootUiPreviewBootimg` 是独立的 `boot_b` 实验镜像。正常启动时，U-Boot 从已选定的 `linux-boot` ESP 直接启动同分区的 `/EFI/sheng/sheng-boot-ui.efi`。普通 EFI 交接与关机充电隐藏系统加载器菜单，固件诊断走串口。音量减键进入维护菜单，其中的 **System boot entries (recovery)** 可显式显示标准 EFI 条目。图形应用由同一提交的 `shengBootUi` 单独提供。普通 `shengUbootAndroidDirectV4ProbeBootimg` 保留文本菜单。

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

实验沿用原 v4 候选的 ABL 封装配置。启用实验时只需配套的 B 槽启动镜像及 ESP 上的可选应用。核对适用条件、配套分区和恢复备份后，再按 [RC 指南](uboot-dualboot-rc_zh.md) 安排设备测试。已有 `dtbo_b`、`vendor_boot_b` 和 Android A 分区继续使用。若现有 rootfs 缺少新版管理工具，需先更新 NixOS 系统闭包或部署匹配的 rootfs。

## 从 NixOS 安装图形应用或提交显式启动请求

使用包含新版 `sheng-efi` 的 NixOS 系统。确认 B 槽启动、专用 FAT ESP 已挂载，
核对现有备份和包来源。传入包含 `manifest.sha256` 的完整应用包目录。
包内清单只校验完整性，部署前还需与可信构建的 SHA-256 比对。

```sh
sudo sheng-efi status
sudo sheng-efi install-optional /path/to/sheng-boot-ui
sudo sheng-efi status
```

同一命令也接受 `shengEfiProbe` 和 `shengAndroidAEfi` 的构建目录。可选包只允许
`EFI/sheng/*.efi` 和引用包内应用的 `loader/entries/sheng-*.conf`。图形应用不需要
BLS 条目。触控还需匹配的 `SHENG/NVTFW.BIN`，Android A 直启需按当前 ROM
核对 `SHENG/ANDROID.ENV`。这些文件由设备维护者另行准备。

可选操作与系统载荷共用 ESP 锁，单独保存最近一次实际变更前的文件。
应用更新不会改写 `BOOTAA64.EFI`、`loader.conf`、系统载荷回退快照或 `SHENG/`。
校验失败时先查明差异，避免把未确认的修改写入新清单。

| 操作 | 命令 |
| --- | --- |
| 卸载无条目的图形应用 | `sudo sheng-efi remove-optional sheng-boot-ui.efi` |
| 移除 Android 垫片条目，保留仍被其他条目引用的应用 | `sudo sheng-efi remove-optional sheng-android-a.conf` |
| 撤销最近一次应用变更，或恢复中断的可选事务 | `sudo sheng-efi rollback-optional` |

中断后先执行 `rollback-optional`，复核 `status` 后再安装或同步。系统载荷的
`rollback` 不处理应用。若已安装的应用在更新后被外部修改，应先核对备份与来源。
主机可执行 `nix build ./nixos#checks.x86_64-linux.shengEfiUpdate --no-link`
在合成 ESP 上以真实包验证上述流程。

### 可选的单次入口测试

Preview 普通启动无需写请求。仅测试显式入口时，确认 `/boot` 为专用 ESP 后运行下列命令。

```bash
sudo bash <<'SH'
set -euo pipefail
esp=$(readlink -f /dev/disk/by-partlabel/linux-boot)
test -b "$esp"
test "$(findmnt -n -t vfat -o SOURCE --mountpoint /boot)" = "$esp"
test -s /boot/EFI/sheng/sheng-boot-ui.efi
install -d /boot/SHENG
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

核对哈希和请求后执行 `sudo systemctl reboot`。返回 NixOS 后，用 `sudo stat -c '%s %n' /boot/SHENG/NEXT.ENV` 确认大小为 `0`，再重启一次确认无请求也能进入一级图形菜单。存在非空请求时，先核对其内容与所属测试再处理，避免覆盖待运行的 Android 或触控请求。

## 设备验收与回退

| 场景 | 预期 |
| --- | --- |
| 无请求 | 从选定 ESP 加载图形菜单。自动回退沿用 `bootefi bootmgr`，并隐藏系统加载器菜单。图形菜单启动本身不消费 `BootNext`。 |
| 有请求且按住 Volume Down | 进入原救援菜单。按键处理可以覆盖 `bootcmd`，已消费的预览请求不会进入图形界面。ABL 的 fastboot 入口仍由 ABL 管理。 |
| 有请求的关机插线充电 | 原充电绕过直接走 `BOOTAA64.EFI`，跳过图形预览与触控初始化。请求保留到下一次正常启动。 |
| EFI 文件缺失、为空、加载失败或无动作返回 | 当前请求已消费，继续静默启动配置的 EFI 系统。可用唯一的临时备份名移开 EFI 文件来测试缺失，再恢复原路径和哈希。 |
| 格式无效或超过 256 字节 | 不执行请求。若成功截断，回到 NixOS 后文件大小为 `0`。 |
| 截断或确认失败 | U-Boot 输出 `Failed to clear /SHENG/NEXT.ENV` 并进入原路径。修复 ESP 写入问题前手动核查并取消该请求，文件仍可能保留原内容。 |
| EFI 返回 `linux-fallback` | 直接尝试 `BOOTAA64.EFI`。该引导器若返回同一目标，结束本次交接，避免递归。 |
| 旧 EFI 返回 `menu` | 继续正常的静默回退。实体音量减键保留维护入口。 |
| EFI 返回 `android-a` | 写入 `sheng_next=android-a` 并重启一次。下一轮先消费请求，然后用既有 Android A 接口启动。后续正常开机应恢复默认路径。 |

设备验收还需检查冷启动、关机充电恢复、屏幕与触控点按、实际 EFI 交接、Android A 完整启动和实体键恢复。预览无法退出时，先经 ABL 恢复已知可启动且已校验 SHA-256 的 `boot_b`。回到 NixOS 后，核实挂载点和请求内容再使用上述命令回退或移除应用，另行处理尚未消费的预览请求。需要诊断 ESP 错误时，卸载后先运行只读 `fsck.vfat -n`。
