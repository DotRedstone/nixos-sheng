# sheng 三系统交接与独立根存储

适用 Xiaomi Pad 6S Pro 12.4（SM8550）。基线为 `sheng@15c3d7b`，实验仅覆盖
B 槽 direct 版 U-Boot、一级 EFI 菜单及跨复位启动 BootShim → Mu-Silicium 的空
ramdisk 探针。**尚未证实 BootShim 已在本机执行。** 第三项 UniXNU 用于验证
固件点亮，不含 iPadOS、OS 负载、分区工具或安装流程。所有新测试均在宿主机进行。

## 1. 末行能定位到哪里

`exp/unixnu-uefi` 的 `637530d` 新增了菜单直跳和转换器，`2c23236` 记录了两次
不同实验。ABL 对临时启动返回成功，主机仍看到 Fastboot。第二次 B 槽 U-Boot
从 ESP 读到了两个文件，屏幕最后显示 `Working FDT set to b4000000`。记录未给出
当时 ESP 文件的回读哈希，也未证明转换后的文件已经重测。本地留存的 v0 探针
和转换产物可复现，不能据此确认平板当前文件的字节。

锁定的 [U-Boot a06e89ab](https://github.com/u-boot/u-boot/tree/a06e89ab05eaa2b8344d521319399333cd760ae5)
中，`cmd/fdt.c:set_working_fdt_addr()` **先打印再设置工作指针**。
旧脚本的 `fdt addr`、`boot/bootm.c:bootm_find_images()` 和
`boot/image-fdt.c:boot_relocate_fdt()` 都能触发这行，原地 FDT 的地址还能重复。
没有后续标记、完整顺序或独立串口，无法判断是否进入 `booti`、是否通过
LMB 分配、是否跳转、是否仅丢失画面。普通 `bootmenu 15` 未带 `-e`，
`cmd/bootmenu.c` 不会因此执行 `handle_uefi_bootnext()`，不能倒推旧故障由 EFI 引起。

| 核查点 | 源码和本地证据 | 对探针的处理 |
| --- | --- | --- |
| USB ACM | 旧探针明确保留 `usbacm` 和 `vidconsole`，漏掉已实机直启 Android A 的 `android_release_usb`。控制台复用器在最后一个引用消失时调用 `acm_stdio_stop()`，执行 `g_dnl_unregister()`、清 detach 和私有指针 | 先静默，再从 stdin、stdout、stderr 移除 ACM，仅保留串口及输入按键。任何一步失败均不跳转。仍需实测 DWC3、DMA 和 USB 枚举 |
| 显示 | 移除 `vidconsole` 只停止控制台绘制。面板扫描、时钟、GOP 及旧 framebuffer 内容是不同状态 | 保留 ABL 的扫描输出，不执行 video stop、清屏或关面板。ACM 断开和屏幕停留均不能作为进入固件的证明 |
| CPU | `cmd/booti.c` 走 Linux ARM64 启动路径，关闭中断。`arch/arm/lib/bootm.c` 经 `bootm_final` 静止设备、移除带标志的设备，再由 `cleanup_before_linux` 处理缓存。当前 `CMO_BY_VA_ONLY=n`，关闭并失效 I-cache，正常 D-cache 开启时清 SCTLR.C/M、清理数据缓存和 TLB | 不另发 `dcache off`、`go` 或手动改 MMU。若 C 位本来为零，`dcache_disable()` 有提前返回，实际 SCTLR 需在入口测量 |
| EL 和寄存器 | `ARMV8_SWITCH_TO_EL1=n`。按 `transition.S`，AArch64 从 EL1/EL2 可直接分支，从 EL3 按宏转换。x0 是最终 FDT，x1–x3 为 0。SEC 的 `ModuleEntryPoint.S` 选 SP_ELx、保存 x0、处理缓存并区分 EL1/EL2 | 记录跳前 CurrentEL，不能假定或强制 EL1。跳后 EL、DAIF、SCTLR、x0 尚未测量。参见 [Arm64 启动协议](https://docs.kernel.org/arch/arm64/booting.html) |
| FDT | 留存附带树有 splash，但 `memory@a0000000/reg` 长度为 0，`/chosen/bootargs` 非空。ARM 的 `arch_fixup_fdt` 可用 `gd->dram` 回填首个内存节点，不能断定交给固件的是零长度表 | 使用 `prevbl_fdt_addr` 的副本，不用 `OF_EMBED` 控制树或 ESP 静态树，检查真实 RAM 和保留区。最终树还会经 U-Boot fixup |
| 命令行和 initrd | `setenv bootargs` 删除变量，`fdt_chosen()` 缺少变量时可保留原属性。锁定版本删除不存在的变量也返回成功。BootShim 不解析字符串 | 同时清环境变量和副本中的 bootargs 字符串，删除旧 `linux,initrd-start/end`，`booti` 显式传 `-`。这是隔离 Android 状态的选择，未发现 BootShim 要求空参数 |

### 定位规则与实际依赖

核对 [uefi-sheng 66421cb](https://github.com/UniXNU/uefi-sheng/tree/66421cb7bb5694843aec8de1ca3d1de4c20cca38)
的 `Resources/Configs/sheng.toml`、`BootShim/BootShim.S` 和
`Platforms/Xiaomi/shengPkg/Library/MemoryMapLib/MemoryMapLib.c`。
v0 的 `kernel_addr=0x8000` 是 Android 容器字段。原始 ARM64 Image 头另写
`text_offset=0xa7100000`、`image_size=0x3000c0`、`flags=0`。
[booti_setup](https://github.com/u-boot/u-boot/blob/a06e89ab05eaa2b8344d521319399333cd760ae5/arch/arm/lib/image.c)
在 bit 3 清零时计算 `ALIGN(gd->dram[0].start, 2 MiB) + text_offset`。
例如首 bank 从 `0x80000000` 开始时会得到 `0x127100000`。重定位发生在
`cmd/booti.c` 校验目标 LMB 分配之前，不能把原镜像交给它试错。

转换器仅将偏移置零并置 bit 3，得到 `ALIGN(0xa8000000, 2 MiB)` 原址执行。
本地用公开汇编重新编译的前 192 字节与原探针一致，转换后与留存的
`UNIXNU-UEFI.bin` 一致。入口 ADR 指向 `0xa80000c0`，按 16 字节复制 3 MiB，
执行数据缓存清理、指令缓存失效和屏障后 `br x5`。指令内的 FD_BASE 没有改变。
旧文件若已经正确转换，不能再用原头的偏移解释故障。

| 物理范围，右端不含 | 责任 |
| --- | --- |
| `[0xa7100000,0xa7400000)` | 固件卷目的地，位于上游已记录的 FD 窗口 |
| `[0xa7400000,0xa8000000)` | 固件后续栈、页表、堆、FV 和保留区，按整段保守检查 |
| `[0xa8000000,0xa83000c0)` | BootShim 和 FD 源。与目标无交集 |
| `[0xb4000000,0xb4200000)` | 8 字节对齐的工作树。先留出 `CONFIG_SYS_FDT_PAD=0x3000`，`fdt_high=~0` 原地交给 booti |
| `[0xb8000000,0xbab00000)` | 3048×2032、32 bpp 的 Display Reserved，拒绝地址或大小不符的 splash |

`sheng_handoff prepare` 在 ARM64 上核对保存的 x0 来源。先按重定位时的
`gd->dram[]` 检查最小树头，再按 `totalsize` 检查整段不回绕、在同一 bank 内且
不超过 1 MiB，最后才按实长调用 libfdt。此检查依赖前级已建立的 RAM 映射，
无法独立证明原始缓冲区的分配长度。FD 至 Image 末尾、工作树各自须完整落在
单个已映射且 ABL memory 覆盖的 bank，并通过 LMB、源树、保留表和静态区间检查。
`reserved-memory` 要求双 cell 地址与长度、显式空 `ranges` 和各子节点非空、
非零长度的静态 `reg`。地址转换、动态分配或缺少映射信息时拒绝复制，避免把
总线地址直接当作物理地址。只在副本上改属性。固件其余内存描述符、运行中的
DMA 及最终 fixup 后的树仍需复查。检查拒绝时先核对实际表，不能沿用 Android
低地址读窗口的结论放行 FD，也不能删掉保留区。

BootShim 只保留 x0。SEC 将入口参数传入 HOB，`ShengBootMemoryDxe` 按 FDT
的 memory 和 reserved-memory 补充 GCD 内存，缺树时可跳过，无法据此认定
SEC 必然停机。`SHENG_VENDOR_HW=0` 的 `SimpleFbDxe` 从平台内存描述符和 PCD
取得基址及几何。上游 `scripts/sheng-abl-dtb.py` 的 splash 节点旨在让 **ABL**
保留显示，后级换树不能让已关闭的面板恢复。B 槽 v4 的 ABL 输入也不同于
直接启动上游 v0。需分别验证扫描是否持续、GOP 是否安装和菜单是否绘制。

## 2. 一级菜单与一次性请求

### 入口和可选探针

本分支从 `feat/uboot-boot-ui@5dc6ae5` 引入独立的 `shengBootUi` 和主机测试，
在 direct 探针上移植 `DotRedstone/exp-uboot-ui-entry@93ee8ff` 的一级入口、
GENI SPI4、NT36532E 和 EFI AbsolutePointer。保留原有 Android A 直启、NixOS
世代及社区 Linux 入口。未合并整条分支，未引入独立 Android shim、触控诊断
命令、日志写入、安装服务或 BootOrder 修改。普通 U-Boot 和 fastboot 探针不启用
这批触控补丁。只构建或只复制 EFI 文件无法更新 B 槽消费者。

1. 正常启动时 `preboot` 先处理待办，`bootcmd=run sheng_boot_entry` 随后从同一
   `linux-boot` 读取 `/EFI/sheng/sheng-boot-ui.efi`。读前限制为 1 字节至 4 MiB，
   读后核对实际长度，直接 `bootefi`，保留最后一次 FAT 加载的设备路径。
   未安装、读取失败或 EFI 启动报错走原文本菜单。不要替换 `/EFI/BOOT/BOOTAA64.EFI`
   或将图形程序注册为其默认 BLS 子项，以免回退绕回自身。
2. `sheng_bls_load_catalog_from_esp` 在 LoadedImage 的 DeviceHandle 上只读
   `Open` 和 `GetInfo`，只认 `/SHENG/UNIXNU-UEFI.bin` 非空普通文件，随即关闭。
   目录、空文件、不可访问或嵌套启动均不显示。此处只做发现，**可见不代表已校验**。
   必须有 NixOS BLS 和非空 `/SHENG/ANDROID.ENV` 才有完整的三项。
   有探针时按 NixOS、Android、UniXNU、其他 Linux 排列，多系统沿用分页视图。
   NixOS 多世代可展开，倒计时仍走原默认项。无探针时沿用原排序，恰好两项时
   保持曲面、计时器和按压反馈。触控另需可信的本机 `/SHENG/NVTFW.BIN`，
   缺少时使用音量键和电源键。镜像不内嵌该固件。
3. 触控按下并在同一行释放，或移到该行并确认，调用 `handoff_uboot_oneshot`。
   按 GUID `f14997e2-2327-432f-9f1c-115399fbe7a7` 设置 `ShengOneShotTarget`，
   仅 `EFI_VARIABLE_BOOTSERVICE_ACCESS`，6 字节 ASCII `unixnu`，无 NUL。
   EFI 成功退出，失败则留在菜单。嵌套启动无法保证返回 U-Boot，UniXNU 不走
   嵌套 Android A 的文件写入路径。补丁 0010 在 EFI 返回时先删除变量，再按
   白名单转交环境，删除失败不分发。仅带 `sheng_stage_next` 的 direct 版接受
   新目标，兼容 UTF-16LE。
4. `efi_handle_oneshot` 调用 `sheng_stage_next`，发现已有非空请求便拒绝覆盖。
   当前 `fatsize` 失败无法区分文件不存在与 I/O 错误，读故障时仍有覆盖旧请求的风险。
   写同一 ESP 的 `/SHENG/NEXT.ENV`，回读并解码为预期目标才 reset。请求是
   `sheng_next=unixnu\n`（18 字节、LF、无 BOM、NUL 或第二行）。Android 使用
   `sheng_next=android-a\n`（21 字节，兼容旧 export 多出的一个 NUL）。
   写入失败、回读不符或 reset 返回时尝试清空并回退。FAT 无断电事务保证，
   写保护、读错或异常掉电后需离线检查残留。
5. 新一轮 `preboot` 的 `sheng_consume_next` 最多读取 256 字节，按字节匹配，
   不执行环境导入。非空请求包括非法文本均先清空并回读为零，随后才分发。
   除上述两个目标外仅接受显式 `sheng_next=boot-ui\n`，不支持触控诊断请求。
   `unixnu` 调用 `boot_unixnu_uefi`。它检查 `efi_init_obj_list()` 尚未执行
   （允许 `efi_init_early()`），在 EFI 取得 LMB 页之前检查 ABL 树与内存，
   限长读探针，校验长度、转换后 shim 摘要、卷头和全文件 SHA-256。
   通过后才释放 ACM、清空 bootargs、执行 `booti 0xa8000000 - 0xb4000000`。
   仅退回 shell 无法恢复 EFI 分配前的内存图。全文件摘要与文件同盘，检测损坏
   但不能认证来源。EFI 程序及探针均须另行校验来源和回读哈希。

### 安全自审

| 场景 | 分支行为与限制 |
| --- | --- |
| NixOS 默认项 | 按普通文件长度读取 BLS 和 loader.conf。短读、扫描不完整或默认项不确定时，点击曲面和倒计时均交还标准加载器决定。保留显式选择的世代。写入一次性选择失败或无法清除旧选择时，留在菜单 |
| 输入与标题 | 缺触屏可用按键。WaitForEvent 报错时关闭计时器，借助 Stall 轮询。曲面长标题和焦点线限制在各自标题框内 |
| Android A | `android-a` 同样跨重启，进入原 `boot_android_a`。保留 ROM 配置、分区窗口、DTB 和 ACM 步骤。首个 LUN 命中后用变量短路，避免旧 Hush 的 `break`。维护菜单仍可直接选择 Android。沙盒只验证分发，不读取实际 A 槽 |
| 关机充电 | `sheng_charger_boot=1` 时只走固定 `BOOTAA64.EFI`。跳过请求读取、清除、触控、按键菜单和 UI，忽略 EFI 返回目标。待办保留到下一次普通启动。依赖板级 ABL 启动原因识别正确 |
| 音量减 | `common/main.c` 先跑 preboot，后跑 `process_button_cmds()`。因此在消费前额外采样 Volume Down，命中则尝试清除请求、禁止分发，回文本维护菜单。保留 `button_cmd_0`。须从上电前按住，跳转后才按无法拦截 |
| 写隔离 | 补丁 0009 仅为同名 SCSI ESP 开放 EFI SFS 与可写 BlockIO，整盘及其他分区只读。Hush 的 FAT 命令绕过 EFI，故 `sheng_handoff esp` 另查 SCSI、GPT、分区名 `linux-boot` 及 ESP 位。只写 `/SHENG/NEXT.ENV`。部署前确认唯一同名 ESP，代码按首个命中选择，不验证 PARTUUID。此隔离不约束人工 shell、后续 OS 或另一个固件 |
| 坏请求或探针 | 消费时先置回退状态。未知目标、文件缺失、截断、超长、错误的 shim、卷头、摘要或 ABL 布局均禁止跳转。清零失败时即使看到合法目标也不执行，原标记可能仍在。回退直接读原 `BOOTAA64.EFI`，不再处理其返回目标，不经 BootOrder 或图形前端重试 |
| 晚期失败 | ACM 释放失败时恢复控制台并回退。若已执行 booti 后返回，设备可能已被停用，只请求一次 reset，若复位仍返回也不再进入 EFI。标记已经清零。标准加载器故障需走硬件恢复，不能保证任意第三方固件或外部看门狗不会重启 |

## 3. 根存储定位与共存约束

### 已核对的读取者和写入者

- [UniXNU e67a79e](https://github.com/UniXNU/UniXNU/tree/e67a79eb64012e8f30ba04c56ea37753bdb720a2)
  的 `UniXNURamDiskDxe` 从 FDT 的 initrd 属性发布只读 Block I/O，供 FAT 暴露
  启动负载。另有 `UniXNULib/Slice.c` 按 EFI GPT 分区名匹配切片，是否启用由
  负载配置决定。不能把通用切片示例当作本机原生根路径。无 initrd 只测固件，
  后续还要另行规划 FAT payload、XNU、ADT、信任缓存、策略和内存窗口。
- [DarwinBoot 3c75734](https://github.com/UniXNU/DarwinBoot/blob/3c75734014cdab0acd9541e88057b7606ee7ae08/DarwinBootPkg/Driver/DarwinBoot.c)
  消费 Request 的内核、设备树、BootArgs 和可选 RAMDisk 等数据。此版未在该驱动
  发现按 GPT 名字寻找 Android 根分区的逻辑。XNU BootArgs 与前级 Linux FDT
  bootargs 分属两层，清空后者无法禁止 XNU 写盘。
- [设备配置 965460a](https://github.com/UniXNU/UniXNU-sheng/blob/965460a9ac1715636c769634fd0d69f58b2bd0f9/board.toml)
  的 iPadOS 27 profile 启用 `native-source-storage=1 native-ufs-root=1`，并带
  `sheng-data-persist=2 sheng-log=1`。禁止原样启动。应在构建输出再次审计
  最终参数、内置组件和板级日志路径，第一阶段禁用持久化及日志，并在驱动侧拒绝写。
- [ShengUfs af14068 的 RootLayout.h](https://github.com/UniXNU/ShengUfs/blob/af14068c329f4d8693d20a3ed38a435ade04bb75/RootLayout.h)
  在 LUN 0 按 4096 字节 LBA 读主 GPT，要求 revision 1.0、128 字节项、最多 128 项、
  项数组起点 2–64，检查 CRC、可用范围、重叠及 READ(10) 范围。按 UTF-16LE
  精确匹配唯一 `userdata`，读首个 4 KiB 的 `SHNGROOT`。它不核验两份 GPT
  一致性，也不按预期 PARTUUID 绑定。成功解析 GPT 不等于找到有效清单，
  还要检查 `manifestStatus == 0` 和窗口。前 4064 字节的 SHA-256、版本、
  边界、重名、4 KiB 尾部补齐及窗口重叠均有独立检查。
- [NativeUfs.cpp](https://github.com/UniXNU/ShengUfs/blob/af14068c329f4d8693d20a3ed38a435ade04bb75/NativeUfs.cpp)
  从清单所在分区推导根对象、Data、日志和导出区。只改 EFI 或刷写目的地仍然会
  找旧分区。`RootCommands.h` 的 `hostWrite4k` 限制 LUN 和已打开窗口，但开窗方
  必须先证明窗口在正确分区内。日志检查的 `partition - reserveBlocks()`
  要在减法前另验容量，防止小分区无符号下溢。日志和 panic 导出也必须受同一限制。

宿主机用真实 `findRootLayout` 和模拟的 `hostRead4k` 对照。合成盘把 ESP 的表项排在
新分区前，物理顺序相反。原版读取合成 userdata，得到零窗口。仅在临时头文件
将 `wanted` 改为 `unixnu` 后，解析器读取独立分区并接受合成 OS 窗口。
缺失、前缀、重名、重叠、坏 CRC 和坏清单都未产生窗口。没有修改上游仓库。
此对照只证明名字与几何的作用，不验证备份 GPT、签名、UFS、APFS、写路径或挂根。

### 候选布局和停止条件

给定布局为 `userdata → linux (76.7 GiB) → linux-boot (1 GiB)`。
容量为近似值，未重新采样。本项目早期扩容文档中的历史容量不能用于计算 LBA。
[上游分区工具](https://unixnu.com/zh/porting/dual-system-partition)要求 userdata
位于末尾并会调整 F2FS，直接写入[默认根镜像](https://unixnu.com/zh/concepts/userdata)
也会覆盖 Android 数据。**两条路线均禁用**。不重命名、缩小、格式化、写入
或借用 userdata，不动 metadata、super 和现有 ESP 的边界。

候选为 `userdata → linux（缩短）→ unixnu → linux-boot`。优先用已有合适的
未分配连续空间。若无，只考虑离线从 linux 尾部划出空间。目标是保全文件，
没有无损保证。以下是未来设计评审条件，本分支不执行分区变更。

1. 先在副本复演。核对 LUN、扇区、主备 GPT 头和数组 CRC、磁盘 GUID、空闲表项、
   分区名、类型、起止 LBA、PARTUUID、属性及无重叠。查明实际 linux 为可缩的
   单层 ext4，记录特性、块大小、块数、最小估算、已用空间、世代和升级余量。
   文件系统不支持缩小、快照或加密映射不明、备份未离机复核、可用空间不足均停止。
2. 容量以实际清单 `imageBytes` 计算，至少容纳根镜像、4 MiB 保护间隙、
   Data 持久区和尾部 reserve，另留升级余量。默认 reserve 1024 MiB，启用日志时
   至少需容纳末尾 32 MiB 日志及紧邻的 256 MiB 导出。Data 位于 reserve 之前，
   不能在部署后随意改变 reserve。OS/SystemOS 窗口和策略对象在清单内单独校验。
   ESP 仅存引导文件，1 GiB 也需计入现有世代和回退副本。
3. 设旧 linux 为闭区间 `[L,E]`，目标所需字节为 B，逻辑扇区为 S，对齐单位 A
   取设备要求与 1 MiB 的公倍数并换算为扇区。
   `P = align_down(E + 1 - ceil(B / S), A)`，先验算减法和 `L < P <= E`。
   仅允许 linux 改成 `[L,P-1]`，unixnu 使用 `[P,E]`，新表项用独立 GUID。
   保持原有编号、起点、标识及属性，避免重排。新分区类型应与未来消费者约定，
   不标为 ESP。真实大小、LBA、GUID 和可用表项都待确认，不能按 GiB 四舍五入。
4. 另获授权后才能在隔离恢复环境中评估实施。先卸载、检查、按
   [resize2fs 离线缩容规则](https://man7.org/linux/man-pages/man8/resize2fs.8.html)
   缩文件系统并复检，证明实际块数乘块大小小于新容量且留余量，再考虑更改 GPT。
   **两步之间不得启动普通 NixOS**，[stage-1 自动扩容](linux-partition-resize_zh.md)
   可能用旧分区尺寸重新扩展。重读分区表并逐项比较主备 GPT，先验收 NixOS 和
   ESP 回退，暂不写新根。表和文件系统备份必须分别验证，GPT 备份无法恢复文件。
5. 驱动适配须把唯一 `unixnu` 名、LUN、预期 PARTUUID 和几何交叉绑定，任何不符均
   停止，不得退回 userdata。先证实只读定位、窗口哈希、策略、APFS 及根挂载。
   后续每个写请求都要验证在授权窗口和分区内，并对 GPT、Android、linux、ESP
   做禁止范围测试。还要检查板级 BootLog、导出脚本、刷写工具、自动容量探测、
   更新和恢复流程。文件形式的根镜像只有在新增可靠的文件系统或块映射后才可考虑，
   当前原生 UFS 解析器无法直接使用 ext4 中的文件。
6. 若仅缩了文件系统，核对原边界后方可扩回。GPT 已变更时先停写，离线备份新分区，
   确认其空间可释放且其他分区未漂移，再撤销新表项、恢复 linux 原边界和校验主备表，
   最后检查并扩回 ext4。遇到错位、文件损坏或 GPT 不一致，停止自动恢复，按已验证的
   离线镜像恢复受影响的 Linux 数据。任何回退都不得改写 userdata。

## 4. 离线复验

依赖已缓存的 flake 输入、工具链和 Inter 4.1。EFI 使用 Pillow 按字体族与样式加载
字形。宿主机若只有已安装的同版 Inter，可先用
`nix store add --mode flat --name Inter.ttc "$INTER_TTC"` 导入单个文件。
Nix 按 `sheng-boot-ui.nix` 中固定的 SHA-256 匹配，其他内容不会满足该依赖。
默认输出只含 EFI 与清单，独立的 `preview` 输出为四张原生分辨率 PNG。

```sh
work=$(mktemp -d)
nix build --offline ./nixos#packages.x86_64-linux.shengUbootAndroidDirectV4ProbeBootimg \
  --no-write-lock-file -o "$work/boot_b.img"
nix build --offline ./nixos#packages.x86_64-linux.shengBootUi \
  --no-write-lock-file -o "$work/ui"
nix build --offline './nixos#packages.x86_64-linux.shengBootUi^preview' \
  --no-write-lock-file -o "$work/ui"
(cd "$work/ui" && sha256sum -c manifest.sha256)
ls "$work/ui-preview"
nix flake check --offline ./nixos --no-build --all-systems --no-write-lock-file
```

沙盒还需要 Python 3、dtc（含 fdtget）、C++、pkg-config、OpenSSL 开发文件、
ShellCheck、U-Boot 主机构建工具、Clang、llvm-objcopy、sfdisk 和 mtools。
源码变量分别指向上述版本的 U-Boot、uefi-sheng 和 ShengUfs 解包目录。
使用普通用户，不需要私有固件、块设备或已连接的平板。

```sh
python3 scripts/test-prepare-unixnu-uboot.py
python3 scripts/test-sheng-android-rom-config.py
python3 scripts/test-unixnu-root-layout.py "$SHENG_UFS"
shellcheck scripts/build-unixnu-sandbox.sh
clang --target=aarch64-none-elf -c -DREQUIRES_KERNEL_HEADER=1 \
  -DFD_BASE=0xa7100000 -DFD_SIZE=0x300000 \
  "$UEFI_SHENG/BootShim/BootShim.S" -o "$work/shim.o"
llvm-objcopy -O binary "$work/shim.o" "$work/shim.bin"
scripts/build-unixnu-sandbox.sh "$U_BOOT" "$work/sandbox"
python3 scripts/test-unixnu-uboot.py "$work/boot_b.img" "$work/sandbox/u-boot" "$work/shim.bin"
```

宿主机 Nix 编译器若未自动发现 OpenSSL，可为 sandbox 构建设置
`NIX_CFLAGS_COMPILE="$(pkg-config --cflags openssl)"` 和
`NIX_LDFLAGS="$(pkg-config --libs-only-L openssl)"`。沙盒使用 3072 MiB 虚拟 RAM。

| 验证层 | 已验证 | 未覆盖 |
| --- | --- | --- |
| Nix | x86_64 主机交叉构建 direct V4 和 AA64 PE32+ EFI，检查头、尺寸、DTB、配置、命令、导入表、内存原语及浮点指令。全平台 flake 离线求值通过 | 其他平台的实际构建、ABL 接受性和硬件运行 |
| EFI 主机测试 | 以模拟协议运行实际 `efi_main`，验证目录、分页、触控、按键、默认项、GUID、属性、目标字节及拒写。对照 `5dc6ae5` 的 3048×2032 首页、Android 焦点与世代页，三个 PPM 逐字节相同 | 实机 GOP、NT36532E、物理键、EFI 设备路径与退出 |
| sandbox64 | 从 V4 提取真实命令，使用补丁 0009（总线替为 host）、0010、`sheng_handoff`、`bootefi hello`、Hush、临时 GPT/FAT、libfdt、LMB 和 SHA-256。69 个场景通过。原 52 项覆盖同盘跨进程消费、不重放、写隔离、充电、维护与坏镜像回退。新增 10 项源树与保留区边界、7 项重算摘要后的坏卷头 | UI 和标准加载器用替身，模拟按键状态、控制台、Android 入口、reset 和最终 booti。没有执行 ARM64 代码，无法证明 ACM 注销、缓存维护或点亮 |
| 工具与存储 | 5 组转换、12 组 Android 配置、两版 ShengUfs 共 8 项断言通过 | 真实 UFS 读写、GPT 调整、根文件系统启动 |

私有空 ramdisk 探针另用
`python3 scripts/prepare-unixnu-uboot.py "$PROBE_V0" "$work/converted"` 转换。
仅支持固定 shim 和 3 MiB 卷，输入上限 8 MiB，拒绝非空 initrd、未知指令摘要、
二次转换、非 sheng DTB 和已有输出目录。DTB 按原始 NUL 分隔的 compatible 列表核对。
转换器与 `sheng_handoff fv` 共同检查指定 `sheng.fdf` 外层卷的长度、签名、72 字节头、
修订 2、16 位校验和、768 × 4096 字节块表及零终止项。合成测试只构造合法头，
不验证 SEC、压缩内容或签名。只配对 `UNIXNU-UEFI.bin` 与 32 字节
**原始二进制**摘要 `UNIXNU-UEFI.sha256`，不要用文本清单替代。附带 DTB、空
initrd 和 JSON 留在主机。更换 shim 必须重审代码、布局、转换前后摘要及测试。

## 5. 后续最小点亮与回退

以下仅供另行授权的设备验收。旧 `out/unixnu-preview/` 对应 `bcae1c1`，
不含后续修复。必须先按第 4 节从同一待测提交重新生成并核对配套产物和清单。
主机交付目录可用
`(cd out/unixnu-preview && sha256sum -c SHA256SUMS)` 复核。四张预览图分别是
`boot-ui-main.png`（双系统）、`boot-ui-three.png`（三系统）、
`boot-ui-focus.png` 和 `boot-ui-press.png`（第三项焦点与按下）。目录中的
`esp/` 只有增量文件，不含完整 ESP、ROM 配置、触控固件或预置启动请求。

1. 按[双系统验收指南](uboot-dualboot-rc_zh.md)确认 sheng、当前 B 槽、配套
   DTBO、可用 fastboot 和恢复键，备份并校验原 `boot_b` 与 ESP。复核唯一
   `linux-boot`、原标准加载器、NixOS 默认 BLS、Android A 配置和空的或不存在的
   `NEXT.ENV`。核对 ABL 内存、保留区、splash、LMB 和工作树窗口。须确认探针来源可信、
   不会自动安装或写 Android 分区。上述条件无法确认时停止。
2. 只对 `boot_b` 使用配套 `boot_b.img`，仅把 `esp/EFI/sheng/sheng-boot-ui.efi`
   合并到原 ESP 同路径。保留 `BOOTAA64.EFI`、`ANDROID.ENV`、BLS、可选的
   `NVTFW.BIN`。不切槽，不改 A、dtbo、linux/rootfs、GPT 或 userdata。
   先备份并移出旧探针文件，确认双系统曲面、NixOS 默认项、Android 入口、充电和按键维护。
3. 核对旧 bin 与可信构建的完整摘要，来源不明或不一致时停止。先只放入已核对的
   `esp/SHENG/UNIXNU-UEFI.bin`，确保没有同名摘要，选择 UniXNU。预期复位后拒绝
   跳转、请求清零、直接回原标准加载器。未通过负对照时不要继续。
4. 补齐配对的 `esp/SHENG/UNIXNU-UEFI.sha256`，同步并回读两文件。普通启动时
   **点第三项 UniXNU**，或菜单出现后用音量键选中、电源键确认。无需手写
   `NEXT.ENV`。预期自动复位一次，提前录制屏幕与独立串口，观察 preboot EL、
   ABL 检查、verified、ACM 退出、booti、SEC/DXE。以可辨识固件菜单或 GOP 标记
   为点亮证据，再核对请求长度为零、下一次启动无重复。不得附带 OS 或根镜像。
5. 未点亮立即停止。优先从上电前按住音量减进入维护，必要时使用已验证的硬件恢复
   通道，清除残留请求、恢复 ESP 文件与原 `boot_b`，核对分区哈希及 NixOS 返回。
   仅撤下探针及摘要可隐藏第三项，撤下图形 EFI 则回文本菜单。无入口证据前不进入存储阶段。

## 6. 在集成候选上叠加 UniXNU

### 冲突基线

以下以 `sheng@15c3d7b` 为共同祖先，固定集成端 `c2c2428` 与实验端
`bcae1c1`。仅模拟合并，未移动分支。两端各改 45 和 37 个路径，交集 27 个。
`git merge-tree --write-tree --name-only c2c2428 bcae1c1` 预期返回 1。
首行是临时树，第二行至首个空行是 **19 个冲突路径**，后续诊断不要重复计数。
主线前进、压缩合并或更换基点后重新核对 `git merge-base`、路径交集及合并结果。
可用临时对象目录复核，避免在共享 Git 库留下模拟结果。

```sh
(
  tmp=$(mktemp -d)
  trap 'rm -rf -- "$tmp"' EXIT
  mkdir "$tmp/objects"
  export GIT_ALTERNATE_OBJECT_DIRECTORIES="$(git rev-parse --path-format=absolute --git-path objects)"
  export GIT_OBJECT_DIRECTORY="$tmp/objects"
  git merge-base c2c2428 bcae1c1
  git merge-tree --write-tree --name-only c2c2428 bcae1c1 > "$tmp/merge" || test "$?" = 1
  sed -n '2,/^$/p' "$tmp/merge"
)
```

表内花括号分别展开为实际文件名。`P` 表示 `nixos/packages/`，
`E` 表示 `nixos/packages/sheng-efi-apps/`，
`U` 表示 `nixos/patches/u-boot/sheng-baseline/`。

| 类型 | 路径 | 文件数 |
| --- | --- | ---: |
| 内容冲突 | `nixos/flake.nix` | 1 |
| 内容冲突 | `P/sheng-uboot-{android-bootimg.nix,android-direct-v4-bootimg.nix,android-direct.env}` | 3 |
| 同名新增 | `P/{mk-sheng-efi-app.nix,sheng-boot-ui.nix}` | 2 |
| 同名新增 | `E/include/{sheng_bls,sheng_ui}.h`、`E/src/{sheng_bls,sheng_boot_ui,sheng_ui}.c` | 5 |
| 同名新增 | `E/tools/{build_ui_assets.py,preview_boot_ui.c,test_bls_catalog.c,test_boot_ui.c}` | 4 |
| 同名新增 | `U/common/{0008-geni-se-enable-ahb-clocks-before-probe,0009-spi-qcom-geni-fifo-driver}.patch` | 2 |
| 同名新增 | `U/sm8550/0006-sm8550-qup1-se4-clock-pinctrl.patch`、`U/sheng/0012-sheng-nt36532e-efi-touch.patch` | 2 |

其余 8 个重叠路径中，`README.md`、`README_zh.md` 可自动合并，仍需校对镜像名。
`E/include/{efi_min,sheng_boot,sheng_gfx,sheng_input}.h` 和
`E/src/{sheng_gfx,sheng_input}.c` 当时完全相同。**修复后的差异**为
`eb5222a` 修改了 `E/src/sheng_input.c`，因此用 `a5cc42d` 代替
`bcae1c1` 直接合并时增为 **20 个冲突**，新增一个同名新增冲突。逐提交
重放时该修复可在已有文件上应用，不能把直接合并的冲突数当成 rebase 停顿次数。

按每个原提交的父节点做三方重放，前一冲突在临时索引中暂取实验端整文件以便统计。
在这个假设下 `c94bc1c` 首遇 android-bootimg.nix 与 direct.env 两项，
`769cc12` 遇到 flake 和 11 个 EFI 文件，`506103f` 遇到 V4 封装和 4 份补丁。
`7688903`、`8637dec`、`1518a87`、`bcae1c1` 无文本冲突。
实际按接口移植会改变后续冲突分布，尤其要复核后续提交对前两项的再次修改。

### 最小移植顺序

1. **保留候选的构建目标及触控栈。** `c2c2428` 的 `nixos/flake.nix:188–211,235–258,417–437`
   分开提供文本 `shengUbootAndroidDirectV4ProbeBootimg` 和图形
   `shengUbootUiPreviewBootimg`。本实验将图形入口放在 Direct V4，
   合入后只在 Preview 路径接入可选消费者，保留 Direct 文本、普通 U-Boot 和 fastboot
   的原有行为。保留 `shengEfiProbe`、`shengAndroidAEfi`、`shengBootUi`、
   两个架构的包与 checks，避免重复注册。四份冲突补丁沿用候选版本。
   **还需舍弃异名的** `U/sheng/0011-sheng-spi4-touch-dts.patch`，候选的
   `0011-sheng-spi4-touch-probe.patch` 已含该 DTS 与诊断命令。
   两端按各自 Nix 顺序各应用 27 份补丁后，锁定源码中的 SPI、GENI、时钟、引脚、
   DTS、触控驱动及 EFI 服务逐字节一致。差异只在候选的 cmd 诊断文件和实验端的
   Snapdragon board.c 一次性变量处理。不能重复应用 0011，不能删掉 0012 的诊断配套改动。
2. **在最终生效的环境里接消费者。** 移入 `U/sheng/0010-efi-oneshot-target.patch`
   的属性、删除结果及目标白名单增量，配套编入 `P/sheng-uboot-handoff.c`、按键和哈希命令。
   0010 虽可自动合并，仍依赖 `sheng_stage_next` 存在。
   `P/sheng-uboot-android-bootimg.nix:83–96` 用 awk 删除与
   `P/sheng-uboot-ui-preview.env` 同名的 Direct 变量再追加覆盖层。仅改 Direct 会丢掉
   preboot、请求消费及 bootcmd 等改动。按 Preview 的 3–66 行接入第 2 节的
   充电优先、提前采样维护键、同盘严格解码与清零、失败回退、限长读 UI 及
   `boot_unixnu_uefi`，同步修改继承的 `efi_handle_oneshot` 和 Android 暂存调用。
   不并存两套写入器或两套入口状态。诊断目标若保留，须显式增加精确字节白名单、
   维护键拦截和日志写入测试，不回退到导入任意环境文本。
3. **保留候选恢复语义。** Preview 的 68–103 行负责静默交接、阻断
   linux-fallback 递归和 `bootmenu_4` 的显式恢复。保留这些接口，把失败后的
   固定加载器限制到已验证的同一 ESP。未消费请求时保留候选的正常菜单流程。
   不可在已处理 fallback 或 booti 已返回时继续执行外层无条件 `run boot_linux`。
   同步核对 android-bootimg.nix 的 277–300、354–364 行及 V4 封装 29–33 行的
   字符串断言。断言应区分两条镜像路径，检查最终编译环境每个键只有一个定义。
4. **只叠加 EFI 差量。** `5dc6ae5..c2c2428` 的 `E` 无变化，可用
   `git diff c2c2428 a5cc42d -- <表中 EFI 路径>` 逐文件核对。整目录替换会遗漏
   候选独有的 `efi_util`、`android_a_shim` 和 `sheng_efi_probe`。让共用打包器的
   `extraOutputs` 默认空，仅 UI 增加 preview。保留探针发现、嵌套禁用、第三项、
   分页和双系统像素基准，并带上 `45ab9ed`、`eb5222a` 的读长、默认项、变量、
   等待和绘制修复，以及 `a5cc42d` 的探针校验和转换器测试。
5. **分开管理包与探针。** 有托管 ESP 时，先处理未完成事务并核对可信清单。
   只把 `shengBootUi` 的默认输出目录交给 `sheng-efi install-optional`，
   按 `nixos/scripts/sheng-efi-optional.py:11–12,60–80` 保留包内 manifest。
   第 5 节的裸复制仅适用于未托管的实验 ESP。不得把含 SHENG 文件的整个增量目录、
   PNG 或私有镜像装作可选包。探针与摘要单独核验和撤下，UI 回退走
   `rollback-optional`，B 槽用独立备份。不能靠自动同步重新生成清单来认可未知变化。

### 合入前复验

- 候选的 `scripts/test-sheng-efi.sh` 已分别使用候选 UI 和本分支 UI 搭配同一个
  Android A 垫片通过。合入前仍需修复自动同步重建清单掩盖无关损坏、独立同步绕过
  安装中断标记、维护键晚于 Android 或诊断分发的问题，并复测清单丢失恢复。
- 同时构建两个 V4 目标、三个 EFI 包及 `checks.x86_64-linux.shengEfiUpdate`，
  运行第 4 节的离线 flake 检查与宿主机测试。先在候选原版复现 25 项入口测试，
  再对合成后的 Preview 重跑两套沙盒。两套脚本对 bootcmd、Android 尾 NUL、
  多行请求、诊断及 UI 缺失后的回退有不同预期，须按目标契约分别断言。
  原版测试通过不能证明合成环境已通过。
- 真机前仍须核实唯一 ESP、主备 GPT 与分区无重叠、前级 RAM 和实际保留区、
  挂起与复位路径、固件来源及完整摘要。中间 EFI 的 BlockIO 限制不约束后级固件。
  未完成这些核验前仅作离线探针，不放行根存储。
