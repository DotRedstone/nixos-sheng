# sheng 三系统交接与独立根存储

适用 Xiaomi Pad 6S Pro 12.4（SM8550）。基线为 `sheng@15c3d7b`，实验仅覆盖
B 槽 direct 版 U-Boot → BootShim → Mu-Silicium 的空 ramdisk 探针。**尚未证实
BootShim 已在本机执行。** 保持 Android A、NixOS、充电、恢复入口和默认菜单。
当前不提供 iPadOS 选项、OS 负载、分区工具或安装流程。所有新测试均在宿主机进行。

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

`sheng_handoff prepare` 要求前级树不超过 1 MiB，ARM64 上核对保存的 x0 来源。
检查 libfdt 完整性、双 cell 地址和长度、首个 memory 节点的各 bank、LMB 空闲范围、
FDT 本身、保留表和 `reserved-memory/*/reg`。要求 FD 至 Image 末尾、FDT 各自
完整落在一个 bank。只在副本上改属性。动态分配、固件其余内存描述符、运行中的
DMA 及最终 fixup 后的树仍需复查。检查拒绝时先核对实际表，不能沿用 Android
低地址读窗口的结论放行 FD，也不能删掉保留区。

BootShim 只保留 x0。SEC 将入口参数传入 HOB，`ShengBootMemoryDxe` 按 FDT
的 memory 和 reserved-memory 补充 GCD 内存，缺树时可跳过，无法据此认定
SEC 必然停机。`SHENG_VENDOR_HW=0` 的 `SimpleFbDxe` 从平台内存描述符和 PCD
取得基址及几何。上游 `scripts/sheng-abl-dtb.py` 的 splash 节点旨在让 **ABL**
保留显示，后级换树不能让已关闭的面板恢复。B 槽 v4 的 ABL 输入也不同于
直接启动上游 v0。需分别验证扫描是否持续、GOP 是否安装和菜单是否绘制。

## 2. 一次性请求

本分支在 `sheng-uboot-android-direct.env` 实现消费者，未合并图形分支。
`feat/uboot-boot-ui@5dc6ae5` 的 `sheng_boot_ui.c` 已有 Android 的顶层变量与
嵌套文件两条路径，目前不会主动生成 UniXNU 请求。

1. 未来顶层 EFI 应用按 GUID `f14997e2-2327-432f-9f1c-115399fbe7a7` 设置
   `ShengOneShotTarget`，属性仅 `EFI_VARIABLE_BOOTSERVICE_ACCESS`，推荐 6 字节
   ASCII `unixnu`，然后 Exit。补丁 0010 的公共回调先删除变量，删除失败则拒绝
   分发。兼容 UTF-16LE，仅带 `sheng_stage_next` 的 direct 环境接收新目标。
2. `efi_handle_oneshot` 不在已有 EFI 分配的地址空间执行探针。
   `sheng_stage_next` 写同一 ESP 的 `/SHENG/NEXT.ENV`，回读比对目标后 reset。
   嵌套前端若不能直接返回 U-Boot，应仿照 Android shim 在自己的 ESP 新建或截断、
   精确写入、Flush、回读、Close 后 EfiResetCold。两条路径只能选一条。
   写入失败或 reset 返回时应撤销请求。FAT 非事务性，断电或清除失败后须检查残留。
3. 请求内容严格为 `sheng_next=unixnu\n`（18 字节，LF，无 NUL、BOM 或第二行）。
   Android 兼容 21 字节 `sheng_next=android-a\n` 及旧 export 多出的一个 NUL。
   依照 `DotRedstone/exp-uboot-ui-entry@93ee8ff`，preboot 选首个 `linux-boot`，
   旧 Hush 不依赖 break。充电绕过请求并保留文件至普通启动。正常启动先查长度，
   最多读 256 字节，按字节白名单解析，不执行 env import。无效非空请求也清除。
   必须清零并回读为零后才分发，同时清掉内存请求。未合入的 `boot-ui`、
   `touch-probe` 和 `touch-fw` 不在本分支白名单内，合并时要显式保留其独立分支。
4. “EFI 前”指 `efi_init_obj_list()` 之前，U-Boot 的 `efi_init_early()` 仍可执行。
   完整 EFI 页分配与 LMB 关联，仅恢复 shell 无法重建初始内存图。探针检查锁定版
   `efi_obj_list_initialized` 的未初始化值，不允许热跳。先检查 ABL 树和内存，
   再限长读文件、校验长度、转换后 shim 摘要、固件卷头和全文件 SHA-256。
   校验成功才释放 ACM 并执行 `booti 0xa8000000 - 0xb4000000`。
   预检失败回到原有菜单，booti 若返回则请求复位，避免继续使用已清理的设备。
   不改 BootOrder、BootNext、槽位或持久环境。
5. 同盘摘要仅检测损坏，无法认证固件来源。只使用独立可信渠道核对过的本地构建。
   未接入任意 EFI 文件、路径或参数。已有菜单中的 Android A 直启行为保持独立。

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

依赖 Python 3、dtc（含 fdtget）、C++、pkg-config、OpenSSL 开发文件、ShellCheck、
U-Boot 主机构建工具、Clang、llvm-objcopy、sfdisk 和 mtools。使用普通用户及
空的临时目录。下面的源码变量分别指向前述锁定版本的已解包 U-Boot、
uefi-sheng 和 ShengUfs 源码，`V4_IMAGE` 指向本分支 direct v4 包或其 `u-boot.bin`。
不需要私有固件或已连接的设备。

```sh
python3 scripts/test-prepare-unixnu-uboot.py
python3 scripts/test-sheng-android-rom-config.py
python3 scripts/test-unixnu-root-layout.py "$SHENG_UFS"
shellcheck scripts/build-unixnu-sandbox.sh
nix flake check --offline ./nixos --no-build --all-systems --no-write-lock-file

work=$(mktemp -d)
clang --target=aarch64-none-elf -c -DREQUIRES_KERNEL_HEADER=1 \
  -DFD_BASE=0xa7100000 -DFD_SIZE=0x300000 \
  "$UEFI_SHENG/BootShim/BootShim.S" -o "$work/shim.o"
llvm-objcopy -O binary "$work/shim.o" "$work/shim.bin"
scripts/build-unixnu-sandbox.sh "$U_BOOT" "$work/sandbox"
python3 scripts/test-unixnu-uboot.py "$V4_IMAGE" "$work/sandbox/u-boot" "$work/shim.bin"
```

若宿主机 Nix 编译器未自动发现 OpenSSL，可为 sandbox 构建设置
`NIX_CFLAGS_COMPILE="$(pkg-config --cflags openssl)"` 及
`NIX_LDFLAGS="$(pkg-config --libs-only-L openssl)"`。沙盒需要 3072 MiB 虚拟 RAM。
测试使用临时 GPT/FAT 文件、公开汇编和合成固件卷。替换 SCSI 后端、控制台、
充电回退、Android 直启、reset 和最终 booti，保留真实 EFI 变量、`bootefi hello`
返回钩子、Hush、FAT、libfdt、LMB 检查和 SHA-256。主机不会执行 ARM64 固件。

缓存齐备时构建 direct 探针：

```sh
nix build --offline ./nixos#packages.x86_64-linux.shengUbootAndroidDirectV4ProbeBootimg \
  --no-write-lock-file --no-link --print-out-paths
```

本次全平台离线求值、5 组转换测试、12 组 Android 配置测试、ShengUfs 两版共 8 项
断言及 34 个沙盒场景通过。完整 Nix 构建缺本地依赖，已停止。独立验证采用
同一 U-Boot 源码、derivation 补丁顺序及 configurePhase，使用已有 AArch64 GCC、
U-Boot 自带 dtc，禁用缺 GnuTLS 的宿主机 `TOOLS_MKEFICAPSULE`。交叉编译
`u-boot.bin` 后将 derivation 的输入路径指向本地输出，运行 gzip、v0 与 v4 封装
及校验脚本，通过后从 v4 包提取环境运行沙盒。结果不代表完整 Nix 构建成功，
也不覆盖 ABL、真机电源状态、USB 注销、缓存维护和固件点亮。

本地另以已授权的空 ramdisk 探针运行
`python3 scripts/prepare-unixnu-uboot.py "$PROBE_V0" "$work/converted"`。
仅支持当前固定 shim 和 3 MiB 卷，输入上限 8 MiB，拒绝非空 initrd、未知
指令摘要、二次转换、非 sheng DTB 和已有输出目录。只将 `UNIXNU-UEFI.bin`
与 32 字节**原始二进制**摘要 `UNIXNU-UEFI.sha256` 配对。JSON、附带 DTB
和空 initrd 留在主机，所有产物都不得提交。更换 shim 时须重审源代码、
布局、转换前后摘要与测试，不允许只取消校验。

## 5. 后续最小点亮与回退

以下仅供另行授权的设备验收。先完成可复现构建并按[双系统验收指南](uboot-dualboot-rc_zh.md)
确认 sheng 身份、B 槽、DTBO、恢复键、可用 fastboot、可信 boot_b 和 ESP 备份及
完整回读校验。没有恢复通道或无法确认固件不自动安装、不写 Android 分区时停止。

1. 先不放请求。仅评估 direct v4 的 `boot_b` 和原 `linux-boot` 上的探针文件，
   不切槽、不动 A、dtbo、linux/rootfs、GPT 或 userdata。确认普通启动、充电、
   按键恢复和 B 槽回退。不能以 ABL 的临时启动 OKAY 代替验证。
2. 核对实际 ESP 上旧 bin 的全文件摘要、规范头和已知来源，无法匹配则停止。
   核对 ABL 的内存、保留区、splash、LMB 和工作树窗口，仅记录脱敏范围。
   先用缺少摘要的负对照验证请求清空、拒绝跳转并返回原菜单。
3. 确认没有其他待处理请求，放入已核对的 bin 和摘要，回读后最后写入
   `/SHENG/NEXT.ENV` 的 18 字节请求，同步并正常重启一次。不携带 OS 或根镜像。
   记录 preboot EL、ABL 检查、verified、ACM 退出及外部视频。若有独立串口，
   再记录进入 booti、Starting kernel 和 SEC/DXE。以固件可辨认的菜单或 GOP
   标记为点亮证据，随后检查请求长度为零、再次普通重启无重复。
4. 未点亮立即停止。通过已验证的硬件恢复路径移除残留请求，恢复 ESP 文件和
   原 boot_b，核对整分区哈希及 NixOS 返回。若需要分界，另审独立的
   `BootShimProbe.S` 入口画条后复位实验，再单独比较进入 FD 的版本。
   当前转换器有意拒绝这些不同指令，不可直接替换。没有入口证据前不进入存储阶段。
