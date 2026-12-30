# Sony A7R V (ILCE-7RM5) 魔改增强固件（Ver. 4.47 · Base R5 4.85）

[![跨平台桌面刷写台 Mac & Windows](https://img.shields.io/badge/%F0%9F%96%A5%EF%B8%8F%20%E5%AE%98%E6%96%B9%E9%85%8D%E5%A5%97%E6%A1%8C%E9%9D%A2%E5%88%B7%E5%86%99%E5%8F%B0-A7R5%20Studio%20Workbench%20(Mac%20%26%20Win)-2563EB?style=for-the-badge)](https://github.com/ArakiW/a7r5-studio-workbench)
[![简体中文固件说明书 PDF](https://img.shields.io/badge/%F0%9F%93%96%20%E5%9B%BA%E4%BB%B6%E4%BD%BF%E7%94%A8%E8%AF%B4%E6%98%8E%E4%B9%A6-%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87%20PDF%20(20%E9%A1%B5)-E85D04?style=for-the-badge)](docs/manuals/Sony_A7R5_Custom_Firmware_Manual_ZH.pdf)
[![English Firmware Manual PDF](https://img.shields.io/badge/%F0%9F%93%98%20Firmware%20Manual-English%20PDF%20(20%20Pages)-1E293B?style=for-the-badge)](docs/manuals/Sony_A7R5_Custom_Firmware_Manual_EN.pdf)
[![v4.47 SD Card Pack Release](https://img.shields.io/badge/%F0%9F%93%A6%20v4.47%20Release-SD%20%E5%8D%A1%E5%85%A8%E5%A5%97%E8%B5%84%E6%BA%90%E5%8C%85%20%2B%2067%E9%A6%96%E9%9F%B3%E6%95%88-7C3AED?style=for-the-badge)](https://github.com/ArakiW/sony-a7r5-custom-firmware/releases/tag/v4.47)
[![AI Agent Manual & Startup Prompt](https://img.shields.io/badge/%F0%9F%A4%96%20AI%20%E4%B8%93%E7%94%A8%E6%89%8B%E5%86%8C%20%26%20%E5%90%AF%E5%8A%A8%E6%8C%87%E4%BB%A4-Ver.%204.47-0D9488?style=for-the-badge)](docs/AI_AGENT_MANUAL.md)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-请我喝冰可乐%20%7C%20Buy%20me%20a%20Cold%20Cola-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white)](https://ko-fi.com/arakiw)

**简体中文** | [English](README_EN.md) | [🖥️ 跨平台刷写台 Mac & Win (`a7r5-studio-workbench`)](https://github.com/ArakiW/a7r5-studio-workbench) | [🔐 第 1 步首次信任与救砖 (`a7r5-rea`)](https://github.com/ArakiW/a7r5-rea) | [🤖 AI 专用手册](docs/AI_AGENT_MANUAL.md) | [🚀 AI 启动提示词](docs/AUTO_DEPLOY_PROMPT.md) | [Upstream README](README_UPSTREAM.md)

> [!TIP]
> ### 🖥️ 强烈推荐：使用官方配套桌面刷写台 [**A7R5 Studio Workbench (macOS & Windows)**](https://github.com/ArakiW/a7r5-studio-workbench)
> 不想敲命令行？直接前往 [**A7R5 Studio Workbench 仓库与 Releases**](https://github.com/ArakiW/a7r5-studio-workbench/releases/latest) 下载 **macOS (arm64)** 或 **Windows (x64)** 全量便携包：
> - **傻瓜式 5 步向导**：第 1 步置顶「首次信任写入、原机备份与救砖认知」→ 缺件体检与一键 `pip` / 一键 `gamelab.phd` 密钥 / **图形界面一键解包原厂 4.00 `BODYDATA.DAT`** → 19 模块控温裁剪 → 自定义版本号编译验签 → 冷缓存防坏写卡与全量 67 音效同步！
>
> | 全部官方说明书与核心入口 | 在线阅读 / 打开 | 直接下载 | 说明 |
> |---|---|---|---|
> | **🖥️ 桌面刷写台（Mac & Windows）** | **[🚀 前往 A7R5 Studio Workbench 仓库](https://github.com/ArakiW/a7r5-studio-workbench)** | **[⬇️ 下载 Mac / Windows 全量包](https://github.com/ArakiW/a7r5-studio-workbench/releases/latest)** | 含 5 步向导、19 模块裁剪、冷缓存写卡、67 音效 |
> | **📖 固件说明书（20 页 · Ver. 4.47）** | **[🇨🇳 中文 PDF](docs/manuals/Sony_A7R5_Custom_Firmware_Manual_ZH.pdf)** · **[🇺🇸 English PDF](docs/manuals/Sony_A7R5_Custom_Firmware_Manual_EN.pdf)** | **[⬇️ 下载中文](https://github.com/ArakiW/sony-a7r5-custom-firmware/raw/main/docs/manuals/Sony_A7R5_Custom_Firmware_Manual_ZH.pdf)** · **[⬇️ Download EN](https://github.com/ArakiW/sony-a7r5-custom-firmware/raw/main/docs/manuals/Sony_A7R5_Custom_Firmware_Manual_EN.pdf)** | 完整菜单路径、全功能详解与硬件物理上限表 |
> | **📘 工作台说明书（12 页 · Ver. 4.47）** | **[🇨🇳 工作台中文 PDF](docs/manuals/A7R5_Studio_Workbench_Manual_ZH.pdf)** · **[🇺🇸 Workbench EN PDF](docs/manuals/A7R5_Studio_Workbench_Manual_EN.pdf)** | **[⬇️ 下载工作台中文](https://github.com/ArakiW/sony-a7r5-custom-firmware/raw/main/docs/manuals/A7R5_Studio_Workbench_Manual_ZH.pdf)** · **[⬇️ Download EN](https://github.com/ArakiW/sony-a7r5-custom-firmware/raw/main/docs/manuals/A7R5_Studio_Workbench_Manual_EN.pdf)** | 图文演示 Mac/Win 安装、裁剪、签名与写卡 |
> | **🤖 给 AI 看的专用手册 & 启动指令** | **[📘 AI Agent 专用架构与红线手册](docs/AI_AGENT_MANUAL.md)** | **[🚀 一键复制 AI 启动指令 (中英双语)](docs/AUTO_DEPLOY_PROMPT.md)** | 给 Antigravity / Claude Code / Cursor 零踩坑执行 |
> | **🔐 第 1 步首次信任写入与救砖** | **[🛡️ ArakiW/a7r5-rea（已合 PR #1）](https://github.com/ArakiW/a7r5-rea)** | **[📦 v4.47 SD 卡全套资源包](https://github.com/ArakiW/sony-a7r5-custom-firmware/releases/tag/v4.47)** | 原厂 4.00 首次必做 + `cnflasha1.img` 备份 + MODE5 救砖 |

> [!IMPORTANT]
> ### 🔥 Ver. 4.47 真机全项验证重大更新（感谢 `@Thronedoct`、`@Faintnotion` 与社区反馈！）
> 1. **根治 OSAL Inbound IPC 死锁（AB-BA 互锁）**：彻底移除入站 IPC 与取景叠加绘制中的索尼全局 APID 模型锁 (`0x2e7d208`)，经二进制调用图证明 **0 条路径可达**，真机带 `多重曝光=均值` 实拍（2s 自动检视 `RAW+JPG`）+ 冷重启零卡死。
> 2. **完整修复 7 项双卡与原片数据安全缺陷**（`Thronedoct` 审计 7/7 全部真机 + 主机 ASan/UBSan 回归通过）：UHDR 模式 5 原子原位保护、多重曝光先写 `MEXP/` 临时区防 2s 自动检视冲突、双卡对焦堆栈源卡隔离（仅录卡槽 2 绝不误碰卡槽 1）、`copy_file_io` 严格校验 `flush`/`close`、2.4 亿像素转换重命名真实性检查、256 槽每卡独立 UHDR 双卡去重、对焦堆栈超 48 张防静默丢帧（保留第 49/50 张原片并记 `FSTACK_CAP48`/`FSTACK_TRUNC`）。
> 3. **同步上游 R5 4.85 全部升级**：**DCL3 v3 12 路硬件校色**（新版 **864 B `DCAL.BIN`**，ΔE₀₀=0.40）、**100% 自包含 ADAM KP14/15 AI Auto**（免外部 `A7R5-Toolbox`）、**Plan-B 960 槽波形图**（Sprite 省 67.3%）、**LocalSend v2.1 Wi-Fi 无线快传 + 回放 Fn 传图**、静态自定义快门声迁移至 `0x64a` 彻底避开索尼 `0x636` 哨兵。

基于 [`Hearts-Ace/sony-a7r5-custom-firmware`](https://github.com/Hearts-Ace/sony-a7r5-custom-firmware)（`4.85` 稳定基线 + `DCL3 v3`）深度扩展并经真机实测验收的 **Sony A7R V（ILCE-7RM5）全功能模块化固件源码工程（Ver. `4.47`）**。配套跨平台桌面刷写台见 [**`ArakiW/a7r5-studio-workbench`**](https://github.com/ArakiW/a7r5-studio-workbench)，纯原厂 4.00 首次信任写入与 RP2040 MODE5 救砖工具见 [**`ArakiW/a7r5-rea`**](https://github.com/ArakiW/a7r5-rea)。

> **免责声明**：本仓库**仅包含开源固件补丁源码、构建脚本、主机离线测试、公开滤镜/音效资源与文档**，**不包含任何索尼原厂固件二进制（`BODYDATA.DAT`、`appFw.so`、`cpapp-b.bin`、`nflasha*`）、签名私钥（`*.pem`）、机身分区备份或个人数据**。编译所需的原厂 A7R V `4.00` 与可选 A7CR `2.01` 升级包须由用户自行合法获取。固件刷写存在硬件风险，请先完成原机备份并自行承担风险。上游说明见 [README_UPSTREAM.md](README_UPSTREAM.md)。

![Camera](https://img.shields.io/badge/camera-Sony%20A7R%20V%20(ILCE--7RM5)-blue)
![Version](https://img.shields.io/badge/version-Ver.%204.47%20Verified-brightgreen)
![Base](https://img.shields.io/badge/base-Hearts--Ace%204.85%20%2B%20DCL3%20v3-orange)
![Workbench](https://img.shields.io/badge/Workbench-macOS%20%26%20Windows-2563EB)
![Status](https://img.shields.io/badge/status-Real%20Hardware%20Verified-brightgreen)
![Repo](https://img.shields.io/badge/repo-zero%20keys%20%7C%20source%20only-brightgreen)
---

## 核心特性一览

| 功能特性 | 状态与说明 |
|---|---|
| **① 机内 ISO 21496-1 Ultra HDR + 15MP 夜景纯净 HDR + 相册原生 `UHDR` 角标** | ✅ 纯 C 零外部依赖引擎（[`r5_uhdr_engine.c`](firmware/r5/ap/shared/r5_uhdr_engine.c)、[`r5_uhdr_runtime.c`](firmware/r5/ap/r5_uhdr_runtime.c)），支持全 14-bit 未压缩 / 无损压缩（LJ92）/ 有损 ARW2 与任意画幅裁切，低优先级后台 `SCHED_OTHER` 线程运行：<br>• **夜景纯净 HDR（15MP）**：纯暗部多尺度 3-Scale NLM 降噪叠加手机级动态影调提亮，暗部干净通透且明处锐利不发糊<br>• **快速高光（61MP）**：提供 `+1.5 / +2 / +3 档`（无损写入 `SD:/UHDR/`）及 `原位覆盖+2档`（直传 Creators' App 点亮手机 HDR 相册）<br>• **Ver. 4.38/4.39 连续拍摄稳态加固**：新增 **15 秒 `.ARW` 落盘宽限 + 350ms 稳态校验 + 拍摄优先自动让路（连续拍新片立即挂起后台让出 SD 总线）+ 256 槽每卡独立双卡去重**，彻底解决偶发不生效与连拍后越拍越慢<br>• **严格 3-Entry MPF & 原生 `UHDR` 角标**：保留索尼 `1616×1080` 内嵌预览字节不变，iOS/macOS/Android/Windows 全平台点亮；ARM64 Hook `0x23de6b8` 渲染 54×34 `UHDR` 精灵角标（`0x02001e9f`），绝不干扰原生 HLG |
| **② 独立计算摄影堆栈套件：6 档智能景深合成 + 2.4 亿像素转换机内直出** | ✅ 独立引擎（[`r5_stack_engine.inc`](firmware/r5/ap/shared/r5_stack_engine.inc)、[`r5_stack_runtime.c`](firmware/r5/ap/r5_stack_runtime.c)），直接挂在 `驱动模式` 菜单底部：<br>• **智能景深合成（`0x63f`，Ver. 4.38 扩至 6 档）**：配合原厂「对焦包围」停手 `2.6s`（单组上限 48 张 + 双卡源卡隔离） 自动合成，提供 **柔和防光晕（`SML² r=3`）/ 标准（`SML⁴ r=2`）/ 锐利微距（`SML⁶ r=1`）** 三级可调融合强度（15MP / 61MP / 相册直看）；**Ver. 4.47 彻底移除完成后的 2 秒空闲全卡轮询**，`FSTACK_OK` 后立即降至 **0 次 SD 扫卡 + 1 Hz Futex 深度休眠**，告别 FS 后掉电发烫<br>• **2.4 亿高像素合成（`0x640`）**：支持 4 张 61MP 色彩超采 / 8 张 1.2 亿 / 12 张 1.8 亿 / 16 张 2.4 亿（`19008×12672`）+ 61MP 相册预览 / 16 张 61MP 双超采；双因子防鬼影 + 32 行流式条带（峰值 `≤ 3 FD`） |
| **③ 松下风专业辅助三件套（7 档旁轴裁切 / 像素测光色温表 / 混合 Futex 双核多重曝光）** | ✅ 深度整合进实时取景 GFX 管线（[`r5_pro_tools.c`](firmware/r5/ap/r5_pro_tools.c)、[`ui_draw.c`](firmware/r5/ap/shared/ui_draw.c)）：<br>• **旁轴亮线模式（`0x63c`，Ver. 4.38 扩至 7 档焦距）**：全画幅 61MP 取景叠 **`1.15× / 1.25× / 1.35× / 1.5× / 1.75× / 2.0× / 2.5×`**（`46MP–10MP`）亮线框/暗边遮罩，并支持 **8×8 MCU 无损 DCT 裁切直出**（`SD:/CROP/`，&lt; 0.3s）<br>• **像素测光/色温表（`0x63d`）**：中心十字实时测算 `IRE%` 与 CP 原始 Bayer RGB 灰卡色温（`K`）及白平衡 `A/B · G/M` 偏移；Ver. 4.35+ 优化至 5 Hz 脏检测 **0 次静态 GPU 重绘**，支持 Big 6 视频屏<br>• **多重曝光叠图（`0x63e`，Ver. 4.32–4.38 全面提速）**：解析 Sony MPF 内嵌预览实现 **~30ms 极速生成 640×480 全屏 50% 半透明鬼影**（拍第 2 张 0ms 瞬清），支持 **平均 / 变亮 / 变暗 / 滤色 / 加法** 5 模式；**混合 Futex 双核并行解码（`SCHED_OTHER`，0 忙等发热，提速 2.25×）+ 拍摄优先让路 + 双卡去重**，直出替换相册即刻回看 |
| **④ 动静分离自定义音效 + 高速连拍原生音回退 + 视频启停录像音（Ver. 4.37–4.39）** | ✅ `设置 → 声音选项` 按静态/视频自动分流，共用 SD 根目录 `*.R5S`（仓库自带 [`sounds/R5-Sounds-4.55.zip`](sounds/R5-Sounds-4.55.zip) 6 款音效，支持中文名与 10–100% 独立音量）：<br>• **静态照片专属**：`自定义快门声`（`0x64a/637`）+ `自定义对焦音`（`0x639/63a`）；**Ver. 4.47 精准读取 A7R V 独立连拍速指针 `0x28b30e8`（`0=Hi+, 1=Hi`）**，开启自定义快门声且音频信号设为 `开:除快门外` 时，切入 `Hi / Hi+` 250ms 内自动切回原厂零延迟高速快门/对焦音，切回单张/`Lo`/`Mid` 自动复原自定义声<br>• **视频 / S&amp;Q 专属（Ver. 4.47 门控修复）**：自动隐藏拍照音并显示 **`开始录像音`（`0x645/646`）** 与 **`停止录像音`（`0x647/648`）**；钩子上移至 `0x34c3424/0x34ec590` 并调用 `adf_sys_set_path` 主动唤醒扬声器——**即使原厂视频音频信号默认关闭也能发声**（仅受静音模式控制） |
| **⑤ 全机菜单锁死原因直出（Ver. 4.47）+ 四向自动互斥系统** | ✅ 底层只读读取机身原生设置（驱动模式 / 像素转换 / 文件格式），杜绝误组合：<br>• **锁死原因直出（Ver. 4.47）**：触发互斥灰显时菜单右侧与 Fn 列表**直接显示精确锁定原因**（`锁:需设RAW+JPG`、`锁:需含JPG格式`、`锁:需关对焦包围`、`锁:需开对焦包围`、`锁:需关像素转换`、`锁:需开像素转换`），无需按 `?` 键一眼看懂<br>• **四向自动互斥**：开启任一机内合成模块或 `Hi++` 时自动关闭冲突写入器（旁轴 `+无损裁切` 智能降级为纯取景框） |
| **⑥ 3 页 36 槽触控滑动 Fn 菜单（FN3）+ 17 枚专属图标 + 网页配置台** | ✅ 原生 Fn 菜单由 12 槽扩展至 **3 页 × 12 槽 = 36 槽**（[`r5_fn_pages.c`](firmware/r5/ap/r5_fn_pages.c)），并配套 **17 枚专属 `70×60` 像素图标**（`0x02001E70..0x02001E85`，含 `HD60`、`REC▶`、`REC■`）与 **网页可视化配置台**（[`docs/resource-library/`](docs/resource-library/README.md) `#fn` 标签）：<br>• **照片/视频独立第 2 页 + 冷启动自动导入（`FN3CFG.BIN` v3，320 B）**：静态第 2 页预置计算摄影 + `RAW 色深`/`Hi++`，视频第 2 页预置 `开始/停止录像音`、`显示/选择 LUT`、`图片配置文件`、波形图与测光；放 0 字节 `FN3CFG.BIN` 一键重置默认<br>• **触控左右滑动 + 防误触 + `Trash/C4` 物理键翻页**：底栏原生字体显示 `Fn 1/3`~`Fn 3/3`（录像自动保留 `REC`），自定义画幅遮幅不遮底栏 |
| **⑦ Cinema Line 电影机视频套件（Big 6 / 原生 17³ 硬件 3D-LUT / 视频波形图与测光）** | ✅ 保持 100% 原厂视频录制稳定性（`AVCAM` 逐字节原厂），解锁旗舰电影机监看与色彩能力：<br>• **Cinema Line `Big 6` 主屏**：原厂 3 字节解锁（`0x3efef62/63/67`）<br>• **原生 17³ 硬件 3D-LUT（VFX MLUT）**：完整解锁 `Log 拍摄（Flexible ISO）`、`色域`、`内嵌 LUT（MP4 SONYBCUB/ELUT）`、`选择 LUT（0x1f5）`、`显示 LUT（0x43c）`、`管理用户 LUT（User1–16）`、`PPLUT1–4` 及视频 Fn `0x1e9`/`0x429`，冷启动自动创建 `/usr/data/lut/AAA`；CP 激活 Task `171` + DMAC-5 + 124 B 非均匀采样网格 DMA，VSYNC 严格实现 `Out0` 录纯 S-Log3、`Out1..3` 监看套 LUT；随仓附带标准 ARRI/Atomos S-Log3 17³ 硬件伪色 LUT（[`SLOG3_FalseColor_ARRI.cube`](firmware/r5/luts/SLOG3_FalseColor_ARRI.cube)）<br>• **视频模式波形图 V2 + Big 6 像素测光色温表**：完整适配视频与 S&Q 模式（波形图自动识别传感器比例、Big 6 界面可见中心 `IRE%` 与色温表）<br>• **FL3 Profile 48 Gamma 高光表搬迁修复**：同步上游 Hearts-Ace 4.83 将 FL3 Gamma 槽位 [6] 搬迁至 `SOUND+0xdc0`（`0x01a3adc0`），消除 `af_port` 跳板踩踏高光段问题<br>• *归属致谢：Big 6 机制基于 Arcane Lantern；VFX MLUT 基于 `xcsilent/a7iv-video-extensions`（Apache-2.0）；FL3 Gamma 修复同步 Hearts-Ace 4.83* |
| **⑧ 智能分级电子快门（1/16000 & 1/25600）+ RAW 14/12b 可选 + 电子连拍加速（Ver. 4.28–4.36）** | ✅ 挂在 `拍摄 → 驱动模式` 底部，与 5 路静态计算堆栈严格互斥，全部经实机线性 RAW 光子实测验收：<br>• **智能电子快门分级解锁（`r5_eshut_max_tv`）**：精准匹配 IMX451E 传感器 4H 硬件最低曝光行时，自动三档联动——① **机械 / 前帘 / 自动（静音关）** 永久硬锁 `≤ 1/8000 s`；② **电子 / 静音 + 自动或强制 14-bit** 封顶 **`1/16000 s`**；③ **电子 / 静音 + 强制 12-bit** 动态解锁至 **`1/25600 s`**（1/2 EV 步进 `1/24000 s`，`38.52 µs > 36.75 µs` 物理下限，全档位 100% 精准零过曝）<br>• **RAW 色深模式（`0x643`）**：`原厂自动` / `强制 14-bit` / `强制 12-bit（提速/1/25600）`（Hook `0x00b05850`）<br>• **电子连拍加速（`0x644`，Ver. 4.36 修复 CP `cap+0x1618` 枚举判定 `shutter==1..3`）**：真正放宽 A7R V 电子快门 Hi+ 软限速（APS-C 26MP 12b 约 14–20fps / 14b 提速，全幅 12b 提速），**机械快门与电子前帘（`shutter==0`）硬锁 `≥ 100 ms`（`≤ 10 fps`）保护机械帘幕** |
| **⑨ 半按高清取景（`HD60` · `0x642` · Ver. 4.27）** | ✅ 彻底解决索尼 A7R V 半按快门（S1）瞬间 EVF/LCD 分辨率骤降发糊与强烈锯齿问题：<br>• `设置 → 取景器/显示屏` 新增 **`半按高清取景`（`0x642`，默认关）**，配备专属 `HD60` Fn 图标<br>• 开启后 CP 侧 Hook `0x004a0876` 将半按垂直跳行低分取景（`0x5000/5200/5400` 等）重映射为原生 IMX451E **3×3 合并 60fps 全相位对焦高清模式**（`0x5020` 全幅 `3168×2112` / `0x5021` APS-C），不干扰对焦放大、视频与成像 |
| **⑩ 副厂镜头协议全放行 + 实用解限三件套 + DCL3 v3 LCD 校色（Ver. 4.14–4.28）** | ✅ 一次补齐日常高频痛点：<br>• **副厂 E 口镜头协议全放行（Ver. 4.28）**：4 字节解除 `cp_Mount_IsModelIdFiltered`（`0x00a6bce2`），放开全部 12 处 `model_id >= 0xC000` 副厂镜头协议/信息屏蔽与命令掩码（仍尊重镜头自身上报的能力位图）<br>• **副厂电池兼容 + 弹窗屏蔽 + 卡速解限（Ver. 4.26）**：移植 Erlla Method 04/13/14 1:1 A7R V 适配——恢复副厂电池百分比显示并屏蔽警告弹窗（不碰充电/温控/低电保护）、屏蔽开机 NTSC/PAL 与 XAVC HS 10-bit 提醒弹窗、解除视频 SD/CFexpress 速度等级限制（`libmpr.so` 单指令补丁）<br>• **全界面水平仪（`0x446` 信息与水平仪）+ 副厂矫正热插拔自动恢复（Ver. 4.26）**：所有 DISP 模式（全部信息 / 无信息 / 直方图 / 波形图）均可叠水平仪；换回已标定副厂头自动恢复白平衡校准<br>• **DCL3 v3 LCD 硬件屏幕校色（`0x641`）**：移植上游 14 轮实机闭环标定（`ΔE₀₀ = 0.40`）管线，6 路 VPH P1 钩子 + ILI7807 DSI 覆盖，仅校 LCD、EVF 100% 原厂直通 |
| **⑪ 完整继承上游 Hearts-Ace 4.85 + DCL3 v3 + FL2/FL3 免线自愈 + 8 画幅 + 冷核待机架构** | ✅ 100% 保留上游基线并持续打磨：<br>• **30 槽自定义滤镜（`R5NATIVE.BIN`）**：随仓附带 11 大系列 **166 款单滤镜**与即装整合包 [`filter-bundles/常用十五款.bin`](filter-bundles/常用十五款.bin)；**Ver. 4.38 FL2/FL3 免线自愈**（启动读取原厂 `BACKUP.BIN` 时 RAM 自动将空槽 `0→10/11` 修复，无需刷 `nflasha2`）<br>• **8 种画幅比例（含 `5:4 = 1.25:1`）**：Ver. 4.32 彻底修复画幅与滤镜菜单行号碰撞（`0x1660→0x1770`），切换滤镜绝不误切画幅，4 构图网格横竖屏跟随<br>• **Ver. 4.35/4.39 冷核零待机扫卡功耗架构**：缓存 `dlsym` + Linux AArch64 Futex 1 Hz 休眠 + CP OPD/VDF/VSYNC 电源门控 + 0 次空闲 SD 扫卡，常开音效/测光/景深待机冰凉省电<br>• 保留实时曝光波形图 V2、A7CR 2.01 AI Auto 自动主体识别、LA-EA5 A 口对焦与分镜头白平衡校准（`LENSWB.BIN`） |

---

## ⚠️ 已尝试失败 / 受硬件物理限制未实现清单（实话实说）

本着开源透明原则，将研发过程中**实机尝试失败、主动回退，或经底层逆向证实触及物理硬件天花板**的项目全部如实列出，避免后来者重复踩坑：

| 项目 | 当前状态 | 真实原因与底层结论 |
|---|---|---|
| **机内常驻 3:2 片门全开（`3840×2560`）、原生 `2.35:1`（`3840×1632`）与反挤压显示** | ❌ 已于 Ver. `4.25` 主动移除 | Ver. `4.19`–`4.24` 连续 5 版实机攻关虽已打通编码分辨率、XML 与预览比例，但 4K 25p 录影仍存在录 1 秒死机及 USB 存取卡死需拔电池问题。为确保 100% 原厂视频稳定性，已彻底剥离相关补丁（`AVCAM` 恢复逐字节原厂），并**完整保留与上游 [`ArcaneLantern/a7rv-open-gate-test`](https://github.com/ArcaneLantern/a7rv-open-gate-test) RAM-only USB 脚本的 100% 兼容性**。 |
| **真 `1/32000 s` 电子快门** | ⚠️ 实测后回调至 `1/25600 s` | Ver. `4.30` 实机虽能拍出 EXIF `1/32000 s`，但直接解包 12-bit 线性 RAW 实测仅比 `1/16000` 暗 `-0.70 EV`（有效约 `1/26,000 s`），精准命中 IMX451E 12-bit 最短 4H 行曝光物理底线（`36.75 µs ≈ 1/27,211 s`），会导致 `+0.23 EV` 虚标过曝；14-bit 下限更慢（`68.61 µs ≈ 1/14,575 s`）。故 Ver. `4.31` 实事求是标定为 **14-bit 封顶 `1/16000 s`、12-bit 精准 `1/25600 s`**。 |
| **机械快门突破 `1/8000 s` / 突破 `10 fps` / 闪光同步突破 `1/250 s`** | ❌ 物理不可突破（硬锁死） | 逆向核对 A7R V 原厂机械快门标定表（`BKID 0x02a60017` / `0x02a6001a`），机械帘幕物理行程耗时 `3.5–3.95 ms`，`1/250 s`（`4.26 ms`）同步速度与 `10 fps / 1/8000 s` 均是机械物理极限，固件中**代码级硬锁死**防损快门；电子快门闪光同步受 61MP ~`100 ms` 满读速度限制（原厂 `1/8 s`），同样无法硬破。 |
| **全画幅 61MP / 33MP `60 fps` 超高速连拍** | ❌ 物理带宽限制 | IMX451E 61MP 满读耗时 `100 ms`（14b）/ `50 ms`（12b），物理天花板仅 `10 / 18 fps`；APS-C 26MP 12b 约 `33 ms`（实战 `14–20 fps`）；仅 3×3 合并 `6.7MP`（`8.3 ms`）或裁切 4K 具备 60fps 硬件读出，无法通过软件变出 61MP 60fps。 |
| **0.5 秒预拍摄（Pre-Capture）** | ❌ 机身无底层队列 | 社区 `cjryrx/a7c2-precapture` 能在 A7C II 上解锁 0.8s 预拍摄是因为激活了索尼休眠的原厂 TimeShift 环形缓存队列（`0x4172/0x4173`）；二进制审计证实 A7R V 4.00 CP **不存在该休眠环形缓存状态机**，无法靠补丁开启。 |
| **机内免电脑自动屏幕校色** | ❌ 未实现 | 机身无内置色度计传感器，`屏幕校色`（`0x641`）需使用上游 14 轮实机标定的 [`dcal/DCAL.BIN`](dcal/DCAL.BIN) 或自行用校色仪生成后放 SD 根目录导入。 |

---

## 机内菜单入口速查表

| 菜单名称 | MID | 相机菜单路径 | 前置条件 / 强约束 | 输出路径 |
|---|---|---|---|---|
| **机内 Ultra HDR** | `0x63b` | `拍摄 → 颜色/色调`（自定义滤镜下方） | 需 `RAW+JPG`；与像素转换、对焦包围互斥 | `SD:/UHDR/` 或原位 `/DCIM/` |
| **多重曝光(叠图)** | `0x63e` | `拍摄 → 颜色/色调`（Ultra HDR 下方） | 需含 `JPG`；与像素转换、对焦包围互斥 | `SD:/MEXP/` |
| **旁轴亮线模式** | `0x63c` | `拍摄 → 图像质量/录制`（APS-C 下方） | 纯亮线/暗边随时可用；`+无损裁切` 需含 `JPG` | `SD:/CROP/` |
| **像素测光/色温表** | `0x63d` | `曝光/颜色 → 斑马线显示`（斑马线下方） | 无限制，随时可用 | EVF / LCD 实时叠加 |
| **智能景深合成** | `0x63f` | `拍摄 → 驱动模式` 列表底部 | 需「驱动模式 = 对焦包围」且格式含 `JPG` | `SD:/FSTACK/` 或相册直看 |
| **多帧高像素合成** | `0x640` | `拍摄 → 驱动模式` 列表底部 | 需开启「像素转换多重拍摄」（4 张或 16 张）；支持 4 张 61MP 色彩超采 / 8 张 1.2 亿 / 12 张 1.8 亿 / 16 张 2.4 亿 / 16 张 61MP 双超采 | `SD:/PXSHIFT/`（`RAW+JPG` 可相册直看） |
| **自定义快门 / 对焦音（静态）** | `0x64a / 0x637–63a` | `设置 → 声音选项`（静态档可见） | SD 根目录 `.R5S` 冷启动导入；`Hi/Hi+` 自动回退原厂高速快门音（`0x28b30e8`） | 机内扬声器实时播放 |
| **开始 / 停止录像音（视频）** | `0x645–648` | `设置 → 声音选项`（视频/S&Q 可见） | 上游门控 + `adf_sys_set_path` 唤醒，原厂视频音频关也能响（仅受静音控制） | 视频录影启停提示音 |
| **屏幕校色 (DCL3 v3)** | `0x641` | `设置 → 取景器/显示屏` 底部 | SD 根目录放置 864 B `DCL3 v3` `DCAL.BIN` 冷启动导入 | 仅校正 LCD，EVF 100% 原厂直通 |
| **半按高清取景 (`HD60`)** | `0x642` | `设置 → 取景器/显示屏`（屏幕校色下方） | 默认关；开启后半按对焦锁定 3×3 60fps 全相位高清取景（`3168×2112`） | 实时 EVF / LCD 消除半按变糊锯齿 |
| **RAW 色深模式 (14/12b)** | `0x643` | `拍摄 → 驱动模式` 列表底部 | `原厂自动` / `强制 14-bit`（电子快门 `≤ 1/16000`）/ `强制 12-bit`（提速、降果冻并自动解锁电子快门至 **`1/25600 s`**） | 实时控制 IMX451E ADC 位深与电子快门上限 |
| **电子连拍加速 (Hi++)** | `0x644` | `拍摄 → 驱动模式` 列表底部 | 仅放宽电子快门 Hi+ 软限速，机械/前帘硬锁 `≤10fps`；与 5 路堆栈合成互斥 | 电子快门 Hi+ 提速 |
| **信息与水平仪 (全界面)** | `0x446` | `设置 → 显示选项`（波形图显示下方） | 开/关切换，覆盖全部信息 / 无信息 / 直方图 / 波形图 4 路 DISP | EVF / LCD 全模式水平仪叠加 |
| **原生 17³ 3D-LUT / Log / PPLUT1–4** | `0x09b` / `0x1f5` / `0x43c` | `拍摄 → 图像质量(Log)` / `颜色(选择/管理LUT)` / `显示选项(显示LUT)` | SD `/PRIVATE/SONY/PRO/LUT/*.cube` 导入至 `User1–16`；支持自定义键与视频 Fn `0x1e9`/`0x429` | 硬件 VFX MLUT（Log 录灰片监看套 LUT / PPLUT1–4 烘焙） |
| **3 页滑动 Fn 菜单 & 网页配置台** | — | 拍摄按 `Fn` / `Fn 菜单设置` / 网页 `#fn` 配置台 | 左右滑动 LCD 或按 `Trash/C4` 切页（`1/3`~`3/3`）；SD 根目录放置 `FN3CFG.BIN` 冷启动自动导入（0 字节重置默认） | eMMC `FN3CFG.BIN` v3（照片/视频独立第 2 页，15 枚专属图标） |

---

## 系统架构与互斥管线

```mermaid
flowchart TB
    subgraph Camera["Sony A7R V (AP ARM64 + CP RTOS)"]
        UI["原生菜单 & 实时取景 GFX<br/>0x635..0x641 · 3页Fn · 强约束校验"]
        CP["CP 协处理器<br/>DCL3 v3 校色 · Bayer 测光 · 音频 · 3D LUT"]
        Shot["快门/曝光事件捕获<br/>非阻塞原子通知"]
        Worker["低优先级后台线程 (SCHED_OTHER)"]
        Mutex["四向自动互斥仲裁<br/>Ultra HDR / MEXP / 裁切 / 景深 / 2.4亿"]
        Badge["相册回放 Hook 0x23de6b8<br/>无锁 <1us · UHDR 精灵角标"]
    end

    UI --> Mutex
    CP -->|"共享内存快照"| UI
    Shot --> Worker
    Mutex --> Worker
    Worker -->|"Ultra HDR / 15MP Night"| SD1["SD:/UHDR/ + 3-Entry MPF"]
    Worker -->|"Focus Stack (<=4 FDs)"| SD2["SD:/FSTACK/"]
    Worker -->|"4/8/12/16-Shot Pixel Shift (<=3 FDs)"| SD3["SD:/PXSHIFT/ (61MP/120MP/180MP/240.8MP)"]
    Worker -->|"MEXP / Lossless DCT Crop"| SD4["SD:/MEXP/ · SD:/CROP/"]
    SD1 -->|"eMMC v2 索引"| Badge
```

---

## 快速编译与刷机教程（macOS Apple Silicon）

完整流程分为 **「环境与首次信任写入」→「源码编译 `BODYDATA.DAT`」→「SD 卡安全升级」** 三步。

### 第一步：准备刷写台与首次信任环境（使用 `ArakiW/a7r5-rea`）

> 若你的机身此前已写入过 `a7r5-rea` 的社区研究公钥（`research-public.pem`，SHA-256 `7f65b296...858a`），可直接跳到第二步。

```sh
# 1. 安装宿主机依赖
xcode-select --install
brew install uv llvm lld e2fsprogs libusb

# 2. 拉取配套刷写台（已包含纯原厂 4.00 Issue #4 修复）并初始化环境
git clone https://github.com/ArakiW/a7r5-rea.git
cd a7r5-rea
uv python install 3.14
A7R5_BUILD_PYTHON="$(uv python find 3.14)" sh scripts/bootstrap.sh
chmod 600 a7r5-dat-tool/keys/research-signing-private.pem

# 3. 相机设 USB=大容量存储(MSC) 连 Mac，原厂 4.00 机身仅首次执行信任写入：
.venv/bin/python -B scripts/trust_update/update_trust.py --engine kit
```

执行完成后请妥善保存 `a7r5-rea/.local/trust-update-*/cnflasha1.img` 原机备份！

### 第二步：从源码编译并签名 `BODYDATA.DAT`

1. 克隆本仓库与 AI Auto 供体依赖 [`Aestate/A7R5-Toolbox`](https://github.com/Aestate/A7R5-Toolbox)（放在同级目录即可，也可通过 `A7R5_TOOLBOX_CORE` 指定）：

```sh
cd ..
git clone https://github.com/ArakiW/sony-a7r5-custom-firmware.git
git clone https://github.com/Aestate/A7R5-Toolbox.git
cd sony-a7r5-custom-firmware
```

2. 一键解包合法获取的原厂 **A7R V 4.00 `BODYDATA.DAT`**（`754,525,608` 字节，SHA-256 `51e1176a...c2e2`）并自动校验生成 `inputs.json`（公私钥自动绑定 `../a7r5-rea/a7r5-dat-tool/keys/`）：

```sh
../a7r5-rea/.venv/bin/python -B firmware/r5/prepare_stock_inputs.py \
  --stock-dat /path/to/R5_4.00_BODYDATA.DAT \
  --keys-dir ../a7r5-rea/a7r5-dat-tool/keys \
  --output ../stock-400-inputs
```

> 若你使用自定义 RSA-2048 密钥或 Hearts-Ace 原公钥，编译前加上环境变量 `R5_PUBLIC_KEY_SHA256=<你的公钥SHA256>`（或 `R5_PUBLIC_KEY_SHA256=any`）即可，无需改源码。

3. 传入原厂 **A7CR 2.01 `BODYDATA.DAT`**（脚本会自动提取并缓存供体至 `--donor-cache`），执行一行完整编译、静态校验、加密、RSA 签名与独立明文回读验签：

```sh
# --version 须高于你机身当前版本（例如原厂 4.00 可用 4.11 或 4.80）
# 若在 Linux 或不同版本 clang 上编译导致组件哈希与锁文件略有差异，可追加 --allow-different-compiler
A7R5_TOOLBOX_CORE=../A7R5-Toolbox/core \
../a7r5-rea/.venv/bin/python -B firmware/r5/build.py \
  --inputs ../stock-400-inputs/inputs.json \
  --a7cr-dat /path/to/A7CR_2.01_BODYDATA.DAT \
  --donor-cache ../a7cr-201-donor \
  --version 4.39 \
  --output ../build-r5-out \
  --stage all
```

编译通过后，最终可直接刷机的升级包位于 `../build-r5-out/package/BODYDATA.DAT`（同时生成 `verification.json` 完整解密核验回执）。

### 第三步：安全拷入 Slot 1 SD 卡并升级

**⚠️ macOS 关键防坑**：千万不要直接用 Finder 拖进 SD 卡！Finder 会生成 `._BODYDATA.DAT` AppleDouble 隐藏文件，导致索尼相机误报 **「文件版本不正确」**。请用终端 `cp -X` 干净写入 **Slot 1** SD 卡根目录：

```sh
# 先用 diskutil list 确认你的 Slot 1 SD 卡挂载路径（示例为 /Volumes/UNTITLED）
rm -f /Volumes/UNTITLED/BODYDATA.DAT /Volumes/UNTITLED/._BODYDATA.DAT
cp -X ../build-r5-out/package/BODYDATA.DAT /Volumes/UNTITLED/BODYDATA.DAT
xattr -c /Volumes/UNTITLED/BODYDATA.DAT
sync && diskutil eject /Volumes/UNTITLED
```

将卡插入相机 **SLOT 1**，确认电量充足并取下竖拍手柄，进入：
`MENU → 设置 → 设置选项 → 版本 → 软件更新` 按屏幕提示确认，等待进度条走完自动重启即可。

> **降级版本号或异常救砖**：若此前刷过更高自定义版本号（例如想从 `4.54` 刷回 `4.11`）或遇到异常，请使用 [`ArakiW/a7r5-rea`](https://github.com/ArakiW/a7r5-rea) 中的 `a7r5-fastboot/` 配合 RP2040-Zero 魔改线触发 MODE5 强制升级即可无视版本号比较直接刷入。

---

## 离线主机自测（无需相机、无需外部样张）

仓库内置完整 ASan + UBSan 独立单元测试，克隆后在 macOS / Linux 宿主机即可直接验证核心算法与状态机：

```sh
# 1. 上游运行时 + CP 代际 + LensWB 校验
python3 -B firmware/r5/run_checks.py --output /tmp/r5-host-checks

# 2. 机内 Ultra HDR 引擎（未压缩/LJ92 RAW + 16:9 裁切 + 中途取消 0 泄漏 + 相册角标 + eMMC v2）
clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror \
  -DR5_UHDR_HOST_TEST -Ifirmware/r5/ap -Ifirmware/r5/ap/shared -Ifirmware/r5/common \
  firmware/r5/tests/test_ultrahdr.c firmware/r5/ap/shared/r5_uhdr_engine.c firmware/r5/ap/r5_uhdr_runtime.c \
  -lm -o /tmp/test_ultrahdr && /tmp/test_ultrahdr

# 3. 松下风专业工具（像素测光/灰卡色温 Bayer 四相位 + 多重曝光 RGBA4444 预览）
clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror \
  -DR5_PRO_HOST_TEST -DR5_UHDR_HOST_TEST -Ifirmware/r5/ap -Ifirmware/r5/ap/shared -Ifirmware/r5/common \
  firmware/r5/tests/test_pro_tools.c firmware/r5/ap/r5_pro_tools.c firmware/r5/ap/shared/r5_uhdr_engine.c \
  -lm -o /tmp/test_pro_tools && /tmp/test_pro_tools

# 4. 自定义对焦合焦音 + CP 单页音频增益 + 调度防冲突单测
clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror \
  -DR5SS_COMPLETION_HOST -DR5SS_GAIN_HOST -DR5SS_SNAPSHOT_HOST \
  -Ifirmware/r5/ap -Ifirmware/r5/ap/shared -Ifirmware/r5/build_support/cp_aux -Ifirmware/r5/common \
  firmware/r5/tests/test_focus_sound.c firmware/r5/build_support/cp_aux/r5_sound_completion.c \
  firmware/r5/build_support/cp_aux/r5_sound_gain.c firmware/r5/build_support/cp_aux/r5_sound_snapshot.c \
  firmware/r5/ap/shared/r5_shutter_backend_native.c firmware/r5/ap/shared/r5_shutter_bridge_native.c \
  firmware/r5/ap/shared/r5_shutter_scheduler.c firmware/r5/ap/shared/r5_shutter_ap.c \
  firmware/r5/ap/shared/r5_sound_menu437.c firmware/r5/ap/shared/r5sound_catalog.c \
  firmware/r5/ap/shared/r5sound_package.c firmware/r5/ap/shared/r5sound_integrity.c \
  -o /tmp/test_focus_sound && /tmp/test_focus_sound
```

---

## 核心新增源码索引

| 路径 | 功能说明 |
|---|---|
| [`firmware/r5/ap/shared/r5_uhdr_engine.h`](firmware/r5/ap/shared/r5_uhdr_engine.h) / [`.c`](firmware/r5/ap/shared/r5_uhdr_engine.c) | 零依赖 ISO 21496-1 Ultra HDR、15MP 3-Scale NLM 夜景 HDR、3-Entry MPF 与无损 DCT 裁切引擎 |
| [`firmware/r5/ap/r5_uhdr_runtime.h`](firmware/r5/ap/r5_uhdr_runtime.h) / [`.c`](firmware/r5/ap/r5_uhdr_runtime.c) | 菜单 `0x63b`、低优先级后台线程、四向互斥中心、eMMC v2 持久化与无锁角标索引 |
| [`firmware/r5/ap/shared/r5_uhdr_badge.S`](firmware/r5/ap/shared/r5_uhdr_badge.S) | 相册原生 `UHDR` 精灵角标 16 指令 ARM64 Hook（`0x23de6b8`） |
| [`firmware/r5/ap/shared/r5_stack_engine.h`](firmware/r5/ap/shared/r5_stack_engine.h) / [`.inc`](firmware/r5/ap/shared/r5_stack_engine.inc) | 智能景深合成（拉普拉斯金字塔 + 缩略图对齐）与 4/16 张 2.4 亿像素流式条带合成引擎 |
| [`firmware/r5/ap/r5_stack_runtime.h`](firmware/r5/ap/r5_stack_runtime.h) / [`.c`](firmware/r5/ap/r5_stack_runtime.c) | 菜单 `0x63f` / `0x640`、原生驱动/像素转换强约束读数、批处理状态机与日志 |
| [`firmware/r5/ap/r5_pro_tools.h`](firmware/r5/ap/r5_pro_tools.h) / [`.c`](firmware/r5/ap/r5_pro_tools.c) | 旁轴亮线与无损裁切（`0x63c`）、像素测光与灰卡色温表（`0x63d`）、多重曝光鬼影叠图（`0x63e`） |
| [`firmware/r5/ap/shared/r5_sound_menu437.c`](firmware/r5/ap/shared/r5_sound_menu437.c) · [`r5sound_runtime.c`](firmware/r5/ap/shared/r5sound_runtime.c) | 自定义对焦合焦音（`0x639` / `0x63a`）、独立音量与连拍防爆音状态机 |
| [`firmware/r5/ap/r5_fn_pages.h`](firmware/r5/ap/r5_fn_pages.h) / [`.c`](firmware/r5/ap/r5_fn_pages.c) | 3 页 36 槽 Fn 菜单、`FN3CFG.BIN` v3 编解码与冷启动 SD 自动导入、71 静态 / 61 视频原生槽位白名单 |
| [`firmware/r5/build_support/resources/fn_custom_icons.py`](firmware/r5/build_support/resources/fn_custom_icons.py) | 17 枚自定义功能 `70×60` RGBA4444 Fn 图标生成器（`0x02001E70..0x02001E85`，含 `HD60`、`REC▶`、`REC■`） |
| [`docs/resource-library/`](docs/resource-library/README.md) | 滤镜 / 快门声 / 3 页 36 槽 Fn 菜单可视化网页配置台（`fn-codec.mjs`、`src/fn-config.jsx`） |
| [`firmware/r5/tests/`](firmware/r5/tests/) | `test_ultrahdr.c`、`test_pro_tools.c`、`test_focus_sound.c`、`fn_pages.c` 全量离线 ASan/UBSan 单测 |

---

## 致谢与许可

- 上游固件源码基线：[`Hearts-Ace/sony-a7r5-custom-firmware`](https://github.com/Hearts-Ace/sony-a7r5-custom-firmware)
- 配套刷写台与救砖工程：[`ArakiW/a7r5-rea`](https://github.com/ArakiW/a7r5-rea)（派生自 [`Liwenru88/a7r5-rea`](https://github.com/Liwenru88/a7r5-rea)）
- 独立 Ultra HDR 专题文档仓库：[`ArakiW/a7r5-ultrahdr`](https://github.com/ArakiW/a7r5-ultrahdr)
- 社区先驱与参考：[`Erlla/sony-a7m4-custom-firmware`](https://github.com/Erlla/sony-a7m4-custom-firmware)、[`Aestate/A7R5-Toolbox`](https://github.com/Aestate/A7R5-Toolbox)、[`DavidBuchanan314/ILCE-7M4-RE`](https://github.com/DavidBuchanan314/ILCE-7M4-RE)、[`ma1co/Sony-PMCA-RE`](https://github.com/ma1co/Sony-PMCA-RE)
- 许可协议与使用边界：遵循 [`LICENSE`](LICENSE) 与 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。
