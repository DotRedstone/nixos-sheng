# CI 加固与主线候选合并就绪核对

当前候选在 `3c61b05` 上以 `116ba08` 合入 `18cbb9e`，再引入默认关闭的挂起诊断（`4de61d8`）和 DirectV4 / Preview 共用的 UFS 检查（`e9f9a8c`）。已包含两侧历史，主线验收后只需快进一次。下述模拟合并记录仅用于追溯，不要重复合并旧提交。

## 早期模拟合并与证据

| 顺序 | 引用 | 固定提交 | 相对共同基线 |
| --- | --- | --- | --- |
| 0 | `sheng` | `15c3d7b0010c5cbda6eb71a53fe14e6b779bef69` | 两侧唯一 merge base |
| 1 | `exp/ci-release-hardening` | `6e8bba346ea679ca78bb5c081b7cd24c60a34081` | 8 个提交，25 个文件 |
| 2 | `exp/overnight-verify` | `3c61b056b4098581b11fbda91514776d7361f35f` | 45 个提交，46 个文件 |

1. 从 `sheng@15c3d7b` 开始，在集成分支用 `git merge --ff-only 6e8bba3` 纳入 CI。
2. 以 CI 侧为第一父，在同一集成分支上执行 `git merge --no-ff -m 'merge(efi): 合入已核对的 U-Boot 与 EFI 集成候选' 3c61b05`。保留两侧自动合并结果，避免按整文件选边。任一端点变化时重新核对。
3. 在集成分支执行下述门禁。门禁通过后将 `sheng` 快进到已验收的集成提交。未通过时保留原主线和两侧分支。整合阶段不打发布 tag。

Git 2.56.1 在临时对象目录执行 `git merge-tree --write-tree --messages --name-only 6e8bba3 3c61b05`，
退出 0。模拟结果树为 `bc6010174a81bb59a9b78c76e4863486fc93620a`，相对基线共 68 个文件变化。

- 交集只有 `README.md`、`README_zh.md`、`docs/uboot-dualboot-rc_zh.md`。三者均自动合并，保留图形入口指南、`upload_artifact` 和 `SHENG_RELEASE_APPROVAL`，旧 `skip_release` 说明未恢复。
- 8 个 workflow 的目录树与 CI 侧完全一致。`scripts/`、`nixos/scripts/` 均无同路径双改。相对 CI 侧，候选在顶层 `scripts/` 仅扩展 `test-sheng-efi.sh` 并新增 `test-sheng-uboot-ui-entry.py`。
- 基线、两端和模拟结果的 `nixos/flake.lock` 均为同一 Git blob `11ac405de03e58aecf258f220e244ffcab82d167`。候选的 `git diff --check` 空白告警集中于 5 个 U-Boot 补丁文件，workflow 和脚本路径检查通过。不要直接格式化补丁上下文。

## 统一入口的参数适配

`ff214ee:scripts/sheng-local-ci.sh` 第 100–148 行自动发现测试，普通 Python 脚本默认不传参数。
`3c61b05:scripts/test-sheng-uboot-ui-entry.py` 第 139–145 行要求位置参数 `image` 和 `sandbox`。
旧入口直接调用时 argparse 返回 2。修复后的入口只在发现该测试时启用专用分派，
快速模式输出 `DEFER`，完整模式运行两轮。缺少工具或 sandbox 配套文件会列出缺项，
记为 `SKIP` 并在无其他失败时返回 3。镜像构建或测试失败返回 1。
`test-sheng-efi.sh` 也已补充 Python 3 依赖检测。

## 早期模拟树的离线复验

将模拟结果导出到临时目录，以 `git write-tree` 确认树哈希一致后运行原始入口。
使用锁定源码构建的 sandbox64，DirectV4 和 Preview 均通过。
另行移除测试目录中的 `helloworld.efi` 时，完整入口指出缺项并返回 3。

下表列出 `sheng-local-ci.sh` 的通过项数与独立全系统求值的覆盖范围。
两种模式均无失败和依赖跳过，各排除 2 个真机脚本。完整模式包含本机 flake 检查。

| 源码 | 快速模式 | 完整模式 | 全系统离线求值 |
| --- | --- | --- | --- |
| CI 修复提交 `6e8bba3` | 15 | 16 | 27 个 package、20 个 check |
| 模拟合并树 `bc60101` | 15 | 18 | 35 个 package、29 个 check |

CI 修复提交和模拟合并树的 8 个 workflow 均通过 actionlint 和 YAML 重复键检查，34 个运行步骤通过
`bash -n`，19 个 Shell 脚本通过 ShellCheck。发布测试使用临时 Git 仓库与本地
`gh` 替身，覆盖撤销、移指、附注 tag、同 SHA 再构建、重跑和配置混配。
合成的两份 32 MiB ext4 镜像通过缩容、7-Zip 解包比对和发布清单复核。
未合入主线、触发远端 Actions、发布或操作真机。

## DirectV4 构建范围

| 入口 | 触发条件与验证范围 |
| --- | --- |
| 拉取请求 | `sheng-uboot-efi-bootimg.yml` 的 `pull_request.paths` 命中即构建。单改 `nixos/packages/sheng-uboot-esp.c` 或单改同目录的 `sheng-uboot-esp.h` 均可触发。 |
| 主线推送 | `push` 同时匹配分支和路径。`sheng` 已列入分支表，两份 ESP 源码均可独立触发。实验分支仅限 workflow 列出的分支模式。 |
| 手动构建 | `workflow_dispatch` 使用选定引用，无路径限制。以上三个入口均测试 Android ROM 配置，构建基础与 DirectV4 镜像，上传临时附件，不发布版本。 |
| 本地专项 | 两种本地模式均用 `ruby scripts/test-sheng-boot-workflow.rb` 校验 YAML 中的四个事件与文件组合、主线分支、手动入口和 DirectV4 目标。仅完整模式另跑 DirectV4 与 Preview 的 sandbox64 场景及本机 flake 检查。 |

工作流静态测试不触发远端运行。上表的镜像 workflow 不包含 Preview 和 sandbox64，合入前单独核对本地完整日志中的两条通过记录。

## 统一候选门禁

两种镜像均从最终 v4 文件提取环境。DirectV4 54 项，Preview 80 项，覆盖切槽后滞后的备表项 CRC、相邻字节漂移、未配对槽、ESP 歧义和启动回退。GPT 区域始终逐字节核对，未绑定磁盘和旁盘逐盘核对 SHA-256。已绑定 ESP 的变量服务可能创建 `ubootefi.var`，另核对请求内容。主机验证不代替真实 ABL 切槽和设备签收。


- [ ] **宿主快速回归**。执行 `bash scripts/sheng-local-ci.sh --quick`。预计发现 21 个文件。EFI 和挂起诊断均依赖 `flock`，挂起诊断使用合成 PM 节点。控制台事务检查需要 Nix、jq 与 systemd-analyze，可用 `SYSTEMD_ANALYZE` 指定 260.1 复现旧告警。新增 `test-sheng-release.py` 验证 tag、签收记录、重跑与配置混配，保留[原有 14 项宿主检查](ci-audit-2026-12-19_zh.md)，覆盖 boot 清单、EFI、ROM、设备预检替身、rootfs、KMSCON、重启标记、stage-1、充电、动画和世代菜单。扩展的 EFI 测试还须核对可信清单、中断恢复、独立应用回退和默认世代。仅 `test-camss-runtime-pm.sh`、`test-sensor-startup.sh` 属于真机排除项，剩余 1 个脚本为下述双模式专项。
- [ ] **本机完整回归**。执行 `bash scripts/sheng-local-ci.sh`，预计快速模式 18 项、完整模式 21 项通过（含双模式和 flake），要求退出 0、无失败或依赖跳过。x86_64 Linux 下 `nix flake check --offline` 预期覆盖 12 个 checks。原 7 项之外新增 `shengEfiProbe`、`shengAndroidAEfi`、`shengBootUi`、`shengEfiUpdate`、`shengUbootUiPreviewBootimg`。其中 `shengBootUi` 含 C 输入与 BLS 目录测试，`shengEfiUpdate` 通过 `SHENG_TEST_EFI_DIR` 使用实际 EFI 包。
- [ ] **sandbox64 双模式**。按[图形入口指南](uboot-ui-entry-preview_zh.md#构建与离线检查)准备带 ESP 校验补丁的 sandbox64、同目录 `.config`、`u-boot.dtb`、`lib/efi_loader/helloworld.efi`、Python 3.11+、支持 `--sector-size` 的 `sfdisk` 和 mtools。完整模式默认使用 `out/sandbox64/u-boot`，也可指定 `SHENG_UBOOT_SANDBOX`。入口离线构建两份镜像，复用同提交产物时分别设置 `SHENG_UBOOT_DIRECT_IMG` 和 `SHENG_UBOOT_PREVIEW_IMG`。两轮均须通过，核对文本与图形默认入口、维护键优先级、充电绕过、同盘请求消费和失败回退。
- [ ] **全系统求值**。单独执行 `nix flake check --offline ./nixos --no-build --all-systems --no-write-lock-file`，确认退出 0、锁文件无差异。此命令只做求值。
- [ ] **流水线与发版边界**。运行 `python3 -B scripts/check-doc-links.py` 离线检查已跟踪 Markdown 的本地链接与章节锚点。另运行 `actionlint .github/workflows/*.yml`、`shellcheck -x scripts/*.sh nixos/scripts/*.sh build-nixos-rootfs.sh`，并逐份执行 `bash -n`。现有 bootimg workflow 构建基础镜像和 DirectV4，未覆盖 Preview 双模式专项。标准发布须核对[三组签收记录](mobile-nixos-7.3-rc_zh.md#签收三组附件)、既有 tag 及内核路径，检查 rootfs 属主、4096 字节几何和分卷解包一致性。候选的 `v0.4.0-draft_zh.md` 保持草案，实验 EFI 附件和设备验收独立处理。

双模式专项命令如下，`SANDBOX` 指向已配置的 sandbox64 可执行文件。可用于独立复查路由。

```bash
set -eu
: "${SANDBOX:?请指定 sandbox64 的 u-boot 路径}"
mkdir -p out
nix build --offline ./nixos#packages.x86_64-linux.shengUbootAndroidDirectV4ProbeBootimg \
  --no-write-lock-file -o out/rc-uboot-mainline
nix build --offline ./nixos#packages.x86_64-linux.shengUbootUiPreviewBootimg \
  --no-write-lock-file -o out/sheng-uboot-ui-preview.img
python3 -B scripts/test-sheng-uboot-ui-entry.py --direct out/rc-uboot-mainline "$SANDBOX"
python3 -B scripts/test-sheng-uboot-ui-entry.py out/sheng-uboot-ui-preview.img "$SANDBOX"
```
