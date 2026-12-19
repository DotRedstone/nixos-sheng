# Sheng U-Boot 双系统候选版验收指南

## 范围与发布状态

候选基线为 `sheng@9d7d2c8`，整合历史实验 `314df47` 的 U-Boot 固件、独立
ESP、Android A 槽直启、EFI 世代同步及离线充电启动。保留主线 rfkill 提前加载、
无线及桌面并行、pd-mapper 解压路径和 iio-sensor-proxy 关机超时修复。
固定 Linux 7.3.0 `125eb0c0bfb52e1ce3e15c1b8c976031fba09501`，U-Boot
固定官方 `a06e89ab05eaa2b8344d521319399333cd760ae5`；其余 flake input 不变。
不包含其他系统的新适配、图形 Live 或 RAM Installer。独立 RAM storage recovery
仅提供离线分区维护环境，不是安装器，不会自动改写磁盘。

历史[实验记录](uboot-efi-experiment_zh.md)中的无白闪、充电、Android 直启结果属于
此前构建，不能外推至本候选。当前分支不得视为已发布版本，正式发布前须完成下列
构建和实机验收，并解决或明确接受硬件回归。

### 可选 EFI 图形菜单

单独构建 `nix build ./nixos#packages.x86_64-linux.shengBootUi -o out/sheng-boot-ui`，
产物为 `EFI/sheng/sheng-boot-ui.efi`。主屏上 NixOS 与 Android 的整块色面均可点按。
按下时，触点周围出现沿色面轮廓裁切的短暂扩散反馈。在同一色面抬起即启动，
在另一面、接缝或空白处抬起会取消。
有效按压或实体键会暂停倒计时。已解析的 NixOS 默认项在其名称下显示计时，否则计时独立显示。
触摸空白处时，原倒计时继续。
音量键移动独立焦点，电源键确认。

Generations 页可点选条目，再点 Start 启动；Default 标明已配置的默认项。
自定义标题按可用宽度折行，标题相同的条目显示各自的 BLS 文件名。多页时显示当前页码及
可用方向的翻页按钮，首尾不循环。往返翻页和离开该子页再返回会保留页内选择。
Tools 提供重启。图形菜单最多保留 48 个 NixOS 条目，包括可解析的默认世代。
点选 NixOS 和倒计时结束使用同一默认策略。配置或条目未读全、默认项无法确定时，
清除一次性选择并交给 systemd-boot 决定。明确选定的世代仍按其文件名交接。
一次性选择写入或清除失败时留在图形菜单。标准入口默认静默，已有的加载器超时策略会保留。
目录超量或需要选择其他 EFI 条目时，
从实体音量减键打开 U-Boot 的维护菜单并选择 **System boot entries (recovery)**。
详细的默认匹配、目录容量和发行版身份规则见[图形菜单的只读目录](community-linux-efi-entry_zh.md#图形菜单的只读目录)。

主屏在两个系统时使用曲面，系统更多时使用按页浏览的大触控区域。只在系统具有多个条目
时提供版本选择，NixOS 保留 Generations 入口。其他发行版通过各自的 Linux Type #1 条目
加载。Android A 仍使用专用交接。USB 和外部介质的发现依赖固件的设备支持。

包构建会运行主机预览及模拟输入检查。预览器
`nixos/packages/sheng-efi-apps/tools/preview_boot_ui.c` 与 EFI 共用绘制代码。
三个输出文件名依次对应主屏、Android 按键焦点和世代页。可继续指定宽、高、
`--long-catalog`（或 `--sample`），Android 按下态的输出文件名和从 1 开始的世代页码。
`--multiboot` 和 `--debian-android` 各输出一张对应组合的首页。
[一级图形入口](uboot-ui-entry-preview_zh.md)说明 Preview 镜像的默认启动路径、可选应用管理与回退。
普通 DirectV4 保留文本入口，安装应用不会切换固件。实机需检查触点映射、实体键和系统交接。

## 内核与用户态兼容性

| 项目 | 源码审计 | 候选处理及验收 |
| --- | --- | --- |
| 显示 | 固定显示时钟接管修订 | 冷启动及两个菜单交接无白闪需复测 |
| Wi-Fi | WCN7850 单次加载，rfkill 提前加载，NetworkManager 通过 udev 管理接口 | c7 固件已通过双频扫描 A/B 验证。新镜像待验证冷启动、关联和联网 |
| 传感器 | 主线 pd-mapper 路径和 iio-sensor-proxy 超时修复保留 | SSC、转屏、关机耗时与失败单元 |
| 指纹 | QCOMTEE、TEE、UFS BSG 配置存在；缺少 FPC1552 资源驱动及对应设备树节点 | FPC1553 服务与唤醒解锁默认关闭；保留模块源码。恢复支持需独立移植和实测 |
| 触控与笔 | 有 `nt36532e_ts` 原生输入模块，但无 `/proc/nvt_thp_{stream,raw,stylus}` 接口 | 默认关闭 THP 用户态处理器避免循环启动失败；保留原生输入与蓝牙笔状态服务，测试触点/压力/倾斜/悬停 |
| 音频 | DTS 声卡模型 Xiaomi-Pad6SPro、六个 CS35L43 前缀、WCD9380 与 UCM2 静态匹配；相关 Kconfig 保留 | 核对实际 ALSA mixer、耳机/扬声器、录音及待机；不能仅凭名称认定兼容 |
| MiPPS | 固定内核无 `request_vdm_cmd` 和 Xiaomi 私有认证接口 | 保留带 sysfs 条件的服务及 USB device-role 恢复；不承诺私有快充，验证普通 PD 和离线充电 |
| 模块 | 7.1.8 配置模板用于 7.3.0 effective Kconfig，旧 FPC1552 门禁移除 | 核对构建后的配置、模块版本及 rootfs 文件，不能混用旧内核模块 |

## 同一提交构建

在 x86_64 主机运行：

```sh
python3 -B scripts/test-sheng-android-rom-config.py
nix flake show ./nixos --no-write-lock-file
nix build ./nixos#packages.x86_64-linux.shengUbootAndroidDirectV4ProbeBootimg \
  --no-write-lock-file -o out/rc-uboot-v2
```

在原生 aarch64 CI 或构建机，从同一干净提交构建：

| 目标 | 输出/附件 | 部署用途 |
| --- | --- | --- |
| `shengUbootAndroidDirectV4ProbeBootimg` | 单文件 Android v4 镜像 / `sheng-u-boot-android-direct-v4-boot_b-experimental` | `boot_b`，须先验证该设备 ABL 对镜像头的兼容性 |
| `shengUbootEfiEsp` | `esp/` 文件树及 manifest / `sheng-uboot-efi-esp` | `linux-boot` FAT ESP；不是可直接 fastboot flash 的磁盘镜像 |
| `mobileRootfsImage` 或 `mobileRootfsImageGnome` | `rootfs.img` 或 CI `nixos-sheng-*.img` | `linux`，二选一，GNOME 镜像需核对容量 |
| `mobileAndroidBootimg` | `boot_sheng_nixos.img` 和匹配模块 / `sheng-mobile-nixos-boot` | 启动对应新 rootfs 的临时传统引导及兜底 |
| `shengUbootStorageRecoveryBootimg` | RAM-only recovery | 仅在确需存储维护时构建，禁止当安装器或持久 boot 镜像 |

对应 workflow：Build Sheng U-Boot EFI boot image、Build Sheng U-Boot EFI payload、
Build NixOS RootFS、Build Sheng Kernel、Check Public Flake；存储恢复按需单独运行。
在分支手动触发，Kernel 和 RootFS 保留 `upload_artifact=true`。正式发布流程针对传统启动链，
本候选不触发 tag 或发布。各附件先核对 `source-revision`，再核对 SHA-256：

```sh
scripts/sheng-verify-efi-artifacts.sh /path/to/direct-v4-artifact /path/to/esp-artifact <commit-sha>
# 在 rootfs artifact 目录
sha256sum -c rootfs.sha256
```

核对 `rootfs.source-revision` 与目标提交一致，比较 `rootfs.kernel.store-path`、
传统 boot 附件中的 `kernel.store-path` 和 ESP 的 `EFI/NixOS/*/kernel.store-path`；
三者必须完全一致。检查 rootfs 的有效模块、固件和 ext4 完整性，保留已知可启动的
旧 boot/rootfs 配对。

### B 槽 v4 封装兼容性

初始候选（`288b7ec`）的 v4 镜像省略了版本字段。在 device-lab 的首次实机测试中，
ABL 未进入 U-Boot 即返回 A 槽，B 槽为 unbootable、successful=no、retry-count=6。
该现象与独立 sheng-u-boot 仓库 `e569053` 修复前的历史记录一致。候选现已同步
其经过先前冷启动验证的封装参数，且构建时校验 v4 header 大小及版本字段。
本次 x86_64 重建只改变版本字段内的三个字节，U-Boot 固件、DTB 和其余镜像内容均
保持一致。仍须在此次目标设备上确认冷启动；这些字段不是 Android ROM 版本或
实际安全补丁状态的证明，也不能推广给其他 ABL/ROM。

v4 启动链须保留与设备匹配的 `vendor_boot_b`、`dtbo_b`、`init_boot_b`（若使用）、
`vbmeta_b` 及相关配套分区。已有 B 槽备份时先核对它们的兼容性和完整性，避免
因配套分区同时变更而无法定位。没有 ABL 具体错误日志时，槽位状态无法唯一证明
故障原因。若修订后仍失败，应保留日志，停止重复刷写并核对已知可启动的 B 槽
配套分区备份；不要关闭验证或随意修改版本、DTBO、slot 元数据。legacy v0 直启
探针使用不同的 gzip/DTB 和 ramdisk 布局，不是该 v4 修复的单变量对照。

### RootFS 打包验收

device-lab 已确认早期候选的 U-Boot、ESP、pd-mapper 和 Type-C 路径可用，
但旧 rootfs 存在构建用户属主污染和块大小不对齐的问题。原始 CI 镜像的
`/nix`、store 项和 profile 链接为 `1000:100`；其文件长度为 6,853,591,007
字节，而 ext4 有效长度为 6,853,586,944 字节。前者导致 NetworkManager
拒绝插件（与 issue #30 的症状吻合）、logrotate 和 Home Manager 失败；
后者导致 Fastboot 无法正确处理镜像。

新构建在 fakeroot 会话内生成 ext4，按 4 KiB 向上对齐估算容量，并在
CI 只读挂载中检查完整 Nix 树属主及文件长度。旧镜像不得用于复测或发布。
从修复后的分支重建 rootfs；若当前 boot 与 ESP 仍使用完全匹配的内核闭包，
本次修复仅需更新 `linux`，不改变 `boot_b`、ESP 及配套 DTBO。
下一轮重点复测 Fastboot 刷写、NetworkManager Wi-Fi 管理和联网、
logrotate、Home Manager 与 Nix DB 访问。构建检查不替代实机验证。

### Wi-Fi 单次加载与固件验证

device-lab 已验证修订后的 RootFS 可直接刷入，NetworkManager 能加载 Wi-Fi
插件并管理 `wlp1s0`。随后发现 7.3.0 的旧两轮初始化在首次枚举成功后，
卸载驱动时出现 QMI mode-off 超时，重载后又出现 WMI 超时，接口停在
`unavailable`。

参考 `exp/7.3-wifi-single-pass` 的 `ca0d619`，启动服务只显式加载一次
`ath12k_wifi7`。NetworkManager 通过常规 udev 事件管理板载接口，
桌面和网络服务继续与模块初始化并行。RootFS v3（`8d32c07`）消除了卸载时的
QMI mode-off 超时，旧固件在首次激活接口时仍出现 WMI 16387 超时。

device-lab 在内核 `125eb0c`、单次加载和原始 `board-2.bin` 下，只将
`amss.bin` 和 `m3.bin` 换成上游 `c7-00108`。启动日志确认
`WLAN.HMT.1.1.c7-00108-QCAHMTSWPL_V1.0_V2.0_SILICONZ_UPSTREAM-3`，
本轮未见 WMI 16387 或 QMI 错误。NetworkManager 中的 `wlp1s0` 到达
`disconnected`，一次扫描发现 2.4 GHz 11 个和 5 GHz 12 个接入点。

stage-2 固件包从 [linux-firmware 固定提交](https://kernel.googlesource.com/pub/scm/linux/kernel/git/iwlwifi/linux-firmware/+/6fb33265936075ee1bb5a31786a4fe1b30fdd001)
按 SHA-256 获取这两个文件，保留 Sheng 的板级数据库，并同时供
NixOS 运行时固件搜索路径和 RootFS 的 `/lib/firmware` 使用。
CI 从只读挂载的镜像校验三个文件的 SHA-256 和 `0:0` 属主。
首次使用集成镜像时验证固件版本、两频段扫描、关联和实际联网。
在已通过验收的启动链上，确认 ESP 内核与新 RootFS 的内核闭包一致后，只需更新
`linux` 分区。Wi-Fi 在 stage-2 加载，回退可恢复此前的配对 RootFS。

```sh
journalctl -b -u sheng-wifi-modules -u NetworkManager -u wpa_supplicant --no-pager
journalctl -b -k --no-pager | grep -Ei 'ath12k|wmi|qmi'
nmcli -f DEVICE,TYPE,STATE device status
nmcli -f FREQ,IN-USE device wifi list --rescan yes
systemd-analyze critical-chain graphical.target
```

## device-lab 顺序和回退

使用[只读预检指南](device-preflight_zh.md)记录每个候选的产物、独立 ABL 与 ADB 采样、运行系统和人工观察。

1. 确认设备为 sheng、实际 A/B 槽、各分区容量和 GPT，备份 `boot_b`、`dtbo_b`、
   ESP、rootfs/用户数据及 GPT。确认 Android A 能原生启动及可回 ABL fastboot。
   不触碰 A 槽镜像、`userdata`、`super`、固件分区。
2. 仅在已具备独立 `linux-boot` FAT ESP 的设备继续；不存在时须另行审核 GPT、
   离线 ext4 缩容和备份。历史 `sheng-create-efi-esp.sh` 绑定当时唯一分区布局，
   不是通用安装脚本，禁止在不同设备布局盲用。
3. 由原生 Android A 采集配置，随后回到 B 槽 NixOS。按
   [ROM 配置指南](uboot-android-rom-profile_zh.md)核对 A/B DTBO 和镜像范围。
   只有 B 槽 DTBO 全空且脚本明确通过保护检查时才考虑带备份的准备操作；
   不执行旧安装指南中的 `fastboot erase dtbo_b`。
4. 经授权刷入匹配 rootfs 到 `linux`。通过对应传统 Mobile NixOS boot 镜像启动新
   rootfs，确认 `uname -r`、系统闭包与模块匹配。安装 ESP 时必须在运行匹配内核的
   新系统中执行 `sudo sheng-efi install /path/to/esp`，并查看 `sheng-efi status`；
   不覆盖整块 `linux-boot`。已有旧载荷及 Android 配置应备份并保留。
5. 在新 rootfs 中完成 ROM 配置安装，再核对 ESP manifest、默认项、B 槽备份及
   Android v4 封装接受性。仅经 device-lab 明确授权后刷候选 `boot_b` 并启动 B 槽。
6. 验收开机和普通重启、U-Boot 双系统菜单（默认 NixOS、15 秒、实体键）、
   EFI 世代选择/长按、内核交接无白闪、stage-2 以及同内核世代增删和回退；
   关机插墙充跳过两级菜单、拔线/电源键和 USB 连接下 Fastboot 重启；
   Android A 桌面与 ADB、`sys.boot_completed=1`、`ro.boot.slot_suffix=_a`，
   核对 ABL 活动槽仍为 B 并重启回 NixOS。直启不执行 AVB，不能用 ROM 后报状态
   认定通过 AVB。验证恢复键及 `sheng-reboot-bootloader`。
7. 记录 `systemctl is-system-running`、`systemctl --failed`、`uname -r`、
   `bootctl --esp-path=/boot list`、`sudo sheng-efi status`、`iw dev`、
   `rfkill list`、`/sys/class/typec`、SSC 及音频实测。核对实际硬件回归和关机耗时。

无法进入系统时，由 ABL fastboot 恢复已知可启动的同代传统 boot 镜像。
若回退到旧 7.1.8 系统，必须同时恢复其匹配 rootfs，不能仅回刷旧 boot；必要时从
离线环境恢复 ESP 备份、经核对后恢复 DTBO。仅当当前内核仍与旧 EFI 载荷匹配时
才使用 `sheng-efi rollback`。任何回退都不应清空 Android A 或 userdata。
