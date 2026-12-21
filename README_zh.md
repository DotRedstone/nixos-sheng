[🇬🇧 English](README.md) | [🇨🇳 简体中文](README_zh.md)

# nixos-sheng

Xiaomi Pad 6S Pro 12.4 (`sheng`, Qualcomm SM8550) 的 Mobile NixOS 移植项目。

![设备](https://img.shields.io/badge/device-Xiaomi%20Pad%206S%20Pro%2012.4-blue)
![内核](https://img.shields.io/badge/kernel-7.3.0%20RC-blueviolet)
![NixOS](https://img.shields.io/badge/NixOS-Mobile%20NixOS-5277c3)
![许可证](https://img.shields.io/badge/license-MIT%20%2B%20third--party%20terms-orange)

本仓库仅提供 NixOS 设备移植。当前维护的刷机路径是基于 Mobile NixOS 的 Android 启动流程：编译一个 `boot.img` 刷入非活动（inactive）的 Android slot，以及一个由 Mobile NixOS 生成的 ext4 rootfs 镜像刷入专门分配的 `linux` 分区。

## U-Boot / EFI 正式版候选

实验性 U-Boot 已能从 B 槽读取独立的 `linux-boot` ESP，经 systemd-boot 选择 NixOS 世代。
此前 7.3.0 候选已在实机完成持久启动、普通重启、断开电源冷启动、
关机插墙充进入电池画面、音量加加电源键进入 TWRP，以及刷回原 B 槽镜像并核对完整分区哈希。
最新关机充电测试未出现 U-Boot 或 EFI 菜单，直接进入电池界面；显示时钟修复候选在多次 EFI 正常启动实测中未见白闪，
完整发布验收尚未完成。U-Boot 已直接加载现有 Android A 镜像；ADB 报告 `sys.boot_completed=1`，Fastboot 仍显示活动槽位 B。Alpine 与 Debian 仅通过短时 EFI PID 1 探针。
本实验分支保留 Direct V4 文本菜单，独立的 `shengUbootUiPreviewBootimg` 提供
[可选的 UniXNU 一级 EFI 入口](docs/unixnu-multiboot-plan_zh.md)。默认未绑定 FD 时拒绝交接。
空探针已在设备上点亮 Mu-Silicium。非空 FAT32 卷要求配套的内存预留版 FD、
独立载荷摘要与长度。208 MiB 菜单验收卷仅通过离线验证。更换构建后先用
`unixnu-fdt` 采集活树与 LMB，在 ESP 回读 `SHENG/UXFDT.TXT`。
实机读卷、存储隔离和 iPadOS 引导仍待验证。
双系统基线的构建配对、硬件回归与验收见
[候选版交接指南](docs/uboot-dualboot-rc_zh.md)。历史实现与证据见
[U-Boot / EFI 实验记录](docs/uboot-efi-experiment_zh.md)，后续多系统范围见
[路线图](docs/uboot-multiboot-roadmap_zh.md)。
[一级图形入口](docs/uboot-ui-entry-preview_zh.md)使用独立实验镜像，正常启动时自动加载 `linux-boot` 上的图形应用。普通 DirectV4 仍使用文本菜单。

实验性图形 Live 镜像使用独立的 `linux-live` 分区。参见
[Sheng Live 构建与启动](docs/sheng-live_zh.md)及待验收事项。

如果这个项目帮到了你，或者你只是想看到 NixOS 在移动设备上变得更真实，
欢迎给仓库点一个 star。它能帮助更多 sheng 用户找到这个移植项目，也能让深夜
调试 boot image 的人稍微感受到一点人间温度。

## 启动与关机充电界面

![NixOS 启动动画](docs/assets/boot-flow.gif)

![关机充电动画](docs/assets/offline-charging.gif)

以上预览由平板实际使用的原生 framebuffer painter 生成。启动动画在 stage-1
与 stage-2 交接前后保持同一套 NixOS 循环；充电动画则是实际的圆角电池界面。

## 项目亮点

- 面向 Xiaomi Pad 6S Pro 12.4 (`sheng`) 的 Mobile NixOS 启动流程
- 可刷入 Android `boot_b` 的 boot 镜像，以及专用 `linux` 分区 rootfs 镜像
- 面向私人 dotfiles 仓库的桌面无关公开 flake 构造器
- 可选 GNOME 镜像，集成触屏键盘、自动旋转和盖板开合处理
- 稳定启动路径提供 stage-1 世代菜单；实验性 U-Boot/EFI 路径在引导器中选择世代
- Wi-Fi、USB-C role/OTG、SSC 传感器和 RAW 相机抓取已在早期构建验证
- 原生 NT36532E 输入；候选内核默认禁用不匹配的 THP 与 FPC1553 服务

## 当前状态

首个公开版本可从
[GitHub Releases](https://github.com/DotRedstone/nixos-sheng/releases/latest)
下载。部分硬件仍未完全支持，刷写前请阅读下方状态表和已知问题。
本候选固定含显示时钟接管修复的 Linux 7.3.0 修订 `125eb0c`。下表除明确标注候选版外，
均为先前构建的实机状态；本次集成尚未完成同等实机验收。

| 领域 | 状态 | 备注 |
| --- | --- | --- |
| 设备框架 | Mobile NixOS | 设备定义位于 `nixos/hardware/xiaomi-sheng` |
| 内核 | Sheng 设备内核 | 通过 Nix 从 `DotRedstone/linux-sheng` 构建 |
| 启动镜像 | Bring-up | 面向 `boot_b` 的 Mobile NixOS Android boot image |
| RootFS | Mobile NixOS 生成的 rootfs | 面向 `linux` 分区的 ext4 镜像 |
| 显示/桌面 | 可用 | 3048x2032 面板、GNOME shell、gjs-osk 屏幕键盘、物理电源键息屏唤醒、四向旋转与盖板开合亮灭屏均可用 |
| 调试访问 | Bring-up | Stage-1/stage-2 的 ADB 已通过 Mobile NixOS 启用 |
| Wi-Fi | 已知问题 | 过去已验证 2.4GHz 与 5GHz 扫描、连接和联网，但 [#30](https://github.com/DotRedstone/nixos-sheng/issues/30) 报告 0.2/0.3 上通过 NetworkManager/nmtui 使用失败；安装过程请勿依赖无线网络 |
| 蓝牙 | 部分可用 | hci0、bluetooth.service 与 Focus Pen HID 重连已验证；普通配对、蓝牙音频和休眠恢复仍需扩大测试 |
| 音频 | 部分可用 | ALSA 播放/录音 PCM 与用户态链路已接入；发布镜像仍需重复播放、录音和受控音质对比 |
| 相机 | 部分可用 | 前后摄 RAW10 实际画面已抓取；libcamera、自动曝光与桌面相机应用待完善 |
| 传感器 | 用户态可用 | 加速度计、距离传感器、光感、指南针已通过 SSC + iio-sensor-proxy D-Bus 路径验证 |
| 触控与触控笔 | 候选版回归 | 保留原生 NT36532E 输入；缺少 THP procfs ABI，用户态处理器默认禁用 |
| 指纹 | 候选版回归 | 固定内核缺少 FPC1552 资源驱动，默认禁用 FPC1553 服务 |
| 充电 | 候选版待验收 | 标准 PD 和关机充电需配对实测；固定内核缺少 MiPPS 认证接口 |

## 上游项目

- [mobile-nixos/mobile-nixos](https://github.com/mobile-nixos/mobile-nixos)
  提供设备框架、stage-1 initramfs、Android boot image 构建器、生成的 rootfs 支持、USB gadget 设置以及设备移植约定。
- [DotRedstone/sheng-firmware-full](https://github.com/DotRedstone/sheng-firmware-full)
  提供完整的闭源固件、ADSP 传感器通信配置与注册表。
- [DotRedstone/linux-sheng](https://github.com/DotRedstone/linux-sheng)
  提供本项目维护的设备内核、驱动与 DTS。
- [map220v/sm8550-mainline](https://github.com/map220v/sm8550-mainline)
  提供上游 Xiaomi Pad 6S Pro 主线内核支持。
- [ianchb/xiaomi-mipps-auth](https://github.com/ianchb/xiaomi-mipps-auth)
  提供小米 120W 私有快充协议的用户态认证守护进程。

内核源码在 `nixos/flake.nix` 中配置：

```nix
shengKernelSrc.url = "git+https://github.com/DotRedstone/linux-sheng?ref=codex/fix-sheng-dispcc-handoff&rev=125eb0c0bfb52e1ce3e15c1b8c976031fba09501&shallow=1";
```

## 启动原理

平板仍然像 Android 设备一样启动。

```text
Android bootloader
  -> boot_b / boot.img
       -> sheng kernel
       -> sm8550-xiaomi-sheng.dtb
       -> Mobile NixOS stage-1 initramfs
            -> 挂载 /dev/disk/by-partlabel/linux
            -> 读取 nix-path-registration
            -> 切换到选定的 NixOS 系统闭包

linux 分区
  -> Mobile NixOS 生成的 ext4 rootfs
       -> nix/store
       -> nix-path-registration
```

这里的 rootfs 镜像故意没有采用标准的 PC 风格根目录。对于 Mobile NixOS 生成的 rootfs 而言，顶层只有 `nix/store` 和 `nix-path-registration` 是正常的现象：stage-1 会使用这些注册数据来寻找 NixOS 系统闭包并运行其 `init`。

### 世代回滚菜单

已发布的 Android `boot_b` 路径无法直接显示标准引导器菜单，因此在 `stage-1` initramfs 中提供 framebuffer 世代菜单。

每次启动都会短暂显示菜单，3 秒无操作后自动进入最新世代。也可以在系统中执行
`sudo sheng-reboot-generation-menu` 主动重启到菜单：

- 使用音量键或外接键盘上下方向键切换高亮项，长按可连续移动。
- 使用电源键或 Enter 确认。
- 一旦手动操作，倒计时暂停；确认后会保存选择并快速重启一次，下一次 stage-1
  直接进入所选世代。该交接让用户可以慢慢选择，同时避免 Qualcomm SSC 注册窗口
  被长时间菜单停留拖过。

这使移动设备也能使用 NixOS 的原子升级与回滚。详细文档见
[`docs/boot-generation-menu_zh.md`](docs/boot-generation-menu_zh.md)。

实验性 U-Boot 路径使用独立的 `linux-boot` ESP，在 systemd-boot 中列出 NixOS 世代；
stage-1 根据选中的 EFI 条目进入对应系统，不再显示上述 stage-1 菜单。在 EFI 路径执行
`sudo sheng-reboot-generation-menu` 会正常重启，进入已显示的 systemd-boot 菜单。第 97 与第 98 世代
已经通过临时 U-Boot 引导完成实机切换，第 99 世代也通过持久 B 槽启动和热重启；
开机动画与关机充电的电池画面已在早期实验 EFI 路径现场确认。实体音量键短按及长按连续切换均已实机确认。现用 7.3.0 候选的实机结果见本页开发进展，架构、验证与回退步骤见
[`docs/uboot-efi-experiment_zh.md`](docs/uboot-efi-experiment_zh.md)。
Android A 槽及其他 Linux 的适配范围见[多系统路线图](docs/uboot-multiboot-roadmap_zh.md)。

## 仓库结构

```text
.
|-- .github/workflows/
|   |-- kernel.yml          # 构建 Mobile NixOS Android boot image
|   `-- nixos-rootfs.yml    # 构建 Mobile NixOS rootfs image
|-- nixos/
|   |-- flake.nix           # Flake 入口
|   |-- configuration.nix   # 系统核心与基础服务配置
|   |-- hardware/           # 硬件抽象层：包含设备树、内核、ALSA调音、底层引导
|   |   |-- xiaomi-sheng/   # Mobile NixOS 基础设备定义
|   |   |-- audio/          # ALSA UCM2 硬件调音文件
|   |   |-- hardware.nix    # NixOS 硬件特性模块
|   |   `-- mobile.nix      # Mobile NixOS Stage-1 配置
|   |-- modules/            # 自定义 NixOS 服务与特性 (MiPPS 认证等)
|   |-- home/               # 用户级 Home Manager 配置
|   |-- profiles/           # 上层桌面方案 (GNOME 等)
|   |-- packages/           # 自定义构建软件包
|   |-- patches/            # 启动流程 Ruby 补丁
|   `-- scripts/            # 目标机执行脚本
|-- scripts/
|   `-- inspect-bootimg.sh  # 离线的 boot.img/initrd 检查辅助脚本
`-- build-nixos-rootfs.sh
```

## 仓库职责

本仓库负责可复用的 sheng 平台：kernel、DTB、firmware、Mobile NixOS
启动流程、硬件服务、rootfs 布局，以及可选的 GNOME profile。
本仓库也会构建带临时默认用户的公开测试镜像。

个人用户、凭据、应用、Home Manager 配置，以及 hostname、locale、时区等个人设置
应放在独立的 dotfiles flake 中。下游 flake 应调用
`nixos-sheng.lib.aarch64-linux.mkShengSystem`，不要尝试将 Mobile NixOS
设备模块导入普通的 `nixpkgs.lib.nixosSystem` 求值。

```nix
{
  inputs.nixos-sheng.url =
    "github:DotRedstone/nixos-sheng?dir=nixos";

  outputs = { self, nixos-sheng, ... }@inputs: {
    nixosConfigurations.sheng =
      nixos-sheng.lib.aarch64-linux.mkShengSystem [
        { _module.args.inputs = inputs; }
        ./hosts/sheng/configuration.nix
      ];
  };
}
```

`mkShengSystem` 只提供不绑定桌面环境的 sheng 平台。只有下游明确希望使用本仓库
GNOME profile 时才调用 `mkShengGnomeSystem`。`mkShengMinimalSystem` 作为
`mkShengSystem` 的兼容别名保留。公开构造器不会创建用户，也不会注入本仓库的
Home Manager profile，用户配置必须由下游模块提供。

完整的私人 flake 起始模板位于
[`examples/sheng-dotfiles`](examples/sheng-dotfiles)。

## 使用 GitHub Actions 构建

打开 Actions 标签页并在 `sheng` 分支上运行以下工作流：

- `Build Sheng Kernel`：构建 `boot_sheng_nixos.img`。
- `Build NixOS RootFS`：构建可刷入的 `nixos-sheng-*.img`。
- `Check Public Flake`：验证公开构造器与仓库锁文件。

Kernel 和 RootFS 只上传构建产物，关闭 `upload_artifact` 可仅做构建检查。
正式发布前，将三组已验收的构建记录写入仓库变量 `SHENG_RELEASE_APPROVAL`。
推送版本 tag 或手动运行 `Publish Release` 时，远端 tag 必须指向签收提交。
单独选择 `create_tag_only` 只建 tag，不发布。
Linux 7.3 的 boot 和两种 rootfs 从同一提交构建。工作流参数、可选 EFI 配对和
回退步骤见 [Mobile NixOS 候选版指南](docs/mobile-nixos-7.3-rc_zh.md)。

正式 Release 的 rootfs 镜像会以分卷 ZIP 发布，方便 Windows 用户使用 Bandizip、
7-Zip、WinRAR 等图形解压工具。请下载所选版本的全部分卷，例如
`rootfs-minimal.z01`、`rootfs-minimal.z02` 和 `rootfs-minimal.zip`，
然后打开最后的 `.zip` 文件，解压得到可直接刷入的 `.img`。

## 本地回归

`bash scripts/sheng-local-ci.sh --quick` 串行运行宿主测试，
`bash scripts/sheng-local-ci.sh` 额外运行 [DirectV4 与 Preview 的 sandbox64 测试](docs/ci-merge-readiness_zh.md)和本机离线 flake 检查。
两种模式均排除真机测试。依赖、退出码与发布检查见 [CI 审计](docs/ci-audit-2026-12-19_zh.md)。

## 本地构建

本地构建需要一个启用了 Nix flakes 的 aarch64 Linux 环境。

当需要刷新 inputs 时更新 flake lock：

```bash
nix flake lock ./nixos
```

构建 boot image：

```bash
nix build ./nixos#mobileAndroidBootimg -o out/mobile-bootimg
```

构建可刷入的 Mobile NixOS rootfs 镜像：

```bash
nix build ./nixos#mobileRootfsImage -o out/mobile-rootfs
```

构建设备内 `nixos-rebuild` 使用的 GNOME stage-2 系统：

```bash
nix build ./nixos#nixosConfigurations.sheng.config.system.build.toplevel
```

将所有面向 fastboot 的 Mobile NixOS 镜像输出到一个目录中：

```bash
nix build ./nixos#mobileFastbootImages -o out/mobile-fastboot
```

构建并将 rootfs 镜像复制到 `out/nixos-sheng-*.img`：

```bash
./build-nixos-rootfs.sh
```

包装脚本无需 root 权限运行。原始 ext4 和导出镜像均须满足实际字节数等于
ext4 块数乘以 4096；`/nix` 树的属主为 root，只有 store 目录本身为
`0:30000`。CI 在只读挂载中检查整个 Nix 树。显式 `IMAGE_SIZE` 向上按
4096 字节对齐，校验通过后才生成最终文件名。在 x86_64 主机上运行
`nix build ./nixos#checks.x86_64-linux.rootfsImagePackaging --no-link`
执行打包回归测试（ARM64 使用 `aarch64-linux`）。

保留了 `fullRootfsImage` 作为旧命令的兼容别名。它与 `mobileRootfsImage` 指向同一个 Mobile NixOS 生成的 rootfs。

## 刷机指南

U-Boot 候选请先阅读[候选版交接指南](docs/uboot-dualboot-rc_zh.md)。以下仅适用旧 Mobile NixOS 路径；Android 直启不得清空 `dtbo_b`。

对于插槽 `b` 的双启动测试，请将 Android 保留在另一个插槽，并仅刷入非活动插槽的 boot 镜像以及专用的 `linux` rootfs 分区：

```bash
fastboot erase dtbo_b
fastboot flash boot_b out/mobile-bootimg
fastboot flash linux out/nixos-sheng-YYYYMMDD_HHMMSS.img
fastboot --set-active=b
fastboot reboot
```

如果您直接使用 `nix build ./nixos#mobileRootfsImage` 构建了 rootfs，需要刷入的文件是生成的 `rootfs.img`：

```bash
fastboot flash linux out/mobile-rootfs/rootfs.img
```

如果 stage-1 代码或 Android 启动配置发生了变化，请重新构建并刷入 `boot_b`。如果只有 NixOS userspace/rootfs 发生了变化，请重新构建并刷入 `linux`。

全新刷入后的首次启动曾低概率出现 5GHz 网络未暴露，普通软重启可恢复。由于该问题
尚未稳定复现，不把“首次必须重启”写成正常步骤；若遇到，请在重启前先保存
`dmesg`、`journalctl -b -u NetworkManager` 和 `iw dev` 输出，便于继续定位。

不要刷入 `userdata`。固件、软件包、systemd 单元、用户和其他 rootfs 内容都位于 `linux` 分区；仅刷入 `boot_b` 并不会更新 `/lib/firmware`。

完成首次刷机后，普通 stage-2 配置可以直接在平板上通过
`nixos-rebuild` 构建、测试、切换和回滚。kernel、DTS、stage-1 initrd
和 boot cmdline 仍需要单独构建并刷入 `boot_b`。安全操作流程见
[`docs/nixos-rebuild_zh.md`](docs/nixos-rebuild_zh.md)。

生成的 rootfs 文件系统可能小于专用 `linux` 分区。创建多个世代前应先离线扩容，
具体步骤见 [`docs/linux-partition-resize_zh.md`](docs/linux-partition-resize_zh.md)。

## 固件、传感器与 USB-C

sheng 上的 USB-C 主机模式和各类传感器均强依赖于完整的 Qualcomm remoteproc 固件（包含 ADSP 与 CDSP）。
由于 NixOS 是无状态的，我们在系统中引入了 [sheng-firmware-full](https://github.com/DotRedstone/sheng-firmware-full) 来管理所有闭源文件，并配置了系统去挂载原生的 Android `persist` 分区以提供 DSP 传感器所需的注册表。

当前传感器走 Qualcomm SSC 用户态路径。`iio-sensor-proxy` 已能通过 D-Bus 暴露加速度计、距离传感器、光感和指南针数据。该方案不会创建 kernel IIO sysfs 节点，因此当前 `/sys/bus/iio/devices` 为空属于预期现象。

有关完整的依赖链、离线 rootfs 检查、运行时验证命令以及常见的故障特征，请参阅：
- [docs/sheng-firmware-and-usbc_zh.md](docs/sheng-firmware-and-usbc_zh.md)
- [docs/sensors-ssc-userland_zh.md](docs/sensors-ssc-userland_zh.md)
- [docs/nixos-rebuild_zh.md](docs/nixos-rebuild_zh.md)
- [docs/install-dualboot_zh.md](docs/install-dualboot_zh.md)
- [docs/linux-partition-resize_zh.md](docs/linux-partition-resize_zh.md)
- [docs/boot-generation-menu_zh.md](docs/boot-generation-menu_zh.md)
- [docs/camera-raw-capture_zh.md](docs/camera-raw-capture_zh.md)
- [docs/mipps-120w_zh.md](docs/mipps-120w_zh.md)
- [docs/release-readiness_zh.md](docs/release-readiness_zh.md)
- [docs/sheng-optimization-post-draft_zh.md](docs/sheng-optimization-post-draft_zh.md)

## 许可证与第三方材料

由 DotRedstone 原创的项目内容采用 [MIT License](LICENSE)。第三方源代码、
Linux 内核代码与补丁、固件、二进制文件和商标仍受各自条款约束，详情见
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

本移植使用的设备专有固件并非开源软件。文件出现在公开仓库中并不自动代表获得了
再分发许可。任何分发预构建镜像的人都需要自行确认其所在地对所有内含二进制文件的
再分发权限。法律风险最低的发布方式是仅发布源代码，并由用户从自己拥有的设备中
提取和提供固件。

权利人如认为仓库文件或 Release 产物涉及权利问题，可以通过 GitHub 请求复核；详见
`THIRD_PARTY_NOTICES.md`。本项目与 Xiaomi、Qualcomm 或其他组件厂商不存在隶属或
背书关系。

## 调试

ADB 通过 `mobile.adbd.enable` 启用。在成功的过渡期间，stage-1 的 ADB 可能会在 stage-2 接管 USB gadget 设置时短暂断开。

要离线检查生成的 boot image：

```bash
scripts/inspect-bootimg.sh out/mobile-bootimg
```

该辅助脚本会打印 `/etc/boot/config`、initrd applets 以及关键的启动标志（如 `boot_as_recovery`、`splash.disabled`、rootfs 挂载设置和 USB 特性）。

## 测试镜像凭据

RootFS 工作流分别为测试账户和 root 生成一次性随机密码，丢弃明文，仅将
yescrypt 哈希写入公开镜像。不要提交个人凭据。仓库本地默认不设密码。
两种配置都保留测试用户的本地自动登录和免密 sudo，同时关闭 SSH 密码认证和
SSH root 登录。长期使用时应通过私人下游 flake 替换测试用户配置。

## 免责声明

本项目是实验性 Mobile NixOS 移植。正常按照文档操作通常不会导致问题，但刷机、
分区和 slot 切换仍然具有风险。操作前请备份数据，并确认你理解每一条命令。

本项目不对因误操作、跳过文档步骤、刷错分区、设备差异或实验性驱动造成的无法启动、
数据丢失或硬件异常负责。源代码、说明文档、镜像和其他产物均按现状提供，不附带担保。
