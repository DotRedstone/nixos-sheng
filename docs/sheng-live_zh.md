# Sheng 图形 Live 镜像（实验）

Sheng Live 从独立的 `linux-live` 分区启动到 GNOME。内核、设备树、
initramfs、设备固件和 NixOS 系统都在同一张 ext4 镜像内。桌面使用
`live` 用户自动登录，提供 GNOME 原生触屏键盘、GNOME Console、文件管理器和
NetworkManager。网络配置、下载和 Nix 构建结果保存在该分区。
此配置用于本机临时体验，允许本地无密码 sudo，关闭 SSH 与 ADB。
当前集成版本仍待实机验收。

## 构建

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

## 启动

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
