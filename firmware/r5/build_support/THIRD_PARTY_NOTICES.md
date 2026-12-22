# 第三方来源

声音格式检查、宿主SHA工具和Q24 FIR转换参考 [Erlla/sony-a7m4-custom-firmware](https://github.com/Erlla/sony-a7m4-custom-firmware/tree/0bfeee4f961610434588dc89c2cd3bc658816a3d/native/custom-sounds)，固定提交 `0bfeee4f961610434588dc89c2cd3bc658816a3d`。本版保留源码来源及散列见 `provenance.json` 与 `../ap/shared_sources.json`，许可保留于 `LICENSE.Erlla`；其 `THIRD_PARTY_NOTICES.md` 明确 `native/custom-sounds/` 为该项目原创适配代码。Q24系数采用无损四阶差分和nibble escape存储，恢复后的769项值及转换输出不变。4.40另参考其独立10档音量、默认50%、持久提交、GUI异步刷新和精确所有权内的原生增益7；R5使用单快门槽和既有原子文件接口。R5机内SHA复用原厂已有导入，原生地址、单声音播放、批量导入/持久化、所有权与退休判断另行适配，未照搬M4原生地址或双槽策略。

底层FL2/FL3参考仍固定 `086df3b1e33dfa0206553ac2bb003535c58ddb80`，声音参考提交不替换该基线身份。fwtool许可见 `LICENSE.fwtool`。Python与编译工具依赖保留各自许可，不包含其发行包。

## Ver. 4.18 新增视频与硬件 3D-LUT 第三方归属（GPL-3.0-only + §7 NOTICE / Apache-2.0）

1. **Arcane Lantern (`https://github.com/ArcaneLantern`) 及贡献者 `lynchseattle`** — 协议：**`GPL-3.0-only` + §7 `NOTICE`**（完整协议与补充条款见 `LICENSE.ArcaneLantern` 与 `NOTICE.ArcaneLantern`）：
   - `Copyright (C) 2026 Arcane Lantern <https://github.com/ArcaneLantern>`。
   - Ver. 4.18 中的 **3:2 全画幅 Open Gate（`3840×2560`, 24/25/30p, XAVC HS/S/S-I）**（`avcam_og.S` / `avcam_patch.py`、`mpr_og.S` / `mpr_patch.py`、`r5_opengate_cp*.c/.h/.S`）、**Cinema Line `Big 6` 主屏解锁**（`appFw.so` `0x3efef62/63/67`）以及 **反挤压显示 `De-Squeeze Display` op-`0x147` 预览几何算法**（`r5_video_burst.c` / `r5_dsq_opt_hook.S`）基于 Arcane Lantern 与 `lynchseattle` 针对 ILCE-7RM5 4.00 的逆向研究与实现进行适配与重构（在本固件中进一步实现了机内菜单 `0x642`/`0x645` 热切换、零 `/proc/self/mem` 原生菜单集成、纯差量 RLE 构造与 60p/8K 安全保护）。
   - 依据 GPL-3.0-only §7 补充条款（`NOTICE.ArcaneLantern`），上述源自 Arcane Lantern 的功能与工具**严禁用于商业打包、付费代刷或闭源分发**，任何二次分发须完整保留 `LICENSE.ArcaneLantern` 与 `NOTICE.ArcaneLantern` 及本署名。
2. **xcsilent / `a7iv-video-extensions` (`https://github.com/xcsilent/a7iv-video-extensions`)** — 协议：**`Apache-2.0`**（完整协议见 `LICENSE.a7iv-video-extensions`）：
   - Ver. 4.18 中的 **原生 17³ VFX MLUT 硬件 3D-LUT 驱动**（`r5_vfx_mlut.c` / `r5_vfx_mlut_hooks.S` 以及 `appFw.so` 菜单列 `menu_col=16` / HAITA / `PPLUT1–4` / 自定义键解锁）参考并移植自 `xcsilent/a7iv-video-extensions` 的 124 B 非均匀网格 DMA（`MLUT_CONFIG_ENABLE = 0x4C334443`）与 VSYNC `Out0` 旁路 / `Out1..3` 监看分流架构，针对 A7R V 4.00 原生 `0x4154`–`0x4158` IPC、Task `171`、`MLUT_ON_DESC_TBL`（15 项）及 `/dev/nflasha30` `/usr/data/lut/AAA` 目录进行了原生适配。

这些许可不覆盖Sony原厂固件、原始镜像、机身设置、用户签名密钥或声音素材。本目录不附带原厂镜像、签名私钥或上游示例WAV。
