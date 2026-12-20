# Harmony 引导菜单资源

`design.json` 和 `Icons/` 来自 Sheng MD3 Expressive Harmony。构建时使用锁定的 Pillow 和 fontTools 将 SVG 以四倍分辨率采样，按行压缩覆盖率。Inter Display SemiBold 烘焙为 32、68 和 172 像素三组字形，另有 208 像素数字。运行时按 GOP 各向等比缩放。主题在构建时用 `shengBootUi.override { theme = "mist"; }` 选择，默认 `dusk`，另有 `steel`。

## 来源与许可

- 系统图形由 Simple Icons 16.41.0 适配，逐项来源、许可和品牌指南见 [brands.json](Credits/brands.json)、[许可](Credits/Simple-Icons-LICENSE.md)和[免责声明](Credits/Simple-Icons-DISCLAIMER.md)。各品牌归各自权利人所有，公开分发前应核对未标明许可和商标使用条件。GooglebookOS 使用示意笔记本，SteamOS 使用 Steam 标志。
- NixOS 雪花参考 Simon Frankau 和 Tim Cuthbertson 的[官方图稿](Credits/NixOS-original.svg)，分为两组蓝色花臂。
- 导航和操作符号来自 MonetCraft Solid 的 Material Symbols Rounded，Copyright 2026 Google LLC，见 [Apache 2.0](Credits/Apache-2.0.txt)。
- Inter Display 字体随 Nix 构建输入提供，见 [SIL Open Font License](Credits/Inter-OFL.txt)。
