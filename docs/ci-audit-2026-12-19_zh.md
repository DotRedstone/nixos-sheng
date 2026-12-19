# 2026-12-19 GitHub Actions 与本地回归审计

本文记录 `ff214ee` 的审计结果。后续修订取消了自动选包，正式发布按
[三组签收记录](mobile-nixos-7.3-rc_zh.md#签收三组附件)核对已有 tag 和附件。
新增发布回归与候选分支的双模式检查见[集成门禁](ci-merge-readiness_zh.md#集成后预期门禁)。

审计基线为 `exp/ci-release-hardening` 的 `15c3d7b`，覆盖全部 8 个 workflow、
宿主测试和相关打包脚本。验证环境为 x86_64 Linux、Nix 2.35.6，全程离线。
修正后宿主测试 14 项全部通过，另有 2 个真机脚本明确排除。本机 flake 检查和
全系统求值均通过。未触发远端 Actions、上传附件、创建 tag、发布或操作设备。

## 本地入口与结果

在仓库根目录运行以下命令。默认模式会实际构建当前架构的 flake checks，
可能耗时较长。最后一条单独检查所有架构的求值。

| 命令 | 本轮结果 |
| --- | --- |
| `bash scripts/sheng-local-ci.sh --quick` | 61 秒，PASS 14、FAIL 0、SKIP 0、EXCLUDE 2 |
| `bash scripts/sheng-local-ci.sh` | 129 秒，PASS 15、FAIL 0、SKIP 0、EXCLUDE 2。额外的 1 项为 `nix flake check --offline ./nixos --no-write-lock-file --option builders ""`，含本机 U-Boot 交叉构建和 rootfs 打包检查 |
| `nix flake check --offline ./nixos --no-build --all-systems --no-write-lock-file` | 退出 0，27 个 package、20 个 check 求值通过。保留工作树有改动及 `system` 更名为 `stdenv.hostPlatform.system` 的警告 |

入口按 `scripts/test-*` 和 `nixos/tests/test-*` 自动发现并串行运行。
新增需要专用参数、特殊解释器或真机的脚本时须同步更新入口的分派或排除规则。
失败会显示该项日志并继续汇总。退出码 0 表示全部通过，1 表示有失败，2 表示参数错误，
3 表示有缺依赖等跳过项或没有通过项。真机排除不计入跳过。
独立临时目录中的模拟测试已覆盖失败后继续、缺 Python 或 Nix、错误参数及帮助入口。

| 已通过的测试文件 | 验证内容 |
| --- | --- |
| `test-sheng-efi.sh`、`test-sheng-boot-artifact.sh` | 合成 ESP 的安装、世代、回滚、并发互斥，以及传统 boot 清单和篡改拒绝 |
| `test-sheng-device-preflight.py`、`test-sheng-android-rom-config.py` | 替身 ADB/Fastboot、同提交附件、内核路径、清单漏项、损坏数据及脱敏 |
| `test-sheng-rootfs-image.sh` | fakeroot、原始 inode、镜像伸缩、几何及异常清理 |
| `test-sheng-kmscon-wake.py`、`test-sheng-reboot-bootloader-marker.pl` | 唤醒事件和临时目录内的一次性标记 |
| `test-stage1-early-charge-guard.rb`、`test-stage1-udev-tolerant.rb`、`test-boot-mode-handoff.py` | 启动原因、udev 容错、stage-1 到 stage-2 的模式交接 |
| `test-stage1-boot-animation.rb`、`test-boot-animation.py`、`test-offline-charging.py`、`nixos/tests/test-stage1-generation-menu-renderer.rb` | 启动动画、充电画面、文件 framebuffer 和世代菜单绘制命令 |

`test-camss-runtime-pm.sh` 会切换设备电源状态，`test-sensor-startup.sh` 会重启传感器服务。
两者在两种模式下均显示 EXCLUDE，不执行。

入口优先使用 PATH，可通过离线 Nix 求值定位锁定的 Ruby、mruby、Perl、fakeroot、
e2fsprogs、Pillow、Inter、绘制器和动画缓存。快速模式允许查询本地依赖，不运行 flake check。
缺少绘图模块时仅复用与宿主 Python 版本匹配且通过 Nix 签名验证的缓存。
本轮使用本地 Inter.ttc、Pillow、fontTools 和 C 编译器在临时目录编译当前绘制器，
使用缓存的 243 个动画帧文件。也可显式提供 `SHENG_CHARGING_FONT`、`SHENG_FB_PAINTER`、
`SHENG_MENU_FONT` 和 `SHENG_BOOT_ANIMATION`（帧目录）。使用与待验源码匹配的资产。

## 逐文件结论

所有 checkout 均关闭凭据持久化。构建任务使用只读仓库权限，Nix 命令禁止更新锁。
写入 `out/` 的任务先核对 checkout SHA，再由 runner 创建权限为 0700 的新目录，
已有目录或符号链接会使任务失败。未对 Nix store 递归改权。

| Workflow | 审计发现与修正 |
| --- | --- |
| `flake-check.yml` | 原流程可在锁缺失时临时生成并上传。现要求已跟踪的锁，使用 `--no-update-lock-file` 检查元数据、求值和构建，缺失即失败。主线推送、PR 和手动运行均不发布。 |
| `kernel.yml` | 移除单独发布和失败时大段回放构建日志的路径。保留非空和 192 MiB 上限，核对 stage-1 与模块包的内核路径。诊断和触控附件带源 SHA，校验文件使用附件内相对路径。上传完整包前复用发布校验器。 |
| `extract-boot-artifact.yml` | 原脚本以带斜杠的路径查找裸文件名，且未验证 run 来源。改为正整数 ID、成功的手动 kernel run、同一 SHA 和完整清单检查。精简包保留源 SHA、内核路径及校验文件。 |
| `nixos-rootfs.yml` | 移除可绕过配对和分卷的单独发布，取消外部密码哈希输入，限制非 root 测试用户名。两处检查均要求唯一普通镜像文件。保留 stage-2、固件哈希、模块比对、只读挂载与 ext4 检查。 |
| `publish-release.yml` | 唯一发布入口。推送 `v*` 或手动指定 tag 后，检查版本格式、Git ref、提交、run、内核及镜像清单。两种 rootfs 依次处理，缩容前后检查几何和文件系统。专版和默认说明均带硬件状态、已知问题、配对刷写、容量判断、回滚、禁止刷写 userdata 及构建来源。 |
| `sheng-uboot-efi-bootimg.yml` | 两个实验镜像分别检查非空、计算相对路径 SHA-256 并记录源提交。限制构建日志输出，保留独立上传，不进入正式发布。 |
| `sheng-uboot-efi-payload.yml` | 保留 ESP 清单、默认 BLS 条目、stage-2 求值和手动全量开关。新增 kernel.store-path 与 stage-1 内核路径比对，修复菜单探针校验文件多余的 `out/` 前缀。 |
| `sheng-uboot-storage-recovery.yml` | RAM 恢复镜像新增非空、来源提交及其校验，附件缺失时报错。保持独立构建，不作为安装器或正式附件。 |

## 发布和脚本验证证据

- **来源与配对**。构建、提取和发布共用 `scripts/sheng-verify-boot-artifact.sh`。
  从源码确定内核版本，按固定文件名重算清单，拒绝缺项、重复记录、错误提交、
  损坏的镜像或模块。发布要求 boot、minimal、GNOME 三次成功构建的 workflow、
  事件、head SHA、附件来源和内核闭包一致。两种配置的 stage-1、系统和构建内核
  离线求值均为同一 `linux-7.3.0` store 路径，nixbld GID 均为 30000。
  EFI 独立校验器逐字节检查两份提交记录，从实际 EFI/loader 文件重建清单，
  拒绝清单外文件、缺失的必要载荷和符号链接。
- **RootFS**。同一 fakeroot 会话执行 chown 和 mkfs，`/nix/store` 要求
  `0:30000`、模式 `1775`，其余 Nix 树要求 `0:0`。新增拒绝以符号链接
  替代 `/nix`，防止 `find -P` 跳过递归检查。实测 33554463 字节向上对齐至
  33558528 字节，扩容、缩容和 `e2fsck -fn` 通过。错误权限、普通文件或链接
  属主异常、过度缩容、尾部多出 31 或 4096 字节均被拒绝。仅整块对齐仍不够，
  文件长度必须等于 ext4 块数乘以 4096。
- **离线发布演练**。在临时目录执行 workflow 的实际 Bash 片段，使用合成 run、
  替身 `gh` 与本地 tag 响应。显式 ID 和自动选取都完成两份 32 MiB ext4 的
  `resize2fs -M`、校验、打包、7-Zip 解包比对及最终清单验证。错误 workflow、
  事件、状态、SHA、内核路径、rootfs 校验值及已存在的异提交 tag 均被拒绝。
  有无专版说明两条路径均验证了必备内容。未连接 GitHub。
- **Windows 分卷**。保留 Info-ZIP `zip -9 -s 1900m`，仅归档单个可刷写的
  `.img`。使用本地 Zip 3.0 和 p7zip 17.05，另以 64 KiB 分卷测试随机数据，
  以 1 MiB 分卷测试 4294971392 字节的 ZIP64 文件。后者生成四卷，
  从最后的 `.zip` 执行 `7z t`、`7z x -so | cmp` 均通过。未测试 Windows GUI。
- **历史 ESP 脚本**。`sheng-create-efi-esp.sh` 中的 `[1-29]` 只匹配 1、2、9。
  改为完整匹配 1 至 29，写入前查数量，缩容后及追加分区后复核。
  仅抽取比对逻辑，在临时文件中逐项改动 29 个表项均被拒绝，缺项被拒绝，
  允许预期的第 30、31 项变化。未运行分区脚本或读写块设备。

## 静态检查和安全边界

- `actionlint -shellcheck "$(command -v shellcheck)" .github/workflows/*.yml`
  通过。actionlint 1.7.12、ShellCheck 0.11.0、PyYAML 6.0.3 检查全部 8 个文件。
  YAML 解析额外拒绝重复键，29 个 run 块均通过 `bash -n`。
- `shellcheck -x scripts/*.sh build-nixos-rootfs.sh` 和逐文件 `bash -n`
  通过，共 18 个文件。两处 fakeroot 子 Bash 的单引号延迟展开保留，局部注明 SC2016。
  12 个 Python 文件通过 AST 解析，4 个 Ruby 测试和 1 个 Perl 测试通过语法检查。
- Gitleaks 8.30.1 对 `.github/workflows`、`scripts` 及本次改动的扫描无命中。
  未发现上传原始日志、设备转储或直接输出 token 的步骤。只读令牌用于安装工具和
  读取附件，`RELEASE_TOKEN` 仅提供给最后的发布步骤。外部 Action 实现、历史日志、
  真实镜像内容及仓库权限未在线核验，静态检查不能证明这些范围没有泄露。
- `git diff --check` 通过。`nixos/flake.lock` 修改前后 SHA-256 均为
  `800c1217e0819a474c87e25dce127a116cc5cc02b101cac66a2d4a83f1218d47`。

## 兼容性和回退

原有调用方须移除 `skip_release`、`user_password_hash` 和 `root_password_hash`。
Kernel 与 RootFS 分开触发，默认 `upload_artifact=true`，关闭后仅检查构建。
RootFS 对两个账户分别使用随机 yescrypt 哈希并注册日志掩码，合成用户名及拒绝
非法输入已在本地验证。每次构建的哈希不同，同一提交不保证镜像逐字节一致。
公开测试用户仍可本地自动登录和免密 sudo，详见[测试镜像凭据](../README_zh.md#测试镜像凭据)。

本次无需刷写 `boot_b`、`linux` 或 `linux-boot`，无需重启。未实际构建或挂载
完整 ARM64 rootfs，也未验收真机。正式使用前仍需在同一提交运行原生 ARM64
构建并完成[候选版验收](mobile-nixos-7.3-rc_zh.md)。如需撤回，按提交逆序
`git revert` 对应变更并同步恢复调用参数，保留已有 tag 和已验收的成套镜像。
