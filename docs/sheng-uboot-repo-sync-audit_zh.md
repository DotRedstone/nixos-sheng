# sheng 两仓 U-Boot 补丁与镜像对账

**冻结 preview.2。** 两仓上游源码和工具集的锁定版本相同，七条直启构建链共有 20 份完全相同的补丁。分叉集中在 EFI 存储与一次性请求、菜单回退、Android profile、触控和 USB 探针。相同的 Android v4 头无法保证这些行为相同。建议由 `sheng-u-boot` 维护固件和封装，`nixos-sheng` 维护 EFI 应用、载荷和发行版集成。先让独立仓库能复现当前发行版所需的功能，再切换消费者。

## 快照与比较方法

只读 Git 对象，忽略外仓工作目录中的未提交改动。表中代号仅用于标明版本。补丁数按选中目标的固件推导计算。

| 代号 | 仓库、分支与提交 | x86_64 交叉构建目标 | 补丁数 |
| --- | --- | --- | ---: |
| P | sheng-u-boot · `release-uboot-preview2@38f85ee` | `bootImage` | 21 |
| A | sheng-u-boot · `exp-android-handoff-audit@05b8221` | `bootImage`，Android profile v2 | 22 |
| H | sheng-u-boot · `exp-usb-host@5a65538` | `usbHostProbeImage` | 22 |
| E | sheng-u-boot · `exp-usb-efi-removable@00bfafb` | `usbEfiProbeImage` | 23 |
| N | nixos-sheng · `sheng@15c3d7b` | `shengUbootAndroidDirectV4ProbeBootimg` | 22 |
| S | nixos-sheng · `exp/overnight-verify@c2c2428` | 同 N，另有 `shengUbootUiPreviewBootimg` | 27 |
| X | nixos-sheng · `exp/unixnu-multiboot@bcae1c1` | 同 N，入口已改为三系统实验 | 27 |

P 与 A 共同祖先为 `fcc8357`，A 未带入 P 的发布打包提交 `24658ac`。H 从 P 分出，E 包含 H。S、X 都基于 N。下文路径在本仓相对 `nixos/`，在独立仓相对根目录，`scripts/` 均相对各自仓库根目录。

1. 两仓 `flake.lock` 的 `shengUbootSrc` 都固定 U-Boot v2026.10-rc5 `a06e89ab05eaa2b8344d521319399333cd760ae5`，`nixpkgs` 为 `9ae611a455b90cf061d8f332b977e387bda8e1ca`。本地 U-Boot 源码的 `nix hash path` 等于锁定值 `sha256-P8/MBaIueMPC5cuCBcWfYLPKDhyZHVwEcEimoYC3tGE=`。
2. 用 `git ls-tree -r <提交>` 比较路径与 blob。由 `git archive` 导出到临时目录，按各自 `flake.nix` 传参，用锁定的 `pkgsCross.aarch64-multiplatform.buildUBoot` 求值。逐个比较 `nix derivation show --offline` 中固件的 `structuredAttrs.patches` 与源码列表的顺序和内容。N 的输出路径另与仓库 flake 导出核对一致。
3. 在临时目录复制上游被修改的文件，依序执行 GNU `patch --batch --forward -p1`，比较落地源码。七组均成功。严格拒绝模糊匹配时存在下文列出的失败。此项未运行完整构建、固件或真机测试。

## 逐补丁对账

共核对 35 条补丁路径、40 个不同 blob。前三组短路径分别位于 `patches/u-boot/sheng-baseline/{common,sm8550,sheng}/`。省略统一的 `.patch` 后缀。哈希是 Git blob 前八位。共享表中的每一行均在七个选定目标中启用，建议只在独立仓维护一份。

| 目录 | 补丁 | 七版相同 | 职责 |
| --- | --- | --- | --- |
| common | 0001-acm-stop-cancelled-rx | `b95ebb8a` | 取消 RX 后停止排队 |
| common | 0002-acm-nonblocking-console | `c03004b1` | 未连接主机时控制台不阻塞 |
| common | 0003-button-kbd-events | `85119048` | 按键及输入队列 |
| common | 0004-spmi-single-byte | `7c2bf14c` | 单字节 SPMI 长度编码 |
| common | 0005-pmic-gpio-input-state | `a49f3ffa` | PMIC GPIO 输入偏置及供电 |
| common | 0006-simplefb-optional-properties | `646e103b` | 缺省旋转和行距 |
| common | 0007-button-kbd-navigation-repeat | `755416ee` | 长按导航 |
| sm8550 | 0001-pm8550b-repeater | `971d34a6` | eUSB2 repeater 驱动 |
| sm8550 | 0002-snps-repeater-lifecycle | `6d92ce7a` | PHY 初始化与失败清理 |
| sm8550 | 0003-sm8550-unipro-clock | `532b10d0` | UFS UniPro 时钟 |
| sm8550 | 0004-usb-cfg-noc-clock | `01009318` | USB 配置 NoC 时钟 |
| sm8550 | 0005-unipro-divider | `4aea6aef` | 保留分频编码 |
| sheng | 0001-sheng-boot-dts | `8ddebf64` | 板级设备树 |
| sheng | 0002-usb2-pipe-clock | `ec3bde89` | USB2 选择 UTMI 时钟 |
| sheng | 0003-sheng-abl-framebuffer | `f98e6046` | 继承 ABL 显存 |
| sheng | 0004-efi-abl-boot-reason | `738adcc3` | EFI 传递 ABL 启动原因 |
| sheng | 0005-charger-hide-efi-menu | `7730608c` | 关机充电隐藏 EFI 菜单 |
| sheng | 0006-charger-bypass-direct-menu | `142fd00a` | 直启充电绕开菜单 |
| sheng | 0007-abl-boot-reason-embedded-dt | `275720a4` | 内嵌 DT 时取原 ABL 原因 |
| sheng | 0008-charger-exclude-hard-reset | `a3566ef6` | 排除 HARD_RESET，尊重强制正常启动 |

以下路径中 `sheng-android-direct/`、`sheng-usb-host/`、`sheng-usb-efi/` 直接位于 `patches/u-boot/`。只有所列版本含该文件。

| 补丁 | 版本与 blob | 处理建议 |
| --- | --- | --- |
| sheng/0009-bootmenu-label-console | P A H E `3ae9c35b` | 只改内建退出项标题，和 N 的 0009 完全不同。保留 P 的控制台断言 |
| sheng-android-direct/0001-readbytes-bounded-partition-read | A `11faae19` | 与 v2 环境、生成器和 sandbox 测试成组保留 |
| sheng-usb-host/0001-usb2-storage-probe | H E `a95e77f2` | 仅显式 Host 目标，默认禁止导出本机存储 |
| sheng-usb-efi/0001-usb-efi-inspection | E `f0b37c9c` | 依赖 Host，板端仅检查外部 EFI |
| sheng/0009-efi-esp-linux-boot-only | N S X `6330f23e` | 移到独立仓 EFI 组合。限制 SCSI 的 linux-boot ESP，需复测与 USB 的交互 |
| sheng/0010-efi-oneshot-target | N S `1defd959`，X `3f76ed74` | 先提取 X 的消费失败保护，UniXNU 目标单独控制 |
| common/0008-geni-se-enable-ahb-clocks-before-probe | S `bf9e29a4`，X `5ad8d4b0` | GENI AHB，落地相同 |
| common/0009-spi-qcom-geni-fifo-driver | S `d7b272aa`，X `bd2faa83` | FIFO SPI 控制器，落地相同 |
| sm8550/0006-sm8550-qup1-se4-clock-pinctrl | S `2af707b5`，X `3b77d252` | 时钟及引脚，优先采用 X 上下文 |
| sheng/0011-sheng-spi4-touch-probe | S `9bf92f1e` | 拆出诊断命令及其 Kconfig 和 Makefile |
| sheng/0011-sheng-spi4-touch-dts | X `84d85c1b` | 与 S 共有的 SPI4 节点，不复位 GPIO133 |
| sheng/0012-sheng-nt36532e-efi-touch | S `dcd0b87a`，X `bc317254` | 固件加载与 EFI Absolute Pointer，落地相同 |

另有三份 N/S/X 独有文件直接位于 `patches/u-boot/`，七条固件链均未引用。保留历史来源，不能再次追加到队列。

| 补丁 | blob | 同领域的现用补丁 |
| --- | --- | --- |
| 0001-arm64-dts-add-sheng-boot-subset | `a194b725` | sheng/0001 |
| 0002-clk-qcom-program-sm8550-unipro-rate | `1c4e0cdc` | sm8550/0003、0005 |
| 0003-phy-qcom-add-pm8550b-eusb2-repeater | `2d820c35` | sm8550/0001、0002 |

### 顺序和实际差异

- `packages/sheng-uboot-android-bootimg.nix` 的 `extraPatches` 是顺序依据。P:36–59 先取 common 1–7、sm8550 1–5、sheng 1–5，直启再加 sheng 6–8 和菜单 9。A 追加 readbytes。H、E 通过独立参数依次追加 Host、EFI 检查，普通 `bootImage` 求值仍与 P 同路径。
- N:36–60 在直启条件外先加 EFI 9、10，直启再加 sheng 6–8。S:38–67 把五份触控补丁分放到对应目录组，**非直启构建也收到补丁**。X:36–65 把五份放在直启分支内、充电 6–8 之前。N 的 `sheng-uboot-efi-sheng-dts-preflight.nix:20–37` 仅取前 16 份，不能代替最终直启验证。
- 七版的 sheng/0008 在 `arch/arm/mach-snapdragon/board.c` 首块均需 fuzz 1。S 另有 sm8550/0006 在 `clock-sm8550.c` 需 fuzz 2 和 1，sheng/0011 在 `cmd/Kconfig` 需 fuzz 2 且偏移 −736 行，sheng/0012 在 `lib/efi_loader/Makefile` 需 fuzz 1。刷新时核对上下文和 Kconfig 所在条件，随后要求 `--fuzz=0`。不要按编号排序或直接拷贝同名文件。
- S、X 应用完补丁后，比较修改过的文件，差异仅剩 `board.c` 和 S 的 `cmd/{Kconfig,Makefile,sheng_touch_probe.c}` 改动。**此比较止于 patch 阶段。** X 在配置阶段还复制 `packages/sheng-uboot-handoff.c` 并追加编译规则。仅同步补丁会漏掉该命令。

## 环境和打包

| 文件 | P / A / H / E | N / S / X |
| --- | --- | --- |
| `packages/sheng-uboot.env` | 均为 `b611d348`，扫描 SCSI 并直接加载 `/EFI/BOOT/BOOTAA64.EFI` | 均为 `5f966c3d`，优先 `bootefi bootmgr`，增加 fallback 和 menu 处理 |
| `packages/sheng-uboot-android-direct.env` | P H E `0b7c700a`，A `671ecf93` | N `bd44300d`，S `2c361517`，X `f7eb5f11` |
| `scripts/sheng-android-rom-config.py` | P H E `f7ab5986`，A `9cdd2cf2` | 均为 `b594409a` |
| `packages/sheng-uboot-android-bootimg.nix` | 依次 `c21a9a81 9a19d65a 3c405c16 0390e0b8` | 依次 `d5ff10e5 f4216b60 7efcb32a` |
| `packages/sheng-uboot-android-direct-v4-bootimg.nix` | P A `38206372`，H `f74e5e65`，E `71cfe474` | 依次 `c410216d 7cddc5e4 ba677cff` |

### 启动契约

1. **P、H、E** 的直启环境第 15–33、126–141 行先扫描 `linux-boot`。充电直接走 Linux，正常用 `bootcmd=run menucmd`。菜单初次倒计时 15 秒，选中动作返回后可回无倒计时菜单。A 保留该菜单。普通 `sheng-uboot.env` 与直启环境是二选一，不能用前者判断 v4 行为。
2. **Android A 槽。** P/N/S/X 导入 v1 `/SHENG/ANDROID.ENV`，按块数 `4000/3000/800/1000`（十六进制）读 boot、vendor_boot、init_boot、dtbo_a，只有 4 KiB 块才对应 64/48/8/16 MiB。A:23–45,49–110,117–139 限制 profile 为 1–2048 字节，要求 v2，用 readbytes 按 LUN 的块长读取并校验这四段及 dtbo_b 的 16 MiB，去掉 `bootm loados`，检查 initrd 并在返回时恢复环境。P 的生成器已增加 DTBO 与暂存配置校验，N 的脚本仍有独立写入流程。不能把 A 的生成器交给 v1 固件，或仅合并 readbytes。窗口摘要不能证明整个 ROM 的启动兼容性。
3. **N** 的直启环境第 15–26、131–214 行在充电时绕过普通菜单与请求消费。正常先消费 `/SHENG/NEXT.ENV`，再执行 `run menucmd; run boot_linux; reset`。EFI 10 将返回的 `ShengOneShotTarget` 限于 `android-a/linux-fallback/menu`。Android 要先写文件、复位，再在下一次 EFI 初始化前清空并分发。N 对 EFI 变量的删除未检查返回值，文件也仅限读 0x100 字节，未核实原长或清空后的长度。
4. **S** 的普通直启新增 `touch-probe`、`touch-fw`，会写探针日志，入口仍同 N。只有 `bootUiPreview=true` 才按变量名覆盖并追加 `sheng-uboot-ui-preview.env@7ef45e81`。该文件 3–66、69–103 行在有效 ESP 上默认尝试 `/EFI/sheng/sheng-boot-ui.efi`，有 `boot-ui` 请求、清空回读及恢复菜单。入口为 `run sheng_boot_entry; run boot_linux`。UI 文件本身由发行版提供。
5. **X** 的入口为 `run sheng_boot_entry`。直启环境 15–28、134–253 行和 `sheng-uboot-handoff.c:27–62,64–182` 检查 ESP、内存和 ABL FDT，精确解析 `boot-ui/android-a/unixnu`，音量减可拦截待处理请求。UI 限 4 MiB。UniXNU 检查固定长度、BootShim 与整个文件摘要，用无 initrd 的 `booti` 交接。EFI 10 增加删除失败即退出、仅在指定环境及 Boot Services 属性下接受 unixnu。X 不含 S 的两个触控诊断动作。旧 Hush 对 `break` 的支持也需核查，S 的 UI 覆盖和 X 用首个匹配保护，P/N 的扫描仍有 `break`。后续应拒绝歧义目标。
6. **外部 USB。** H 要求显式角色准备，保持板级 peripheral、high-speed、USB2 PHY，不自行控制 VBUS，禁用存储导出和 DFU。E 以 PARTUUID 选择唯一 GPT ESP，只检查不超过 32 MiB 的固定 `BOOTAA64.EFI`，结束后恢复 ACM。执行测试仅限 sandbox。N 的 EFI 9 限制 EFI 可写块设备及文件系统为 SCSI 的 `linux-boot` ESP，不能据此推断 Hush 的 `fatwrite` 同样受限。不要为外部检查扩大内部写权限或加入自动启动。

### 镜像与证据边界

两仓固件均由 `qcom_defconfig` 合并 `qcom-phone.config` 再运行 `olddefconfig`。N:94–161 明确要求 EFI Boot Manager、文件变量存储、131072 字节变量区、FAT 写入和重命名、环境导出等，关闭 EFI runtime reset。P 没有逐项显式要求这些选项，不能推导为全部关闭。S 启用 SPI 探针，X 另启用 hash 校验和按键。S/X 的缓存配置确认均为旧 Hush，启用 SPI 和 EFI Absolute Pointer。两者的 `CMD_SHENG_TOUCH_PROBE` 与 `CMD_HASH` 选择不同。

- **v4** 使用内嵌控制 DT 的 `u-boot.bin`、空 ramdisk、4096 字节页、1584 字节头、`17.0.0` 和 `2026-11`（编码 `0x220001ab`），上限 201326592 字节。版本字段是 ABL 封装参数。P 直接检查固件、菜单与控制台字符串，N 还通过 `test -s ${directProbe}` 引入下层断言。A 的 wrapper 与 P 相同，单独构建 v4 不保证跑过新增的下层断言。
- **v0** 是另一条产物链。N:310–337 将 gzip 或 raw 载荷拼接 DTB，普通布局为 base 0，kernel/ramdisk/tags 偏移 `0x8000/0x1000000/0x1e00000`，上游布局探针 base `0x80000000`。不能把下层 v0 产物当作 v4 发布附件。

| 样本 | 文件字节数 | SHA-256 前 16 位 | 证据 |
| --- | ---: | --- | --- |
| P | 1572864 | `fd86c6c94521599d` | 冻结附件与对应源码、source-revision 三项清单通过，revision 为 38f85ee |
| H | 1544192 | `b2904e3192c521d1` | 按目标推导命中的本地缓存 |
| E | 1544192 | `8b0e22d44c380e75` | 同上，长度同 H，内容不同 |
| S 普通直启 | 1605632 | `5b31378f3a4fbf1d` | 本地缓存 |
| S 图形预览 | 1609728 | `cd134cbf56bb47b5` | 本地缓存 |
| X | 1601536 | `13f6601ac722a320` | 本地缓存 |

以上六个样本读回 v4 头和内嵌 bootcmd。短摘要只供索引，验收须比较完整清单。P 的完整镜像摘要为 `fd86c6c94521599dae67a013a4fe8ea5e4f68bc0618730981a1da9f3c702d88c`。A、N 目标输出路径未命中本地镜像，只有源码、补丁和推导证据。没有使用同名的其他产物代替。

## 建议按以下顺序同步

1. **先锁定回退点。** 保留 P 的镜像、对应源码、revision 和清单，沿用 `scripts/package-preview.sh:24–51` 按提交导出。N 同时保存原固件、ESP 载荷、匹配的内核与 rootfs 身份。P 的草案只记录一组同镜像冷启动，其他验收不可跨摘要继承。
2. **整理独立仓的共享补丁。** 先刷新 0008 的上下文，保留作者、来源与许可。按目标记录有序路径、blob 和最终文件哈希。用 P 的原始参数重建并比较固件、DTB、有效配置、环境和完整镜像。任何差异都单列新候选，禁止覆盖 preview.2。
3. **单独迁移 N 的 EFI 契约。** 在独立仓提供新输出，迁入 EFI 9/10、配置、直启和非直启环境、回退及断言。统一请求格式，严格限制大小、允许值、目标 ESP 和清除回读。先测异常请求、清空失败、充电旁路、维护键、缺失 UI、EFI 返回与 Android 跨重启，不让失败触发重复分发。
4. **分开接入可选功能。** A 的 v2 与采集安装器、旧 profile 迁移和回退一起验收。S/X 的公共 SPI 和触控采用一份补丁，探针与 UniXNU 分别显式启用。H/E 保持独立输出。每次检查普通输出没有意外新增的命令、设备写路径或默认入口。
5. **最后切换发行版消费方式。** 经独立依赖更新评审后，固定独立仓完整提交与 NAR，优先消费其命名构建输出。若暂需镜像副本，由同一提交导出并自动比对有序补丁、最终环境、工具版本及 v4 参数。发行版继续负责内核、EFI UI、BLS 世代、ESP 事务和系统配对。将现有同提交检查扩展为同时核对发行版 SHA、固件 SHA、产物摘要和接口版本，禁止以两个仓库 SHA 不相同为由取消配对检查。
6. **退出双份维护。** 新旧消费者并行核验通过后再单独删除重复文件。冷启动、无 USB、关机充电、恢复键、Android A 往返、断电恢复及原镜像回退各自留证。任一失败先恢复上一组固件、ESP/profile 和匹配系统，保留旧消费者入口。此次仅交付对账与方案，没有切换依赖、构建或部署镜像。
