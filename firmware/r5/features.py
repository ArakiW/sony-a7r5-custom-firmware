#!/usr/bin/env python3
"""Canonical modular feature graph, dependency/conflict resolver & thermal budget engine.

Single source of truth shared by:
  - firmware/r5/build.py (AP, CP, Waveform, AI Auto, MPR, Partitions, Package)
  - A7R5 Studio Workbench Desktop App (macOS & Windows)
"""
from __future__ import annotations
from pathlib import Path
import argparse
import json
import sys

ALL_FEATURE_ORDER = (
    'core_base',
    'ai_auto_af',
    'third_party_lens_unlock',
    'lens_wb_cal',
    's1_hires_hd60',
    'dcal_lcd',
    'cinema_mlut',
    'waveform_v2',
    'spot_meter',
    'ultra_hdr',
    'focus_stack',
    'pixel_shift_240m',
    'rangefinder_crop',
    'multi_exposure',
    'eshutter_burst_raw',
    'custom_audio_4ch',
    'fn_3pages',
    'localsend_wifi',
    'qol_unlocks',
)

FEATURE_CATALOG = [
    {
        'id': 'core_base',
        'category': 'core',
        'category_zh': '核心基座',
        'category_en': 'Core Base',
        'name_zh': '自定义固件核心基座（30槽滤镜 · FL2/FL3自愈 · 8画幅 · 冷核休眠）',
        'name_en': 'Core Firmware Base (30-Slot Filters · FL2/FL3 Auto-Heal · 8 Aspects · Cold Core)',
        'short_zh': '核心基座',
        'summary_zh': '提供安全 AP/CP 扩展装载区、1 Hz Futex 冰凉待机框架、30 槽自定义滤镜 (0x635)、FL2/FL3 免线自愈与 8 种自定义画幅（含 5:4 / XPan）。所有模块依附于此基座运行。',
        'required': True,
        'default_enabled': True,
        'requires': [],
        'coupled_with': [],
        'coupled_note_zh': '内置 30 槽滤镜 + FL2/FL3 内存自愈 + 8 档画幅裁切，不可单独拆离。',
        'conflicts_runtime': [],
        'synergy_with': [],
        'mids': ['0x635'],
        'sd_assets': ['R5NATIVE.BIN'],
        'external_inputs': ['stock_r5_400'],
        'idle_mw': 2,
        'active_mw': 10,
        'heat_tier': 0,
        'bg_threads': 1,
        'cp_hooks': 6,
        'rx_kb': 68,
        'power_note_zh': '1 Hz Futex 深度睡眠 + 零空闲扫卡，静态待机几乎零额外功耗。',
    },
    {
        'id': 'ai_auto_af',
        'category': 'optics',
        'category_zh': '对焦与画质',
        'category_en': 'AF & Optics',
        'name_zh': 'A7CR AI Auto 自动主体识别 + ADAM KP14/15 + LA-EA5 增强',
        'name_en': 'A7CR AI Auto Subject Recognition + ADAM KP14/15 + LA-EA5 AF',
        'short_zh': 'AI Auto 对焦',
        'summary_zh': '移植 A7CR 2.01 自动主体分类字典、NPU 识别管线（人/动物/鸟/昆虫/车/机自动切换）及上游 4.85 ADAM KP14/15 关键点与仿射矩阵修复；100% 自包含配方，不再依赖外部 A7R5-Toolbox，同时放宽 LA-EA5 视频对焦限制。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '构建时强制依赖原厂 A7CR 2.01 BODYDATA.DAT 供体；关闭后仅需单份 A7R V 4.00 原厂固件即可编译。',
        'conflicts_runtime': [],
        'synergy_with': ['s1_hires_hd60'],
        'mids': [],
        'sd_assets': [],
        'external_inputs': ['a7cr_201'],
        'idle_mw': 0,
        'active_mw': 45,
        'heat_tier': 1,
        'bg_threads': 0,
        'cp_hooks': 5,
        'rx_kb': 18,
        'power_note_zh': '仅在识别对象设为 Auto 时触发原生 AI 协处理器多类分类，待机 0 额外功耗。',
    },
    {
        'id': 'third_party_lens_unlock',
        'category': 'optics',
        'category_zh': '对焦与画质',
        'category_en': 'AF & Optics',
        'name_zh': '副厂 E 口镜头协议全放行（4B 静态解锁）',
        'name_en': 'Third-Party E-Mount Lens Protocol Unlock',
        'short_zh': '副厂头放行',
        'summary_zh': '解除 CP 侧 12 处 model_id >= 0xC000 副厂镜头协议与命令掩码过滤，保留镜头自身上报能力位图。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '纯 4 字节静态常量指令补丁，不引入任何额外代码段或后台任务。',
        'conflicts_runtime': [],
        'synergy_with': ['lens_wb_cal', 'eshutter_burst_raw'],
        'mids': [],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 0,
        'active_mw': 0,
        'heat_tier': 0,
        'bg_threads': 0,
        'cp_hooks': 1,
        'rx_kb': 0,
        'power_note_zh': '纯静态指令替换，0 mW 耗电、0 发热，推荐常开。',
    },
    {
        'id': 'lens_wb_cal',
        'category': 'optics',
        'category_zh': '对焦与画质',
        'category_en': 'AF & Optics',
        'name_zh': '副厂分镜头白平衡矫正（热插拔自动恢复）',
        'name_en': 'Per-Lens White Balance Calibration (LENSWB.BIN)',
        'short_zh': '副厂矫正',
        'summary_zh': '在「镜头补偿 → 失真补偿」下方加入副厂矫正 (0x638)，冷启动导入 SD:/LENSWB.BIN，换回已标定副厂镜头自动恢复色偏校正。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '需在 SD 卡根目录提供 LENSWB.BIN 校准档才能生效；不插卡时自动静默待命。',
        'conflicts_runtime': [],
        'synergy_with': ['third_party_lens_unlock'],
        'mids': ['0x638'],
        'sd_assets': ['LENSWB.BIN'],
        'external_inputs': [],
        'idle_mw': 2,
        'active_mw': 5,
        'heat_tier': 0,
        'bg_threads': 0,
        'cp_hooks': 2,
        'rx_kb': 12,
        'power_note_zh': '仅在换镜头事件发生时同步 1 次白平衡增益，几乎零功耗。',
    },
    {
        'id': 's1_hires_hd60',
        'category': 'optics',
        'category_zh': '对焦与画质',
        'category_en': 'AF & Optics',
        'name_zh': '半按高清取景 HD60（3×3 合并 60fps 全相位）',
        'name_en': 'Half-Press Hi-Res Live View (HD60)',
        'short_zh': '半按高清 HD60',
        'summary_zh': '彻底消除 A7R V 半按快门 (S1) 瞬间 EVF/LCD 垂直跳行变糊与锯齿，锁定 3×3 合并 60fps 全相位高清取景 (0x642)。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '挂在「设置 → 取景器/显示屏」，默认关闭，开启后仅在半按 S1 对焦瞬间切换读出模式。',
        'conflicts_runtime': [],
        'synergy_with': ['ai_auto_af'],
        'mids': ['0x642'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 0,
        'active_mw': 55,
        'heat_tier': 1,
        'bg_threads': 0,
        'cp_hooks': 2,
        'rx_kb': 6,
        'power_note_zh': '待机 0 耗电；持续半按追焦时传感器采用 3×3 合并 60fps 读出，略高于原厂低分跳行。',
    },
    {
        'id': 'dcal_lcd',
        'category': 'optics',
        'category_zh': '对焦与画质',
        'category_en': 'AF & Optics',
        'name_zh': 'DCL3 v3 屏幕硬件校色（仅校 LCD · EVF 原厂直通）',
        'name_en': 'DCL3 v3 LCD Hardware Calibration (DCAL.BIN)',
        'short_zh': '屏幕校色',
        'summary_zh': '通过 12 路 VPH P1 硬件色彩管线（含 CABC 旁路/自定义、YCC2RGB BT.601 还原、CHROMA4Q/ENH8/MTX2/Gamma）校色 LCD（实测 ΔE₀₀ = 0.40），EVF 100% 保持原厂直通。冷启动自动导入 SD:/DCAL.BIN。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '需在 SD 根目录放入新版 864 B 的 DCL3 v3 DCAL.BIN 标定文件（不兼容旧 800 B DCL2，刷写台支持一键写入）。',
        'conflicts_runtime': [],
        'synergy_with': [],
        'mids': ['0x641'],
        'sd_assets': ['DCAL.BIN'],
        'external_inputs': [],
        'idle_mw': 0,
        'active_mw': 12,
        'heat_tier': 0,
        'bg_threads': 0,
        'cp_hooks': 13,
        'rx_kb': 11,
        'power_note_zh': '纯 VPH 硬件矩阵寄存器直通，几乎不增加 CPU/电池负担。',
    },
    {
        'id': 'cinema_mlut',
        'category': 'cinema',
        'category_zh': '电影机视频与监看',
        'category_en': 'Cinema & Monitoring',
        'name_zh': 'Cinema Line 套件（Big 6 主屏 + 原生 17³ 硬件 3D-LUT）',
        'name_en': 'Cinema Line Suite (Big 6 Home + Native 17³ 3D-LUT / Log / PPLUT)',
        'short_zh': '电影机 Big6+LUT',
        'summary_zh': '解锁电影机 Big 6 主屏、Log 拍摄 (Flexible ISO)、原生 17³ 硬件 3D-LUT (User1–16)、内嵌 LUT、PPLUT1–4 与视频 Fn LUT 快捷键；AVCAM 保持 100% 原厂稳定。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '已强耦合 Big 6 主屏 + AP 11 项 LUT 菜单/自定义键 + CP Task 171 DMAC-5 硬件引擎 + /usr/data/lut/AAA 自动建目录。',
        'conflicts_runtime': [],
        'synergy_with': ['waveform_v2', 'spot_meter'],
        'mids': ['0x09b', '0x1f5', '0x43c'],
        'sd_assets': ['SLOG3_FalseColor_ARRI.cube'],
        'external_inputs': [],
        'idle_mw': 0,
        'active_mw': 75,
        'heat_tier': 1,
        'bg_threads': 0,
        'cp_hooks': 10,
        'rx_kb': 9,
        'power_note_zh': '纯静态拍照待机 0 额外功耗；视频开启硬件 3D-LUT 监看时占用 DMAC-5（中低功耗）。',
    },
    {
        'id': 'waveform_v2',
        'category': 'cinema',
        'category_zh': '电影机视频与监看',
        'category_en': 'Cinema & Monitoring',
        'name_zh': '实时曝光波形图 V2 (Plan-B 960 槽) + 全界面水平仪（0x443 / 0x446）',
        'name_en': 'Live Waveform Monitor V2 (Plan-B 960-Slot) + All-DISP Level (0x443 / 0x446)',
        'short_zh': '波形图+水平仪',
        'summary_zh': '升级上游 4.85 Plan-B 960 槽位波形图（Sprite 占用 -67.3%、数据包 508 B、关闭态 CP 零开销旁路），支持横竖屏翻转、视频/S&Q 与自定义画幅裁切测光，并解锁全部 DISP 水平仪。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '波形图 V2 与全界面水平仪共享 wfm2 AP/CP 渲染段，作为一体模块打包；关闭时彻底移除全部 3 路 VSYNC/VDF/Notify CP 钩子。',
        'conflicts_runtime': [],
        'synergy_with': ['cinema_mlut', 'spot_meter'],
        'mids': ['0x443', '0x446'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 0,
        'active_mw': 75,
        'heat_tier': 1,
        'bg_threads': 0,
        'cp_hooks': 5,
        'rx_kb': 20,
        'power_note_zh': '关闭波形图时经 WFM2_IPC_DISABLE_BIT 彻底旁路 CP（待机 0 额外开销）；开启时采用 960 槽位 + 隔帧刷新，较旧版 2938 槽大幅降温省电。',
    },
    {
        'id': 'spot_meter',
        'category': 'cinema',
        'category_zh': '电影机视频与监看',
        'category_en': 'Cinema & Monitoring',
        'name_zh': '像素测光 / 灰卡色温表（0x63d · 支持 Big 6）',
        'name_en': 'Live Spot IRE & Kelvin/Tint Color Meter (0x63d)',
        'short_zh': '像素测光色温',
        'summary_zh': '取景中心十字实时读取 IRE% 曝光百分比与 CP 原始 Bayer RGB 色温 (K) 及 A/B · G/M 偏移，5 Hz 脏检测零静态重绘，兼容 Big 6 视频屏。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': ['comp_worker_core'],
        'coupled_note_zh': '自动挂载共享实时调度核心与 CP Bayer 快照钩子。',
        'conflicts_runtime': [],
        'synergy_with': ['cinema_mlut', 'waveform_v2'],
        'mids': ['0x63d'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 5,
        'active_mw': 40,
        'heat_tier': 1,
        'bg_threads': 1,
        'cp_hooks': 2,
        'rx_kb': 18,
        'power_note_zh': '开启时以 5 Hz 采样，静态不重绘 GPU；关闭菜单后自动休眠。',
    },
    {
        'id': 'ultra_hdr',
        'category': 'computational',
        'category_zh': '机内计算摄影',
        'category_en': 'Computational Photography',
        'name_zh': '机内 ISO 21496-1 Ultra HDR + 15MP 夜景纯净 HDR + 相册角标',
        'name_en': 'In-Camera ISO 21496-1 Ultra HDR + 15MP Night HDR + UHDR Badge',
        'short_zh': '机内 Ultra HDR',
        'summary_zh': '直接读取 14-bit ARW 合成 iOS/Android/macOS 全平台点亮的 3-Entry MPF Ultra HDR（含 15MP 3-Scale NLM 夜景纯净降噪），并带相册原生 UHDR 角标 (0x63b)。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': ['comp_worker_core', 'comp_jpeg_engine'],
        'coupled_note_zh': '自动绑定共享 14-bit ARW/JPEG 引擎与后台 SCHED_OTHER 调度线程；要求相机设为 RAW+JPG。',
        'conflicts_runtime': ['eshutter_burst_raw', 'focus_stack', 'pixel_shift_240m', 'multi_exposure'],
        'synergy_with': ['localsend_wifi'],
        'mids': ['0x63b'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 15,
        'active_mw': 260,
        'heat_tier': 3,
        'bg_threads': 1,
        'cp_hooks': 0,
        'rx_kb': 96,
        'power_note_zh': '【高算力模块】关闭状态低功耗；开启后每张 RAW+JPG 触发 AP 后台 ARW 解码与 NLM 降噪，连续拍摄会产生明显机身温升。',
    },
    {
        'id': 'focus_stack',
        'category': 'computational',
        'category_zh': '机内计算摄影',
        'category_en': 'Computational Photography',
        'name_zh': '6 档可调智能景深合成（0x63f · 零待机扫卡休眠）',
        'name_en': '6-Mode Smart Focus Stacking (0x63f)',
        'short_zh': '智能景深合成',
        'summary_zh': '配合原厂对焦包围停手 1.6s 自动机内对齐并拉普拉斯金字塔合成（柔和/标准/锐利三档强度，15MP/61MP/相册直看），完成后零扫卡深度休眠。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': ['comp_worker_core', 'comp_jpeg_engine'],
        'coupled_note_zh': '共享后台调度核心与 JPEG 编解码引擎；机内强制校验「驱动模式 = 对焦包围」。',
        'conflicts_runtime': ['eshutter_burst_raw', 'ultra_hdr', 'pixel_shift_240m', 'multi_exposure'],
        'synergy_with': [],
        'mids': ['0x63f'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 5,
        'active_mw': 230,
        'heat_tier': 3,
        'bg_threads': 1,
        'cp_hooks': 0,
        'rx_kb': 32,
        'power_note_zh': '待机已修复为零扫卡休眠；多张景深堆栈合成期间 AP 满载计算，温升较明显。',
    },
    {
        'id': 'pixel_shift_240m',
        'category': 'computational',
        'category_zh': '机内计算摄影',
        'category_en': 'Computational Photography',
        'name_zh': '多帧高像素机内合成（61M / 1.2亿 / 1.8亿 / 2.4亿 · 0x640）',
        'name_en': 'In-Camera 4/8/12/16-Shot 240MP Pixel Shift Synthesis (0x640)',
        'short_zh': '2.4亿高像素',
        'summary_zh': '无需电脑直接机内把 4/8/12/16 张像素转换 ARW 合成至最高 2.4 亿像素 (19008×12672) JPEG 与相册预览，双因子防鬼影 + 32 行流式条带防 OOM。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': ['comp_worker_core', 'comp_jpeg_engine'],
        'coupled_note_zh': '共享后台调度核心与 14-bit ARW/JPEG 引擎；机内强制校验开启「像素转换多重拍摄」。',
        'conflicts_runtime': ['eshutter_burst_raw', 'ultra_hdr', 'focus_stack', 'multi_exposure'],
        'synergy_with': [],
        'mids': ['0x640'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 5,
        'active_mw': 310,
        'heat_tier': 3,
        'bg_threads': 1,
        'cp_hooks': 0,
        'rx_kb': 34,
        'power_note_zh': '【最高峰值算力】16 张 2.4 亿合成期间 CPU 持续高负载读写 SD 卡，会显著发热耗电；不拍 2.4 亿建议关闭。',
    },
    {
        'id': 'rangefinder_crop',
        'category': 'computational',
        'category_zh': '机内计算摄影',
        'category_en': 'Computational Photography',
        'name_zh': '7 档旁轴亮线模式 & 8×8 无损 DCT 裁切（0x63c）',
        'name_en': '7-Step Rangefinder Brightlines & Lossless DCT Crop (0x63c)',
        'short_zh': '旁轴亮线裁切',
        'summary_zh': '全画幅 61MP 取景叠 1.15×–2.5× 旁轴亮线框/暗边遮罩，并可选 <0.3s 无损 DCT 裁切直出 SD:/CROP/。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': ['comp_worker_core', 'comp_jpeg_engine'],
        'coupled_note_zh': '无损 DCT 裁切复用共享 JPEG 引擎；开启其他写入器时自动降级为纯亮线框不冲突。',
        'conflicts_runtime': ['eshutter_burst_raw'],
        'synergy_with': ['spot_meter'],
        'mids': ['0x63c'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 5,
        'active_mw': 65,
        'heat_tier': 1,
        'bg_threads': 1,
        'cp_hooks': 0,
        'rx_kb': 20,
        'power_note_zh': '纯亮线框几乎零开销；无损 DCT 裁切单张耗时 <0.3s，发热轻微。',
    },
    {
        'id': 'multi_exposure',
        'category': 'computational',
        'category_zh': '机内计算摄影',
        'category_en': 'Computational Photography',
        'name_zh': '5 模式双核多重曝光实时叠图（0x63e · 30ms 全屏鬼影）',
        'name_en': '5-Mode Dual-Core Multi-Exposure with Live Ghost Overlay (0x63e)',
        'short_zh': '多重曝光叠图',
        'summary_zh': '拍第 1 张后 30ms 生成 640×480 全屏 50% 半透明鬼影对位，第 2 张以平均/变亮/变暗/滤色/加法双核 Futex 并行合成直出替换相册。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': ['comp_worker_core', 'comp_jpeg_engine'],
        'coupled_note_zh': '共享后台调度核心、JPEG 引擎与取景叠加管线；要求拍摄格式含 JPG。',
        'conflicts_runtime': ['eshutter_burst_raw', 'ultra_hdr', 'focus_stack', 'pixel_shift_240m'],
        'synergy_with': [],
        'mids': ['0x63e'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 5,
        'active_mw': 190,
        'heat_tier': 2,
        'bg_threads': 2,
        'cp_hooks': 0,
        'rx_kb': 26,
        'power_note_zh': '合片瞬间启用双核 Futex 并行解码（零忙等），较旧版大幅降温；不玩重曝可裁掉节省空间。',
    },
    {
        'id': 'eshutter_burst_raw',
        'category': 'speed',
        'category_zh': '速度与快门解限',
        'category_en': 'Speed & Shutter',
        'name_zh': '智能电子快门 (1/16000 & 1/25600) + RAW 14/12b + 电子 Hi++ 加速',
        'name_en': 'Smart E-Shutter (1/16000 & 1/25600) + RAW 14/12-bit + E-Hi++ Burst',
        'short_zh': '电子快门+连拍加速',
        'summary_zh': '原子级安全耦合三件套：RAW 色深可选 (0x643)、电子快门 14b=1/16000 与强制 12b=物理精准 1/25600、电子 Hi+ 软限速放宽 (0x644)；机械/前帘永久硬锁 ≤1/8000s & ≤10fps。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '【强制安全耦合】1/25600 s 电子快门物理依赖 12-bit 4H 行时（36.75 µs），因此与 RAW 色深菜单 (0x643) 强绑定，杜绝 14-bit 误超速过曝。',
        'conflicts_runtime': ['ultra_hdr', 'focus_stack', 'pixel_shift_240m', 'multi_exposure', 'rangefinder_crop'],
        'synergy_with': ['third_party_lens_unlock', 's1_hires_hd60'],
        'mids': ['0x643', '0x644'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 0,
        'active_mw': 140,
        'heat_tier': 2,
        'bg_threads': 0,
        'cp_hooks': 9,
        'rx_kb': 14,
        'power_note_zh': '待机 0 额外功耗；电子 Hi++ 高速连拍时传感器与高速写卡热量较高。',
    },
    {
        'id': 'custom_audio_4ch',
        'category': 'ux',
        'category_zh': '交互、音效与无线',
        'category_en': 'UX, Audio & Wireless',
        'name_zh': '4 通道零冲突自定义音效（静照快门/对焦 + 录像启停 + Hi+ 回退）',
        'name_en': '4-Channel Zero-Conflict Custom Audio (Still + Movie REC + Burst Fallback)',
        'short_zh': '4通道自定义音效',
        'summary_zh': '支持静止快门/对焦声与视频开始/停止录像声及 10 档独立音量，Ver. 4.40 CP 底层门控彻底消除原厂混播冲突，Hi/Hi+ 高速连拍 0 拷贝秒切原厂连拍音。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '关闭此模块将完全移除全部 4 路 CP 音频拦截钩子与 250ms 连拍监听，恢复 100% 索尼原厂声效与最低待机唤醒频次。',
        'conflicts_runtime': [],
        'synergy_with': [],
        'mids': ['0x64a', '0x637', '0x639', '0x63a', '0x645', '0x646', '0x647', '0x648'],
        'sd_assets': ['*.R5S'],
        'external_inputs': [],
        'idle_mw': 12,
        'active_mw': 35,
        'heat_tier': 1,
        'bg_threads': 0,
        'cp_hooks': 4,
        'rx_kb': 58,
        'power_note_zh': '关闭所有自定义音效时 0 轮询；开启自定义声后每 250ms 监测一次连拍档位切换。不爱折腾快门声可裁掉省电！',
    },
    {
        'id': 'fn_3pages',
        'category': 'ux',
        'category_zh': '交互、音效与无线',
        'category_en': 'UX, Audio & Wireless',
        'name_zh': '3 页 36 槽触控滑动 Fn 菜单（FN3CFG.BIN · 专属图标）',
        'name_en': '3-Page 36-Slot Swipeable Fn Menu + Custom Pixel Icons',
        'short_zh': '3页滑动 Fn',
        'summary_zh': '将原厂 12 槽 Fn 扩至 3 页 × 12 槽 = 36 槽，支持触控左右滑与 Trash/C4 翻页、照片/视频独立第 2 页与冷启动自动导入 FN3CFG.BIN。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '自动联动你勾选的其他模块：Fn 候选列表与配套 FN3CFG.BIN 仅显示已刷入的功能；关闭后恢复原厂单页 12 槽 Fn。',
        'conflicts_runtime': [],
        'synergy_with': [],
        'mids': [],
        'sd_assets': ['FN3CFG.BIN'],
        'external_inputs': [],
        'idle_mw': 0,
        'active_mw': 10,
        'heat_tier': 0,
        'bg_threads': 0,
        'cp_hooks': 0,
        'rx_kb': 22,
        'power_note_zh': '纯事件驱动 UI 钩子，待机 0 耗电、0 发热。',
    },
    {
        'id': 'localsend_wifi',
        'category': 'ux',
        'category_zh': '交互、音效与无线',
        'category_en': 'UX, Audio & Wireless',
        'name_zh': '机内原生 LocalSend v2.1 无线快传 + AirDrop 硬件探针（0x649）',
        'name_en': 'Native LocalSend v2.1 Wi-Fi Transfer + AirDrop NAN/BLE Probe (0x649)',
        'short_zh': 'LocalSend 无线快传',
        'summary_zh': '复用相机 Wi-Fi（手机热点或路由器）通过 OpenSSL 3.0 HTTPS/HTTP 流式直传照片/RAW/视频至手机或电脑 LocalSend App，内置只读 AirDrop NAN/BLE 探针。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': ['comp_worker_core'],
        'coupled_note_zh': '「边拍边传」模式复用共享抓拍通知；与机内 Ultra HDR 同开时自动推送合成后的 UHDR 成片。',
        'conflicts_runtime': [],
        'synergy_with': ['ultra_hdr'],
        'mids': ['0x649'],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 0,
        'active_mw': 240,
        'heat_tier': 3,
        'bg_threads': 1,
        'cp_hooks': 0,
        'rx_kb': 30,
        'power_note_zh': '关闭状态懒加载零线程零网络（0 耗电）；开启 Wi-Fi 边拍边传时射频持续工作，机身发热量与耗电显著上升。',
    },
    {
        'id': 'qol_unlocks',
        'category': 'ux',
        'category_zh': '交互、音效与无线',
        'category_en': 'UX, Audio & Wireless',
        'name_zh': '日常痛点解限三件套（副厂电池百分比 · 去弹窗 · 解卡速）',
        'name_en': 'QOL Trio (3rd-Party Battery % · Remove Popups · Video SD Speed Unlock)',
        'short_zh': '日常解限三件套',
        'summary_zh': '恢复副厂电池百分比并屏蔽警告（保留原厂充放电/温控/低电保护）、屏蔽开机 NTSC/PAL 与 HS 10-bit 弹窗、解除视频录制 SD/CFexpress 速度等级锁。',
        'required': False,
        'default_enabled': True,
        'requires': ['core_base'],
        'coupled_with': [],
        'coupled_note_zh': '纯静态分支/常量补丁（AP + libmpr.so 0x105e4c），无任何后台线程或额外 CPU 循环。',
        'conflicts_runtime': [],
        'synergy_with': ['third_party_lens_unlock'],
        'mids': [],
        'sd_assets': [],
        'external_inputs': [],
        'idle_mw': 0,
        'active_mw': 0,
        'heat_tier': 0,
        'bg_threads': 0,
        'cp_hooks': 0,
        'rx_kb': 0,
        'power_note_zh': '纯静态补丁，0 mW 耗电、0 发热，强烈建议保留。',
    },
]

CATALOG_BY_ID = {m['id']: m for m in FEATURE_CATALOG}

PRESETS = [
    {
        'id': 'ice_cool_pure',
        'name_zh': '冰凉省电纯净版',
        'name_en': 'Ice-Cool Minimal',
        'badge_zh': '最低发热 · 续航最强',
        'desc_zh': '零计算摄影后台线程、零音频轮询、零无线模块。仅保留滤镜/画幅基座、副厂头放行、日常解限三件套与半按高清取景，纯静态补丁为主，单份 R5 4.00 即可编译。',
        'features': [
            'core_base', 'third_party_lens_unlock', 's1_hires_hd60', 'qol_unlocks', 'fn_3pages',
        ],
    },
    {
        'id': 'street_daily',
        'name_zh': '日常街拍轻享版',
        'name_en': 'Street & Daily Light',
        'badge_zh': '均衡省电 · 街拍顺手',
        'desc_zh': '滤镜 + AI Auto + 半按高清 + 屏幕校色 + 旁轴亮线 + 4 通道自定义音效 + 3 页 Fn + LocalSend 快传 + 副厂/日常解限，省去重度多帧合成模块。',
        'features': [
            'core_base', 'ai_auto_af', 'third_party_lens_unlock', 's1_hires_hd60',
            'dcal_lcd', 'rangefinder_crop', 'custom_audio_4ch', 'fn_3pages',
            'localsend_wifi', 'qol_unlocks',
        ],
    },
    {
        'id': 'sports_speed',
        'name_zh': '体育生态极速连拍版',
        'name_en': 'Sports & Wildlife Speed',
        'badge_zh': '高速追焦 · 零堆栈干扰',
        'desc_zh': '专为体育/打鸟优化：AI Auto + 副厂头放行 + 半按高清 HD60 + 智能电子快门 (1/25600) + RAW 12b + 电子 Hi++ 加速 + 日常解限，彻底裁掉互斥的计算摄影与无线模块，保持连拍最冷静。',
        'features': [
            'core_base', 'ai_auto_af', 'third_party_lens_unlock', 'lens_wb_cal',
            's1_hires_hd60', 'eshutter_burst_raw', 'fn_3pages', 'qol_unlocks',
        ],
    },
    {
        'id': 'cinema_video',
        'name_zh': '电影机视频创作者版',
        'name_en': 'Cinema Video Creator',
        'badge_zh': 'Big 6 · 3D-LUT · 波形图',
        'desc_zh': '专注视频监看与录影稳定性：Cinema Line Big 6 + 硬件 17³ 3D-LUT + 波形图 V2 + 全界面水平仪 + 像素测光色温 + 4 通道录像音 + LocalSend 快传 + 日常解限。',
        'features': [
            'core_base', 'ai_auto_af', 'third_party_lens_unlock', 'dcal_lcd',
            'cinema_mlut', 'waveform_v2', 'spot_meter', 'custom_audio_4ch',
            'fn_3pages', 'localsend_wifi', 'qol_unlocks',
        ],
    },
    {
        'id': 'computational_pro',
        'name_zh': '风光计算摄影满血版',
        'name_en': 'Computational Landscape Pro',
        'badge_zh': 'UHDR · 景深 · 2.4亿 · 重曝',
        'desc_zh': '开启全部机内计算摄影引擎（Ultra HDR / 夜景 HDR / 智能景深合成 / 2.4 亿像素合成 / 多重曝光 / 旁轴裁切）+ 屏幕校色 + LocalSend，省去互斥的 Hi++ 连拍模块。',
        'features': [
            'core_base', 'ai_auto_af', 'third_party_lens_unlock', 'lens_wb_cal',
            'dcal_lcd', 'spot_meter', 'ultra_hdr', 'focus_stack', 'pixel_shift_240m',
            'rangefinder_crop', 'multi_exposure', 'fn_3pages', 'localsend_wifi', 'qol_unlocks',
        ],
    },
    {
        'id': 'flagship_all',
        'name_zh': 'Ver. 4.47 全功能旗舰版（基线 R5 4.85）',
        'name_en': 'Ver. 4.47 Full Flagship (Base R5 4.85)',
        'badge_zh': '19/19 全开 · DCL3 v3 · Plan-B',
        'desc_zh': '完整启用全部 19 项功能模块（基于上游 R5 4.85 + DCL3 v3 + ADAM KP14/15 + Plan-B 960 槽波形图），输出离线全验证的完整旗舰固件。',
        'features': list(ALL_FEATURE_ORDER),
    },
]


def resolve_features(selected_ids: list[str] | set[str] | dict[str, bool] | None) -> dict:
    """Resolve feature toggles, dependencies, couplings, runtime mutex warnings & thermal budget."""
    if selected_ids is None:
        enabled = {fid: True for fid in ALL_FEATURE_ORDER}
    elif isinstance(selected_ids, dict):
        enabled = {fid: bool(selected_ids.get(fid, False)) for fid in ALL_FEATURE_ORDER}
    else:
        wanted = set(selected_ids)
        enabled = {fid: (fid in wanted) for fid in ALL_FEATURE_ORDER}

    # Always enforce required base
    enabled['core_base'] = True

    # Transitive dependency expansion
    auto_added = []
    changed = True
    while changed:
        changed = False
        for fid in ALL_FEATURE_ORDER:
            if not enabled[fid]:
                continue
            for dep in CATALOG_BY_ID[fid]['requires']:
                if dep in enabled and not enabled[dep]:
                    enabled[dep] = True
                    auto_added.append((fid, dep))
                    changed = True

    is_full = all(enabled[fid] for fid in ALL_FEATURE_ORDER)

    # Derived internal coupled subsystems (not directly user-toggled)
    needs_comp_jpeg = any(enabled[k] for k in (
        'ultra_hdr', 'focus_stack', 'pixel_shift_240m', 'rangefinder_crop', 'multi_exposure',
    ))
    needs_pro_tools = any(enabled[k] for k in ('rangefinder_crop', 'spot_meter', 'multi_exposure'))
    needs_stack_runtime = any(enabled[k] for k in ('focus_stack', 'pixel_shift_240m'))
    needs_vidbst = any(enabled[k] for k in ('s1_hires_hd60', 'eshutter_burst_raw', 'cinema_mlut'))
    needs_comp_worker = needs_comp_jpeg or needs_pro_tools or needs_stack_runtime or enabled['localsend_wifi']
    needs_cp_orient_ipc = any(enabled[k] for k in (
        'waveform_v2', 'dcal_lcd', 'lens_wb_cal', 'spot_meter', 's1_hires_hd60', 'eshutter_burst_raw',
    ))
    needs_cp_opd = any(enabled[k] for k in ('waveform_v2', 'spot_meter', 'lens_wb_cal'))
    needs_stage_02b_cp = (
        needs_cp_orient_ipc or needs_cp_opd or enabled['cinema_mlut'] or enabled['third_party_lens_unlock']
    )
    needs_a7cr_donor = enabled['ai_auto_af']

    # Build warnings & runtime conflict insights
    warnings = []
    mutex_pairs = []
    seen_pairs = set()
    for fid in ALL_FEATURE_ORDER:
        if not enabled[fid]:
            continue
        meta = CATALOG_BY_ID[fid]
        for other in meta['conflicts_runtime']:
            if enabled.get(other):
                pair = tuple(sorted((fid, other)))
                if pair not in seen_pairs:
                    seen_pairs.add(pair)
                    a, b = CATALOG_BY_ID[pair[0]], CATALOG_BY_ID[pair[1]]
                    mutex_pairs.append({
                        'a': pair[0],
                        'b': pair[1],
                        'severity': 'mutex',
                        'title_zh': f"拍摄互斥：{a['short_zh']} ↔ {b['short_zh']}",
                        'detail_zh': (
                            f"两者均可安全共存于同一固件，但在相机内无法同时开启拍摄（机内四向互斥锁会自动关闭另一方）。"
                            f"若你日常只用其中一项，裁掉另一项可进一步降低固件体积与发热。"
                        ),
                    })

    if enabled['waveform_v2'] and enabled['cinema_mlut'] and enabled['localsend_wifi']:
        warnings.append({
            'severity': 'heat',
            'title_zh': '视频 + 波形图 + 无线快传高热组合提示',
            'detail_zh': '同时使用视频 3D-LUT、实时波形图与 LocalSend 无线传输会导致机身持续高功耗发热；建议录制长视频时保持 LocalSend 处于关闭档。',
        })
    if enabled['pixel_shift_240m'] and enabled['ultra_hdr'] and enabled['focus_stack']:
        warnings.append({
            'severity': 'heat',
            'title_zh': '多路高算力计算摄影已同时启用',
            'detail_zh': '你同时选入了 Ultra HDR、景深合成与 2.4 亿高像素。待机虽已优化为 1Hz Futex 零扫卡，但拍摄合成阶段 CPU 满载较易发热，请注意散热与电量。',
        })
    if enabled['ultra_hdr'] and enabled['localsend_wifi']:
        warnings.append({
            'severity': 'synergy',
            'title_zh': '联动增益：Ultra HDR + LocalSend 自动协同',
            'detail_zh': '检测到同时勾选「机内 Ultra HDR」与「LocalSend 无线快传」，开启边拍边传后将自动把合成完成的 Ultra HDR 成片直推至手机/电脑。',
        })
    if not needs_a7cr_donor:
        warnings.append({
            'severity': 'info',
            'title_zh': '单文件轻量构建模式（免 A7CR 2.01 供体）',
            'detail_zh': '已关闭 AI Auto 主体识别，本次编译仅需原厂 A7R V 4.00 BODYDATA.DAT 单份文件即可完成，且跳过 02c-af-port 全部补丁。',
        })

    # Compute thermal, power, memory & thread budget
    enabled_list = [CATALOG_BY_ID[fid] for fid in ALL_FEATURE_ORDER if enabled[fid]]
    idle_mw = sum(m['idle_mw'] for m in enabled_list)
    # Peak active power isn't naive sum of mutex features; compute realistic worst-case concurrent envelope
    non_mutex_active = sum(
        m['active_mw'] for m in enabled_list
        if m['id'] not in ('ultra_hdr', 'focus_stack', 'pixel_shift_240m', 'multi_exposure', 'eshutter_burst_raw')
    )
    mutex_peak = max(
        [m['active_mw'] for m in enabled_list
         if m['id'] in ('ultra_hdr', 'focus_stack', 'pixel_shift_240m', 'multi_exposure', 'eshutter_burst_raw')] or [0]
    )
    active_mw = non_mutex_active + mutex_peak
    # Normalize thermal score 0..100
    full_idle = sum(m['idle_mw'] for m in FEATURE_CATALOG)
    full_non_mutex = sum(
        m['active_mw'] for m in FEATURE_CATALOG
        if m['id'] not in ('ultra_hdr', 'focus_stack', 'pixel_shift_240m', 'multi_exposure', 'eshutter_burst_raw')
    )
    full_active = full_non_mutex + 310
    standby_score = min(100, round(idle_mw / max(1, full_idle) * 100))
    active_score = min(100, round(active_mw / max(1, full_active) * 100))
    thermal_score = min(100, round(standby_score * 0.35 + active_score * 0.65))
    if thermal_score <= 25:
        thermal_grade = {'id': 'ice', 'label_zh': '冰凉极省电', 'color': '#10b981'}
    elif thermal_score <= 50:
        thermal_grade = {'id': 'cool', 'label_zh': '清凉均衡', 'color': '#38bdf8'}
    elif thermal_score <= 75:
        thermal_grade = {'id': 'warm', 'label_zh': '中高负载', 'color': '#f59e0b'}
    else:
        thermal_grade = {'id': 'hot', 'label_zh': '满血高热负荷', 'color': '#ef4444'}

    bg_threads = 1 + (1 if needs_comp_worker else 0) + (1 if enabled['localsend_wifi'] else 0) + (1 if enabled['multi_exposure'] else 0)
    cp_hooks = sum(m['cp_hooks'] for m in enabled_list)
    rx_kb = sum(m['rx_kb'] for m in enabled_list) + (24 if (needs_comp_worker and not enabled['ultra_hdr']) else 0)
    sd_assets = []
    for m in enabled_list:
        for a in m['sd_assets']:
            if a not in sd_assets:
                sd_assets.append(a)
    enabled_mids = []
    for m in enabled_list:
        for mid in m['mids']:
            if mid not in enabled_mids:
                enabled_mids.append(mid)

    return {
        'schema_version': 1,
        'is_full_profile': is_full,
        'enabled': enabled,
        'enabled_ids': [fid for fid in ALL_FEATURE_ORDER if enabled[fid]],
        'disabled_ids': [fid for fid in ALL_FEATURE_ORDER if not enabled[fid]],
        'auto_added': auto_added,
        'derived': {
            'comp_worker_core': needs_comp_worker,
            'comp_jpeg_engine': needs_comp_jpeg,
            'pro_tools_core': needs_pro_tools,
            'stack_runtime_core': needs_stack_runtime,
            'vidbst_core': needs_vidbst,
            'cp_orient_ipc': needs_cp_orient_ipc,
            'cp_opd_hook': needs_cp_opd,
            'stage_02b_cp': needs_stage_02b_cp,
            'stage_02b_ap': enabled['waveform_v2'],
            'stage_02c_af': enabled['ai_auto_af'],
            'needs_a7cr_donor': needs_a7cr_donor,
        },
        'budget': {
            'idle_mw_est': idle_mw,
            'active_mw_est': active_mw,
            'standby_score': standby_score,
            'active_score': active_score,
            'thermal_score': thermal_score,
            'thermal_grade': thermal_grade,
            'bg_threads_max': bg_threads,
            'cp_hooks': cp_hooks,
            'rx_kb_est': rx_kb,
            'enabled_count': len(enabled_list),
            'total_count': len(FEATURE_CATALOG),
        },
        'mutex_pairs': mutex_pairs,
        'warnings': warnings,
        'sd_assets': sd_assets,
        'enabled_mids': enabled_mids,
    }


def load_features_file(path: Path | None) -> dict:
    if path is None:
        return resolve_features(None)
    raw = json.loads(Path(path).read_text(encoding='utf-8'))
    if isinstance(raw, dict) and 'enabled' in raw:
        return resolve_features(raw['enabled'])
    if isinstance(raw, dict) and 'features' in raw:
        return resolve_features(raw['features'])
    return resolve_features(raw)


def generate_c_header(resolved: dict) -> str:
    en = resolved['enabled']
    drv = resolved['derived']
    lines = [
        '/* Auto-generated by firmware/r5/features.py — DO NOT EDIT BY HAND */',
        '#ifndef R5_FEATURE_CONFIG_H',
        '#define R5_FEATURE_CONFIG_H',
        f"#define R5_MODULAR_FULL_PROFILE {1 if resolved['is_full_profile'] else 0}",
    ]
    macro_map = [
        ('R5_FEAT_CORE_BASE', en['core_base']),
        ('R5_FEAT_AI_AUTO_AF', en['ai_auto_af']),
        ('R5_FEAT_3P_LENS_UNLOCK', en['third_party_lens_unlock']),
        ('R5_FEAT_LENS_WB', en['lens_wb_cal']),
        ('R5_FEAT_S1_HIRES', en['s1_hires_hd60']),
        ('R5_FEAT_DCAL', en['dcal_lcd']),
        ('R5_FEAT_CINEMA_MLUT', en['cinema_mlut']),
        ('R5_FEAT_WAVEFORM_V2', en['waveform_v2']),
        ('R5_FEAT_SPOT_METER', en['spot_meter']),
        ('R5_FEAT_ULTRA_HDR', en['ultra_hdr']),
        ('R5_FEAT_FOCUS_STACK', en['focus_stack']),
        ('R5_FEAT_PIXEL_SHIFT', en['pixel_shift_240m']),
        ('R5_FEAT_RANGEFINDER', en['rangefinder_crop']),
        ('R5_FEAT_MULTI_EXPOSURE', en['multi_exposure']),
        ('R5_FEAT_ESHUTTER_BURST', en['eshutter_burst_raw']),
        ('R5_FEAT_CUSTOM_AUDIO', en['custom_audio_4ch']),
        ('R5_FEAT_FN_3PAGES', en['fn_3pages']),
        ('R5_FEAT_LOCALSEND', en['localsend_wifi']),
        ('R5_FEAT_QOL_UNLOCKS', en['qol_unlocks']),
        ('R5_DRV_COMP_WORKER', drv['comp_worker_core']),
        ('R5_DRV_COMP_JPEG', drv['comp_jpeg_engine']),
        ('R5_DRV_PRO_TOOLS', drv['pro_tools_core']),
        ('R5_DRV_STACK_RUNTIME', drv['stack_runtime_core']),
        ('R5_DRV_VIDBST', drv['vidbst_core']),
    ]
    for name, val in macro_map:
        lines.append(f'#define {name} {1 if val else 0}')
    lines.append('#endif')
    return '\n'.join(lines) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dump-catalog', action='store_true', help='Print full catalog + presets JSON')
    parser.add_argument('--resolve', type=Path, help='Resolve a features JSON file and print report')
    parser.add_argument('--preset', type=str, help='Resolve a named preset')
    parser.add_argument('--write-header', type=Path, help='Write r5_feature_config.h')
    args = parser.parse_args()
    if args.dump_catalog:
        print(json.dumps({'catalog': FEATURE_CATALOG, 'presets': PRESETS, 'order': list(ALL_FEATURE_ORDER)}, ensure_ascii=False, indent=2))
        return
    if args.preset:
        preset = next((p for p in PRESETS if p['id'] == args.preset), None)
        if not preset:
            raise SystemExit(f'Unknown preset: {args.preset}')
        res = resolve_features(preset['features'])
    else:
        res = load_features_file(args.resolve)
    if args.write_header:
        args.write_header.write_text(generate_c_header(res), encoding='utf-8')
    print(json.dumps(res, ensure_ascii=False, indent=2))


if __name__ == '__main__':
    main()
