# Sheng 候选版只读预检

使用 `scripts/sheng-device-preflight.py` 分次记录发布产物、ABL Fastboot、Android ADB 和 Linux。每次运行输出一个 JSON 对象，包含 UTC 时间和 `issues`；退出码 `1` 表示所请求的证据缺失或校验失败，仍可保留已取得的字段。`null` 表示当前接口未给出唯一可识别的值。操作前参照[候选版验收与回退指南](uboot-dualboot-rc_zh.md)确认备份和操作范围。历次实机结果见 [EFI 实验记录](uboot-efi-experiment_zh.md)和[发布审查清单](release-readiness_zh.md)，按对应构建查阅。

主机需要 Python 3.11 或更新版本。CI 产物核验另需 Bash 和 GNU 工具；ADB 与 Fastboot 采样分别需要对应的 Platform Tools 客户端和明确的目标 ID。Linux 可在设备上用 `--local` 执行，也可用 `--adb-serial` 在主机执行。`--esp` 和 `--boot-b` 需要运行系统已有相应读取权限，通常需要 root。命令不会提权、挂载、刷写、重启或切槽；由操作者在另行授权的步骤中到达每个采样点。输出省略目标 ID、账号、完整启动参数和 ROM 配置；示例中的日志重定向发生在执行命令的主机。

`adb shell -T` 可用时走原生 shell 通道。旧版 adbd 报告只支持 PTY 时，工具改用 `exec-out` 校验响应首尾和设备端退出码。Linux 身份采样读取同目录的 `sheng-boot-identity.sh`，因此应从完整仓库运行。响应截断会报告 ADB 传输错误，平台标识缺失会报告设备树身份缺失。

## 1. 固定候选来源

使用实际出包提交的完整 SHA。标准 CI 附件目录沿用发布指南中的结构，`--rootfs` 指向解包后的原始镜像，旁边须有 CI 生成的校验值、源 revision 和内核闭包文件。使用可信来源的附件。

```sh
candidate_commit=$(git -C /path/to/candidate-source rev-parse HEAD)
scripts/sheng-device-preflight.py artifacts --commit "$candidate_commit" \
  --boot-dir ./inputs/boot --esp-dir ./inputs/esp \
  --rootfs ./inputs/rootfs/nixos-sheng-example.img > artifacts.json

scripts/sheng-device-preflight.py file --commit "$candidate_commit" \
  ./inputs/independent-candidate.img > candidate.json
scripts/sheng-device-preflight.py file ./inputs/known-good-boot_b.img > rollback-image.json
```

`artifacts` 复用 `sheng-verify-efi-artifacts.sh`，校验 boot/ESP 的提交、内容和关键文件清单。指定 rootfs 时也校验其哈希、revision 以及与 ESP 相同的内核闭包。`file` 可登记任意本地候选或回退镜像；`declared_commit` 记录传入的出处，来源证明应引用对应的构建报告。

## 2. 分开记录 ABL 和 Android

在 ABL 界面分别采集启动前、退出 Android 后、回退后所需的快照。使用前确认 ID 对应同一台已授权设备。两种传输的 ID 可以不同，工具仅使用显式指定的目标。变量 `FASTBOOT_ID` 和 `ADB_ID` 由操作者在当前 shell 私下设置。

```sh
scripts/sheng-device-preflight.py abl --fastboot-serial "$FASTBOOT_ID" \
  --point before > direct-abl-before.json
# 操作者从 B 槽 U-Boot 菜单选择 Android，Android 的 ADB 可用后取样。
scripts/sheng-device-preflight.py android --adb-serial "$ADB_ID" \
  --path uboot-direct-a > direct-android.json
# 操作者单独回到 ABL，保持槽位观察有效。
scripts/sheng-device-preflight.py abl --fastboot-serial "$FASTBOOT_ID" \
  --point after > direct-abl-after.json
```

一次直启取证需要记录 U-Boot 菜单选择、前后两次 `abl_active_slot=b`、Android 的 `android_reported_slot=a` 和 `boot_completed=1`。若回程看到 A 槽，记录槽回退或路径不明并保留 B 槽可用性和重试计数。原生对照另取一组，目视确认从 ABL 原生启动 Android A，使用 `--path native-a`，并分别采样 ABL 活动槽 A 和 Android A 完成状态。两组证据均需记录是否经过人工切槽；直启的 ROM 属性也无法证明执行过 AVB。Fastboot 的 `is-userspace=no` 表示在 bootloader 接口；`fastbootd` 应回到 ABL 后重采。

## 3. 取证 Linux、ESP、回退镜像和 USB 根

```sh
scripts/sheng-device-preflight.py linux --adb-serial "$ADB_ID" --esp \
  --boot-b ./inputs/boot/sheng-u-boot-android-direct-v4-boot_b.img > linux-efi.json

scripts/sheng-device-preflight.py linux --adb-serial "$ADB_ID" \
  --boot-b ./inputs/known-good-boot_b.img > linux-rollback.json

scripts/sheng-device-preflight.py linux --local \
  --expected-usb-partuuid 12345678-1234-4234-8234-123456789abc > linux-usb.json
```

- `--boot-b` 仅从 Sheng Linux 的 `/dev/disk/by-partlabel/boot_b` 读候选长度的前缀，要求目标是块设备且容量足够，候选上限为 192 MiB。报告只有长度和 SHA-256。若输入为已知覆盖整个分区的备份，且其长度有先前独立容量记录支持，匹配可作为整分区回退证据。较短镜像的匹配仅覆盖其前缀。确认启动路径仍需独立的菜单和运行时证据。
- `--esp` 要求 `/boot` 的 FAT 层已挂载，复用 `sheng-efi status` 核验内部 `linux-boot` 和清单。核对默认项、内核版本、启动时与当前 NixOS 系统闭包的内核，以及默认世代条目所指向的 profile 内核。`requested_generation` 是启动参数请求的世代；可在手选旧世代时与 ESP 默认项不同。比较 `linux` 输出的 `esp.payload_sha256` 和 `artifacts` 输出的 `esp_payload_sha256`，可识别默认项使用的候选。世代同步会改写安装后的清单，清单整体哈希仅用于记录该时点。采样时暂停世代同步和 ESP 安装操作。
- USB 根由当前 `/` 的挂载和块设备父链确认。传入写盘前单独记录的根分区 PARTUUID；成功须同时满足 PARTUUID 相同和父链为 USB。报告记录实际 PARTUUID 的哈希、传输类型和是否使用 `linux` 分区标签对应的设备。overlay、RAM root、设备映射和缺失块设备元数据可能无法给出直接分区证据，需按候选启动架构单独取证。

## 4. 操作者记录

给每项写明候选哈希、UTC 时间和结果（通过、失败、未测），并附对应 JSON 文件名。目视证据只保留必要片段，避开可识别的设备和账号信息。

| 场景 | 应记录的现象 |
| --- | --- |
| 拔数据线冷启动、普通重启 | U-Boot/EFI 菜单、实体键和默认倒计时、是否白闪、目标系统与可操作桌面 |
| Android A 原生对照及 U-Boot 直启 | 实际菜单选择、Android 桌面、两对 ABL 与 ADB 证据、是否切槽、是否回到 NixOS |
| 完全关机后插墙充 | 是否跳过 U-Boot/EFI 菜单并出现电池 UI，拔线、电源键以及普通 USB 重启各自的结果 |
| 恢复键及 ABL 回程 | 音量上 + 电源的实际恢复画面、ABL 界面、能否再次引导 |
| 回刷已知镜像 | 实际写入范围、回刷后 ABL 证据、`boot_b` 读回范围、冷启动进入原系统 |
| USB 启动介质 | 实际插入介质、菜单条目、目标用户态、实际根分区核对和拔除后的恢复路径 |

离线回归 `python3 -B scripts/test-sheng-device-preflight.py` 使用合成 CI 附件和替身 ADB/Fastboot。
