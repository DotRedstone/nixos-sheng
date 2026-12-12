# Sheng 社区 Linux EFI 条目约定（实验性）

Sheng 的 B 槽 U-Boot 提供 UEFI 环境，当前由 `systemd-boot` 展示菜单。Linux 发行版按 [Boot Loader Specification Type #1](https://uapi-group.org/specifications/specs/boot_loader_specification/) 提供条目；不要求每个发行版修改 U-Boot。U-Boot 仍须解决 Sheng 的 UFS、显示、按键、充电和 EFI 交接问题。发行版负责内核、initrd、rootfs、固件和服务的适配与更新。

## 图形菜单的只读目录

Sheng 图形菜单扫描 `linux-boot` ESP 的 `loader/entries/*.conf`。NixOS 编号世代按编号降序排列，同号及无编号条目按文件名排序。图形菜单最多保留 48 个 NixOS 条目，完整扫描后保留排序靠前的条目，并为匹配的默认项保留一席。被省略的世代可从现有 systemd-boot 入口选择。

目录按 BLS 文件名解析 `loader.conf` 的默认项。精确匹配优先，简单的 `*` 和 `?` 模式按图形目录的世代顺序选择。默认项缺失、模式超出此范围（例如 `@saved` 或字符类）、候选同时匹配其他系统或坏条目、扫描不完整时，目录将 `default_nixos_idx` 留为 `-1`，交由 systemd-boot 决定。需要上游完整匹配规则、EFI 默认变量、启动计数、Type #2 UKI 或其他分区时，可走原 systemd-boot 入口。通过 systemd-boot 打开图形菜单的配置应保留独立默认入口，避免缺省交接再次打开图形菜单。[systemd-boot 默认项配置](https://www.freedesktop.org/software/systemd/man/latest/loader.conf.html)

目录接口提供 `nixos_total`、`nixos_count`、`other_total`、`skipped_count` 和 `scan_status`，界面可用总数与保留数提示省略条目。目录仅解析最多 95 字节的 ASCII BLS ID 和不满 2048 字节的条目文件，拒绝将截断值当作完整 ID。现有调用方可继续使用 `sheng_bls_load_from_esp`。需读取其他系统元数据时，可向 `sheng_bls_load_catalog_from_esp` 提供调用方持有的 `SHENG_BLS_DISCOVERY` 缓冲区。

每个条目的稳定 ID 为同一 ESP 内含 `.conf` 的文件名，以 ASCII 大小写无关方式比较。系统分组使用 `sheng_bls_system_id` 返回的类型和 ID。Sheng NixOS 条目归入同一组，其他条目使用其 `sort-key`，缺少有效 `sort-key` 时独立成组。需要将同一发行版的不同安装分组时，请配置不同的 `sort-key`。版本和标题均为显示字段，同名不影响条目身份。目录发现的其他 Linux 或 EFI 条目只提供元数据，启用和启动仍需下文的预检和各系统的实机验证。

## 提交给测试的文件

在**主机上的暂存 ESP 目录**准备 `loader/entries/<发行版>-<版本>.conf` 和它引用的文件。Linux EFI-stub 条目使用 `architecture aa64`，并包含 `title`、`version`、`options`、`linux`、`initrd` 和 `devicetree`。载荷路径必须在同一个 ESP 内，采用规范化的绝对路径；建议每个发行版使用自己的目录，避免覆盖 NixOS 文件。例如：

```text
title Example Linux (Sheng test)
version 1
sort-key example-linux
architecture aa64
options console=tty0 root=PARTUUID=<测试分区的 UUID> ro
linux /EFI/ExampleLinux/1/linux
initrd /EFI/ExampleLinux/1/initrd
devicetree /EFI/ExampleLinux/1/sm8550-xiaomi-sheng.dtb
```

这是条目格式示例，不是可启动配置。实际 rootfs 位置、内核命令行、驱动模块和固件应由该发行版的 Sheng 适配明确给出。若借用本项目内核，必须同时核对内核、DTB、模块和 rootfs 的版本一致性。不能把通用 arm64 用户态启动当作触摸、Wi-Fi、充电、桌面等硬件能力已适配。

在主机上运行：

```sh
python3 scripts/sheng-check-linux-efi-entry.py /path/to/staged-esp example-linux-1.conf
```

预检只读文件，检查条目、AA64 PE 内核、DTB 头、所引用 initrd 的存在性、同一 ESP 路径和符号链接，并打印载荷 SHA-256。它不核验来源签名、内核与 rootfs 的运行时兼容性，也不写设备。首次实机测试应保留 B 槽可启动备份，使用可回退的临时入口，记录屏幕、内核日志、`/etc/os-release`、PID 1、rootfs 挂载和返回 NixOS 的结果。预检通过后也不自动加入日常默认菜单。

Android 的 ABL/v4 启动链与 Linux Type #1 不同，不能套用这份条目约定。其他 EFI 系统须先分别证明固件接口和设备驱动可用，再定义对应适配器。
