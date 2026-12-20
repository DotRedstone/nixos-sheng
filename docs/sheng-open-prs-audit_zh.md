# sheng 硬件 PR 离线审计

以 `sheng@15c3d7b` 为准。**建议关闭 4 项，挑拣 1 项，保留待验 3 项。** 需要优先处理的是 #62 的写盘前检查。就挂起而言，#48 可检验播放后的恢复异常，#49 会引入新的唤醒源，#46 只改变服务启动等待。三者均不足以解除睡眠禁令。

## 处置表

以下为本地 `origin/*` 快照，编号按历史 PR 元数据与仓库记录对应。未查询 GitHub 实时状态，未执行关闭或合并。若后续处置时 head、base 或替代分支有变，应复核新增差异。

| PR | 原目标快照 → 候选分支与 head | 建议 | 相对主线的剩余价值 |
| --- | --- | --- | --- |
| #46 | `a729f24` → `exp/7.3-ssc-readiness@e369e92` | [可关闭] | 仅放宽 SSC 启动等待，保留历史测量方法 |
| #48 | `a729f24` → `exp/7.3-cs35l43-standby-validation@0a2aee7` | [保留待验] | 六路功放的 standby 对照，功耗方向未知 |
| #49 | `a729f24` → `exp/7.3-fpc1553-validation@e9eab5e` | [保留待验] | 缺失的资源与 IRQ 驱动，需先修唤醒生命周期和 ABI |
| #51 | `e379b59` → `codex/exp-uboot-efi-readiness@4d123b7` | [可关闭] | EFI 管理器回退、配对校验和探针已有后继实现 |
| #55 | `e0a74cd` → `codex/fix-uboot-remove-phase-probe@8134447` | [可关闭] | 主线已去掉临时三色探针，保留显示时钟修复 |
| #58 | `735c224` → `codex/feat-sheng-installer@788817c` | [可关闭] | 安装器与 Live 已分拆到 #62、#63，需保留两个后继 |
| #62 | `2bcde2e` → `feat/sheng-installer-clean@455fbb9` | [需挑拣] | **写入保护补齐且恢复验收通过后方可挑拣**，原版会放过危险的分区布局 |
| #63 | `2bcde2e` → `feat/sheng-graphical-live-clean@b111cf9` | [保留待验] | 独立 GNOME Live，需验证启动目标、权限隔离和回程 |

前三项的目标是 `exp/upstream-7.3-validation`，内核为 `9ce9cb0e`。#51、#55、#58 分别面向 `exp/uboot-efi`、`codex/exp-dispcc-pll0-mdp-handoff`、`codex/release-uboot-dualboot-preview`。这六个 head 与主线的共同祖先均为 `18489cb`。#62、#63 从 `sheng@2bcde2e` 分出。先用 `git diff <原目标>...<head>` 确认 PR 自身改动，再用 `git diff <head> 15c3d7b -- <路径>`、`git cherry -v 15c3d7b <head> <原目标>` 检查移植和替代关系。下文“可关闭”包括放弃无充分依据的改动，不表示所有提交都已合入。

## 挂起相关的三个候选

内核位置按 `linux-sheng@125eb0c0bfb52e1ce3e15c1b8c976031fba09501`，板级 DTS 为 `arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dts`。Android 按 `android_kernel_xiaomi_sheng@9e39dbffd` 的 `sources/k618/`，`ws/common/Makefile:2–4` 为 6.18.39。另交叉检查本地历史 vendor DTBO 反编译件 `47.dts`、`48.dts`，两者的 model 均为 `Qualcomm Technologies, Inc. 8550 sheng`。编号为归档序号，与 PR 号无关。归档反映板级连线，不能确认某次 Android 启动选择了哪个 overlay。

### #48　六颗 CS35L43 的低功耗模式

**真实差异。** NixOS 侧只有验证 workflow 与内核来源、锁定值。内核 `024eda33839548f8a1f1c3e8f578a0ad0cc49a54` 在六节点各加一行 `cirrus,low-pwr-mode-standby;`。它和 `125eb0c` 同父，直接切换会丢失 `drivers/clk/qcom/dispcc-sm8550.c:1809–1821` 的 EFI PLL0/MDP 接管修复。后续只移植这六行到同一显示基线，不合并旧锁文件。

- 板级 DTS:1124–1251 的 I²C5 和 I²C8 各有 `0x40/41/42`，依次为 TRL/TLH/TLL 和 BLH/BLL/BRL，共用 GPIO90。驱动 `sound/soc/codecs/cs35l43.c:2702–2721` 对复位线忙按共享处理，不宜单独拉低复位做对照。`nixos/hardware/hardware.nix:196–213` 加载 I²C 模块，`nixos/hardware/audio/ucm2/Xiaomi/sheng/HiFi.conf:57–81` 成组切六路 AMP 开关，播放 PCM 为双声道。声卡枚举不能证明六路实际出声。
- `cs35l43-i2c.c:94,103` 匹配 `cirrus,cs35l43`，`cs35l43-tables.c:541–543` 只注册 runtime PM。`include/sound/cs35l43.h:102–103` 定义 0 为 hibernate、1 为 standby。`cs35l43.c:2467` 按属性存在性读布尔值，**回退须删属性，写成 `<0>` 仍为真**。此前[历史审计](sheng-7.3-upstream-audit.md)提及的 `Documentation/devicetree/bindings/sound/cs35l43.txt` 在这两个内核提交中均未列该属性，驱动支持与 binding 覆盖应分别记录。
- `cs35l43.c:977–979,1510–1519,1565–1568,2792–2804,2834–2843` 显示 standby 在 DSP 启动后发 `PREVENT_HIBERNATE`，跳过 3 秒 autosuspend 初始化和 DAPM 的 hibernate 恢复检查，功放下电时额外清全局使能。它可能绕开 `1440–1499` 的 DSP 休眠与退出故障，也可能增加静置电流。这里没有直接修正系统级 suspend 回调的超时。
- Android 设备目录 `configs/modules/source-kernel/vendor.load:193` 对应 `sheng-ports/cs35l43/Kbuild:3–4` 的 `cs35l43_dlkm`。同目录 `cs35l43-i2c.c:98,107`、`cs35l43.c:1114–1116,2618,2634,2966–2967,3012–3013,3060` 与 `cs35l43-tables.c:545–547` 有同一布尔解析和 runtime PM 分支，另设置 ignore-suspend widgets。归档 `48.dts:15229–15377` 六颗均有该属性 `<1>` 且复位为 `0x5a`，与候选布尔写法等效。两套音频路由与固件行为仍需各自验证。

**验收。** 同样的诊断内核配置、DSP 固件、音量、USB 与供电条件下，对照无属性和仅六行变更。分别记录冷启动未播放、播放后关闭 PCM 且空闲超过 3 秒的六个 I²C 设备 `power/runtime_status`、邮箱错误和首个失败阶段。按[单阶段流程](sheng-suspend-audit_zh.md#逐档运行)核对挂起返回、六路是否均能出声、有无爆音和首声延迟。实际静置电流、温升与真实睡眠驻留另测。若仅消除邮箱报错却有功耗或漏声退化，继续保留实验状态。

### #49　FPC1553 的资源驱动与唤醒

**取证边界。** `e9eab5e` 固定 `fdd45d290d1c89d4af812c4073158a2db65769fa`，并在 `nixos/hardware/xiaomi-sheng/kernel/default.nix:78` 强制检查 `CONFIG_INPUT_FPC1552=y`。本地内核对象库缺少该完整提交。使用对应内核 PR #5 的离线 diff，在 `125eb0c` 的临时副本上通过 `git apply --check`，应用后用 `git hash-object` 对齐补丁四个目标 blob 前缀。DTS 为 `1658285555da`，`drivers/input/misc/` 下 Kconfig、Makefile、fpc1552.c 分别为 `3c1193ac799b`、`f2085040c8c6`、`a0719be389da`。以下行号指该补丁结果。原 PR 完整提交、原始目标 DTB 与 NAR 均未独立验证，不能将归档还原结果等同于原 PR 的整核构建。

**可独立复核的范围。** [参考补丁](patches/fpc1553-wake-cleanup-draft.patch)携带候选 DTS、Kconfig、Makefile 和修改过的驱动。运行 `bash scripts/test-sheng-fpc1553-patch.sh "$KERNEL_REPO"`（本地 linux-sheng 路径），在发行配置锁定的 `125eb0c` 临时副本重算前三个完整 blob 哈希，核对 DTB 和 AArch64 对象，并用 ASan/UBSan 测试实际驱动函数。客户端仓库路径可作为第二个参数。旧 `a0719be389da` 的行号及缺陷只适用于归档原版，新草案不复用旧驱动哈希。板级接线是 DTS 声明，未做电气确认。构建范围及 ABI 见[指纹方案](sheng-audio-fingerprint-next_zh.md)。

| 项目 | 7.3 基线及 #49 | Android 6.18.39 与历史板级描述 |
| --- | --- | --- |
| 绑定、引脚、供电 | 现有 DTS:576 有 L9B，无指纹节点。候选 DTS:118–128,1862–1878 用 `fpc,fpc1020`、`fp_vdd_vreg-supply`、GPIO41 reset 低初值和 GPIO40 上升沿 IRQ 下拉。SoC `sm8550.dtsi:2106–2153,5280–5282,5428–5430` 的冲突复用 I²C3/SPI3 均禁用，板级未开启 | `vendor.load:235`、`sheng-ports/fingerprint/Kbuild:4–5` 将 `fpc1020_tee.o` 链入 `fpc1552.ko`。归档 `48.dts:2683–2695,2755–2804,4034` 同 compatible、L9B 和 GPIO 编号，使用 `fpc,gpio_*` 与三个 pinctrl 状态，IRQ flags 为 0 |
| 复位、申请 IRQ | `fpc1552.c:52–94,203–228,268–325,334–346` 使用描述符，probe 注册线程 IRQ，`device_prepare` 上电并复位。高、低、高分别约 0.1、5、5 ms | `sheng-ports/fingerprint/fpc1020_tee.c:62–67,185–208,475–490,646,1206,1301` 通过 pinctrl 同时序复位，GPIO 转 IRQ，驱动显式指定上升沿和 ONESHOT。私有 DT 属性不能原样搬到新驱动 |
| 唤醒 | `fpc1552.c:21,98–108,172–201,279,308–331` 默认使能，注册 wake IRQ，线程可报 2 秒唤醒事件。`drivers/pinctrl/qcom/pinctrl-sm8550.c:1716` 有 GPIO40 → PDC 77，`drivers/base/power/wakeirq.c:361–373` 还取决于 `device_may_wakeup()` | `fpc1020_tee.c:59,265,871–889,965–978,1204–1215` 有显式 IRQ 唤醒、2 秒保持与灭屏等待状态消费。该处 `IRQF_NO_SUSPEND` 在注释中 |

**阻止直接合入的原因。** 主线 `config.aarch64:3138` 虽写 `y`，缺少符号定义时 `olddefconfig` 实际删除了它。`nixos/configuration.nix:111–113` 默认关闭指纹与唤醒解锁，`nixos/modules/sheng-fingerprint.nix:83–105` 依赖用户态匹配结果。当前内核不会因这份未合入的驱动唤醒。候选即使用户态服务关闭也会在 probe 时注册 wake IRQ，供电状态与唤醒许可需分别检查。

**本地草案的收敛结果。** 历史实现 `139–161,231–248` 的 `fingerdown_wait` 仅保存状态。删除属性后必须配套[实验客户端补丁](patches/fpc1553-client-drop-wait-draft.patch)，锁定客户端之前依赖写入成功。保留 `irq=ack` 的非消费语义，短脉冲由成功读取 `irq` 消费。私有唤醒入口复用 `power/wakeup` 的策略。`devm_pm_set_wake_irq` 绑定失败时，驱动核心逆序撤销已登记的动作，仅撤销本驱动创建的能力。[驱动和客户端](sheng-audio-fingerprint-next_zh.md#草案中的唤醒事件与下电)新增标准唤醒写入排空、上下电失败保护、准备状态读回和有期限的资格查询。采集不接管系统唤醒授权。测试覆盖动作登记失败、已有平台策略、撤销与重绑交错、持续零资格时取消及资源释放顺序。以上仅适用于配套草案，未改变 PR 本身。

**保留待验。** 专用绑定、私有 ABI 文档、完整用户态与镜像配对仍是合入条件。先比较未准备、上电、待机各态下 `irq_count`、中断增量、`wakeup_sources` 与实测唤醒原因，验证禁用唤醒和清理，再独立验收登记、正确和错误指纹匹配、解锁。历史 probe、TEE 枚举与 [fprintd 记录](sheng-7.3-upstream-audit.md)只覆盖探测阶段。出现误唤醒时回退内核、DTB 与客户端。

### #46　SSC 就绪窗口

`f45ad2f` 修改 `nixos/hardware/xiaomi-sheng/sensors/default.nix:65–79,210–257` 的等待逻辑，`e369e92` 增加验证 CI。`adsprpcd-sensorspd.ExecStartPost` 与 `iio-sensor-proxy.ExecStartPre` 都用 `ssccli --sensor light --timeout 1`。候选把 6 次改为 30 次，两处 `TimeoutStartSec` 从 20 秒改为 90 秒。每次失败另等 1 秒，两个服务串行且存在失败重启策略，失效时会拖长启动。没有修改内核挂起回调或恢复路径。

主线保留 6 次和 20 秒，已有 `b264523` 读取实际解压映射、`dc917bb` 限制代理停止等待为 5 秒。[历史样本](sheng-7.3-upstream-audit.md)首次就成功，另有 ADSP subsystem event timeout。建议关闭长等待草案。只有在映射和 ADSP 正常、同一次启动记录证明首次有效数据确实晚于旧窗口时，再考虑有界的就绪通知。保留单次启动的服务时间线、光照和姿态变化值，不能用服务 active 代替数据有效性。

## EFI、安装器与 Live 的替代关系

### #51　EFI 引导管理器回退与产物配对

- `6241bf6` 备份和恢复管理器，`f7d45f4` 记录源提交，`6185146` 检查内核闭包。#60 合并点 `3f5a4bd` 的 `nixos/modules/sheng-uboot-efi.nix:185,228,285,314` 已有这些回退与闭包检查。主线经 #64 和 `e17dd1e` 继续加固，现见 `nixos/scripts/sheng-efi.sh:56–59,76–83,163–212` 与 `sheng-efi-generations.sh:72–95`。
- `.github/workflows/sheng-uboot-efi-{bootimg,payload}.yml` 仍写 `.source-revision`，`scripts/sheng-verify-efi-artifacts.sh:21–43,78–86` 对齐提交及载荷标识。`nixos/packages/sheng-uboot-efi-esp.nix`、`scripts/sheng-check-linux-efi-entry.py`、`scripts/sheng-build-alpine-initrd-probe.sh` 和 `scripts/sheng-build-linux-rootfs-probe-initrd.sh`与候选对应文件相同。
- 建议关闭并指向主线的 [EFI 指南](uboot-dualboot-rc_zh.md)。直接回用候选会带回 #48 的 `024eda338` 和旧引导布局。保留对旧管理器丢失、两套载荷内核不同、世代切换中断的拒绝与恢复测试。

### #55　移除白闪阶段探针

`a7298b8` 只删除 `nixos/patches/u-boot/sheng-baseline/sheng/0006-efi-exit-phase-colors.patch` 和包的引用，`8134447` 更新说明。主线文件和引用均已消失。`nixos/packages/sheng-uboot-android-bootimg.nix:37–59` 仍有其他名为 0006 的补丁，负责 simplefb 和充电路径，不可按序号清理。主线保留 `125eb0c`，启动白闪与 suspend 返回黑屏要分别验收。[历史记录](uboot-efi-experiment_zh.md)已包含移除阶段色和当时的目视限制。关闭即可，后续回归应核对实际镜像无探针和正常显示接管。

### #58　旧预览分支上的安装器与 Live

此分支已超出原始安装器范围。`d7db2d8` 之后经 #59 接入图形 Live，当前快照为 `788817c`。对照后继分支见 `a77c4d8:docs/sheng-installer-acceptance_zh.md:12` 和以下源码结果。

| 增量 | 核查结果 | 处置 |
| --- | --- | --- |
| 映射、代理关机、Wi-Fi 并行启动、rfkill、说明 | `git cherry -v 15c3d7b 788817c 735c224` 对 `7e60662 5dddbe7 85831f3 41722cf f48af14` 均标记为 `-` | 已有等价补丁，主线另有无线加载调整 |
| 安装器、测试和 FIT | 与 #62 的 `scripts/{sheng-installer,test-sheng-installer}.py`、`nixos/packages/sheng-installer{.its,-fit.nix}` 逐文件相同 | 继续审查 #62 与其安全修复 |
| GNOME Live | 与 #63 的 `nixos/profiles/sheng-live.nix`、`nixos/modules/sheng-rootfs-health.nix` 相同，`sheng-live-efi.nix` 仅文件头变化 | 保留 #63 的新镜像生成与检查逻辑 |

旧 `nixos/hardware/mobile.nix` 在生成 ext4 后用 `truncate` 补齐长度，#63 沿用主线在 mkfs 前对齐、fakeroot 保留属主并核对 ext4 实际范围的流程。旧 workflow 与说明依赖预览分支。建议关联 #62、#63 后关闭 #58，避免把预览版的固件、无线和打包实现带回主线。**安装器和 Live 仍未进入 `15c3d7b`。**

### #62　RAM 安装器需要补齐写入保护

主线已有 RAM recovery，缺少 `26204e3` 的安装器、FIT 和 `/run/sheng-storage-installer-v1` 标记。`nixos/flake.nix:357–364,384–390,401–406` 提供启动镜像别名、FIT 和双架构主机检查，`a727432` 增加 CI。`scripts/sheng-installer.py:78–120,156–175,208–236,313–339` 检查包清单、EFI 闭包、设备和 RAM 环境、分区身份与占用，先备份 ESP，再先后写入并读回 linux 和 linux-boot。**自动备份只覆盖 ESP，不能恢复旧 linux 数据。**

**可复现的缺口。** 现有 10 个主机用例全部通过，但 `COLUMNS` 与 `IDENTITY`（23–24）未覆盖 START，且未查只读标记。`select_targets` 检查分区类型、同盘和四个设备号，不能排除分区范围重叠。使用原测试的 `disks()` 构造 1 GiB、逻辑扇区 4096 的内存模型，各分区 96 MiB，START 以 512 字节计，从 2048 起间隔 262144。每行只改一个条件，直接调用纯选择函数，不连接或写入设备。

| 模拟输入 | #62 `455fbb9` | 后续 `26ac02d`、`a77c4d8` |
| --- | --- | --- |
| 独立且可写 | 接受 | 接受 |
| linux 与 userdata 的 START 相同 | 接受 | 拒绝重叠 |
| linux-boot 标记只读 | 接受 | 拒绝只读 |
| linux-boot 与 linux 的 PARTUUID 相同 | 接受 | 拒绝标识冲突 |

**MUST FIX 未满足，禁止直接合入、分步开放 #62 写入或用该快照写盘。** 当前分支没有安装器。以下是后续候选必须作为整体满足的条件，不能先启用旧核心再补保护。

1. 在隔离候选内同时纳入 `26ac02d` 的分区边界与 ext4/FAT 几何校验。预览、备份前、每次写入前、读回结束均重查恢复环境、磁盘及分区身份、扇区大小、START、SIZE、只读、挂载、holders 和 swap。以 `START × 512` 算字节偏移，要求正值、按逻辑扇区对齐、不越界、与同盘其他分区无交集。拒绝重复路径、设备号、大小写等价的 PARTUUID。任何不一致立即停止。旧版能检测预览后 UUID 变化，却会接受一开始就重复的 UUID。
2. 一并复核 `1d835b3`、`96672c2`、`a77c4d8` 的续装与备份流程。预先具备可读回的独立 linux 备份和回退介质。中断后保留原 ESP、候选摘要和锁，重新进入 RAM 环境复核介质、布局、包和备份身份。FAT 签名丢失不能触发格式化。分别验证只重写未通过读回的目标、保留 Android 和第三方 EFI 文件、拒绝错盘及损坏副本。
3. 宿主机执行 `python3 -B scripts/test-sheng-installer-audit.py`，需三个固定 Git 对象、本地 e2fsprogs、dosfstools 和 mtools。内存模型复核表内条件、越界、错位及预览后平移 8 个 START 单位。`455fbb9` 漏检该平移，后两版在 `guard` 拒绝。另从 `a77c4d8` 提取临时普通文件测试，分别覆写 linux 或 ESP 测试文件的前 4096 字节模拟中断，包含 FAT 签名丢失和续装。两种模拟均通过。**仍缺实际断电与冷启动恢复证据**，须在单独授权的可牺牲介质上验证写入、读回、续装各阶段异常断开、原系统回退及第三方条目可启动，之后再评估挑拣与 CI。

### #63　独立分区的图形 Live

`326becf` 为 `linux-live` 提供单独的 ext4 UUID、内核参数、根设备、健康检查和 `/boot/sheng-live` 载荷，普通配置继续使用 `linux`。见 `nixos/flake.nix:231–241,285–288,396–422`、`nixos/hardware/mobile.nix:77–97,142–163` 与 `nixos/modules/sheng-rootfs-health.nix:7–11`。`4de7af0` 的 `.github/workflows/sheng-graphical-live.yml:98–146` 检查 ext4、属主、内核参数和载荷。后继 `217510f` 继续加入 USB 和安装计划预览，扩大了验证范围，不能把这些能力记到 #63 上。

`nixos/profiles/sheng-live.nix:10–36` 允许自动登录、空密码及 wheel 免密 sudo，关闭 SSH、ADB、EFI 同步和启动成功标记，persist 只读。Live 分区会保留用户数据，不能作为普通发行配置或无人值守环境。保留待验，重点检查冷启动挂载源、调优服务实际目标、触屏键盘、联网、重启持久性，以及返回原系统后 linux、ESP、persist 未被意外修改。既有构建记录无法代替这组验收。

#### 7.3 复核与合入门槛

运行 `bash scripts/test-sheng-live-pr63.sh`。需要本地提交 `2bcde2e` 和 `b111cf9`、缓存的 flake 输入、Python 3、jq、fakeroot 与 e2fsprogs。脚本从同一 HEAD 归档两份，在其中一份试贴 PR 的 12 个文件。按配置比较普通系统的登录开关与账户、用户组、空密码标志、sudo、SSH、ADB、持久分区、启动参数、调优服务及派生路径。用最终拼接的 bootargs 核对唯一根参数，并与 Live EFI 派生中写入 DTB 的命令比较。

调优脚本只读检查固定模板，要求唯一 ExecStart，解释器、可执行文件、参数和目标均与求值一致。Live 目标为 `/dev/disk/by-partlabel/linux-live`，普通系统为 `/dev/disk/by-partlabel/linux`。负例包含普通登录或用户变化、追加根参数、注释伪装、替换目标和额外写命令。模板变化需重新评审。基于 `5128565` 的四配置、Live 系统和镜像 drvPath 求值及合成 ext4 标签与属主回归通过。四者均选择 `125eb0c` 和同一 7.3.0 内核派生，未构建完整镜像或运行调优命令。

**仍保留待验。** `sheng-u-boot@15e0692` 的 `flake.nix:54` 与 `packages/sheng-uboot-live.env:5–35` 提供 `liveBootImage`，按 GPT 名称查找分区，加载 `/boot/sheng-live/{linux.efi,initrd,sheng.dtb}` 并取 DTB 中的 bootargs。对应大小上限为 128、128、2 MiB。`38f85ee` 的 flake 和环境脚本没有此入口。仅有 Live rootfs 不足以从普通预览版启动。上机前需另行授权，先核对配对入口及救援回程。

1. 在 ARM64 构建环境实际构建 `shengLiveConfig`、`shengLiveSystem` 和 `shengLiveImage`，按 workflow 核验 ext4 几何、UUID、所有权、AArch64 EFI 头、载荷上限、DTB 唯一根参数、7.3 模块与无线固件。不可使用普通 `linux` 分区替代 `linux-live`。
2. 已有独立测试分区且名称唯一时，记录普通系统、ESP 和 persist 的基线。冷启动核对 `cat /proc/cmdline`、`findmnt /`、`findmnt /mnt/vendor/persist`、`systemctl cat sheng-rootfs-tune` 和本次服务日志。错误根设备、扩容或调优目标、persist 可写均立即停止。
3. 核对 GNOME 自动登录、触屏键盘、网络与重启后数据留存。确认 SSH、ADB、EFI 同步、启动成功标记均未启动，普通系统仍保持原有登录策略。空密码和免密 sudo 只限物理受控测试，禁止保存真实凭据。
4. 返回原启动项，核对根设备、普通系统、ESP 和 persist 的变更。出现跨分区写入、回程失败或权限泄漏时停止合入，按已验证的备份恢复对应载荷。此项不验收 USB 可移动启动或安装器。

### 两个后继分支的集成检查

在临时目录分别对 `git archive 15c3d7b` 应用 `git diff --binary 2bcde2e <head>`，#62 和 #63 各自通过 `git apply --check`。#62 的 `python3 -B scripts/test-sheng-installer.py` 和 #63 的 `bash scripts/test-sheng-rootfs-image.sh` 均通过，使用模拟接口和临时镜像。两个分支都在 `nixos/flake.nix` 的 ARM64 `rootfsImagePackaging` 后插入检查，三方合并出现一处冲突。应同时保留 `shengStorageInstallerHost`、`shengLiveConfig`、`shengLiveSystem` 及原有检查。

仅在临时副本保留双方新增块，使用主线锁定输入离线求值。FIT、Live 镜像、安装器检查和 Live 配置检查均生成推导，minimal 与 Live 的根设备分别为 `/dev/disk/by-partlabel/linux` 和 `/dev/disk/by-partlabel/linux-live`。没有合入候选代码，未构建整套镜像。

## 挂起诊断配置

[独立模块](../nixos/hardware/xiaomi-sheng/kernel/suspend-debug.nix)默认不导入。通过 `mobile.kernel.structuredConfig` 追加选项，避免编辑稳定的 `config.aarch64`、默认 builder 或锁定输入。正常 flake 检查不覆盖未导入的模块，须另按[诊断镜像求值与构建步骤](sheng-suspend-audit_zh.md#先补齐诊断能力)核实。

- `kernel/power/Kconfig:230–263` 中 PM_SLEEP_DEBUG 是 `def_bool y`，依赖 PM_DEBUG 和 PM_SLEEP。当前输入已有 PM_SLEEP，显式要求两项便于核对生效值。`kernel/power/main.c:323–333,1095–1100` 通过 PM_SLEEP_DEBUG 注册 `pm_test` 等节点。该配置本身不发起挂起。
- 从两份内核推导的 `configurePhase` 提取结构化配置，追加到同一输入，使用锁定源码和各自的临时输出目录执行 `make ARCH=arm64 LLVM=1 HOSTCC=gcc O=… olddefconfig`。普通版 PM_DEBUG 关闭，诊断版仅新增 **PM_DEBUG=y、PM_SLEEP_DEBUG=y** 两项启用值。PM_ADVANCED_DEBUG、PM_TEST_SUSPEND 和 DPM_WATCHDOG 均未启用。
- 本地 minimal 普通内核求值前后均为 `4c4rgf0704cvbhmdpil056ringjmlbqq-linux-7.3.0.drv`，输出路径名均为 `0v7q1nl6x8bjz9z0rlhmrg6c8lxskc27-linux-7.3.0`。显式导入后为 `mlzldws5pcjicvc99wn46v6x7x2p5hyl-linux-7.3.0.drv`。`nix-store -qR` 确认诊断 boot 和 rootfs 的推导都引用该内核。两个镜像的 `nix build --dry-run --offline` 也能解析构建计划。这验证了默认内核的构建身份，未测量构建后镜像字节或整套系统的 NAR 哈希。
- 另以固定源码核对 #48、#49。基线、六属性版与指纹版各自预处理并用 `dtc` 编译，警告类别和节点与基线一致。DTB 读回分别确认 standby 属性数从 0 到 6，以及指纹中断为 `40 1`、reset 为 GPIO41。临时加入 #49 的 Kconfig、Makefile 和源文件后 `olddefconfig` 保留 `CONFIG_INPUT_FPC1552=y`，`fpc1552.o` 与 `cs35l43.o` 均编译成 AArch64 目标文件。未完成整核链接、DT schema 或设备验证。

本次不修改系统睡眠策略、常规镜像或任何 PR。无需刷写。将来若启用诊断镜像，先保存同一版本的常规 boot 与 rootfs，按配对回退。每次只改变一个候选，禁止以安装器或 Live 验收代替挂起验证。
