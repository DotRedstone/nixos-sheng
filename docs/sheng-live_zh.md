# Sheng 图形 Live 镜像（实验）

Sheng Live 提供内置 `linux-live` 分区和实验性 USB 整盘镜像两种入口。
两者共用 GNOME 配置。桌面使用
`live` 用户自动登录，提供 GNOME 原生触屏键盘、GNOME Console、文件管理器和
NetworkManager。网络配置、下载和 Nix 构建结果保存在各自的 Live 根分区。
此配置用于本机临时体验，允许本地无密码 sudo，关闭 SSH 与 ADB。
当前集成版本仍待实机验收。

## 内置 Live 分区

内核、设备树、initramfs、设备固件和 NixOS 系统都在同一张 ext4 镜像内。

在 AArch64 Linux 上运行，或为 Nix 配置可用的 AArch64 构建器。

```sh
nix build ./nixos#packages.aarch64-linux.shengLiveImage -o out/sheng-live
stat -Lc '%s bytes' out/sheng-live/sheng-live.img
zstd -T0 -6 -o out/sheng-live.img.zst out/sheng-live/sheng-live.img
(cd out && sha256sum sheng-live.img.zst > sheng-live.img.zst.sha256)
```

也可在 GitHub Actions 中运行 `Build Sheng Graphical Live` 工作流，在原生 ARM64
运行器上构建镜像、校验 4 KiB ext4 几何尺寸、Nix 树属主、Wi-Fi c7 固件和 EFI 载荷，
并下载 `sheng-live.img.zst`、`sheng-live.img.zst.sha256` 及构建源提交记录。

`sheng-live.img` 是刷写文件。`.zst` 用于分发。预留空间按解压后的
镜像大小计算。若平板需要拉取大型包闭包或从源码构建，应另外给
`linux-live` 留出足够的空间。首次启动时会把 ext4 扩容到分区末尾。

### 启动

需要 [Sheng U-Boot](https://github.com/DotRedstone/sheng-u-boot) 中提供
**`liveBootImage`** 的配套实验修订。该入口在公开的 `v0.1.0-preview.1` 中尚不可用。
待配套修订发布并完成验收后，按该项目的 B 槽教程备份和刷入。
在内部 UFS 的未分配空间中准备唯一的 GPT
分区 `linux-live`。确认它的实际容量足够，并在 ABL Fastboot 中
核对分区大小后刷入。

```sh
fastboot getvar current-slot
fastboot getvar partition-size:linux-live
fastboot flash linux-live out/sheng-live/sheng-live.img
fastboot reboot
```

在 U-Boot 菜单用音量键选 **Boot Sheng Live**，按电源键确认。
该入口读出 `linux-live` 内的 EFI 内核、initramfs 和 DTB。刷写
目标为 `boot_b` 和 `linux-live`。回退时从 U-Boot 菜单选择原系统，
或按 U-Boot 教程还原原 `boot_b`。

## USB Live 镜像

在 AArch64 Linux 或配有 AArch64 构建器的主机上构建。

```sh
nix build ./nixos#packages.aarch64-linux.shengUsbLiveImage -o out/sheng-usb-live
(cd out/sheng-usb-live && sha256sum --check --strict sha256sums.txt)
sgdisk --verify out/sheng-usb-live/arm64-live.img
sgdisk --info=2 out/sheng-usb-live/arm64-live.img
mtype -i 'out/sheng-usb-live/arm64-live.img@@1048576' ::/loader/entries/arm64-live.conf
```

`arm64-live.img` 是采用 512 字节逻辑扇区的 GPT 整盘文件。第一个分区是
FAT32 ESP，固件从 `EFI/BOOT/BOOTAA64.EFI` 进入 systemd-boot，由 Live 启动条目
传入内核、设备树、initramfs 和启动参数。第二个分区是 4 KiB 块大小的 ext4
根文件系统，GPT 名称为 `linux-live-usb`。分区起点均按 1 MiB 对齐。
`source-revision.txt` 记录构建输入的源码修订，`sha256sums.txt` 覆盖镜像和修订文件。

当内置和 USB 分区都叫 `linux-live` 时，`PARTLABEL=linux-live` 可能
解析到任一设备。USB 版用同一个 GPT 分区 UUID 设置设备树和 EFI 条目的
`root=PARTUUID=…`、Mobile NixOS initramfs 的根设备、NixOS 根挂载和 ext4
维护任务，并为 USB 根文件系统生成独立的 ext4 UUID。USB 版沿用内置版的
内核及 Live 构建流程，另行构建匹配的 initramfs 和根文件系统。当前源码树
相同的镜像共用 GPT 身份，测试时只连接一份副本。

### 用现成载荷离线打包

`shengUsbLiveBundle` 导出配套载荷、校验清单、源码修订和根分区 UUID。
将 bundle 移到另一台主机时，使用 `cp -Lr` 把 Nix store 符号链接复制为文件。
打包程序在 x86_64 和 AArch64 Linux 上均可运行。以下以 x86_64 为例。

```sh
nix build ./nixos#packages.aarch64-linux.shengUsbLiveBundle -o out/sheng-usb-live-bundle
nix build ./nixos#packages.x86_64-linux.arm64LiveMedia -o out/arm64-live-media
bundle=out/sheng-usb-live-bundle
out/arm64-live-media/bin/build-arm64-live-media \
  --bundle "$bundle" --output out/sheng-usb-live-local \
  --source-revision "$(cat "$bundle/source-revision.txt")" \
  --root-partuuid "$(cat "$bundle/root-partuuid.txt")" \
  --root-name linux-live-usb --dtb-name sheng.dtb --embedded-payload /boot/sheng-live
```

其他 ARM64 系统可以提供自己的 systemd-boot EFI 应用 `bootaa64.efi`、
EFI-stub 内核 `linux.efi`、gzip/newc `initrd`、设备树（默认 `board.dtb`）
及 `rootfs.img`，并用 `sha256sum` 为这五个文件生成 `sha256sums.txt`。
根文件系统内指定目录应包含与 ESP 一致的内核、initramfs 和设备树。
调用方负责按传入的 GPT PARTUUID 配置其 initramfs 和系统。
工具根据载荷选择最小镜像尺寸，也接受 `--size-mib` 指定整盘大小。
输出使用新目录，打包、校验及读回均使用普通文件，无需挂载或 root 权限。
使用相同的输入字节及工具版本可重复生成相同镜像。

运行宿主打包检查可验证 GPT 主备表、FAT 文件、4 KiB ext4 几何、构建的
可重复性和错误输入拒绝。该检查使用合成启动载荷。

```sh
nix build ./nixos#checks.x86_64-linux.arm64LiveMedia ./nixos#checks.x86_64-linux.shengUsbLiveConfig --no-link
```

### 平板验收

1. 使用支持 USB Host 和可移动介质 EFI 启动的 Sheng U-Boot。准备 512 字节
   逻辑扇区且支持 USB Mass Storage BOT 的 U 盘。记录镜像清单、根分区 UUID
   和 U-Boot 源修订。从冷机进入固件，确认 USB 介质可枚举，且从 U 盘 ESP
   读取并执行 `EFI/BOOT/BOOTAA64.EFI`。
2. 检查 Linux 接管 USB 控制器后仍能枚举介质。进入 GNOME 后比对
   `/proc/cmdline` 的 `root=PARTUUID=…`、`findmnt -n -o SOURCE /`、
   以及 `lsblk -o NAME,TRAN,PARTUUID,MOUNTPOINTS` 里的 USB 根分区。
   有内置 `linux-live` 时保留它重复测试，确认根仍在 USB。
3. 验证触屏键盘、Wi-Fi 和本地文件读写。关机后拔出 U 盘，再冷启动验证
   固件仍能进入原系统。USB Live 沿用对 Android `persist` 分区的只读挂载；
   镜像制作无需更改平板的 `boot_b`、`linux` 或 `linux-live`。

## 平板内联网构建

在 GNOME 的快速设置中连网，打开 **Console**，检查根目录、缓存
和剩余空间。以下示例从你自己的 flake 源码目录开始。

```sh
findmnt /
df -h /nix/store
nix store info --store https://cache.nixos.org
nix build nixpkgs#hello --no-link
nix build .#packages.aarch64-linux.shengLiveImage
```

首版验收包含冷启动进入 GNOME、触屏键盘、Wi-Fi、运行 Nix 构建和重启后
读取构建产物。完成实机验收后再登记对应结果。
