# U-Boot 直启 Android A 槽：ROM 配置采集

当前直启入口只适用于 Xiaomi Pad 6S Pro 12.4（`sheng`）上解锁引导器、
使用动态分区的 Android A 槽。U-Boot 从设备自己的 A 槽读取启动镜像；
ROM 的启动设备和 fstab 后缀须从该 ROM 实际启动时采集。U-Boot 直启
没有执行 AVB 验证，因此脚本传给内核的状态为 `orange`；原生 Android A 槽
即使报告 `green`，也不能将其验证结论沿用到直启路径。
配置文件存放在 `linux-boot` ESP 的 `/SHENG/ANDROID.ENV`，不进入公共镜像。
持久 `boot_b` 测试须使用 `shengUbootAndroidDirectV4ProbeBootimg` 的 v4 产物，
先核对 [候选版镜像头与 B 槽兼容性](uboot-dualboot-rc_zh.md#b-槽-v4-封装兼容性)；
`shengUbootAndroidDirectProbeBootimg` 是 RAM 探针，不作为刷写镜像。
从 CI 下载测试镜像时，先在镜像及 `.sha256` 文件所在目录运行
`sha256sum -c sheng-u-boot-android-direct-v4-boot_b.img.sha256`。

## 采集与安装

先用原生 A 槽启动 Android，打开 USB 调试并连接电脑。电脑上运行：

```sh
python3 scripts/sheng-android-rom-config.py capture --output /tmp/sheng-android.env
```

脚本只提取启动所需的非个人参数，并要求 Android 报告设备为 `sheng`、
槽位为 `_a`。缺少参数或发现危险字符时会拒绝生成。
部分 ROM 限制 ADB 读取 `/proc/bootconfig` 或 `/proc/cmdline`；脚本会继续
使用 `getprop` 中的启动属性，所需字段仍缺失时才拒绝生成。
不要将生成文件提交到 Git。ROM 更新后应重新采集。

返回 B 槽 NixOS，确认它已经启动且电脑 ADB 可用，再安装配置：

```sh
python3 scripts/sheng-android-rom-config.py install --profile /tmp/sheng-android.env
```

安装程序要求 root ADB、设备树标识为 `xiaomi,sheng`、`/boot` 已挂载到
`linux-boot`，还会只读检查
`dtbo_a` 和 `dtbo_b` 是否有有效 Android DTBO 头且内容一致。现有
[双系统安装指南](install-dualboot_zh.md)会清空 `dtbo_b`；如果 B 槽仍为空，
先在 NixOS 下显式运行：

```sh
python3 scripts/sheng-android-rom-config.py prepare-dtbo-b --backup-dir ~/sheng-dtbo-backup
```

此命令先把 A/B 两份 DTBO 完整备份到新目录，仅在两分区大小相同、A 有有效
DTBO 头且 B 全为空时复制 A 到 B，写后逐字节校验。B 已有效但与 A 不同时
不会自动覆盖，须人工核对。不要将备份提交到 Git。

安装前，脚本还会按 [AOSP boot v4 镜像格式](https://android.googlesource.com/platform/system/tools/mkbootimg/+/refs/heads/main/include/bootimg/bootimg.h)
检查 A 槽 `boot`、`vendor_boot`、`init_boot` 和 `dtbo` 的有效长度：
它们必须分别落在当前 64/48/8/16 MiB 的已验证 RAM 读取窗口内，且分区
容量必须覆盖窗口。超出窗口的 ROM 会明确拒绝安装，需先扩展并验证
U-Boot 内存布局。

配置安装脚本会在旧配置存在时将其保留为
`ANDROID.ENV.previous`，并在写入后核对 SHA-256。只写 ESP 上的配置文件，
不写 A 槽、`boot_b`、`linux` 或 `userdata`。以后可删除配置文件以停用
Android 直启入口；U-Boot 菜单中的 NixOS 路径仍可用。

## U-Boot 启动时的边界

菜单选择 Android 后，U-Boot 先读取并检查配置，再从 A 槽分区表确认
`boot_a`、`vendor_boot_a`、`init_boot_a` 和 `dtbo_a` 足以覆盖固定读取窗口。
安装脚本已在写入配置前检查实际镜像长度；U-Boot 交接时再确认 boot header
属于 v4。当前交接继续使用 ABL 传入的设备树，未采用固定的
DTB/DTBO 索引。
失败时菜单区分配置缺失、分区布局不受支持、镜像读取失败和交接失败；
后两者会显示最后的 `Android probe` 阶段，便于定位而不写入 ESP 日志。
菜单默认选择 NixOS，等待 15 秒后自动启动；可用音量键选择 Android A，
电源键确认。由 ABL 明确报告的离线充电启动会跳过这层 U-Boot 菜单，直接交给
既有 EFI 与 NixOS 充电路径；普通按电源键且已接线的启动不应被归为充电启动。

配置采集解决了启动参数随 ROM 变化的问题，但**尚不构成跨 ROM 实机验收**。
Android 更新可能改变启动链、内存布局、ramdisk 或 AVB 行为；更新后必须
重新采集配置并验证 Android 桌面、ADB、活动槽仍为 B，以及返回 NixOS。
首次为其他 ROM 使用时应先备份 `boot_b` 和 ESP，并保留 Fastboot 回退路径。

2026-11-02 在本机原生 Android A 槽完成一次直启往返：Android 桌面可操作，
ADB 的 `sys.boot_completed=1`、`ro.boot.slot_suffix=_a`，Fastboot 活动槽仍为 B，
重启后进入 NixOS。2026-11-02 的 CI 附件版再次完成同一闭环；重新采集的
配置与原文件逐字节一致。该 ROM 刚接入 ADB 时报告 `orange`，待
`sys.boot_completed=1` 后报告 `green`，设备上同时运行着
`resetprop-rs` 属性修改进程。这支持启动后有用户空间属性改写，但尚未确认
具体模块。U-Boot 本身没有验证 A 槽镜像，因此不能据最终 `green` 将直启路径
视为已通过 AVB 验证；其他 ROM 也须单独核对。

2026-11-04 的 `boot_b` 测试版在本机完成三条启动路径验收：关机后插墙充直接
进入电池充电界面；连接电脑时从 Fastboot 重启默认进入 NixOS；拔线后按电源
冷启动依次出现 U-Boot 双系统菜单、NixOS 世代菜单并进入桌面。此前同一功能
分支的静默版经菜单直启 Android A，桌面可操作，且开机动画前不再显示探针日志。
ABL 在 USB 连接的硬复位中可同时报告 `HARD_RESET` 与 `USB_CHG`
（实测 `bootinfo.pureason=0x800011`）；U-Boot 将这类复位排除在离线充电之外，
也不向 EFI stage-1 传递充电原因。该处理与
[ABL 的充电启动判定](https://gitlab.com/Codeaurora/abl_tianocore_edk2/-/blob/797918c3bf59e2d65b4acb2acdfd6883a0605ee1/QcomModulePkg/Library/BootLib/UpdateCmdLine.c)
一致。本次只刷写 `boot_b`；未改动 `linux`、A 槽或 `userdata`。最终镜像的
Android A 直启尚未在同一轮重新目视验收。
