# TODO

[English](TODO.md) | [简体中文](TODO_zh.md)

`sheng` 主线 `596b08b` 固定 Linux 7.3.0（`125eb0c`）。历史实测只适用于当时的镜像。
[v0.4.0 发布草案与签收单](docs/releases/v0.4.0-draft_zh.md)仍待实机签收。

## 图例

- `[x]` 已在 sheng 实机验证
- `[~]` 已接入或已通过离线检查，仍待实机签收或扩大验证
- `[ ]` 尚未完成
- `[-]` 当前阶段明确不做

## 历史实机验证

- [x] 使用非活动 `boot` slot 和独立 ext4 `linux` 分区的 Mobile NixOS
  Android 启动流程。
- [x] 可写 rootfs、stage-1 离线检查/扩容、ext4 健康监控，以及设备内
  `nixos-rebuild` 世代切换。
- [x] GNOME、gjs-osk、四向旋转、盖板处理、触控和电源键亮灭屏控制。
- [x] 早期镜像已验证双频 Wi-Fi 连接、USB-C 角色检测、OTG 和标准 USB-PD。
- [x] Qualcomm SSC 加速度计、距离、光感和指南针，经
  `iio-sensor-proxy` D-Bus 提供给桌面。
- [x] 前后摄通过 V4L2/CAMSS 抓取 RAW10 实际画面。
- [x] 在 stage-1 手动选择世代后，下一次启动跳过菜单，SSC/IIO 均为 `NRestarts=0`。
- [x] 早期 `3c61b05` Preview 已从 NixOS 直启 Android A，普通重启返回 NixOS，
  一次性请求已清空。

## Linux 7.3.0 待验证项

- [~] 在发布镜像上复测 GNOME 与桌面无关配置，核对世代切换、转屏、盖板和 SSC 启动。
- [~] 实屏核对 [stage-1 世代菜单](docs/boot-generation-menu_zh.md)的 3 秒倒计时、分页、长按连续移动与确认。
- [~] WCN7850 `c7-00108` 已通过双频扫描，两个频段仍需分别验证关联、获取地址、联网和重连。
- [~] 复测 NT36532E 原生触控与 Focus Pen 压感、倾斜、悬停和按键，检查绘画应用中的防误触。
  固定内核缺少 THP procfs 接口，默认关闭对应用户态处理器。
- [ ] 补齐 FPC1552 内核支持后复测 FPC1553 录入、验证及熄屏唤醒解锁。相关服务默认关闭。
- [~] 早期镜像已验证蓝牙控制器启动和 Focus Pen HID 重连，候选版需复测扫描与配对。
- [~] ALSA 播放/录音设备已枚举，音频用户态已接入；发布镜像仍需重复播放、录音
  和受控音质对比。
- [ ] 补齐缺失的 MiPPS 内核认证接口后复测私有快充。早期认证结果无法证明持续功率。
- [~] 电脑 C-to-C 充电遵循 USB 数据口电流限制；没有主机和 charger firmware
  允许更高档位的证据前，不强推电流。
- [~] RAW 相机可用，但 libcamera、自动曝光和完整桌面相机应用尚未完成。
- [~] zram 与用户 slice OOMD 策略已接入；宣称性能提升前，仍需在 sheng 上采集
  同负载的修改前后 PSI、压缩率、温度和应用存活报告。

## 发版阻断项

- [ ] 从同一提交构建 boot、minimal 与 GNOME rootfs，分别[绑定签收运行与产物](docs/mobile-nixos-7.3-rc_zh.md#签收三组附件)，
  核对摘要、模块 ABI、ext4 特性和恢复备份。
- [ ] minimal 至少启动三次，覆盖冷启动和热重启，核对系统状态、失败单元、coredump、
  根文件系统可写性和 UFS 错误。
- [~] 实机核对 minimal 控制台屏蔽与 tty3 登录，验证电源键唤醒 KMSCON 显示，
  两种 rootfs 分别签收曲面关机充电界面。系统挂起和休眠仍禁用。
- [ ] 每次发布前复核固件和二进制的再分发权限。

## 可选 U-Boot / EFI 专项签收

- [~] [DirectV4 与 Preview](docs/uboot-ui-entry-preview_zh.md) 已通过沙盒测试。
  两份镜像分别实测 ABL 切槽、UFS 32/96 项表识别和 Android A 往返，核对恢复入口与一次性请求消费。
- [~] 实屏核对图形菜单倒计时、触控、维护键、DMA 停机交接及 EFI 交接时显示无白闪。
- [~] 实机验证世代同步、更新中断恢复和可选 EFI 应用回退，核对 ESP 清单与默认项。

## 后续工作

- [ ] 接入 libcamera 调校/IPA 和完整桌面相机路径。
- [ ] 验证蓝牙音频 profile。启用系统睡眠前单独完成[挂起恢复验证](docs/sheng-suspend-audit_zh.md)。
- [ ] 在同一 PipeWire/WirePlumber 状态下做可重复的扬声器和麦克风 A/B 测试，
  同时公开测试方法。
- [ ] 使用外置功率计扩大充电器、线材、电量和温度覆盖。
- [ ] 解码剩余的 Xiaomi proximity payload 告警；只有应用确实需要时再单独暴露 gyro。
- [ ] 完善恢复文档，并自动生成脱敏的候选版健康检查包。
- [-] 当前 SSC + D-Bus 已满足桌面，不为“看起来更原生”单独编写 kernel IIO
  bridge；只有软件严格依赖 IIO sysfs 时再评估。
