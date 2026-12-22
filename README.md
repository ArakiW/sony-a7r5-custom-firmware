# Sony A7R V (ILCE-7RM5) 魔改增强固件（Pro Computational Suite）

[![Ko-fi](https://img.shields.io/badge/Ko--fi-请我喝冰可乐%20%7C%20Buy%20me%20a%20Cold%20Cola-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white)](https://ko-fi.com/arakiw)

**简体中文** | [English](README_EN.md) | [Upstream README](README_UPSTREAM.md)

基于 [`Hearts-Ace/sony-a7r5-custom-firmware`](https://github.com/Hearts-Ace/sony-a7r5-custom-firmware)（`4.80` 稳定基线 `fb34968`）深度扩展的 **Sony A7R V（ILCE-7RM5）全功能机内计算摄影与专业辅助固件源码工程**。在完整保留上游 30 槽自定义滤镜、FL2/FL3、A7CR 2.01 AI Auto 主体识别、波形图 V2 与副厂镜头白平衡校准的基础上，实机验收并集成 **机内 ISO 21496-1 Ultra HDR + 手机级 15MP 夜景纯净 HDR + 相册原生 `UHDR` 角标**、**独立智能景深合成**、**4/16 张 2.4 亿像素转换机内流式直出**、**松下风三件套（旁轴亮线与无损裁切 / 像素测光与色温表 / 多重曝光实时叠图）**、**自定义对焦合焦音（AF-S/AF-C）与独立音量** 以及 **双层强约束四向互斥系统**。

配套刷写台、纯原厂 4.00 信任环境写入（含 Issue #4 修复）与 RP2040-Zero 救砖/降级工具见：**[`ArakiW/a7r5-rea`](https://github.com/ArakiW/a7r5-rea)**。

> **免责声明**：本仓库**仅包含开源固件补丁源码、构建脚本、主机离线测试、公开滤镜/音效资源与文档**，**不包含任何索尼原厂固件二进制（`BODYDATA.DAT`、`appFw.so`、`cpapp-b.bin`、`nflasha*`）、签名私钥、机身分区备份或个人数据**。编译所需的原厂 A7R V `4.00` 与 A7CR `2.01` 升级包须由用户自行合法获取。固件编译、刷写与分区操作存在硬件风险，请务必在电池满电条件下严格遵循教程并自行承担风险。上游原项目说明见 [README_UPSTREAM.md](README_UPSTREAM.md)。

![Camera](https://img.shields.io/badge/camera-Sony%20A7R%20V%20(ILCE--7RM5)-blue)
![Base](https://img.shields.io/badge/base-Hearts--Ace%204.80%20%2F%20Stock%204.00-orange)
![UltraHDR](https://img.shields.io/badge/Ultra%20HDR-ISO%2021496--1%20%2B%2015MP%20Night-brightgreen)
![PixelShift](https://img.shields.io/badge/Pixel%20Shift-240.8MP%20In--Camera-blueviolet)
![Status](https://img.shields.io/badge/status-Hardware%20Verified-brightgreen)
![Repo](https://img.shields.io/badge/repo-source%20only-brightgreen)

---

## 核心特性一览

| 功能特性 | 状态与说明 |
|---|---|
| **① 机内 ISO 21496-1 Ultra HDR + 15MP 夜景纯净 HDR + 相册原生 `UHDR` 角标** | ✅ 纯 C 零外部依赖引擎（[`r5_uhdr_engine.c`](firmware/r5/ap/shared/r5_uhdr_engine.c)、[`r5_uhdr_runtime.c`](firmware/r5/ap/r5_uhdr_runtime.c)），支持全 14-bit 未压缩 / 无损压缩（LJ92）/ 有损 ARW2 与任意画幅裁切，低优先级后台 `SCHED_OTHER` 线程运行，不卡拍摄、不卡滤镜：<br>• **夜景纯净 HDR（15MP）**：纯暗部多尺度 3-Scale NLM 降噪叠加手机级动态影调提亮，暗部干净通透且明处文字/边缘保持锐利不发糊<br>• **快速高光（61MP）**：提供 `+1.5 / +2 / +3 档`（无损写入 `SD:/UHDR/`）及 `原位覆盖+2档`（直传 Creators' App 点亮手机 HDR 相册）<br>• **严格 3-Entry MPF**：保留索尼原厂 `1616×1080` 内嵌预览图字节不变，Apple Photos（iOS/macOS）、Android / Chrome、Windows HDR 全平台自动点亮<br>• **相册原生 `UHDR` 角标**：ARM64 16 指令 Hook `0x23de6b8`（[`r5_uhdr_badge.S`](firmware/r5/ap/shared/r5_uhdr_badge.S)）复用静态 HDR 图标位渲染 54×34 索尼风格 `UHDR` 精灵图（`0x02001e9f`），绝不干扰原生 HLG 照片，UI 线程无锁 `< 1 µs` 查询 + eMMC v2 掉电持久化 |
| **② 独立计算摄影堆栈套件：智能景深合成 + 2.4 亿像素转换机内直出** | ✅ 独立引擎（[`r5_stack_engine.inc`](firmware/r5/ap/shared/r5_stack_engine.inc)、[`r5_stack_runtime.c`](firmware/r5/ap/r5_stack_runtime.c)），直接挂在 `驱动模式` 菜单底部，即开即用：<br>• **智能景深合成（`0x63f`）**：配合原厂「对焦包围」连拍，停手 `1.6s` 自动极速合成；提供 `15MP 极速(存FSTACK)`、`61MP 高清(存FSTACK)`、`15MP 极速(相册直看)` 三档；采用 EXIF IFD1 缩略图 300× 加速特征对齐 + 4:3 黑边剔除、蝴蝶 4×4 IDCT、Y 通道 3 层 / 4:2:0 CbCr 2 层拉普拉斯金字塔与 AAN FDCT，`FSTACK_KEEP_OPEN = 4` 防句柄溢出<br>• **2.4 亿高像素合成（`0x640`）**：配合原厂「像素转换多重拍摄」（4 张 61MP 无马赛克 / 16 张 240.8MP `19008×12672`），提供 `2.4亿JPG+61MP预览`（相册可回看 61MP 预览图）、`仅2.4亿高清JPG`、`61MP超采样(相册看)` 三档；内置双因子防鬼影、32 行流式条带单文件句柄顺序读取（全程峰值 `≤ 3 FD`，完美适配 Sony RTOS `Fsys_Open` 句柄上限）与 64 KiB 分块读取，4 张/16 张均无条纹、不爆内存 |
| **③ 松下风专业辅助三件套（旁轴亮线 / 像素测光色温表 / 多重曝光叠图）** | ✅ 深度整合进实时取景 GFX 管线（[`r5_pro_tools.c`](firmware/r5/ap/r5_pro_tools.c)、[`ui_draw.c`](firmware/r5/ap/shared/ui_draw.c)）：<br>• **旁轴亮线模式（`0x63c`）**：全画幅取景叠 `1.25x / 1.5x / 2.0x` 亮线框或半透明暗边遮罩（实现旁轴框外留白预判），并支持附加 **无损 DCT 裁切直出**（`38MP / 26MP / 15MP`，免重新解码压缩）<br>• **像素测光/色温表（`0x63d`）**：取景中心十字实时测算亮度 `IRE%` 与 CP 原始 Bayer RGB 灰卡色温（`K`）及白平衡 `A/B · G/M` 偏移档位<br>• **多重曝光（叠图）（`0x63e`）**：拍完第 1 张后在取景器叠加 50% 半透明鬼影图辅助构图，拍完第 2 张机内合成至 `SD:/MEXP/`，支持 **平均 / 变亮 (Lighten) / 滤色 (Screen) / 加法 (Additive)** 4 种混合模式 |
| **④ 自定义对焦合焦音（AF-S / AF-C）+ 独立音量 + 连拍防爆音修复** | ✅ 在声音选项新增 **`自定义对焦音`（`0x639`）** 与 **`自定义对焦音量`（`0x63a`，10%–100%）**，与自定义快门声共用 SD 根目录 `.R5S` 音频库：<br>• CP 侧单页常驻槽位安全隔离，快门声与对焦声互不踩踏<br>• 修复高频连切声音丢音与 16 张高速连拍尾张偶发爆音问题（[`r5_shutter_scheduler.c`](firmware/r5/ap/shared/r5_shutter_scheduler.c)、[`r5_sound_gain.c`](firmware/r5/build_support/cp_aux/r5_sound_gain.c)） |
| **⑤ 双层强约束与四向自动互斥系统** | ✅ 底层只读读取机身原生设置（驱动模式 / 像素转换 / 文件格式），避免误组合导致写卡异常或算力冲突：<br>• **前置强校验**：未满足格式或驱动模式要求时对应菜单项自动灰显锁定，帮助栏精确提示缺少的前置开关<br>• **四向自动互斥**：开启任一机内合成模块（Ultra HDR / 多重曝光 / 旁轴无损裁切 / 智能景深 / 2.4 亿高像素）时，自动关闭其余冲突合成模块（纯亮线取景框、测光表、声音、滤镜不受限制） |
| **⑥ 3 页 36 槽触控滑动 Fn 菜单 + 16 枚专属图标 + 网页配置台（Ver. 4.18）** | ✅ 原生 Fn 菜单由 12 槽扩展至 **3 页 × 12 槽 = 36 槽**（[`r5_fn_pages.c`](firmware/r5/ap/r5_fn_pages.c)），并配套 **16 枚专属自定义像素图标** 与 **网页可视化配置台**：<br>• **照片/视频独立第 2 页 + 冷启动 SD 自动导入（`FN3CFG.BIN` v3）**：静态第 2 页预置计算摄影 + `RAW 色深`/`电子连拍加速`，视频第 2 页预置 `3:2 Open Gate`、`反挤压显示`、`显示 LUT`（`0x429`）、`选择 LUT`（`0x1e9`）、`图片配置文件` 与波形/测光；配套网页配置台（[`docs/resource-library/`](docs/resource-library/README.md) `#fn` 标签）支持拖拽排列静态/视频共 **72 槽**（含可选「第 1 页覆盖」开关与 0 字节重置），一键下载 `320 B` `FN3CFG.BIN` 放 SD 根目录冷启动自动导入<br>• **16 枚专属 70×60 Fn 图标（`0x02001E70..0x02001E7F`）**：覆盖全部 16 项自定义菜单（新增 `OG32`、`RAW 14/12`、`Hi++`、`ANAM`），彻底告别重复占位图标<br>• **触控左右滑动翻页 + 防误触 + `Trash/C4` 物理键翻页**：底栏控件 `[25]` 原厂字体显示 `Fn 1/3`~`Fn 3/3`（录像自动保留 `REC`），自定义画幅遮幅沿 Fn 底栏上沿裁切不遮挡提示 |
| **⑦ Cinema Line 电影机视频套件（Big 6 / 3:2 Open Gate & 真原生 2.35:1 宽银幕 / 原生 17³ 3D-LUT / 反挤压 · Ver. 4.19）** | ✅ 一键解锁五项旗舰级电影机视频功能：<br>• **Cinema Line `Big 6` 主屏**：原厂 3 字节解锁（`0x3efef62/63/67`）<br>• **原生 17³ 硬件 3D-LUT（VFX MLUT）**：完整解锁 `Log 拍摄（Flexible ISO）`、`色域`、`内嵌 LUT（MP4 SONYBCUB/ELUT）`、`选择 LUT（0x1f5）`、`显示 LUT（0x43c）`、`管理用户 LUT（User1–16）`、`PPLUT1–4` 及视频 Fn `0x1e9`/`0x429`，冷启动自动创建 `/usr/data/lut/AAA`；CP 激活 Task `171` + DMAC-5 + 124 B 非均匀采样网格 DMA，VSYNC 严格实现 `Out0` 录纯 S-Log3、`Out1..3` 监看套 LUT；随仓附带标准 ARRI/Atomos S-Log3 17³ 硬件伪色 LUT（[`SLOG3_FalseColor_ARRI.cube`](firmware/r5/luts/SLOG3_FalseColor_ARRI.cube)）<br>• **机内原生视频画幅（`0x642`，非遮罩）**：三档动态切换 **`关（原厂 16:9 3840×2160）`** / **`3:2 片门全开（3840×2560，全幅 24/25/30p）`** / **`2.35:1 真原生宽银幕（3840×1632，全幅与 S35 24/25/30/50/60p，XAVC HS/S/S-I 全格式）`**。其中 `2.35:1` 保持 100% 原厂传感器与读出表（零传感器风险），通过原生 `CalcRC`（`0x4b631e`）注入 `40:17` 实现录影+取景统一 1:1 方形像素居中裁切 + LCD/EVF 对焦/追踪框全自动适配 + 波形图 V2 `2.39:1` 比例，并配套 Clip XML `VideoLayout`（`3:2` / `2.35:1`）元数据直写<br>• **统一 9 档反挤压显示（`0x645`）**：原生 op-`0x147` 钩子（`0x352318c`）支持 `关/3:2`、`2:1`、`2.25:1`、`2.4:1`、`2.55:1`、`1.33V/1.5V/1.6V/1.7V`，动态自适应 16:9、3:2 Open Gate 与 2.35:1 宽银幕（零 `/proc/self/mem`）<br>• **FL3 Profile 48 Gamma 高光表搬迁修复**：同步上游 Hearts-Ace 4.83 将 FL3 Gamma 槽位 [6] 搬迁至 `SOUND+0xdc0`（`0x01a3adc0`），彻底消除 `af_port` 跳板踩踏高光段问题<br>• *归属致谢：Open Gate / Big 6 / De-Squeeze / Clip XML 机制基于 Arcane Lantern & `lynchseattle`（GPL-3.0-only + §7 NOTICE）；VFX MLUT 基于 `xcsilent/a7iv-video-extensions`（Apache-2.0）；FL3 Gamma 修复同步 Hearts-Ace 4.83* |
| **⑧ RAW 色深可选（14/12-bit）+ 电子连拍加速（Ver. 4.18）** | ✅ 挂在 `拍摄 → 驱动模式` 底部，与 5 路静态计算堆栈严格互斥：<br>• **RAW 色深模式（`0x643`）**：`原厂自动` / `强制 14-bit` / `强制 12-bit（提速降果冻）`（Hook `0x00b05850`）<br>• **电子连拍加速（`0x644`）**：`关（原厂限速）` / `开（电子 Hi+ 解限）`（Hook `0x00ae9890`）— 解除电子快门 Hi+ 软限速（APS-C 26MP 12b 封顶 40ms / 14b 71ms，全画幅 12b 封顶 60ms），**机械快门与电子前帘快门（EFCS）硬锁 `≥ 100 ms`（`≤ 10 fps`）保护机械帘幕** |
| **⑨ DCL2 v2 LCD 硬件屏幕校色（`0x641` · Ver. 4.14）** | ✅ 移植上游 14 轮实机闭环标定（`ΔE₀₀ = 0.70`）的 `DCL2 v2` 硬件显示校色管线（[`r5_dcal.c`](firmware/r5/ap/r5_dcal.c)、[`wfm2_cp.c`](firmware/r5/waveform/source/wfm2_cp.c)）：<br>• `设置 → 取景器/显示屏` 底部新增 **`屏幕校色`（`0x641`）**，冷启动导入 SD 根目录 800 B [`dcal/DCAL.BIN`](dcal/DCAL.BIN) 并支持开/关实时切换<br>• 6 路 VPH P1 硬件钩子（RGB Gain / 3×3 MTX2 / 49×3 Gamma / 4 象限 YCbCr 色度 / 非线性增强）+ ILI7807 MIPI DSI `0x55` 覆盖；EVF 100% 原厂直通且完整保留像素测光表 |
| **⑩ 完整继承上游 Hearts-Ace 4.80 全部能力** | ✅ 100% 保留上游基线：<br>• 30 槽自定义滤镜（`R5NATIVE.BIN`）+ FL2/FL3 + Fn 24 槽跨版本保持、实时曝光波形图 V2 + 直方图水平线、6 档自定义画幅与四构图网格横竖屏跟随、A7CR 2.01 AI Auto 自动主体识别、LA-EA5 与副厂镜头 AF 过滤解除、分镜头白平衡校准（`LENSWB.BIN`） |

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
| **自定义对焦音 / 音量** | `0x639` / `0x63a` | `设置 → 声音选项` 底部 | SD 根目录放置 `.R5S` 音频冷启动导入 | 机内扬声器实时播放 |
| **屏幕校色 (DCL2 v2)** | `0x641` | `设置 → 取景器/显示屏` 底部 | SD 根目录放置 800 B `DCAL.BIN` 冷启动导入 | 仅校正 LCD，EVF 100% 原厂直通 |
| **视频原生画幅 (3:2 / 2.35:1)** | `0x642` | `设置 → 显示选项` 底部（波形图/水平线下方） | `3:2` 限全幅 4K 24/25/30p；`2.35:1` 支持全幅/S35 4K 24–60p（均须关代理，XAVC HS/S/S-I） | 原生 `3840×2560` / `3840×1632` MP4 + Clip XML + 波形图适配 |
| **反挤压显示 (9 档)** | `0x645` | `设置 → 显示选项` 底部（Open Gate 下方） | 电影模式 LCD 生效，自动适配 16:9 与 3:2 Open Gate | 实时 op-`0x147` 预览反挤压 |
| **RAW 色深模式 (14/12b)** | `0x643` | `拍摄 → 驱动模式` 列表底部 | 手动控制原厂自动 / 强制 14-bit / 强制 12-bit（提速降果冻） | 实时控制 IMX451E ADC 位深 |
| **电子连拍加速 (Hi++)** | `0x644` | `拍摄 → 驱动模式` 列表底部 | 仅放宽电子快门 Hi+ 软限速，机械/前帘硬锁 `≤10fps`；与 5 路堆栈合成互斥 | 电子快门 Hi+ 提速 |
| **原生 17³ 3D-LUT / Log / PPLUT1–4** | `0x09b` / `0x1f5` / `0x43c` | `拍摄 → 图像质量(Log)` / `颜色(选择/管理LUT)` / `显示选项(显示LUT)` | SD `/PRIVATE/SONY/PRO/LUT/*.cube` 导入至 `User1–16`；支持自定义键与视频 Fn `0x1e9`/`0x429` | 硬件 VFX MLUT（Log 录灰片监看套 LUT / PPLUT1–4 烘焙） |
| **3 页滑动 Fn 菜单 & 网页配置台** | — | 拍摄按 `Fn` / `Fn 菜单设置` / 网页 `#fn` 配置台 | 左右滑动 LCD 或按 `Trash/C4` 切页（`1/3`~`3/3`）；SD 根目录放置 `FN3CFG.BIN` 冷启动自动导入（0 字节重置默认） | eMMC `FN3CFG.BIN` v3（照片/视频独立第 2 页，16 枚专属图标） |

---

## 系统架构与互斥管线

```mermaid
flowchart TB
    subgraph Camera["Sony A7R V (AP ARM64 + CP RTOS)"]
        UI["原生菜单 & 实时取景 GFX<br/>0x635..0x641 · 3页Fn · 强约束校验"]
        CP["CP 协处理器<br/>DCL2 v2 校色 · Bayer 测光 · 音频 · 3D LUT"]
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
  --version 4.11 \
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
| [`firmware/r5/build_support/resources/fn_custom_icons.py`](firmware/r5/build_support/resources/fn_custom_icons.py) | 12 枚自定义功能 `70×60` RGBA4444 Fn 图标生成器（`0x02001E70..0x02001E7B`） |
| [`docs/resource-library/`](docs/resource-library/README.md) | 滤镜 / 快门声 / 3 页 36 槽 Fn 菜单可视化网页配置台（`fn-codec.mjs`、`src/fn-config.jsx`） |
| [`firmware/r5/tests/`](firmware/r5/tests/) | `test_ultrahdr.c`、`test_pro_tools.c`、`test_focus_sound.c`、`fn_pages.c` 全量离线 ASan/UBSan 单测 |

---

## 致谢与许可

- 上游固件源码基线：[`Hearts-Ace/sony-a7r5-custom-firmware`](https://github.com/Hearts-Ace/sony-a7r5-custom-firmware)
- 配套刷写台与救砖工程：[`ArakiW/a7r5-rea`](https://github.com/ArakiW/a7r5-rea)（派生自 [`Liwenru88/a7r5-rea`](https://github.com/Liwenru88/a7r5-rea)）
- 独立 Ultra HDR 专题文档仓库：[`ArakiW/a7r5-ultrahdr`](https://github.com/ArakiW/a7r5-ultrahdr)
- 社区先驱与参考：[`Erlla/sony-a7m4-custom-firmware`](https://github.com/Erlla/sony-a7m4-custom-firmware)、[`Aestate/A7R5-Toolbox`](https://github.com/Aestate/A7R5-Toolbox)、[`DavidBuchanan314/ILCE-7M4-RE`](https://github.com/DavidBuchanan314/ILCE-7M4-RE)、[`ma1co/Sony-PMCA-RE`](https://github.com/ma1co/Sony-PMCA-RE)
- 许可协议与使用边界：遵循 [`LICENSE`](LICENSE) 与 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。
