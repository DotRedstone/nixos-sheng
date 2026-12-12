# Sheng Mobile NixOS 7.3 候选版

标准入口使用 `mobileAndroidBootimg` 写入 `boot_b`，搭配同提交构建的 minimal
或 GNOME rootfs 写入 `linux`。候选基于 `sheng@784fe75`，固定 Linux
`7.3.0`（`125eb0c0bfb52e1ce3e15c1b8c976031fba09501`）和原有 flake
lock。minimal 的早期控制台在 systemd 启动前用 shell 内建命令读取充电模式，
避免文本控制台抢占电池画面。该修复源自 `7e5e810`，只改变 stage-2。

已安装、已验证的 U-Boot 设备可选用同提交的 `shengUbootEfiEsp`。它与传统
boot 共用相同的 Linux Image、设备树和 Mobile NixOS initrd 输入，可搭配任一
同内核 rootfs。ESP 产物是 `linux-boot` FAT 分区的文件树。U-Boot 固件、
GPT 准备和 Android 直启的整机验收见 [U-Boot 候选指南](uboot-dualboot-rc_zh.md)。

## 同一提交构建

从包含本指南的待验收提交读取完整 SHA，冻结构建 ref。所有 workflow 的
`headSha`、附件来源文件与该 SHA 一致后才配对。正式 `v0.3.1` 对应
Linux 7.1.8，是可保留的回退版本。

| 目标 | 工作流与输入 | 附件 |
| --- | --- | --- |
| `mobileAndroidBootimg` | `kernel.yml`（Build Sheng Kernel），`skip_release=true` | `sheng-mobile-nixos-boot`，含 `boot_sheng_nixos.img`、匹配模块归档和校验清单 |
| `mobileRootfsImage` | `nixos-rootfs.yml`（Build NixOS RootFS），`rootfs_flake_attr=mobileRootfsImage` | `nixos-sheng-rootfs-mobileRootfsImage` |
| `mobileRootfsImageGnome` | `nixos-rootfs.yml`，`rootfs_flake_attr=mobileRootfsImageGnome` | `nixos-sheng-rootfs-mobileRootfsImageGnome` |
| 可选 `shengUbootEfiEsp` | `sheng-uboot-efi-payload.yml`（Build Sheng U-Boot EFI payload），`build_full_stage2=false`；minimal rootfs 任务已构建对应 stage-2 | `sheng-uboot-efi-esp`，含 ESP 文件树、源提交和 manifest 校验文件 |
| 构造器与检查 | `flake-check.yml`（Check Public Flake），无输入 | 求值、回归测试和 lock 检查 |

以上构建工作流使用 `ubuntu-24.04-arm`。两种 rootfs 都选 `image_size=auto`
和 `skip_release=true`，并分别按 README 提供的方式输入测试账户的
`user_password_hash` 和 `root_password_hash`。默认用户名为 `luser`；
工作流将选定的测试凭据写入构建用的 `vars.nix`。下载测试 artifact 后无需运行
`Publish Release` 即可验收标准配对。

原生 ARM64 Linux 主机也可直接从干净的同一提交构建：

```sh
nix build ./nixos#mobileAndroidBootimg --no-write-lock-file -o out/mobile-bootimg
nix build ./nixos#mobileRootfsImage --no-write-lock-file -o out/mobile-rootfs
nix build ./nixos#mobileRootfsImageGnome --no-write-lock-file -o out/mobile-rootfs-gnome
# 可选
nix build ./nixos#shengUbootEfiEsp --no-write-lock-file -o out/sheng-uboot-efi-esp
```

## 离线验收与正式打包

1. 检查传统 boot 的 `source-revision`，及每个 rootfs 的
   `rootfs.source-revision`。进入各自的附件目录执行
   `sha256sum --check --strict sha256sums.txt`（boot）或
   `sha256sum --check --strict rootfs.sha256`（rootfs）。用
   `scripts/inspect-bootimg.sh` 核对传统 boot 的 initrd 与启动参数。
2. 比较 `kernel.store-path` 与两个 `rootfs.kernel.store-path`，要求完整
   Nix store 路径一致。核对模块归档的版本目录为 `7.3.0`，与 rootfs 的
   `/lib/modules/7.3.0` 对应。RootFS CI 只读挂载检查 stage-2 系统
   profile、模块、硬件固件、Nix 属主、ext4 几何和 `e2fsck -fn`。
3. 如需验收 EFI，在其附件目录依次执行
   `sha256sum --check --strict sheng-uboot-efi-esp.manifest.sha256`，读取
   `sheng-uboot-efi-esp.source-revision`，再到 `sheng-uboot-efi-esp/esp`
   执行 `sha256sum --check --strict manifest.sha256`。将
   `EFI/NixOS/*/kernel.store-path` 与传统 boot 和 rootfs 的内核路径逐字
   比对。EFI 包构建还检查 AA64 PE/COFF、FAT 布局及默认 BLS 条目。
4. 配对实机验收后，验收提交上的 `v*` tag 可触发 `publish-release.yml`，
   从同提交的构建记录选取附件。也可在同一 ref 手动指定 `tag_name` 与三个 run ID。
   可选 `release_name` 留空时，标题取 tag 和经过核对的 kernel 版本。
   正式打包重新校验两份缩小后的 ext4，以 7-Zip 流式解包逐字节比对，
   并生成 `build-provenance.txt` 与 `sha256sums.txt`。标准组合只包含
   传统 boot 和两种 rootfs、来源记录、校验文件及许可声明。解压任一
   rootfs 时应下载对应的全部分卷，再打开最后的 `.zip`。

## 实机验收与回退

- 核实设备确为 sheng、槽 A 的 Android 可启动，记录活动槽和 `linux` 容量，
  保留已知可用的配对 boot/rootfs、B 槽现有镜像及已修改的 DTBO/ESP 的备份。
  用 Fastboot 检查 `boot_b` 和 `linux` 容量。若现有 `linux` 容量不足，
  将分区调整作为单独的维护操作。标准更新保留 `userdata`、Android A 槽和
  其他 Android 分区。传统安装步骤及 DTBO 边界见
  [双系统安装指南](install-dualboot_zh.md)。
- 先验收 minimal。记录三次从冷启动或重启进入 stage-2 的结果，以及实体键
  选择旧世代后的一次性重启。检查 `uname -r`、`readlink -f
  /run/current-system/kernel`、`systemctl --failed`、`sheng-rootfs-status`
  和内核日志，核对模块 ABI、根文件系统可写且无 UFS I/O 错误。GNOME 使用
  同一 boot 单独验收桌面、转屏、键盘和盖板。
- minimal 和 GNOME 均测试完全关机后插墙充、电源键短按显示电量、长按进入正常
  系统、拔线关机，以及连 USB 普通重启仍进入正常系统。分别检查
  `/run/sheng-boot-ui.mode`、`systemctl status sheng-offline-charging.target`
  和实际屏幕。另测普通 PD、USB-C 主机、Wi-Fi 双频关联与联网、SSC、原生触控、
  音频和 RAW 相机。硬件状态和已知限制见 [README 状态表](../README.md#status)。
- 既有传统启动设备若只升级 stage-2 充电修复，且当前 boot 已有相同模式交接，
  可以激活新世代，并通过上一个世代回退。跨内核回退到 7.1.8 时同时恢复旧
  `boot_b` 与其对应的 `linux` rootfs。继续使用同一 7.3 rootfs 时，按传统
  链路核对 B 槽 DTBO 后，可回刷已验收的传统配对 boot。EFI 单独验收菜单、冷启动、充电
  和恢复键，安装及回退应以 [U-Boot 候选指南](uboot-dualboot-rc_zh.md) 为准。

本候选已通过全系统 flake 求值、x86_64 rootfs 打包检查、stage-1/stage-2
现有主机用例，以及用合成 ext4 对正式分卷打包和失败路径的离线验证。
实际 ARM64 镜像、挂载内容及整机行为以本提交的新构建和实机结果为准。
