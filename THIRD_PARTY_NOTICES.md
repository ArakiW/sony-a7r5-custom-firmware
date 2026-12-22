# 参考项目、致谢与许可

当前版本为 R5 4.78 候选。色彩训练与标定已独立至 [sony-r5-colorlab](https://github.com/Hearts-Ace/sony-r5-colorlab)。

- [Erlla/sony-a7m4-custom-firmware](https://github.com/Erlla/sony-a7m4-custom-firmware/tree/086df3b1e33dfa0206553ac2bb003535c58ddb80)：参考 FL2／FL3、菜单、颜色参数保留及快门声实现；声音参考固定提交 `0bfeee4f961610434588dc89c2cd3bc658816a3d`，详见 [声音来源](firmware/r5/build_support/THIRD_PARTY_NOTICES.md)。[MIT 许可](licenses/Erlla-MIT.txt)。
- [QAQLeonard/a7c2-fl23-research](https://github.com/QAQLeonard/a7c2-fl23-research)：参考自定义滤镜导入、原生网格及颜色参数处理思路。[MIT 许可](licenses/a7c2-fl23-MIT.txt)。
- [ma1co/fwtool.py](https://github.com/ma1co/fwtool.py) 与 [DavidBuchanan314/fwtool.py](https://github.com/DavidBuchanan314/fwtool.py/tree/a7iv)：固件容器解析与封装参考。派生代码保留 [fwtool MIT 许可](firmware/r5/build_support/LICENSE.fwtool)。
- [DavidBuchanan314/ILCE-7M4-RE](https://github.com/DavidBuchanan314/ILCE-7M4-RE)：引导与存储协议研究参考；2026-11-22按用户要求发布已验证RP2040 Zero开漏桥UF2，来源与构建说明见tools/rp2040-bridge/README.md。该第三方产物不由本仓库MIT许可重新授权；相机端RAM载荷仍不分发。
- **Arcane Lantern**（`https://github.com/ArcaneLantern`）及贡献者 **`lynchseattle`**：Ver. 4.18/4.19 集成的 **3:2 全画幅 Open Gate（`3840×2560`）**、**Clip XML `VideoLayout` 元数据挂钩（`xmlmeta_a7r5_v1` PR #9）**、**Cinema Line `Big 6` 主屏解锁** 与 **反挤压显示 `De-Squeeze Display` op-`0x147` 预览几何算法** 基于其针对 ILCE-7RM5 4.00 的开源研究与代码适配重构（`Copyright (C) 2026 Arcane Lantern <https://github.com/ArcaneLantern>`）。该部分派生代码严格遵循 **[GPL-3.0-only 许可](licenses/ArcaneLantern-GPL-3.0-only.txt)** 与 **§7 补充条款 [NOTICE](licenses/ArcaneLantern-NOTICE.txt)**（禁止商业打包、付费代刷或闭源分发；任何二次分发须完整保留该许可、NOTICE 与署名），不受根目录 MIT 许可重新授权。
- **[xcsilent/a7iv-video-extensions](https://github.com/xcsilent/a7iv-video-extensions)**：Ver. 4.18 的 **原生 17³ VFX MLUT 硬件 3D-LUT 驱动**（124 B 非均匀采样网格 DMA `MLUT_CONFIG_ENABLE = 0x4C334443`、VSYNC `Out0` 旁路/`Out1..3` 监看分流与 AP 菜单/HAITA/`PPLUT1–4` 解锁）参考并移植自该项目并针对 A7R V 4.00 原生 IPC/Task 171/`/dev/nflasha30` 进行了原生适配。遵循 **[Apache-2.0 许可](licenses/a7iv-video-extensions-Apache-2.0.txt)**。

4.78 沿用的纵横比与双格式存储修复参考由项目维护者提供的 R5 `audit-fixes-20261123`。参考归档的身份见[验证摘要](publication/4.78/validation.json)。AI Auto 主体识别与 A 口对焦移植参考 [Aestate/A7R5-Toolbox](https://github.com/Aestate/A7R5-Toolbox)（构建时通过 `A7R5_TOOLBOX_CORE` 与 `--a7cr-dat` / `--donor-cache` 传入）。

本仓库原创代码按根目录 [MIT 许可](LICENSE) 发布；第三方代码遵循各自声明，根许可不覆盖它们。固件源码来源及固定身份见 [来源记录](firmware/r5/build_support/provenance.json)。

Capstone、Unicorn、Ghidra、Python 及相关依赖分别遵循其许可证。Sony 固件、Imaging Edge、原始镜像、签名材料及第三方数值资料的权利不因本项目开源而改变。滤镜名称仅说明模拟目标，不代表品牌官方产品或上游认可。

本次随包R5S声音的来源与范围见[sounds/README.md](sounds/README.md)。六槽工具复用本项目已公开USB主机代码，相机端引导载荷及外部存储协议资料由使用者自备；RP2040桥固件独立提供于tools/rp2040-bridge/。
