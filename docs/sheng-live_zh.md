# Sheng 图形 Live 镜像（实验）

Sheng Live 提供内置 `linux-live` 分区和实验性 USB 整盘镜像两种入口。
两者共用 GNOME 配置，提供 **Install Plan Preview** 和 `sheng-storage-snapshot`。桌面使用
`live` 用户自动登录，提供 GNOME 原生触屏键盘、GNOME Console、文件管理器和
NetworkManager。网络配置、下载和 Nix 构建结果保存在各自的 Live 根分区。
此配置用于本机临时体验，允许本地无密码 sudo，关闭 SSH 与 ADB。
当前集成版本仍待实机验收。

## 内置 Live 分区

内核、设备树、initramfs、设备固件和 NixOS 系统都在同一张 ext4 镜像内。

在 AArch64 Linux 上运行，或为 Nix 配置可用的 AArch64 构建器。

```sh
nix build ./nixos#checks.aarch64-linux.shengLiveConfig --no-link
nix build ./nixos#packages.aarch64-linux.shengLiveImage -o out/sheng-live
stat -Lc '%s bytes' out/sheng-live/sheng-live.img
zstd -T0 -6 -o out/sheng-live.img.zst out/sheng-live/sheng-live.img
(cd out && sha256sum sheng-live.img.zst > sheng-live.img.zst.sha256)
```

也可运行原生 ARM64 工作流 [Build Sheng Graphical Live](../.github/workflows/sheng-graphical-live.yml)。
常规 PR、`sheng` 和 `feat/sheng-graphical-live-clean` 分支的构建只生成内置镜像。
手动选择默认的 `media=internal` 也生成内置镜像。附件 `sheng-graphical-live` 内含
`sheng-live.img.zst`、`sheng-live.img.zst.sha256` 和 `sheng-live.source-revision`。
两种镜像均校验 4 KiB ext4 几何、Nix 树属主、Wi-Fi c7 固件、EFI 载荷、GTK
桌面条目和两个命令入口。

`sheng-live.img` 是刷写文件。`.zst` 用于分发。预留空间按解压后的
镜像大小计算。若平板需要拉取大型包闭包或从源码构建，应另外给
`linux-live` 留出足够的空间。首次启动时会把 ext4 扩容到分区末尾。

### 从同一提交构建双介质候选

`ci/sheng-live-candidate` 是实验构建分支。推送包含工作流监测路径变更的候选时，
两个独立的原生 ARM64 作业分别生成内置与 USB 镜像。候选提交应包含该工作流。

```sh
git push origin HEAD:refs/heads/ci/sheng-live-candidate
```

从同一次运行下载 `sheng-graphical-live` 与 `sheng-usb-live`，核对
`sheng-live.source-revision` 和 `source-revision.txt` 均等于该运行的提交 SHA。
GitHub 的手动运行入口在工作流进入默认分支后可用。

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
nix build ./nixos#checks.aarch64-linux.shengUsbLiveConfig --no-link
nix build ./nixos#packages.aarch64-linux.shengUsbLiveImage -o out/sheng-usb-live
(cd out/sheng-usb-live && sha256sum --check --strict sha256sums.txt)
sgdisk --verify out/sheng-usb-live/arm64-live.img
sgdisk --info=2 out/sheng-usb-live/arm64-live.img
mtype -i 'out/sheng-usb-live/arm64-live.img@@1048576' ::/loader/entries/arm64-live.conf
```

从双介质候选构建获取 USB 附件，或在手动入口选择 `media=usb`。
从 `sheng-usb-live` 下载 `arm64-live.img`、
`sha256sums.txt` 和 `source-revision.txt`。打包器检查 AArch64 EFI 头、initramfs、DTB、
ext4、GPT 主备表及 ESP 文件，并读回根分区与配套 bundle 比较。CI 另外核对
产物摘要、检出提交、GPT 根分区 UUID 与 EFI 条目，并从匹配的 ext4 载荷验证桌面入口。
下载后可在解包目录用 `sha256sum --check --strict sha256sums.txt` 校验，再用上面的
`sgdisk` 和 `mtype` 检查 GPT 与 EFI 条目。EFI 条目的 `root=PARTUUID=…` 应与 GPT
第二分区的 `Partition unique GUID` 一致，大小写可忽略。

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

[离线验证](#离线验证)中的宿主打包检查使用合成启动载荷验证 GPT 主备表、FAT 文件、
4 KiB ext4 几何、构建的可重复性和错误输入拒绝。

## 安装计划预览

在 GNOME 应用列表打开 **Install Plan Preview**，通过 **Open plan…**
打开本地 JSON 文件，或点 **View sample** 查看合成示例。预览按字节比例
显示磁盘布局。导入安装计划时，窗口单独列出受影响的 Linux 分区。
容量概览使用二进制单位，带设备身份的视图还会显示精确的字节偏移和长度。

单独运行预览不依赖 Sheng 或 ARM64。以下命令适用于 x86_64 和 AArch64 Linux。

```sh
nix run --no-write-lock-file ./nixos#shengInstallPreview
nix run --no-write-lock-file ./nixos#shengInstallPreview -- --sample
nix run --no-write-lock-file ./nixos#shengInstallPreview -- --plan ./plan.json
```

### 导出只读磁盘快照

Live 终端已提供下列命令。将示例路径替换成要观察的整盘设备节点。
普通 Linux 主机可以先执行 `nix build ./nixos#shengInstallPreview`，再从
`./result/bin/` 运行同名命令。

```sh
sheng-storage-snapshot --disk /dev/sda > snapshot.json &&
  sheng-install-preview --plan snapshot.json
```

探测只读取 sysfs 和 `lsblk` 的 udev 属性，遇到容量未知、分区重复或范围重叠、
两次扫描结果不一致时以非零状态退出。`lsblk --bytes` 的 `SIZE` 是字节，
`START` 仍以 512 字节为单位。工具以 sysfs 核对两者，再按逻辑扇区大小检查对齐。
设备身份包含路径、主次设备号、内核启动 ID 和 `diskseq`，以及读取到的分区表 ID
与分区 UUID。快照记录采样时的状态，重新插拔或调整分区后应重新导出。

**Disk snapshot** 表示观测到的布局。识别为 GPT 时，相邻分区之间的间隙显示
为未分配。磁盘头尾可能含分区表元数据，工具无法读取 GPT 可用 LBA 边界，
因此将头尾空隙以及分区表类型未知时的所有空隙标为 **Unverified**。保护状态
和变更项由安装后端预检提供。实机快照含设备标识，截图和公开示例使用合成数据。

### 计划视图格式 v1

后端负责识别目标磁盘和受保护的分区，并导出显示所需的数据。预览仅检查
JSON 结构和字节区间，窗口会明确标注外部计划的目标磁盘未经本程序核验。
预览程序的输入是普通 JSON 文件。块设备观测由独立的 `sheng-storage-snapshot`
命令提供。当前交互限于打开文件、查看布局和展示计划，安装目标保持只读。

| 对象 | 字段 |
| --- | --- |
| 根对象 | `version` 为整数 `1`，`source` 为 `synthetic`（示例）、`backend`（计划）或 `observation`（快照），另有 `disk`、`regions` |
| `disk` | `model`、`label` 为供显示的字符串，`size_bytes` 为磁盘总长度。`observation` 必须带 `identity`，其中包含 `path`、`major_minor`、`boot_id`、`diskseq` 和可为空的 `table_uuid` |
| `regions[]` | `label` 为区域名称，`start_bytes` 和 `size_bytes` 分别为起点和长度，`kind` 为 `protected`、`linux`、`allocated`、`free`、`reserved` 或 `unknown`。磁盘有 `identity` 时，分区也须提供 `identity`，包含 `path`、`major_minor` 和可为空的 `partuuid` |
| 计划影响 | 只在计划替换现存 Linux 分区时，在对应的 `kind: linux` 区域附加 `effect: replace` |

输入为最多 128 KiB 的 UTF-8 JSON 普通文件，最多含 256 个区域。
所有容量和偏移均为整数，长度为正，最大值为有符号 64 位整数上限。
区域从字节 0 开始，按偏移升序连续覆盖整块磁盘，GPT 等元数据和空闲空间
需要显式列为区域。名称为 1 至 80 个字符，无首尾空白和控制类字符。
重复 JSON 字段、未知字段、未支持的版本和相互重叠的区域会导致整个文件被拒绝。
快照仅接受 `allocated`、`free`、`reserved` 和 `unknown` 区域。新版预览能载入
既有 v1 示例与计划。完整示例见 [sample.json](../nixos/packages/sheng-install-preview/sample.json)。

### 安装后端接入

安装后端接入点为 `storage_snapshot.preflight_view(observed, approved, *, protected, replacements)`。
`observed` 是新探测的布局，`approved` 是后端判定保护与替换项时使用的同结构
快照。后端须在已识别的机型上通过自己的预检，再传入对应的分区路径。投影函数
要求两份 GPT 布局完全匹配、GPT 与分区 UUID 可用，并拒绝重复、未知或同时
标为保护和替换的目标。分区名仅用于界面显示。写入前重新探测、备份和交互确认
由安装器负责。实际写入待事务核心和权限路径验收后接入。

## 离线验证

以下命令在 x86_64 Linux 上运行。预览包构建时执行解析和快照单元测试、
桌面文件校验，并用 Xvfb 启动 GTK 加载由合成 4 KiB 逻辑扇区夹具生成的快照。

```sh
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -v -s nixos/packages/sheng-install-preview
nix build ./nixos#packages.x86_64-linux.shengInstallPreview \
  ./nixos#checks.x86_64-linux.arm64LiveMedia \
  ./nixos#checks.x86_64-linux.shengUsbLiveConfig --max-jobs 1 --cores 2 --no-link -L
for profile in sheng-live sheng-live-usb; do
  nix eval --raw "./nixos#nixosConfigurations.$profile.config.system.build.toplevel.drvPath"
  printf '\n'
done
for image in shengLiveImage shengUsbLiveImage; do
  nix eval --raw "./nixos#packages.aarch64-linux.$image.drvPath"
  printf '\n'
done
```

宿主测试和求值覆盖打包、解析、GTK 界面及 ARM64 系统配置。真实镜像由上文的
原生 ARM64 构建路径生成。桌面、USB 接管及回退需按下表在平板验证。

## 平板验收矩阵

记录每份镜像清单、NixOS 源码修订、配套 U-Boot 修订和测试介质。USB 路径需要
支持 USB Host 和可移动介质 EFI 启动的 Sheng U-Boot，以及 512 字节逻辑扇区、
支持 USB Mass Storage BOT 的介质。

| 场景 | 操作与验收条件 |
| --- | --- |
| 内置 Live 冷启动 | 在 U-Boot 选择 **Boot Sheng Live**，确认进入 GNOME。用 `cat /proc/cmdline` 和 `findmnt -n -o SOURCE /` 确认根为内置 `linux-live`。 |
| USB Live 冷启动 | 固件从 USB ESP 执行 `EFI/BOOT/BOOTAA64.EFI`。Linux 接管 USB 后进入 GNOME，发现同一 USB 介质。核对 `/proc/cmdline`、`findmnt -n -o SOURCE /` 与 `lsblk -o NAME,TRAN,PARTUUID,MOUNTPOINTS`；USB 根的 PARTUUID 应与镜像一致。保留内置 `linux-live` 重测。 |
| 两种桌面 | 验证 GNOME 应用入口、触控、文件选择、滚动、旋转、缩放、屏幕键盘和 Wi-Fi。验证文件与 Nix 构建产物写入当前 Live 根，并在重启后可读。 |
| 只读观测 | 两种 Live 均以 `live` 用户运行快照命令，打开导出的文件，对照 GPT 核对磁盘身份、分区偏移与容量。快照显示 **Disk snapshot · Read-only**，保护和替换项由后端的计划提供。确认 `/mnt/vendor/persist` 为只读，并比对预览前后的目标 GPT 身份和布局。 |
| 安装计划预览 | 打开合成示例、外部计划和错误输入，核对受影响分区、只读提示及错误提示。后端接入后再使用实际预检输出核对保护和替换项。 |
| 回退 | USB 关机拔盘后冷启动并验证原系统。内置路径从 U-Boot 菜单选择原系统，必要时恢复已验收的 `linux-live` 镜像和配套的 `boot_b`。 |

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
