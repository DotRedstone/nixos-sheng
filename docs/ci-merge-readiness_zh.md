# CI 加固与主线候选合并就绪核对

2026-12-19 对本地固定提交的只读检查表明，**可以按 CI 在前、overnight 在后的顺序自动合并，但合并后的统一回归入口会因缺少测试参数而失败**。本次仅比较源码和模拟合并，未实际合入、构建、运行集成测试或发布。

## 合并顺序与证据

| 顺序 | 引用 | 固定提交 | 相对共同基线 |
| --- | --- | --- | --- |
| 0 | `sheng` | `15c3d7b0010c5cbda6eb71a53fe14e6b779bef69` | 两侧唯一 merge base |
| 1 | `exp/ci-release-hardening` | `ff214ee0a3fd1a6c17aa751bf0b63f926e1a9934` | 6 个提交，21 个文件 |
| 2 | `exp/overnight-verify` | `3c61b056b4098581b11fbda91514776d7361f35f` | 45 个提交，46 个文件 |

1. 从 `sheng@15c3d7b` 开始，在集成分支上先用 `git merge --ff-only ff214ee` 纳入 CI。基线是其祖先，第一步可快进。
2. 以 CI 侧为第一父，在同一集成分支上执行 `git merge --no-ff -m 'merge(efi): 合入已核对的 U-Boot 与 EFI 集成候选' 3c61b05`。保留两侧自动合并结果，避免按整文件选边。若需带入本说明，可在第一步使用仅新增本文档的后继提交。任一端点变化时重新核对。
3. 在集成分支补齐下述参数适配后再验收。门禁通过后将 `sheng` 快进到已验收的集成提交。未通过时保留原主线和两侧分支。整合阶段不打发布 tag。

Git 2.56.1 在临时对象目录执行 `git merge-tree --write-tree --messages --name-only ff214ee 3c61b05`，
退出 0。固定两端的模拟结果树为 `5f9dded064d8ff9ce8b545747b45e18aebe83a08`，相对基线共 64 个文件变化，不含本文档。

- 交集只有 `README.md`、`README_zh.md`、`docs/uboot-dualboot-rc_zh.md`。三者均自动合并，保留图形入口指南和 `upload_artifact`，旧 `skip_release` 说明未恢复。
- 8 个 workflow 的目录树与 CI 侧完全一致。`scripts/`、`nixos/scripts/` 均无同路径双改。相对 CI 侧，候选在顶层 `scripts/` 仅扩展 `test-sheng-efi.sh` 并新增 `test-sheng-uboot-ui-entry.py`。
- 基线、两端和模拟结果的 `nixos/flake.lock` 均为同一 Git blob `11ac405de03e58aecf258f220e244ffcab82d167`。候选的 `git diff --check` 空白告警集中于 5 个 U-Boot 补丁文件，workflow 和脚本路径检查通过。不要直接格式化补丁上下文。

## 统一入口的兼容性阻塞

`ff214ee:scripts/sheng-local-ci.sh` 第 100–148 行自动发现测试，普通 Python 脚本默认不传参数。
`3c61b05:scripts/test-sheng-uboot-ui-entry.py` 第 139–145 行要求位置参数 `image` 和 `sandbox`。
两种模式都会发现该脚本，直接调用时 argparse 将返回 2，入口继续汇总并最终返回 1。
若其余项目均通过且依赖齐全，预计快速模式为 `PASS=14 FAIL=1 SKIP=0 EXCLUDE=2`，
默认模式为 `PASS=15 FAIL=1 SKIP=0 EXCLUDE=2`。默认模式最后才运行 Nix，构建成功也无法补救前面的参数错误。

建议将依赖已构建镜像的 sandbox64 测试单独分派。快速模式明确列为专项，默认模式在准备好同提交镜像后分别执行 DirectV4 与 Preview。缺少工具或镜像应报告具体缺项并标记未完成，不能计为通过。
另将 Python 3 纳入 `test-sheng-efi.sh` 的依赖检测，当前入口只预检 `flock` 和 `sha256sum`，候选已使用 Python 生成测试应用。上述适配尚未实施。

## 集成后预期门禁

- [ ] **宿主快速回归**。执行 `bash scripts/sheng-local-ci.sh --quick`。合并树共发现 17 个文件。保留[原有 14 项宿主检查](ci-audit-2026-12-19_zh.md)，覆盖 boot 清单、EFI、ROM、设备预检替身、rootfs、KMSCON、重启标记、stage-1、充电、动画和世代菜单。扩展的 EFI 测试还须核对可信清单、中断恢复、独立应用回退和默认世代。仅 `test-camss-runtime-pm.sh`、`test-sensor-startup.sh` 属于真机排除项，剩余 1 个脚本为下述双模式专项。
- [ ] **本机完整回归**。执行 `bash scripts/sheng-local-ci.sh`，要求退出 0、无失败或依赖跳过。x86_64 Linux 下 `nix flake check --offline` 预期覆盖 12 个 checks。原 7 项之外新增 `shengEfiProbe`、`shengAndroidAEfi`、`shengBootUi`、`shengEfiUpdate`、`shengUbootUiPreviewBootimg`。其中 `shengBootUi` 含 C 输入与 BLS 目录测试，`shengEfiUpdate` 通过 `SHENG_TEST_EFI_DIR` 使用实际 EFI 包。
- [ ] **sandbox64 双模式**。按候选的 `docs/uboot-ui-entry-preview_zh.md` 准备锁定源码构建的 sandbox64、同目录 `u-boot.dtb`、`lib/efi_loader/helloworld.efi`、Python 3、`sfdisk` 和 mtools。DirectV4 仅有 package，需另行构建。两轮均须通过，核对文本与图形默认入口、维护键优先级、充电绕过、同盘请求消费和失败回退。
- [ ] **全系统求值**。单独执行 `nix flake check --offline ./nixos --no-build --all-systems --no-write-lock-file`，确认退出 0、锁文件无差异。此命令只做求值。
- [ ] **流水线与发版边界**。单独运行 `actionlint .github/workflows/*.yml` 和 `shellcheck -x scripts/*.sh build-nixos-rootfs.sh`。现有 bootimg workflow 构建基础镜像和 DirectV4，未覆盖 Preview 双模式专项。标准发布仍须核对同 SHA 的传统 boot、minimal、GNOME 及内核路径，检查 rootfs 属主、4096 字节几何和分卷解包一致性。候选的 `v0.4.0-draft_zh.md` 保持草案，实验 EFI 附件和设备验收独立处理。

双模式专项命令如下，`SANDBOX` 指向已配置的 sandbox64 可执行文件。手动执行两轮只能单独验证路由，统一入口仍须完成参数适配。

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
