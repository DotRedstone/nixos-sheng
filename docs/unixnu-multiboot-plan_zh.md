# sheng 三系统交接与独立根存储

适用 Xiaomi Pad 6S Pro 12.4（SM8550）。基线为 `sheng@15c3d7b`。据设备验收记录，
`d68794e` 的空探针已通过活树诊断，显式选择 UniXNU 后经 B 槽 U-Boot → BootShim
点亮 Mu-Silicium / UniXNU 界面。2026-12-20 的 `UXFDT.TXT` 记录了旧布局通过。
**新增的非空 initrd 和调整过内存表的 FD 仅做过离线验证。** 208 MiB FAT32 验收卷
仅含识别菜单，不含操作系统。必须为新版重新执行第 5 节诊断。识别卷、进入 DarwinBoot、
启动 XNU、挂载独立根是四个不同的验收点。

**不能签署 userdata 零风险。** 本级一次性交接只写经检查的 ESP 上的
`NEXT.ENV`，显式诊断还会创建 `UXFDT.TXT`。固件变量、后级驱动与原生根另有写入路径。
未核对实机分区身份和后级访问范围前，不跳转、不自动分区、不启用原版 ShengUfs 根配置。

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
| 命令行和 initrd | `setenv bootargs` 删除变量，`fdt_chosen()` 缺少变量时可保留原属性。BootShim 不解析字符串 | 同时清环境变量和副本中的 bootargs 字符串，删除旧 `linux,initrd-start/end`。空探针显式传 `-`，非空卷由 booti 回填地址。这是隔离 Android 状态的选择，未发现 BootShim 要求空参数 |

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
| `[0xb602f000,0xb610fe58)` | 12 月 20 日 EL1 的 x0 源树，长度 `0xe0e58`。每次重新取值，只读 |
| `[0xb8000000,0xbab00000)` | 3048×2032、32 bpp 的 Display Reserved，拒绝地址或大小不符的 splash |
| `[0xbab00000,0xc7cc0000)` | 仅空探针原 FD 的 DXE Heap，取代下面两行 |
| `[0xbab00000,0xbfd00000)` | 载荷版 Mu 的 DXE Heap，82 MiB |
| `[0xbfd00000,0xccd00000)` | 载荷版固定预留 208 MiB，实际末端为基址加核准长度 |
| `[0xccd00000,0xccf80000)` | LMB 与 Mu 内存表的 RMTFS，2.5 MiB，禁止使用 |
| `[0xccf80000,0xd4d00000)` | 至下一段 MPSS 前仅 125.5 MiB，不合并使用 |
| `[0xd4d00000,0xd8000000)` | ABL `mpss_dsm_region`，51 MiB，禁止使用 |

`sheng_handoff prepare` 在 ARM64 上核对保存的 x0 来源。先按重定位时的
`gd->dram[]` 检查最小树头，再按 `totalsize` 检查整段不回绕、在同一 bank 内且
不超过 1 MiB，最后才按实长调用 libfdt。此检查依赖前级已建立的 RAM 映射，
无法独立证明原始缓冲区的分配长度。FD 至 Image 末尾、工作树、所选版本的具名
DXE Heap、非空版的完整 208 MiB 窗口，分别须落在单个已映射的 DRAM bank，且各自
有一条 ABL `/memory/reg` 完整覆盖。四个范围逐个排除源树、LMB 当前占用、
FDT 保留表和静态保留区冲突。只允许下文精确匹配的 pstore 与 FD 交叠。
不能从 splash 末址或 initrd 可用推断堆可用。已从 LMB 释放的暂用区不再计入，
检查时仍在表内的区间不假设会在跳转时释放。检查失败时不写工作树、不加载 Image 或卷。
根节点和 `/reserved-memory` 必须分别显式声明地址与长度各两个 cell。
后者还须有长度恰为零的 `ranges`。空或残缺的 `reg`、回绕、混合静态和动态
描述或未知占位均拒绝。只在副本上改属性，保留原保留区。固件其余内存描述符、
运行中的 DMA 及最终 fixup 后的树仍需复查。

### 原厂 FD 窗口与 Linux pstore

本地 `uefi-sheng-device@66421cb` 的 `Resources/Configs/sheng.toml:10–12`、
`Platforms/Xiaomi/shengPkg/sheng.fdf:22–23` 和 `BootShim/BootShim.S` 共同固定目标。
`shengPkg/PORTING.md:15–17` 明确选择原厂 4 MiB FD 窗口。
`Library/MemoryMapLib/MemoryMapLib.c:41–51` 将前 1 MiB 和后 3 MiB 分别列为
`FD Reserved` 和 `UEFI FD`，均为 `SYS_MEM/BsData`，随后是固件工作区。
未找到另一个 sheng FD 基址。只移动 U-Boot 加载地址无法改变 shim 的复制目的地，
改 FD 还需要重做 PCD、内存描述符、shim、卷及独立摘要的配套验证。

Linux 的 `sm8550-xiaomi-sheng.dts` 和实机 ABL 布局把同一段交给 ramoops。
上游明确复用了原厂窗口，未承诺保全 Linux 日志，也无法据此证明所有固件版本的
安全世界权限。**真实跳转会覆盖 pstore 后 3 MiB**，可能丢失 console 与 pmsg，
先离机保存所需日志。仅允许一次精确匹配的 `ramoops@0xa7000000` 或
`ramoops@a7000000`、唯一兼容串 `ramoops`、单段 `[0xa7000000,0xa7400000)`，
属性按 `pstore_window()` 白名单检查。多段、重复节点、`no-map`、其他用途标志、
任何其他静态重叠、FDT 保留表及 LMB 冲突都不能获豁免。

`ShengBootMemoryDxe.c:78–95` 仅接收非零静态区间。按 2026-12-19 样本，
零长度 memory 段不贡献容量，零长保留段仅接受两个 `demura_region_{0,1}` 的
单个全零元组。无 `reg` 时只接受 `unallocated()` 列出的占位和动态池。
例如 `oem_vm_region@f7c00000` 须为可复用 `shared-dma-pool`、4 MiB 对齐，
无尺寸、选址范围及 `no-map`。动态池检查非零双 cell 尺寸、对齐、选址范围与
回绕。`alloc-ranges` 表示允许 Linux 分配的范围，尚未给出物理占用。
若选址受限且找不到避开交接窗口的对齐位置则拒绝。任何实际 `reg` 仍逐段检查，包括 TZ、HYP、
PIL、QSEE、显示与未知节点。载荷版将完整 initrd 窗口纳入同一检查，没有新增豁免。

BootShim 只保留 x0。SEC 将入口参数传入 HOB，`ShengBootMemoryDxe` 按 FDT
的 memory 和 reserved-memory 补充 GCD 内存，缺树时可跳过，无法据此认定
SEC 必然停机。`SHENG_VENDOR_HW=0` 的 `SimpleFbDxe` 从平台内存描述符和 PCD
取得基址及几何。上游 `scripts/sheng-abl-dtb.py` 的 splash 节点旨在让 **ABL**
保留显示，后级换树不能让已关闭的面板恢复。B 槽 v4 的 ABL 输入也不同于
直接启动上游 v0。需分别验证扫描是否持续、GOP 是否安装和菜单是否绘制。

### 208 MiB 卷在三个阶段的所有权

1. **U-Boot**。实机低 bank 为 `[0x811d0000,0xd8000000)`。表面上的
   `[0xbb000000,0xd4d00000)` 共 413 MiB，RMTFS 将它分成 285 和 125.5 MiB。
   即使从 `0xbe000000` 起算也有 237 MiB 连续空间。选前一段的最高 208 MiB，
   保留尽可能大的低端 DXE 堆。不能只看 ABL 的静态节点，RMTFS 也必须按 LMB 扣除。
   编译期断言窗口位于 splash 后、止于 RMTFS。运行时核对 bank、memory、LMB、
   x0 源、FDT 保留表、各非零 reg 和受限动态池。先验证整图再复制树，最后在
   读卷之前重查目标的 LMB 空间，此时 Image 已由 fatload 登记。任一步失败均不跳转。
2. **Mu SEC 和 DXE**。`uefi-sheng-device@66421cb` 的 `MemoryMapLib.c:52–63`
   原将 `[0xbab00000,0xc7cc0000)` 交给 DXE Heap，后到 `0xccd00000` 也是
   ConventionalMemory。`SiliciumPkg/Sec/Sec.c:97–115` 在 DXE 前使用具名堆建 HOB。
   `ShengBootMemoryDxe.c:178–248` 只给 GCD 未描述的低地址内存补洞，扣除收集到的
   静态非零 reg，不按 /chosen 或 FDT 保留表回收已经发布的堆。
   **原 FD 不能直接搭配非空卷**。配套[内存表补丁](../nixos/patches/unixnu/0001-sheng-reserve-initrd.patch)
   缩短堆、移除相交的 gap，用 `MEM_RES / Reserv / WRITE_BACK_XN` 保留并映射完整窗口。
   转换器与 U-Boot 均要求连续的两条 72 字节小端描述符和独立 FD 摘要。描述符检查仅防误配，
   `MemoryInitPeiLib/MemoryInitPei.c:AddHob` 为该条目建立保留资源 HOB，
   `MemoryPeim` 按原址映射。新版仍需验证缩小后的堆、GCD、读卷期间内容稳定性及 GOP。
3. **UniXNU**。`UniXNURamDiskDxe.c:133–202` 从 HOB 所指 FDT 读取 /chosen 的
   `linux,initrd-start` 和 `linux,initrd-end`，每项为 4 或 8 字节大端整数，末端不含。
   长度向上取整到 512 字节，以 `(UINT8 *)(UINTN)Start` 原址发布只读 Block I/O。
   AArch64 上解析器支持 4 GiB 以上地址，但 `[0x8c0000000,0xa00000000)` 已在
   静态表作为可分配 RAM，高处还有 LMB 占用。没有独立预留、映射与硬件验收，不选高址。

锁定 U-Boot 启用 `CONFIG_SUPPORT_RAW_INITRD` 和 `CONFIG_SYS_BOOT_RAMDISK_HIGH`。
工作树先清除旧属性，`initrd_high` 与 `fdt_high` 均置为全 1。
满卷执行 `booti 0xa8000000 0xbfd00000:0xd000000 0xb4000000`。
`cmd/booti.c`、`boot/image-board.c` 及 `boot/fdt_support.c:fdt_initrd` 原地保留卷，
写入两 cell 的 `<0 0xbfd00000>`、`<0 0xccd00000>` 和相应的 FDT 保留项。
小卷按实际长度传递，例如 176 MiB 末端为 `0xcad00000`，整段 208 MiB 仍须安全。

## 2. 一级菜单与一次性请求

### 入口和可选探针

本分支从 `feat/uboot-boot-ui@5dc6ae5` 引入独立的 `shengBootUi` 和主机测试，
在独立的 Preview 上移植 `DotRedstone/exp-uboot-ui-entry@93ee8ff` 的一级入口、
GENI SPI4、NT36532E 和 EFI AbsolutePointer。保留原有 Android A 直启、NixOS
世代及社区 Linux 入口。未合并整条分支，未引入独立 Android shim、触控诊断
命令、触控日志、安装服务或 BootOrder 修改。普通 U-Boot 和 fastboot 探针不启用
这批触控补丁。只构建或只复制 EFI 文件无法更新 B 槽消费者。

`shengUbootAndroidDirectV4ProbeBootimg` 使用 `sheng_text_entry`，保留文本菜单，
不加载图形应用，不接受 UniXNU 变量。仅 `shengUbootUiPreviewBootimg` 追加
`sheng-uboot-ui-preview.env`。两者共享 ESP 与请求检查，文本版消费到遗留的
UniXNU 请求时只清零并回退。**普通 Preview 构建不批准任何 FD**，本地绑定方法见第 4 节。

1. 正常启动时 `preboot` 先处理待办，`bootcmd=run sheng_boot_entry` 随后从同一
   `linux-boot` 读取 `/EFI/sheng/sheng-boot-ui.efi`。读前限制为 1 字节至 4 MiB，
   读后核对实际长度，直接 `bootefi`，保留最后一次 FAT 加载的设备路径。
   未安装、读取失败或 EFI 启动报错走原文本菜单。不要替换 `/EFI/BOOT/BOOTAA64.EFI`
   或将图形程序注册为其默认 BLS 子项，以免回退绕回自身。
2. `sheng_bls_load_catalog_from_esp` 在 LoadedImage 的 DeviceHandle 上只读
   `Open` 和 `GetInfo`，只认 `/SHENG/UNIXNU-UEFI.bin` 非空普通文件，随即关闭。
   目录、空文件、不可访问或嵌套启动均不显示。非空 bin 长度须为 `0x3000c0`，
   同目录 `UNIXNU-UEFI.sha256` 必须是 32 字节普通文件。否则显示
   `UniXNU (unavailable)`，确认只提示检查文件，不设置变量、不复位。
   **可选中不代表已通过固件校验**，EFI 无法得知固件内绑定的摘要。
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
   白名单转交环境，删除失败不分发。仅带 `boot_unixnu_uefi` 的 Preview 接受
   新目标，兼容 UTF-16LE。
4. `efi_handle_oneshot` 调用 `sheng_stage_next`。`sheng_handoff pending` 直接遍历
   FAT，分别报告缺失、空、有效长度及超长。目录异常或底层读错返回失败。
   只有在可读的 SHENG 目录中确认缺失或为空，且本轮消费未失败时，才允许写同一
   ESP 的 `/SHENG/NEXT.ENV`。回读长度、逐字节解码及目标全部相符才 reset。请求是
   `sheng_next=unixnu\n`（18 字节、LF、无 BOM、NUL 或第二行）。Android 使用
   `sheng_next=android-a\n`（21 字节，兼容旧 export 多出的一个 NUL）。
   写入失败不撤销。写成功后若回读失败或 reset 返回，再次确认长度和内容仍与本轮
   完全相符才清空。内容改变或无法确认归属时回退并保留文件。FAT 回读不保证断电原子性，
   写保护、读错或异常掉电后需离线检查残留，完整落盘的请求仍可能在下次普通启动执行一次。
5. 新一轮 `preboot` 的 `sheng_consume_next` 最多读取 256 字节，按字节匹配，
   不执行环境导入。完整读出的请求和确定超长的标记均先清空并回读为零，
   仅分发合法请求。读取失败不覆盖，清零或回读失败阻止本次分发和再次暂存。
   除上述两个目标外接受显式 `sheng_next=boot-ui\n` 和 `sheng_next=unixnu-fdt\n`。
   仅 Preview 有布局诊断命令，EFI 变量不能发起诊断，文本 Direct 清零后回退。
   `unixnu` 调用 `boot_unixnu_uefi`。它检查 `efi_init_obj_list()` 尚未执行
   （允许 `efi_init_early()`），在 EFI 取得 LMB 页之前检查 ABL 树与内存，
   限长读探针，校验长度、转换后 shim 摘要、卷头、编译期固定的完整 FD
   SHA-256 以及同盘的全文件 SHA-256。
   `sheng_handoff initrd` 再核实 ESP 和已清零请求。空探针只接受文件缺失或零字节，
   参数为 `-`。载荷版只读同一分区的 `/SHENG/UNIXNU-INITRD.img`，严格匹配编译期长度、
   足量读取、FAT32 BPB 和独立 SHA-256，成功才设置地址和长度。两版都不导入 ESP 上的参数，
   不允许缺卷时静默降级。全部通过后才释放 ACM、清空 bootargs、执行 booti。
   仅退回 shell 无法恢复 EFI 分配前的内存图。全文件摘要与文件同盘，检测损坏
   但不能认证来源。EFI 程序及探针均须另行校验来源和回读哈希。

### ESP 选择和写入范围

`sheng-uboot-esp.c` 在成功扫描后检查已枚举的 SCSI LUN。未识别为 GPT 的
设备只检查保护 MBR 和两端签名，有残留 GPT 标志或读取失败时拒绝选择。
仅支持 512 或 4096 字节逻辑块、GPT 1.0、128 字节表项。表容量为逻辑块
所容表项数的正整数倍，上限 256，主备两侧各留至少 16 KiB 表空间。
按各自表头的 LBA 读表，允许备表末端留白。实测六个 4 KiB LUN 依次为
32、32、32、32、96、32 项，唯一目标为 sda31，LBA 63745024–64006911（含末端）。
这些位置仅用于对照，固件不按设备编号硬选。

各盘都核验两份头 CRC、镜像 LBA、可用边界、磁盘 GUID 及主数组 CRC。
含任意 ESP 类型或 `linux-boot` 的盘要求两份数组及其 CRC 一致。实测 sde
仅第 44 项 `boot_b` 的偏移 54 从主表 `0x27` 变为备表 `0x2f`，备表数组
CRC 滞后。现象与切槽更新相符，日志无法断言写入者。仅在 **4 KiB 非 ESP 盘**
允许已用且成对的 `_a`、`_b` 表项的属性字节 54（位 48–55）有差异，
并仅在存在该差异时容忍备表数组 CRC 滞后。两个数组相同但 CRC 异常、
单侧改名、起止 LBA、GUID 或其他字节变化均拒绝，绝不修表。
同盘所有已用分区须在界内、互不重叠且 PARTUUID 非零、不重复，覆盖合成测试中
的 userdata。所有已枚举 GPT 中只允许一个精确的 UTF-16LE `linux-boot`，
类型须为 ESP，并与 U-Boot 分区解析结果交叉检查。

`select` 记录设备、分区号、磁盘 GUID、PARTUUID、起点和长度。`esp` 与
`pending` 在读取请求、暂存、清零及回退前重新检查。补丁 0013 收紧 0009 的
EFI 可写句柄和文件系统发布条件，并限制 FAT 写目标和扇区转换范围。
`efi_init_early()` 已注册块设备的 POST_PROBE 回调。此时扫描尚未结束，不能以
首个同名分区决定权限，也不能提前将唯一 ESP 固化为缺少文件系统协议的句柄。
因此推迟创建 `linux-boot` 分区句柄，等 `efi_disks_register()` 探测完成后，
在变量服务初始化前重新验证并只发布通过检查的分区。
这只绑定**本次启动**的发现结果，不能识别未枚举的介质或一套自洽但错误的 GPT，
也无法替代设备清单、外部备份及实机核对。异常时可能连固定加载器也无法访问，
须保留独立硬件恢复通道。

### 安全自审

| 场景 | 分支行为与限制 |
| --- | --- |
| NixOS 默认项 | 按普通文件长度读取 BLS 和 loader.conf。短读、扫描不完整或默认项不确定时，点击曲面和倒计时均交还标准加载器决定。保留显式选择的世代。写入一次性选择失败或无法清除旧选择时，留在菜单 |
| 输入与标题 | 缺触屏可用按键。WaitForEvent 报错时关闭计时器，借助 Stall 轮询。曲面长标题和焦点线限制在各自标题框内 |
| Android A | `android-a` 同样跨重启，进入原 `boot_android_a`。保留 ROM 配置、分区窗口、DTB 和 ACM 步骤。首个 LUN 命中后用变量短路，避免旧 Hush 的 `break`。维护菜单仍可直接选择 Android。沙盒只验证分发，不读取实际 A 槽 |
| 关机充电 | `sheng_charger_boot=1` 时只走固定 `BOOTAA64.EFI`。跳过请求读取、清除、触控、按键菜单和 UI，忽略 EFI 返回目标。待办保留到下一次普通启动。依赖板级 ABL 启动原因识别正确 |
| 触控 DMA | 保留原有 GENI 停机保护。ExitBootServices 回调先标记退出、停定时器、清空队列，再关闭触控。释放 SPI 总线先于释放轮询缓冲区。通道或事件命令未确认时停机。跨复位的 UniXNU 消费在 EFI 对象初始化之前，不以退出回调代替硬件复位验证 |
| 音量减 | `common/main.c` 先跑 preboot，后跑 `process_button_cmds()`。因此在消费前额外采样 Volume Down，命中则尝试清除请求、禁止分发，回文本维护菜单。保留 `button_cmd_0`。Preview 的 `bootmenu_4` 可直接打开原标准加载器的恢复菜单。须从上电前按住，跳转后才按无法拦截 |
| 写隔离 | 本级 Hush 仅写选定 ESP 的 `/SHENG/NEXT.ENV`。显式诊断通过 C 接口另建同盘 `/SHENG/UXFDT.TXT`，创建后回读比对。EFI 可在该 ESP 内写入其他文件。限制不覆盖人工原始块命令、后续 OS 或另一个固件。Android 原有复制 1 MiB DTB 的路径也不享受 UniXNU 的源树检查 |
| 坏请求或探针 | 消费时先置回退状态。未知目标、文件缺失、截断、超长、错误的 shim、卷头、摘要或 ABL 布局均禁止跳转。清零失败时即使看到合法目标也不执行，原标记可能仍在。回退直接读原 `BOOTAA64.EFI`，不再处理其返回目标，不经 BootOrder 或图形前端重试 |
| 晚期失败 | ACM 释放失败时恢复控制台并回退。若已执行 booti 后返回，设备可能已被停用，只请求一次 reset，若复位仍返回也不再进入 EFI。标记已经清零。标准加载器故障需走硬件恢复，不能保证任意第三方固件或外部看门狗不会重启 |

## 3. 根存储定位与共存约束

### 已核对的读取者和写入者

- [UniXNU e67a79e](https://github.com/UniXNU/UniXNU/tree/e67a79eb64012e8f30ba04c56ea37753bdb720a2)
  的 `UniXNURamDiskDxe` 从 FDT 的 initrd 属性发布只读 Block I/O，供 FAT 暴露
  启动负载。另有 `UniXNULib/Slice.c` 按 EFI GPT 分区名匹配切片，是否启用由
  负载配置决定。不能把通用切片示例当作本机原生根路径。无 initrd 只测固件，
  可识别验收卷只测 FAT 配置来源。XNU、ADT、信任缓存、策略和持久化须另行验收。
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
容量为近似值。第 2 节的 sda 样本共 32 个表项，已用 31 个，仅剩一个名额。
空表项不代表存在未分配的连续空间，不为新增分区扩表或移动现有 ESP。
2026-12-20 的 `02-ufs-esp.txt` 中 sda31 对应 4096 B LBA
`63745024..64006911`（含末块）。分区约 1023 MiB，FAT 报告 1021 MiB、
剩余约 327 MiB。一次放入 208 MiB 卷后约余 119 MiB，另计 FD、EFI、簇开销和
世代升级空间。按安装当时的可用字节核算，不能假设能同时存放两卷。先离机备份，
容量不足即停，无需清理旧世代、占用 sda32 或重分区。
本项目早期扩容文档中的历史容量不能用于计算 LBA。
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

### 从一级菜单直接进入 DarwinBoot 的最小改动

直进仅针对已显式选中的一次 `unixnu` 请求。保持原 U-Boot 默认项、充电和维护分支，
不向一级 EFI 写持久 BootOrder。以下仅为后续受控构建方案，验收卷不自动启动内核。

| 阶段 | 已核对的本地实现 | 建议 |
| --- | --- | --- |
| Mu BDS | `SiliciumPkg.dsc.inc` 的 `PcdPlatformBootTimeOut` 为 3，编译后 BdsDxe 的 AutoGen 值相符。`BdsEntry.c:BdsWait` 读取该值。`UniXNUDxe` 将 FV 应用排在 Mu 自身 BootOrder 首位 | 先保留。若实测确实等待，在 sheng 专用 DSC 构建副本将有效 PCD 设为 0，检查 AutoGen、运行时变量、优先启动键和 BootNext 顺序。保留可恢复的原 FD |
| 配置来源 | `UniXNULib/Main.c` 先连接控制器，`Config.c:1530–1591` 先试应用卷再枚举其他 SimpleFileSystem。无配置可进入内建菜单（超时 10 秒、可枚举其他加载器） | 确保只有 RAM 卷有 `EFI/UniXNU/unixnu.toml`。设备验收须确认来源，不能仅凭出现菜单判定。自动模式应在来源不符或解析报错时停在人工选择 |
| 配置生成 | `UniXNU@e67a79e/scripts/unixnu/payload.py:223–246` 从设备的 `[payload]` 生成 `[boot]`，缺省 3 秒，`default = "xnu"`。sheng 的 `loader = "firmware"` 对应 FV 中的 DarwinBoot | 在独立 profile 副本把 `payload.timeout` 设为整数 0，重打卷并重新绑定。核对卷内唯一默认项 `id = "xnu"`、`type = "xnu"`、`path = "Payloads/kernel.macho"`、无确认要求和 `kits.autoload = false`。去掉安装、重置数据与持久化入口，不再链载另一个 EFI |
| 渲染及失败 | `UniXNULib/Menu.c:114–155` 先绘制再判断零超时。负值在有输入时等候，无输入改用 `fallback_timeout`。`Main.c:121–169` 出错后禁用常规倒计时，无输入仍可走回退计时 | 零超时能免确认，仍可能闪屏。若需完全跳过二级绘制，只在临时固件补丁中让第一次有效默认 XNU 选择早于 `UniXNUUiDrawFrame`，保留正常驱动连接、策略检查和 `UniXNUBootEntry`。按键、确认、未知配置或一次失败即退回界面，无输入也禁止自动重试失败项 |

DarwinBoot 消费的是 UniXNU 提交的内核、ADT、参数与可选数据盘。配置中的
`initrd = "Payloads/scratch-data.img"` 指卷内数据盘，不能把外层 FAT32 卷传作该数据盘。
应先单独核对合法来源的系统文件、设备专属输入、信任缓存和驱动写入范围。
U-Boot 绑定卷的摘要并不能约束 Mu 从其他卷选择配置，也不能保证 XNU 不写盘。

## 4. 离线复验

依赖已缓存的 flake 输入、工具链和 Inter 4.1。EFI 使用 Pillow 按字体族与样式加载
字形。宿主机若只有已安装的同版 Inter，可先用
`nix store add --mode flat --name Inter.ttc "$INTER_TTC"` 导入单个文件。
Nix 按 `sheng-boot-ui.nix` 中固定的 SHA-256 匹配，其他内容不会满足该依赖。
默认输出只含 EFI 与清单，独立的 `preview` 输出为四张原生分辨率 PNG。

```sh
work=$(mktemp -d)
nix build --offline ./nixos#packages.x86_64-linux.shengUbootAndroidDirectV4ProbeBootimg \
  --no-write-lock-file -o "$work/direct.img"
nix build --offline ./nixos#packages.x86_64-linux.shengUbootUiPreviewBootimg \
  --no-write-lock-file -o "$work/preview.img"
nix build --offline './nixos#packages.x86_64-linux.shengBootUi^*' \
  --no-write-lock-file -o "$work/ui"
(cd "$work/ui" && sha256sum -c manifest.sha256)
ls "$work/ui-preview"
nix flake check --offline ./nixos --no-build --all-systems --no-write-lock-file
```

沙盒还需要 Python 3.11 以上、dtc（含 fdtget）、C++、pkg-config、OpenSSL 开发文件、
ShellCheck、U-Boot 主机构建工具、Clang、llvm-objcopy、支持 `--sector-size` 的 sfdisk 和 mtools。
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
python3 scripts/test-unixnu-uboot.py "$work/preview.img" "$work/sandbox/u-boot" \
  "$work/shim.bin" --direct "$work/direct.img"
```

宿主机 Nix 编译器若未自动发现 OpenSSL，可为 sandbox 构建设置
`NIX_CFLAGS_COMPILE="$(pkg-config --cflags openssl)"` 和
`NIX_LDFLAGS="$(pkg-config --libs-only-L openssl)"`。沙盒使用 3584 MiB 虚拟 RAM。

完整验收使用下文载荷构建后的命令，同时提供空探针 V4、`--payload-firmware` 载荷 V4
和 `--direct`。省略载荷参数会复用第一份 Preview 的环境，不能证明已抽取两版命令。
V4 仅提供编译后的环境命令。实际运行的是用相同 C 源码、合成 FD 和测试卷单独编译的
主机程序。另核验交叉产物的绑定值、未绑定版本和转换后的完整卷。
交付时保留 `out/unixnu-wave3/sandbox64.log` 中的命令实参、各输入摘要、逐例退出码、
诊断与 FDT 记录，外层命令退出码和交付包映射见同目录报告。

三组都执行同版 ARM64 定位函数和 sandbox 的真实 `booti` 流程，最终进入内核的动作
由 sandbox 返回。逐字节比对源树，读取最终 `/chosen` 的属性，核对空 bootargs、
initrd 属性的存在性、宽度和值。逐个解析 16 字节大端保留项，直到完整的 `(0,0)`。
正例先放五条原始记录，`board/sandbox/sandbox.c:ft_board_setup` 还会追加
`(0xd02000,0x4000)`。对照下表核对其后的条目，拒绝缺项、重复和意外新增项。

| 载荷 | 最终 initrd 起止地址 | 额外保留项（基址，长度） |
| --- | --- | --- |
| 0 B | 两属性均无 | 无 |
| 176 MiB | `0xbfd00000..0xcad00000` | `(0xbfd00000,0xb000000)` |
| 208 MiB | `0xbfd00000..0xccd00000` | `(0xbfd00000,0xd000000)` |

堆边界负例同时跑诊断和配套完整卷的交接，核对阻断原因和源树原文，检查工作树、FD、
Image 及非空载荷目标的首字哨兵。分开验证堆尾一个字节、卷首一个字节、跨界区间、176 MiB 卷
未使用的最后 32 MiB。旧 FD 负对照绑定该合成 FD 自己的正确摘要并提供完整 208 MiB
卷，要求命中 C 的 `reserved_initrd` 描述符拒绝分支。文件长度负例分别比核准大小
少或多 512 B，验证读取前的尺寸比较。底层返回成功但 `done` 不足的情况未注入测试。

| 验证层 | 已验证 | 未覆盖 |
| --- | --- | --- |
| Nix | x86_64 主机交叉构建文本 Direct V4、图形 Preview V4 和 AA64 PE32+ EFI，检查头、尺寸、DTB、配置、命令、导入表、内存原语及浮点指令。全平台 flake 离线求值通过 | 其他平台的实际构建、ABL 接受性和硬件运行 |
| EFI 主机测试 | 以模拟协议运行实际 `efi_main`，验证目录、分页、触控、按键、默认项、GUID、属性、目标字节及拒写。对照 `5dc6ae5` 的 3048×2032 首页、Android 焦点与世代页，三个 PPM 逐字节相同 | 实机 GOP、NT36532E、物理键、EFI 设备路径与退出 |
| sandbox64 | 使用补丁 0009（总线替为 host）、0010、0013、临时 GPT/FAT、真实 C 检查、EFI 协议、LMB 与 SHA-256。覆盖第 31 项 ESP 与第 44 项槽位差异、缺卷、尺寸不符、伪造 BPB、错误摘要、旧 FD、边界重叠、充电、维护和回退 | 留存 ABL DTB 与两套交付 FD 的额外回放仍使用模拟硬件。未复现实际 LMB、DMA、真实掉电或 ARM64 执行 |
| 工具与存储 | 9 组转换、12 组 Android 配置、两版 ShengUfs 共 8 项断言通过 | 真实 UFS 读写、GPT 调整、根文件系统启动 |

### 为单个空 ramdisk 探针绑定 FD

从独立复核的构建记录取得**原始 3 MiB FD** 的小写十六进制 SHA-256，先核对原始
v0 镜像和独立 FD，再将摘要传给转换器和 Preview 构建。不要从待测 ESP、旁置摘要、
刚生成的 JSON 或未经核对的输入反推允许值。摘要固定内容，不证明签发者身份、
固件行为或存储安全。Nix 只接收摘要，摘要会出现在构建记录及固件中，私有载荷
放在 Git 和 Nix 源目录之外。以下命令从仓库根执行，使用预先核准的
`SHENG_FD_SHA256` 和本地 `PROBE_V0`。

```sh
export SHENG_FD_SHA256
python3 scripts/prepare-unixnu-uboot.py "$PROBE_V0" "$work/converted" \
  --fd-sha256 "$SHENG_FD_SHA256" &&
nix build --offline --no-write-lock-file --impure --expr '
  let f = builtins.getFlake ("git+file://" + (toString ./.) + "?dir=nixos");
  in f.packages.x86_64-linux.shengUbootUiPreviewBootimg.override {
    unixnuFdSha256 = builtins.getEnv "SHENG_FD_SHA256";
  }' -o "$work/boot_b.img"
```

仅支持固定 shim 和 3 MiB 卷，v0 头、内核与页填充合计上限 8 MiB。此模式拒绝非空 initrd、未知指令摘要、
二次转换、非 sheng DTB 和已有输出目录。DTB 按原始 NUL 分隔的 compatible 列表核对。
转换器与 `sheng_handoff fv` 共同检查指定 `sheng.fdf` 外层卷的长度、签名、72 字节头、
修订 2、16 位校验和、768 × 4096 字节块表及零终止项。合成测试只构造合法头，
不验证 SEC、压缩内容或签名。只配对 `UNIXNU-UEFI.bin` 与 32 字节
**原始二进制**摘要 `UNIXNU-UEFI.sha256`，不要用文本清单替代。附带 DTB、空
initrd 和 JSON 留在主机。更换 shim 必须重审代码、布局、转换前后摘要及测试。

### 绑定非空 payload.img

1. 仅在已备齐依赖的 `uefi-sheng-device@66421cb` **临时源码副本**上执行以下步骤。
   保留 `UniXNU-sheng@965460a` 的固件 defines、原厂输入校验、Mu BaseCore 的
   `Resources/MuPatches/Gic-Spurious.patch` 和 UniXNU、DarwinBoot 包路径。
   本地用隔离的 LLVM 18 和 BaseCore `8f10084c`，按 `scripts/unixnu/firmware.py`
   设置 EDK 环境，在 sheng 平台目录所属的 WORKSPACE 构建。

```sh
patchfile=$PWD/nixos/patches/unixnu/0001-sheng-reserve-initrd.patch
(
  set -eu
  cd "$MU_COPY"
  git apply --check "$patchfile"
  git apply "$patchfile"
  build -p Platforms/Xiaomi/shengPkg/sheng.dsc -a AARCH64 -b DEBUG -t CLANGPDB \
    -D FD_BASE=0xa7100000 -D FD_SIZE=0x300000 -D FD_BLOCKS=768 \
    -D ENABLE_SECUREBOOT=1 -D DEVICE_MODEL=sheng -D MEMORY_PROTECTION=TRUE \
    -D SHIP_MODE=FALSE -D BUILDID_STRING=sheng-research
  cd Build/shengPkg/DEBUG_CLANGPDB/FV
  grep -E 'UniXNURamDiskDxe|ShengBootMemoryDxe|DarwinBoot|UniXNU$' Guid.xref
  sha256sum SILICIUM_UEFI.fd
)
```

2. 复核 FD 来源、静态描述符及 FV 模块。用上游 `scripts/unixnu/bootimg.py` 的
   v0 封装约定组合原始 shim、新 FD 和已核准的 sheng DTB。外置卷模式的
   `PAYLOAD_V0` 必须含新 FD 且 ramdisk 为空。已有内嵌完整卷的同版 v0 时，省略
   下文的 `--payload "$PAYLOAD_IMG"`。两种方式互斥，v0 总长至多 216 MiB。
   本地交付的 `out/unixnu-conversion/reserved-v0.input` 可作为外置卷模式的
   `PAYLOAD_V0`，含配套 FD，无 ramdisk。该 v0 只作主机输入，绝不能直接刷入 B 槽。
3. 只验证读卷时，执行 `python3 scripts/make-unixnu-test-volume.py "$work/payload.img"`。
   它按上游 mtools 方式创建 425984 个 512 B 扇区，只有返回固件与重启菜单。
   实际系统卷应来自独立核准的上游构建记录。设备 README 写 208 MiB，
   `board.toml:51–60,168–190` 的 27 默认配置为 176 MiB，17、26 覆盖为 208 MiB。
   以最终卷的核准字节数为准。接受 32 至 208 MiB，要求整扇区且 FAT32 簇数、
   分配表及总扇区数与尺寸相符。BPB 检查不验证文件系统全部内容。
4. 从各自可信记录导出新 FD 的 `SHENG_FD_SHA256`、整卷的 `SHENG_INITRD_SHA256`
   和十进制 `SHENG_INITRD_SIZE`（满卷为 `218103808`）。Nix 不读取二进制。

```sh
(
  set -eu
  export SHENG_FD_SHA256 SHENG_INITRD_SHA256 SHENG_INITRD_SIZE
  python3 scripts/prepare-unixnu-uboot.py "$PAYLOAD_V0" "$work/with-rd" \
    --fd-sha256 "$SHENG_FD_SHA256" --initrd-sha256 "$SHENG_INITRD_SHA256" \
    --payload "$PAYLOAD_IMG"
  test "$(stat -c %s "$work/with-rd/UNIXNU-INITRD.img")" = "$SHENG_INITRD_SIZE"
  fsck.fat -n "$work/with-rd/UNIXNU-INITRD.img"
  nix build --offline --no-write-lock-file --impure --expr '
    let f = builtins.getFlake ("git+file://" + (toString ./.) + "?dir=nixos");
    in f.packages.x86_64-linux.shengUbootUiPreviewBootimg.override {
      unixnuFdSha256 = builtins.getEnv "SHENG_FD_SHA256";
      unixnuInitrdSha256 = builtins.getEnv "SHENG_INITRD_SHA256";
      unixnuInitrdSize = builtins.fromJSON (builtins.getEnv "SHENG_INITRD_SIZE");
    }' -o "$work/boot-rd.img"
  python3 scripts/test-unixnu-uboot.py "$work/boot_b.img" "$work/sandbox/u-boot" \
    "$work/shim.bin" --direct "$work/direct.img" --payload-firmware "$work/boot-rd.img"
)
```

更换任何一卷须重新审批和构建配对 Preview，仅替换 ESP 文件会被拒绝。
不从同盘的文本摘要或 JSON 导入 initrd 地址、长度或哈希。菜单仍只检测 bin 和
旁置摘要的外观，确认请求后由 preboot 校验完整配对。此设计不要求 EFI 读取大卷。

## 5. 先采活树，再验证读卷

以下仅供另行授权的设备验收。使用第 4 节同一待测提交生成的绑定版
`boot_b.img`、配套 EFI 和探针，禁止混用旧产物或把文本 Direct 当作 Preview。
`out/unixnu-preview/` 为 208 MiB 菜单验收卷版，`out/unixnu-preview-empty/`
为原 FD 的空探针对照。分别制表，整组选择。第 6 节集成后需重新构建和制表。
四张预览图分别是
`boot-ui-main.png`（双系统）、`boot-ui-three.png`（三系统）、
`boot-ui-focus.png` 和 `boot-ui-press.png`（第三项焦点与按下）。目录中的
`esp/` 只有增量文件，不含完整 ESP、ROM 配置、触控固件或预置启动请求。

### 主机离线检查

从仓库根执行，沿用第 4 节独立核准并导出的环境变量。默认核对载荷版九项。
核对空探针时改为另一个目录，使用原 FD 摘要并清除两个 `SHENG_INITRD_*` 变量。
清单本身须来自可信交付。

```sh
(
  set -eu
  cd out/unixnu-preview
  sha256sum --strict -c SHA256SUMS
  python3 -B - <<'PY'
import hashlib, os
from pathlib import Path
names = [line[66:] for line in Path("SHA256SUMS").read_text().splitlines()]
files = {str(p) for p in Path(".").rglob("*") if p.is_file()} - {"SHA256SUMS"}
rd = Path("esp/SHENG/UNIXNU-INITRD.img")
rd_pin = os.environ.get("SHENG_INITRD_SHA256")
count = 9 if rd_pin else 8
if len(names) != count or set(names) != files or len(files) != count:
    raise SystemExit("交付目录与清单不一致")
probe = Path("esp/SHENG/UNIXNU-UEFI.bin")
data = probe.read_bytes()
pin = os.environ["SHENG_FD_SHA256"]
boot = Path("boot_b.img").read_bytes()
if (len(data) != 0x3000c0 or hashlib.sha256(data[192:]).hexdigest() != pin
        or boot.count(pin.encode()) != 1 or b"boot_unixnu_uefi=" not in boot
        or b"unixnu_fdt=if sheng_handoff diagnose" not in boot
        or probe.with_suffix(".sha256").read_bytes() != hashlib.sha256(data).digest()):
    raise SystemExit("探针、独立摘要或绑定版 Preview 不匹配")
if rd_pin:
    with rd.open("rb") as stream:
        if (rd.stat().st_size != int(os.environ["SHENG_INITRD_SIZE"])
                or hashlib.file_digest(stream, "sha256").hexdigest() != rd_pin
                or boot.count(rd_pin.encode()) != 1):
            raise SystemExit("载荷与独立绑定不符")
elif rd.exists() or "SHENG_INITRD_SIZE" in os.environ:
    raise SystemExit("空探针混入载荷或尺寸")
PY
)
```

### 只采集布局的预检

早期设备记录在 `oem_vm_region@f7c00000` 被拒，后续空探针记录了
4 MiB 对齐占位、`x0=prevbl_fdt_addr=0xb602f000`、EL1、`totalsize=0xe0e58`、
`RAM/LMB OK`、一处 pstore 覆盖提示和 `layout=PASS`。日志中未绑定构建摘要，
不能代替新镜像复验。每次启动重新判断，历史日志不参与放行。
12 月 20 日的 ABL 树离线回放可检查 FDT 字段和内存约束，仍需用新 B 槽读取实际 LMB。

1. 按[双系统验收指南](uboot-dualboot-rc_zh.md)核对 sheng、当前 B 槽、配套
   DTBO、fastboot 和恢复键。先离机备份并校验原 `boot_b` 全分区、ESP 和所需
   pstore。按第 2 节只读复查所有 LUN、两侧 GPT、唯一 ESP 的磁盘 GUID、PARTUUID、
   块大小、起止 LBA 及所有分区不重叠。出现其他差异、缺同盘配对槽或仅 CRC 异常即停，
   不执行 GPT 修复。确认标准加载器（1 字节至 4 MiB）、默认 NixOS BLS 及 Android A
   配置有效。保留原 `BOOTAA64.EFI`、`loader.conf`、`ANDROID.ENV`、BLS 和触控固件。
2. 先备份并移走旧探针、摘要、`UNIXNU-INITRD.img` 和 `UXFDT.TXT`。有非空 `NEXT.ENV` 时先查明来源，禁止覆盖。
   诊断无需安装图形 EFI。只在 ABL fastboot 再确认设备和当前 B 槽后，从主机仓库根执行
   `fastboot flash boot_b out/unixnu-preview/boot_b.img`。成功后执行
   `fastboot reboot`，正常返回 NixOS，回读 B 槽与镜像等长的前缀核对摘要。
   不切槽，不动 A、dtbo、linux/rootfs、GPT 或 userdata，不整盘覆盖 ESP。
3. 在设备上确认 `/boot` 就是上述 FAT 分区且无其他写入者。示例使用现有世代锁，
   要求锁文件已存在。仅写入单行 ASCII 请求（含 LF 共 22 字节），不添加 EFI 变量。

```bash
sudo bash <<'SH'
set -euo pipefail
cd /boot/SHENG
esp=$(readlink -e /dev/disk/by-partlabel/linux-boot)
test -b "$esp"
test "$(findmnt -rn -t vfat -o SOURCE --mountpoint /boot)" = "$esp"
exec 9</boot/.sheng-efi-generations.lock
flock -xn 9
test ! -e UXFDT.TXT
test ! -e UNIXNU-UEFI.bin
test ! -e UNIXNU-UEFI.sha256
test ! -e UNIXNU-INITRD.img
if test -e NEXT.ENV; then
  test -f NEXT.ENV
  test ! -s NEXT.ENV
fi
tmp=$(mktemp .ux.XXXXXX)
trap 'rm -f -- "$tmp"' EXIT
printf 'sheng_next=unixnu-fdt\n' > "$tmp"
sync -f "$tmp"
mv -T -- "$tmp" NEXT.ENV
sync -f /boot
cmp NEXT.ENV <(printf 'sheng_next=unixnu-fdt\n')
SH
```

仅在写入和回读成功后执行 `sudo systemctl reboot`。正常启动，不按维护键。
Preview 在 preboot 清零并复核请求，使用与真实跳转相同的 `inspect_tree()`
只读检查，不复制树、不装载探针、不停 ACM、不执行 booti、不主动复位。
除消费请求外，仅在原 ESP 创建并回读小于 32 KiB 的 `SHENG/UXFDT.TXT`，
不记录 bootargs。拒绝覆盖旧文件。日志写入失败可能留下部分文件，不重试。
无论布局通过与否都只尝试固定标准加载器，后续 EFI 和 OS 仍有各自的写入行为。

回到 NixOS 后核对 `sudo stat -c %s /boot/SHENG/NEXT.ENV` 为零，离机保存并检查
`sudo cat /boot/SHENG/UXFDT.TXT`。需完整记录 `UXFDT v1` 至 `END UXFDT`，
确认 x0 和源树地址相同、EL、RAM bank、LMB、splash、各静态段和动态池符合预期，
仅一处精确的 `PERSISTENT_LOG_OVERWRITE`、`RAM/LMB OK`、`layout=PASS` 且无
`BLOCK` 或 `UNVERIFIED`。两版还须核对以下行，`free` 均以十六进制字节计。

| 版本 | HEAP 和 INITRD 区间 | 分窗结论 |
| --- | --- | --- |
| 空探针 | `HEAP bab00000..c7cc0000`，堆 free 至少 `d1c0000`，`INITRD none` | `HEAP=PASS INITRD=NONE` |
| 载荷 | `HEAP bab00000..bfd00000`，堆 free 至少 `5200000`。满卷 `INITRD bfd00000..ccd00000 reserve-end=ccd00000`，176 MiB 的实际末端为 `cad00000`。两者卷区 free 均至少 `d000000` | `HEAP=PASS INITRD=PASS` |

分窗的 `RAM/LMB=OK` 只说明该阶段覆盖和空间足够。布局失败时，明确冲突标为
`BLOCK`，其余参与检查的窗口保守标为 `UNVERIFIED`。旧日志缺少堆结论，不能复用。
复核 RMTFS 起点并记录镜像和日志摘要。
缺日志、截断、残留请求或异常均停止后续流程并排查，
禁止用真实跳转替代诊断。PASS 只说明本轮布局通过。

### 点亮与回退

1. 独立核实探针来源、后级存储访问与无自动安装行为，确认接受 pstore 覆盖后，
   才能进入本阶段。无法确认时保留诊断结果并停止。
2. 未托管实验 ESP 仅将 `esp/EFI/sheng/sheng-boot-ui.efi` 放到原 ESP 同路径。
   若已由第 6 节候选工具托管，先执行 `sudo sheng-efi status`，有中断或漂移先恢复。
   用 `sudo sheng-efi install-optional "$UI_PACKAGE"` 安装同版 `shengBootUi` 的完整
   默认输出（含 `manifest.sha256`），再查 `status`。不把增量目录当作应用包。
   两种方式均须回读核对 EFI，确认双系统曲面、NixOS 默认项、Android 入口、充电和按键维护。
3. 在已核实的同一 ESP 上先只放入本次核验的
   `esp/SHENG/UNIXNU-UEFI.bin`，确保没有同名摘要。应显示不可用，确认后不写
   请求、不复位。若再验证固件拒绝路径，使用故意不匹配的 32 字节旁置摘要，
   预期复位后拒绝跳转、请求清零、直接回原标准加载器。未通过负对照时不要继续。
4. 在确认无竞争配置、无其他写入者且空间足够后，持同一世代锁放入
   `esp/SHENG/UNIXNU-INITRD.img`（空探针不放），最后补齐配对的
   `esp/SHENG/UNIXNU-UEFI.sha256`。同步并按主机清单回读核对所有文件。
   候选的 `status` 不覆盖 `SHENG/`。正常重启进入一级菜单，**点一次 UniXNU**
   （完整三项时排第三），或菜单出现后用音量键选中、电源键确认。无需手写
   `NEXT.ENV`。预期自动复位一次，提前录制屏幕与独立串口，观察 preboot EL、
   ABL 检查、verified、ACM 退出、booti、SEC/DXE。以可辨识固件菜单或 GOP 标记
   为点亮证据。载荷版还须看到 `Sheng 208 MiB RAM disk` 或
   `RAM disk 208 MiB - Return to firmware`，若有串口再核对
   `UNIXNURAMDISK: initrd block device 0xbfd00000 size 0xd000000` 及成功状态。
   有输入时等候选择，无输入时配置为 120 秒后返回固件。
   只见通用菜单不能判读卷成功。选择 Restart 回到原引导，复核请求长度为零且无重复。
   本阶段不得附带 OS 或根镜像。
5. 未点亮立即停止。优先从上电前按住音量减进入维护，必要时使用已验证的硬件恢复
   通道，核对归属后清除本次残留请求、恢复 ESP 文件与原 `boot_b`，核对分区哈希及 NixOS 返回。
   托管应用若最近一次变更就是本次安装，使用 `sudo sheng-efi rollback-optional`
   并复核 `status`。该操作不还原探针或 B 槽。
   撤下 bin 可隐藏第三项，一并移走配套摘要和载荷。撤下图形 EFI 则回文本菜单。
   不混用新旧 FD 或 B 槽，不进入持久化阶段。

后续硬件验收应分开记录 SEC/HOB 堆高水位、DXE 分配与读卷后摘要，以及
DarwinBoot 的连续内存分配。设备 `board.toml` 的 `payload.adt.owned_memory_size`
为 `0x130000000`（4864 MiB）。仅按高 bank 标称容量计算，余量只有 256 MiB。
须核对最终 ADT、申请前最大连续 ConventionalMemory、对齐后选址及 AllocatePages
结果。跳转前 LMB、读卷菜单和离线回放都不能代替这两项实测。

## 6. 在集成候选上叠加 UniXNU

### 固定提交的冲突清单

以 `sheng@15c3d7b` 为共同祖先，集成端 `3c61b05` 改动 46 个路径，实验端
`108b872` 改动 41 个。**重叠 28 个，直接合并冲突 20 个**（内容 4，同名新增 16）。
固定实验端，对照 `c2c2428` 的 21 个冲突，交集不变、无新增冲突。
`275e267` 使 `E/src/sheng_input.c` 与实验端一致，减少 1 个冲突。
早期 `c2c2428 × bcae1c1` 的 19 项还未计入后来拆分的 Preview 环境。

用临时对象目录复核，避免写入共享对象库。预期返回码 1，首行是临时树，
其后到空行是冲突路径。以下为两端最终树的三方合并，逐提交重放的停顿次数另计。
基点变化或主线压缩合并后须重新统计。

```sh
python3 -B - <<'PY'
import os, subprocess as sp, tempfile
def git(*args):
    return sp.check_output(["git", *args], text=True).strip()
with tempfile.TemporaryDirectory() as tmp:
    os.environ["GIT_ALTERNATE_OBJECT_DIRECTORIES"] = git("rev-parse", "--path-format=absolute", "--git-path", "objects")
    os.environ["GIT_OBJECT_DIRECTORY"] = tmp
    for candidate in ("c2c2428", "3c61b05"):
        base = git("merge-base", candidate, "108b872")
        a, b = (set(git("diff", "--name-only", base, rev).splitlines()) for rev in (candidate, "108b872"))
        result = sp.run(["git", "merge-tree", "--write-tree", "--name-only", candidate, "108b872"],
                        stdout=sp.PIPE, text=True, check=False)
        if result.returncode != 1:
            raise SystemExit("合并结果已变化，请检查基点和诊断")
        paths = result.stdout.split("\n\n", 1)[0].splitlines()[1:]
        print(base, candidate, len(a), len(b), len(a & b), len(paths))
        print(*paths, sep="\n")
PY
```

表内花括号分别展开为实际文件名。`P` 表示 `nixos/packages/`，
`E` 表示 `nixos/packages/sheng-efi-apps/`，
`U` 表示 `nixos/patches/u-boot/sheng-baseline/`。

| 类型 | 路径 | 文件数 |
| --- | --- | ---: |
| 内容冲突 | `nixos/flake.nix` | 1 |
| 内容冲突 | `P/sheng-uboot-{android-bootimg.nix,android-direct-v4-bootimg.nix,android-direct.env}` | 3 |
| 同名新增 | `P/sheng-uboot-ui-preview.env` | 1 |
| 同名新增 | `P/{mk-sheng-efi-app.nix,sheng-boot-ui.nix}` | 2 |
| 同名新增 | `E/include/{sheng_bls,sheng_ui}.h`、`E/src/{sheng_bls,sheng_boot_ui,sheng_ui}.c` | 5 |
| 同名新增 | `E/tools/{build_ui_assets.py,preview_boot_ui.c,test_bls_catalog.c,test_boot_ui.c}` | 4 |
| 同名新增 | `U/common/{0008-geni-se-enable-ahb-clocks-before-probe,0009-spi-qcom-geni-fifo-driver}.patch` | 2 |
| 同名新增 | `U/sm8550/0006-sm8550-qup1-se4-clock-pinctrl.patch`、`U/sheng/0012-sheng-nt36532e-efi-touch.patch` | 2 |

其余 8 个重叠路径中，`README.md`、`README_zh.md` 自动合并，仍需校对入口和验收范围。
`E/include/{efi_min,sheng_boot,sheng_gfx,sheng_input}.h` 与
`E/src/{sheng_gfx,sheng_input}.c` 两端逐字节一致。

### 最小移植顺序

1. **先落候选。** 以已包含 `3c61b05` 的主线为底，保留 `ae71ef2` 的可信清单、
   事务锁与中断恢复，`e8c3e33` 的维护键优先级和同盘读取，以及 `275e267` 的
   世代、超时和标题保护。以上修复已在候选源码中，尚未在组合镜像上验证。
   上表只对固定提交有效。按下列接口取实验分支最新版本，保留第 1、2 节的
   ABL 布局检查、UFS 短表、槽位例外及同盘诊断日志，避免整批重放旧 EFI 和触控栈。
2. **接入校验器和构建参数。** 先带入 `scripts/` 下的转换器、沙盒构建器和
   三个 UniXNU 测试。四份冲突补丁均取候选版，保留候选的
   `U/sheng/0011-sheng-spi4-touch-probe.patch` 和配套 0012，舍弃实验端异名的
   `0011-sheng-spi4-touch-dts.patch`，避免重复应用 DTS。合入实验端 0010 的属性、
   删除结果和目标白名单。仅在 `androidDirectProbe` 下接入 0013、`P/sheng-uboot-esp.{c,h}`
   和 `P/sheng-uboot-handoff.c`，编入 `sheng_esp.o`、`sheng_handoff.o`。
   保留按键、哈希校验、`CONFIG_CMD_ENV_EXISTS` 和 FAT 扇区转换检查。
   沿候选 flake → V4 包装 → 内层 `directProbe.override` 传递 `unixnuFdSha256`，
   仅 Preview 接受绑定，空值拒绝跳转。保留两个架构的包、checks 和原 fastboot 行为。
3. **先合共享 Direct 环境。** 保留候选 `P/sheng-uboot-android-direct.env:15–37`
   的充电优先和提前锁存音量减，松键或 ESP 选择失败仍可维护。用
   `sheng_handoff select/esp` 的唯一 GPT 与会话身份校验替换首个同名命中。
   保留候选 39–48、211–217 行的 Android 配置限长和 `sheng_load_efi` 完整读取，
   在读前复核 ESP。UI、充电、固定回退和显式恢复均须走 1 字节至 4 MiB 的检查。
   用实验端 `pending/decode/encode`、`sheng_stage_next` 和 `sheng_owned_next`
   统一消费与暂存，撤销前核对归属。保留候选 `touch-fw`、`touch-probe` 时，
   在 C 解码器补齐两种精确 LF 请求，维护模式禁止诊断及日志。检查 0011 的日志
   与 0012 的固件查找函数，校验失败不得自行重扫同名分区。诊断日志另计写入范围。
4. **再合 Preview 覆盖层。** 候选 `P/sheng-uboot-android-bootimg.nix:83–96`
   用 awk 移除同名变量再追加覆盖层。共享 `preboot` 和请求处理只定义一次。
   仅 Preview 增加 `unixnu_fdt`、`unixnu_load`、`boot_unixnu_uefi`。统一使用一套入口状态，
   保留候选静默启动、UI 缺失时的正常回退和 `bootmenu_4`。已消费的探针校验失败
   只走一次同盘固定加载器，忽略返回目标。禁止在 `fallback` 或 `stop` 之后执行
   候选 `P/sheng-uboot-ui-preview.env:16` 末尾无条件的 `run boot_linux`。
   同步调整内层和 V4 的字符串断言，检查最终环境每个键只有一个定义。
5. **最后叠加 EFI 菜单。** 在候选 `sheng_bls.c` 保留重复 architecture 和
   linux/efi 指令拒绝、八行 `android_profile_valid`，复用一份 `open_regular_file`
   探测同盘 bin 和摘要。保留候选 `sheng_boot_ui.c` 的变量删除错误、文件名长度、
   已有超时策略和清理结果处理。仅增加 `unixnu_present`、`unixnu_ready` 对应的发现与禁用逻辑、
   `boot_systems` 容量、分页第三项及非嵌套的六字节交接。保留独立探针、Android
   垫片与 `efi_util`。打包器 `extraOutputs` 默认空，仅 UI 增加 preview。保留
   `--debian-android` 长标题检查，叠加 `--unixnu` 与双系统像素基准。
6. **复验后再配套交付。** 同时构建 Direct V4、未绑定和绑定的 Preview V4、
   `shengEfiProbe`、`shengAndroidAEfi`、`shengBootUi` 及
   `checks.x86_64-linux.shengEfiUpdate`。重跑第 4 节和 `bash scripts/test-sheng-efi.sh`。
   先在候选原版分别运行 `scripts/test-sheng-uboot-ui-entry.py` 的 Direct 与 Preview，
   再适配到带校验器的沙盒，与 `scripts/test-unixnu-uboot.py` 一起回归。
   候选脚本 154–162 行默认创建两个同名 ESP，正常用例要改为唯一目标，保留双盘
   同名作为拒绝写入的负例。同步调整 86–90 行暂存与复位替身，覆盖提前松键、
   保留待办、诊断和失败后禁止二次分发。实验分支的结果不覆盖组合镜像。
   完成配套校验前不进入第 5 节设备验收或根存储阶段。
