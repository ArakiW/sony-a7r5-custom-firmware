# Sony A7R V (ILCE-7RM5) Custom Firmware — Pro Computational Suite

[![English User Manual PDF](https://img.shields.io/badge/%F0%9F%93%96%20Official--Style%20User%20Manual-English%20PDF%20(20%20Pages)-E85D04?style=for-the-badge)](docs/manuals/Sony_A7R5_Custom_Firmware_Manual_EN.pdf)
[![简体中文使用说明书 PDF](https://img.shields.io/badge/%F0%9F%93%98%20%E4%BD%BF%E7%94%A8%E8%AF%B4%E6%98%8E%E4%B9%A6-%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87%20PDF%20(20%E9%A1%B5)-1E293B?style=for-the-badge)](docs/manuals/Sony_A7R5_Custom_Firmware_Manual_ZH.pdf)
[![v4.39 SD Card Pack Release](https://img.shields.io/badge/%F0%9F%93%A6%20v4.39%20Release-SD%20Card%20Pack%20%2B%2067%20Sounds-7C3AED?style=for-the-badge)](https://github.com/ArakiW/sony-a7r5-custom-firmware/releases/tag/v4.39)
[![AI Auto Backup Build Deploy Prompt](https://img.shields.io/badge/%F0%9F%A4%96%20AI%20Auto%20Backup%20%26%20Deploy-Copy--Paste%20Prompt-0D9488?style=for-the-badge)](docs/AUTO_DEPLOY_PROMPT.md)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-请我喝冰可乐%20%7C%20Buy%20me%20a%20Cold%20Cola-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white)](https://ko-fi.com/arakiw)

[简体中文](README.md) | **English** | [🤖 AI Auto-Deploy Prompt](docs/AUTO_DEPLOY_PROMPT.md) | [Upstream README](README_UPSTREAM.md)

> [!TIP]
> ### 📖 Official-Style Illustrated User Manual (Ver. 4.39 Complete Edition · 20-Page Full-Color A4 · EN & ZH PDF)
> **Start here for complete operating instructions, resource packs & troubleshooting** — styled like a Sony Alpha official manual, covering 100% of features through **Ver. 4.39**: all 16 custom menu paths, 17 bespoke Fn pixel icons + playback `UHDR` sprite, 3-page 36-slot Swipe Fn (`FN3CFG.BIN`), Ultra HDR, 6-mode Focus Stacking (zero-idle SD scan sleep), 240.8MP Pixel Shift, Hybrid Futex Dual-Core Multiple Exposure, 7-stop Focal Crop (`1.15×–2.5×`), `5:4 (1.25:1)` aspect ratio, zero-cable FL2/FL3 self-heal, split Still/Movie sounds (`Hi/Hi+` native burst sound restore + Movie REC gate/speaker wake fix), Smart `1/25600` E-Shutter, `HD60`, Cinema Line 3D-LUT, **plus NEW Chapters 9–11: Resource Packs (166 filters + 15-slot `R5NATIVE.BIN`, 6× `.R5S` sound pack & plug-and-play configs), `BODYDATA.DAT` local build / AI auto-deploy & safe flashing guide, and the complete Inline Menu Lock-Reason Reference Table (`锁:需设RAW+JPG` etc.) & 9-Q FAQ**:
>
> | Resource | View Online (GitHub) | Direct Download / Usage | Details |
> |---|---|---|---|
> | **🇺🇸 English Manual** | **[📖 Read English User Manual Online](docs/manuals/Sony_A7R5_Custom_Firmware_Manual_EN.pdf)** | **[⬇️ Download English PDF](https://github.com/ArakiW/sony-a7r5-custom-firmware/raw/main/docs/manuals/Sony_A7R5_Custom_Firmware_Manual_EN.pdf)** | 20 Pages A4 · Ver. 4.39 · ~6.7 MB |
> | **🇨🇳 简体中文说明书** | **[📘 在线阅读简体中文说明书](docs/manuals/Sony_A7R5_Custom_Firmware_Manual_ZH.pdf)** | **[⬇️ 下载中文版 PDF](https://github.com/ArakiW/sony-a7r5-custom-firmware/raw/main/docs/manuals/Sony_A7R5_Custom_Firmware_Manual_ZH.pdf)** | 20 页全彩 A4 · Ver. 4.39 · ~10.0 MB |
> | **📦 SD Card Ready Pack (v4.39)** | **[🚀 Open v4.39 Release](https://github.com/ArakiW/sony-a7r5-custom-firmware/releases/tag/v4.39)** | **[⬇️ SD Card Ready Pack ZIP](https://github.com/ArakiW/sony-a7r5-custom-firmware/releases/download/v4.39/A7R5_v4.39_SD_Card_Ready_Pack.zip)** · **[🎵 67 Sounds Pack ZIP](https://github.com/ArakiW/sony-a7r5-custom-firmware/releases/download/v4.39/A7R5_v4.39_Sounds_67_R5S_Pack.zip)** | 30-slot `R5NATIVE.BIN`, `DCAL.BIN`, `FN3CFG.BIN`, `LENSWB.BIN`, False Color LUT & 67 `.R5S` clips |
> | **🤖 AI Auto Backup & Deploy Prompt** | **[🚀 Copy Ready-to-Use AI Prompt (EN + ZH)](docs/AUTO_DEPLOY_PROMPT.md)** | Paste into Antigravity / Claude Code / Cursor | Enforces mandatory backup, verify & macOS `cp -X` gates |

A hardware-verified **in-camera computational photography, cinema monitoring & usability custom firmware source suite for the Sony A7R V (ILCE-7RM5) — Ver. `4.39` Pro Computational Suite**, built on top of [`Hearts-Ace/sony-a7r5-custom-firmware`](https://github.com/Hearts-Ace/sony-a7r5-custom-firmware) (`v4.80` baseline `fb34968`). While keeping 100% stock video recording stability (`AVCAM` byte-identical to stock) and all upstream features, this fork adds **In-Camera ISO 21496-1 Ultra HDR (15s ARW grace + Capture-Priority Yield) + 15MP Night HDR + Native `UHDR` Badge**, **6-Mode Adjustable Focus Stacking (Zero-Idle SD Scan Sleep)**, **4/8/12/16-Shot 240.8MP Pixel Shift**, **5-Mode Hybrid Futex Dual-Core Multiple Exposure (30ms MPF 640×480 Ghost)**, **7-Stop Adjustable Focal Crop (`1.15×–2.5×`)**, **Split Still/Movie Custom Sounds (Movie REC Start/Stop upstream gate + `Hi/Hi+` Burst Native Sound Auto-Restore)**, **Direct Inline Menu Lock Reasons (`锁:需设RAW+JPG` etc.)**, **Zero-Cable FL2/FL3 Self-Heal & `5:4 (1.25:1)` Aspect Ratio**, **Smart 12b/14b Electronic Shutter (`1/16000 s` / physically exact `1/25600 s`)**, **Half-Shutter Hi-Res LiveView (`HD60`, `0x642`)**, **RAW 14/12-bit + Electronic Hi+ Burst Boost (CP Enum Fix)**, **Cinema Line `Big 6` + Native 17³ Hardware 3D-LUT**, **3-Page (36-Slot) Swipe Fn (17 Bespoke Icons)**, **DCL2 v2 LCD Calibration**, **3rd-Party E-Mount Protocol Unfiltered**, and **Cold-Idle Thermal Architecture**.

For the companion flashing workbench, pure stock v4.00 updater trust installer (with Issue #4 fix), and RP2040-Zero RAM Fastboot recovery/downgrade toolkit, see **[`ArakiW/a7r5-rea`](https://github.com/ArakiW/a7r5-rea)**.

> **Disclaimer**: This repository distributes **source code, build recipes, offline host tests, public filter/audio assets, and documentation only**. It contains **zero Sony proprietary binaries (`BODYDATA.DAT`, `appFw.so`, `cpapp-b.bin`, `nflasha*`), private signing keys, camera backups, or personal data**. Users must legally supply official Sony A7R V `4.00` and A7CR `2.01` packages themselves. Flashing firmware carries hardware risk—proceed carefully with a full battery at your own risk. See [README_UPSTREAM.md](README_UPSTREAM.md) for the original upstream README.

![Camera](https://img.shields.io/badge/camera-Sony%20A7R%20V%20(ILCE--7RM5)-blue)
![Version](https://img.shields.io/badge/version-Ver.%204.39%20Pro%20Suite-informational)
![Base](https://img.shields.io/badge/base-Hearts--Ace%204.80%20%2F%20Stock%204.00-orange)
![UltraHDR](https://img.shields.io/badge/Ultra%20HDR-ISO%2021496--1%20%2B%2015MP%20Night-brightgreen)
![EShutter](https://img.shields.io/badge/E--Shutter-1%2F16000%20(14b)%20%7C%201%2F25600%20(12b)-blueviolet)
![Status](https://img.shields.io/badge/status-Hardware%20Verified-brightgreen)
![Repo](https://img.shields.io/badge/repo-source%20only-brightgreen)

---

## Feature Overview

| Feature | Status & Highlights |
|---|---|
| **1. In-Camera ISO 21496-1 Ultra HDR + 15MP Night HDR + Native Playback `UHDR` Badge** | ✅ Zero-dependency freestanding C engine ([`r5_uhdr_engine.c`](firmware/r5/ap/shared/r5_uhdr_engine.c), [`r5_uhdr_runtime.c`](firmware/r5/ap/r5_uhdr_runtime.c)) supporting 14-bit Uncompressed, Lossless Compressed (LJ92), and Lossy ARW2 across all aspect crops on an isolated `SCHED_OTHER` background thread:<br>• **15MP Night Pure HDR**: Shadow-targeted 3-scale NLM denoising + smartphone-grade tonal lift while keeping bright highlights crisp<br>• **61MP Fast Highlight HDR**: `+1.5 / +2 / +3 EV` non-destructive output to `SD:/UHDR/` plus `In-Place +2 EV` for direct Creators' App transfer<br>• **Ver. 4.38/4.39 Reliability & Yield**: **15s `.ARW` wait grace + 350ms stability gate + Capture-Priority Yield (immediately pauses background work during new shots) + 16-slot cross-card dedup** — eliminating skipped shots and burst slowdowns<br>• **Strict 3-Entry MPF & Native `UHDR` Badge**: Preserves Sony's `1616×1080` preview byte-for-byte; ARM64 hook `0x23de6b8` renders bespoke 54×34 `UHDR` sprite (`0x02001e9f`) without disturbing stock HLG |
| **2. Standalone Computational Stacking: 6-Mode Focus Stacking & 240.8MP Pixel Shift** | ✅ Freestanding engine ([`r5_stack_engine.inc`](firmware/r5/ap/shared/r5_stack_engine.inc), [`r5_stack_runtime.c`](firmware/r5/ap/r5_stack_runtime.c)) directly integrated at the bottom of `Drive Mode`:<br>• **Auto Focus Stacking (`0x63f`, 6 modes in Ver. 4.38)**: Auto-triggers `1.6s` after Focus Bracketing stops; offers **Soft Halo-Guard (`SML² r=3`) / Standard (`SML⁴ r=2`) / Crisp Macro (`SML⁶ r=1`)** across 15MP / 61MP / In-Album; **Ver. 4.39 eliminates the permanent 2s idle SD polling loop** — drops to **0 idle SD scans + 1 Hz futex deep sleep** right after `FSTACK_OK` (zero post-FS battery drain!)<br>• **240.8MP Pixel Shift Synthesis (`0x640`)**: Auto-synthesizes 4-shot 61MP True-RGB / 8-shot 120MP / 12-shot 180MP / 16-shot 240.8MP (`19008×12672`) + 61MP preview / 16-shot 61MP dual supersample into `SD:/PXSHIFT/` (`peak <= 3 FDs`) |
| **3. Panasonic-Style Pro Tools Suite (7-Stop Crop / Spot IRE·K / Dual-Core MEXP)** | ✅ Integrated into the native Live View GFX pipeline ([`r5_pro_tools.c`](firmware/r5/ap/r5_pro_tools.c), [`ui_draw.c`](firmware/r5/ap/shared/ui_draw.c)):<br>• **Rangefinder & 7-Stop Focal Crop (`0x63c`, Ver. 4.38)**: Full-frame 61MP view with **`1.15× / 1.25× / 1.35× / 1.5× / 1.75× / 2.0× / 2.5×`** (`46MP–10MP`) brightline/mask overlays + optional **zero-loss 8×8 MCU DCT crop** (`SD:/CROP/`, &lt; 0.3s)<br>• **Spot Luminance & Kelvin Meter (`0x63d`)**: Center crosshair showing live `IRE%`, CP raw Bayer RGB gray-card Kelvin (`K`) & `A/B · G/M` shift; Ver. 4.35+ runs at 5 Hz with **0 static GPU redraws/s** and full Big 6 Movie support<br>• **Live Ghost Multiple Exposure (`0x63e`, Ver. 4.32–4.38)**: Parses Sony MPF screennail for **~30ms full-screen 640×480 50% live ghost** (0ms clear on Shot #2), 5 modes (**Average / Lighten / Darken / Screen / Additive**), **Hybrid Futex Dual-Core `SCHED_OTHER` blending (2.25× faster, 0 spin heat) + Capture-Priority Yield + instant in-album playback** |
| **4. Split Still/Movie Custom Sounds + Burst Native Fallback + Movie REC Chimes (Ver. 4.37–4.39)** | ✅ `Setup → Sound Option` auto-splits by Still vs Movie/S&Q sharing SD root `*.R5S` clips (bundles 6 ready clips in [`sounds/R5-Sounds-4.55.zip`](sounds/R5-Sounds-4.55.zip), UTF-8 filenames, 10–100% per-channel volume):<br>• **Still Mode Only**: `Custom Shutter (0x636/637)` + `Custom AF Beep (0x639/63a)`; **Ver. 4.39 reads A7R V burst speed pointer `0x28b30e8` (`0=Hi+, 1=Hi`)** to auto-restore zero-latency native shutter/AF sound within 250ms in `Hi / Hi+` (when Custom Shutter ON + `Audio Signals = On: w/o shutter` + Silent OFF) and resume custom audio in Single/`Lo`/`Mid`<br>• **Movie / S&Q Only (Ver. 4.39 Gate Fix)**: Exposes **`REC Start (0x645/646)`** & **`REC Stop (0x647/648)`**; hooks moved upstream to `0x34c3424/0x34ec590` + `adf_sys_set_path` speaker wake so custom chimes **play even when Sony native Movie Audio Signals is factory OFF** (muted only by Silent Mode) |
| **5. Direct Inline Menu Lock Reasons (Ver. 4.39) & 4-Way Mutual Exclusion** | ✅ Direct read-only native getters (Drive Mode / Pixel Shift / File Format):<br>• **Inline Lock Reasons (Ver. 4.39)**: Grayed custom menus immediately display the exact missing prerequisite right beside the item (`锁:需设RAW+JPG`, `锁:需含JPG格式`, `锁:需关对焦包围`, `锁:需开对焦包围`, `锁:需关像素转换`, `锁:需开像素转换`) — no `?` press needed!<br>• **4-Way Auto Mutual Exclusion**: Enabling any computational writer or `Hi++` cleanly disables conflicting writers (Rangefinder `+Crop` degrades gracefully to frame-only) |
| **6. 3-Page (36-Slot) Swipe Fn (`FN3`) + 17 Bespoke Icons + Web Configurator** | ✅ Expands the native 12-slot Fn menu to **3 pages × 12 slots = 36 slots** ([`r5_fn_pages.c`](firmware/r5/ap/r5_fn_pages.c)), with **17 bespoke `70×60` RGBA4444 icons** (`0x02001E70..0x02001E85`, incl. `HD60`, `REC▶`, `REC■`) and a **visual Web Configurator** ([`docs/resource-library/`](docs/resource-library/README.md) `#fn` tab):<br>• **Split Still/Movie Page 2 + Cold-Boot SD Auto-Import (`FN3CFG.BIN` v3, 320 B)**: Drag-and-drop all **72 slots** (Movie Page 2 hosts `REC Start/Stop`, `Display/Select LUT`, `Picture Profile`, Waveform & Spot Meter); drop 0-byte `FN3CFG.BIN` to reset defaults<br>• **Swipe Left/Right + Click-Cancel + `Trash/C4` Fallback**: Native widget `[25]` renders crisp `Fn 1/3`–`Fn 3/3` (preserving Movie `REC`) |
| **7. Cinema Line Video Monitoring Suite (Big 6 / Native 17³ 3D-LUT / Movie Waveform & Spot Meter)** | ✅ Keeps 100% stock video recording stability (`AVCAM` byte-identical to stock) while unlocking Cinema Line monitoring:<br>• **Cinema Line `Big 6` Home Screen**: 3-byte native unlock (`0x3efef62/63/67`)<br>• **Native 17³ Hardware 3D-LUT (`VFX MLUT`)**: Full AP unlocks (`Log Shooting Flexible ISO`, `Color Gamut`, `Embed LUT`, `Select LUT 0x1f5`, `Display LUT 0x43c`, `Manage User LUT User1–16`, `PPLUT1–4`, Movie Fn `0x1e9`/`0x429`, cold-boot `mkdirat /usr/data/lut/AAA`); CP Task `171` + DMAC-5 + 124 B nonuniform grid DMA + VSYNC `Out0` S-Log3 bypass / `Out1..3` LUT monitoring; includes ARRI/Atomos S-Log3 False Color LUT ([`SLOG3_FalseColor_ARRI.cube`](firmware/r5/luts/SLOG3_FalseColor_ARRI.cube))<br>• **Movie Waveform V2 + Big 6 Spot Meter HUD** & **FL3 Profile 48 Gamma relocation fix** (Hearts-Ace 4.83)<br>• *Attribution: Big 6 adapted from Arcane Lantern; VFX MLUT adapted from `xcsilent/a7iv-video-extensions` (`Apache-2.0`)* |
| **8. Smart 12b/14b Electronic Shutter (`1/16000` & `1/25600`) + RAW 14/12b + Electronic Burst Boost (Ver. 4.28–4.36)** | ✅ Hardware-verified on real A7R V linear RAW photons:<br>• **Smart 3-Tier Electronic Shutter (`r5_eshut_max_tv`)**: ① **Mechanical / EFCS / Auto (Silent OFF)** permanently hard-locked `<= 1/8000 s`; ② **Electronic / Silent + Auto or Force 14-bit** caps at **`1/16000 s`**; ③ **Electronic / Silent + Force 12-bit** unlocks exact **`1/25600 s`** (`1/24000 s` in 1/2-EV step; `38.52 µs > 36.75 µs` IMX451E 12-bit 4H floor → 0 EV over-exposure)<br>• **RAW Bit-Depth Mode (`0x643`)**: `Stock Auto` / `Force 14-bit` / `Force 12-bit (Faster / 1/25600)` (CP hook `0x00b05850`)<br>• **Electronic Hi+ Burst Boost (`0x644`, Ver. 4.36 CP `cap+0x1618` Enum Fix `shutter==1..3`)**: Uncaps real A7R V Electronic Hi+ limits (APS-C 26MP 12-bit `40ms` / 14-bit `71ms`, FF 12-bit `60ms`) while **hard-locking Mechanical & EFCS (`shutter==0`) `>= 100 ms` (`<= 10 fps`)** |
| **9. Half-Shutter High-Res LiveView Lock (`HD60`, `0x642` · Ver. 4.27)** | ✅ Eliminates A7R V half-shutter (S1) EVF/LCD resolution drop & aliasing on demand:<br>• Adds **`Half-Shutter Hi-Res LV` (`0x642`, default OFF)** under `Setup → Finder/Monitor` with bespoke `HD60` Fn icon<br>• CP hook `0x004a0876` remaps V-skipped S1 LV modes to native IMX451E **3×3 60fps full-PDAF** modes `0x5020` (`3168×2112` FF) / `0x5021` (APS-C) while leaving Focus Magnifier, Movie, and StillCap untouched |
| **10. 3rd-Party Lens Unfiltered + QOL Unlocks + DCL2 v2 LCD Calibration (Ver. 4.14–4.28)** | ✅ Everyday pro upgrades:<br>• **3rd-Party E-Mount Lens Protocol Unfiltered (Ver. 4.28)**: 4-byte bypass of `cp_Mount_IsModelIdFiltered` (`0x00a6bce2`), removing all 12 `model_id >= 0xC000` reply/command/Info3D filters while honoring lens-advertised bitmaps<br>• **3rd-Party Battery / Popup Suppression / Media Speed Bypass (Ver. 4.26)**: 1:1 A7R V port of Erlla Methods 04, 13 & 14 (restores battery % + suppresses 0x462 warning without touching thermal/charging safety; suppresses boot NTSC/PAL & XAVC HS 10-bit popups; bypasses video SD/CFexpress speed-class block in `libmpr.so`)<br>• **All-DISP Info & Level (`0x446`) + LensWB Auto-Resume (Ver. 4.26)** & **DCL2 v2 LCD Hardware Calibration (`0x641`, `ΔE₀₀ = 0.70`)** (EVF 100% factory passthrough) |
| **11. Full Upstream Hearts-Ace v4.80 + Zero-Cable FL2/FL3 Self-Heal + 8 Aspects + Cold-Idle Power** | ✅ Retains 100% of upstream features plus Ver. 4.32–4.39 polish:<br>• **30-Slot Custom Looks (`R5NATIVE.BIN`)**: Bundles **166 individual `.bin` simulations** across 11 series + ready 15-slot pack [`filter-bundles/常用十五款.bin`](filter-bundles/常用十五款.bin); **Ver. 4.38 Zero-Cable FL2/FL3 Auto-Heal** fixes blank stock `BACKUP.BIN` slots (`0→10/11`) in RAM without flashing `nflasha2`<br>• **8 Aspect Ratios (incl. `5:4 = 1.25:1`)**: Ver. 4.32 fixed row alias collision (`0x1660→0x1770`) so switching filters never alters aspect ratio; 4 grids auto-follow orientation & crop<br>• **Ver. 4.35/4.39 Cold-Idle Zero-Scan Power Architecture**: Cached `dlsym` + AArch64 Futex 1 Hz sleep + CP OPD/VDF/VSYNC power gate + 0 idle SD scans<br>• Retains Waveform V2, A7CR 2.01 AI Auto Subject Recognition, LA-EA5 AF, and per-lens WB calibration (`LENSWB.BIN`) |

---

## ⚠️ Failed / Reverted & Hardware-Limited Experiments (Honest Boundaries)

| Item | Status | Root Cause & Hardware Proof |
|---|---|---|
| **In-Firmware 3:2 Open Gate (`3840×2560`), Native `2.35:1` (`3840×1632`) & De-Squeeze** | ❌ Reverted in Ver. `4.25` | After 5 real-hardware iterations (Ver. `4.19`–`4.24`), 4K 25p recording still suffered 1-second REC freeze and USB MSC lockups requiring battery pull. Cleanly removed to restore 100% stock video stability (`AVCAM` byte-identical to stock) and **full compatibility with upstream [`ArcaneLantern/a7rv-open-gate-test`](https://github.com/ArcaneLantern/a7rv-open-gate-test) RAM-only USB scripts**. |
| **True `1/32000 s` Electronic Shutter** | ⚠️ Calibrated to `1/25600 s` | Ver. `4.30` successfully captured EXIF `1/32000 s`, but direct linear 12-bit RAW photon measurement proved actual exposure was `-0.70 EV` below `1/16000` (~`1/26,000 s`), hitting IMX451E's mandatory 12-bit 4H physical floor (`36.75 µs ≈ 1/27,211 s`, `+0.23 EV` bright; 14-bit floor is `68.61 µs ≈ 1/14,575 s`). Ver. `4.31` calibrates honestly to **`1/16000 s` (14-bit) / `1/25600 s` (Force 12-bit)** for 0 EV accuracy. |
| **Mechanical Shutter > `1/8000 s` / > `10 fps` / Flash X-Sync > `1/250 s`** | ❌ Physical Limit (Hard-Locked) | Stock `BKID 0x02a60017` / `0x02a6001a` confirms `3.5–3.95 ms` mechanical curtain transit (`1/250 s` = `4.26 ms`). Hard-locked in code to protect the shutter unit; e-shutter flash sync (`1/8 s`) is bounded by 61MP ~`100 ms` readout. |
| **Full-Frame 61MP / 33MP `60 fps` Burst** | ❌ Sensor Bandwidth Limit | IMX451E 61MP full readout takes `100 ms` (14b) / `50 ms` (12b) (`10 / 18 fps` physical ceiling); APS-C 26MP 12b takes ~`33 ms` (`14–20 fps` real-world). Only 3×3-binned `6.7MP` (`8.3 ms`) or cropped 4K supports 60fps readout. |
| **0.5-Second Pre-Capture** | ❌ No Dormant CP Queue | Community `cjryrx/a7c2-precapture` activates a dormant factory TimeShift ring-buffer queue (`0x4172/0x4173`) on A7C II; binary audit of A7R V 4.00 CP confirms **no dormant TimeShift queue exists**. |
| **In-Camera Phone-Free Auto LCD Calibration** | ❌ Not Implemented | Camera lacks an internal colorimeter; `Display Calibration` (`0x641`) imports pre-calibrated [`dcal/DCAL.BIN`](dcal/DCAL.BIN) from SD root. |

---

## In-Camera Menu Map

| Menu Item | MID | Camera Menu Location | Prerequisites / Constraints | Output Path |
|---|---|---|---|---|
| **In-Camera Ultra HDR** | `0x63b` | `Shooting → Color/Tone` (below Custom Look) | Requires `RAW+JPG`; excludes Pixel Shift & Focus Bracket | `SD:/UHDR/` or in-place `/DCIM/` |
| **Multiple Exposure (Ghost)** | `0x63e` | `Shooting → Color/Tone` (below Ultra HDR) | Requires `JPG`; excludes Pixel Shift & Focus Bracket | `SD:/MEXP/` |
| **Rangefinder Brightlines** | `0x63c` | `Shooting → Image Quality/Rec` (below APS-C) | Overlay always available; `+Lossless Crop` requires `JPG` | `SD:/CROP/` |
| **Spot Meter / WB Meter** | `0x63d` | `Exposure/Color → Zebra Display` | Always available | Live EVF / LCD HUD |
| **Auto Focus Stacking** | `0x63f` | `Shooting → Drive Mode` (bottom) | Requires Drive Mode = Focus Bracket + `JPG` | `SD:/FSTACK/` or In-Album |
| **Multi-Shot Pixel Shift** | `0x640` | `Shooting → Drive Mode` (bottom) | Requires Pixel Shift Multi Shooting (4 or 16-shot); 4-shot 61MP True-RGB / 8-shot 120MP / 12-shot 180MP / 16-shot 240.8MP / 16-shot 61MP dual supersample | `SD:/PXSHIFT/` (In-Album with `RAW+JPG`) |
| **Still Shutter / AF Sound** | `0x636–63a` | `Setup → Sound Option` (Still only) | Cold-boot loads `.R5S`; auto-restores native sound in `Hi/Hi+` burst (`0x28b30e8`) | Camera speaker |
| **Movie REC Start / Stop Sound** | `0x645–648` | `Setup → Sound Option` (Movie/S&Q only) | Upstream gate + `adf_sys_set_path` wake — plays even when Sony Movie Audio is OFF | Movie REC cues |
| **LCD Calibration (DCL2 v2)** | `0x641` | `Setup → Finder/Monitor` (bottom) | Cold-boot loads 800 B `DCAL.BIN` from SD root | LCD calibrated live; EVF 100% factory passthrough |
| **Half-Shutter Hi-Res LV (`HD60`)** | `0x642` | `Setup → Finder/Monitor` (below Display Cal) | Default OFF; locks 3×3 60fps full-PDAF (`3168×2112`) on S1 half-press | Crisp EVF / LCD without half-shutter blur |
| **RAW Bit-Depth (14/12b)** | `0x643` | `Shooting → Drive Mode` (bottom) | `Auto` / `Force 14-bit` (`<= 1/16000`) / `Force 12-bit` (faster + unlocks **`1/25600 s`** E-shutter) | Live IMX451E ADC bit-depth & E-shutter cap |
| **Electronic Burst Boost (Hi++)** | `0x644` | `Shooting → Drive Mode` (bottom) | Uncaps Electronic Hi+ only; Mech/EFCS hard-locked `<=10fps`; excludes 5-way stackers | Higher Electronic Hi+ burst fps |
| **Info & Level (All-DISP)** | `0x446` | `Setup → Display Option` (below Waveform) | Toggle ON/OFF across All-Info, No-Info, Histogram & Waveform views | Live electronic level in all DISP modes |
| **Native 17³ 3D-LUT / Log / PPLUT1–4** | `0x09b` / `0x1f5` / `0x43c` | `Shooting → Image Quality (Log)` / `Color (LUT)` / `Display Option` | Import `.cube` from `SD:/PRIVATE/SONY/PRO/LUT/` into `User1–16`; Movie Fn `0x1e9`/`0x429` | Hardware VFX MLUT (Log Out0 bypass + Out1..3 LUT / PPLUT1–4 baked) |
| **3-Page Swipe Fn Menu & Web Configurator** | — | Press `Fn` / `Fn Menu Settings` / Web `#fn` tab | Swipe LCD left/right or press `Trash/C4` (`1/3`–`3/3`); place `FN3CFG.BIN` on SD root for cold-boot import (0-byte resets to defaults) | eMMC `FN3CFG.BIN` v3 (split Still/Movie Page 2, 15 custom icons) |

---

## System Architecture

```mermaid
flowchart TB
    subgraph Camera["Sony A7R V (AP ARM64 + CP RTOS)"]
        UI["Native Menus & LiveView GFX<br/>0x635..0x641 · 3-Page Fn · Constraints"]
        CP["CP Co-Processor<br/>DCL2 v2 LCD Cal · Spot Meter · Audio · 3D LUT"]
        Shot["Shutter / Exposure Events<br/>Non-Blocking Atomic Sequence"]
        Worker["Low-Priority Worker (SCHED_OTHER)"]
        Mutex["4-Way Auto Mutual Exclusion<br/>Ultra HDR / MEXP / Crop / Stack / 240MP"]
        Badge["Playback Hook 0x23de6b8<br/>Lock-Free <1us · UHDR Sprite"]
    end

    UI --> Mutex
    CP -->|"Shared Snapshot"| UI
    Shot --> Worker
    Mutex --> Worker
    Worker -->|"Ultra HDR / 15MP Night"| SD1["SD:/UHDR/ + 3-Entry MPF"]
    Worker -->|"Focus Stack (<=4 FDs)"| SD2["SD:/FSTACK/"]
    Worker -->|"4/8/12/16-Shot Pixel Shift (<=3 FDs)"| SD3["SD:/PXSHIFT/ (61MP/120MP/180MP/240.8MP)"]
    Worker -->|"MEXP / Lossless DCT Crop"| SD4["SD:/MEXP/ · SD:/CROP/"]
    SD1 -->|"eMMC v2 Index"| Badge
```

---

## Quick Build & Flash Guide (macOS Apple Silicon)

### Step 1: Companion Workbench & One-Time Trust Setup (`ArakiW/a7r5-rea`)

> Skip the trust-update command if your camera already has `a7r5-rea`'s community research public key (`research-public.pem`, SHA-256 `7f65b296...858a`) installed.

```sh
xcode-select --install
brew install uv llvm lld e2fsprogs libusb

git clone https://github.com/ArakiW/a7r5-rea.git
cd a7r5-rea
uv python install 3.14
A7R5_BUILD_PYTHON="$(uv python find 3.14)" sh scripts/bootstrap.sh
chmod 600 a7r5-dat-tool/keys/research-signing-private.pem

# Connect stock v4.00 camera in USB Mass Storage (MSC) mode (one-time only):
.venv/bin/python -B scripts/trust_update/update_trust.py --engine kit
```

Keep the automatically backed up `a7r5-rea/.local/trust-update-*/cnflasha1.img` safe!

### Step 2: Build & Sign `BODYDATA.DAT` from Source

1. Clone this repository alongside [`Aestate/A7R5-Toolbox`](https://github.com/Aestate/A7R5-Toolbox) (used by stage `02c-af-port` for AI Auto overlay extraction):

```sh
cd ..
git clone https://github.com/ArakiW/sony-a7r5-custom-firmware.git
git clone https://github.com/Aestate/A7R5-Toolbox.git
cd sony-a7r5-custom-firmware
```

2. Unpack and SHA-256 verify your legally obtained official Sony **A7R V 4.00 `BODYDATA.DAT`** in one command (automatically generates `inputs.json` paired with `../a7r5-rea/a7r5-dat-tool/keys/`):

```sh
../a7r5-rea/.venv/bin/python -B firmware/r5/prepare_stock_inputs.py \
  --stock-dat /path/to/R5_4.00_BODYDATA.DAT \
  --keys-dir ../a7r5-rea/a7r5-dat-tool/keys \
  --output ../stock-400-inputs
```

> To sign with a custom RSA-2048 keypair (or Hearts-Ace's key), set `R5_PUBLIC_KEY_SHA256=<your-sha256>` (or `R5_PUBLIC_KEY_SHA256=any`) without editing source files.

3. Pass your official **A7CR 2.01 `BODYDATA.DAT`** (donor cache auto-extracts on first run) and run the end-to-end build, static checks, AES encryption, RSA signing, and independent plaintext decrypt verification:

```sh
# Set --version higher than your camera's current firmware version (e.g. 4.11 or 4.80 on stock 4.00)
# Add --allow-different-compiler if building on Linux or a different clang version
A7R5_TOOLBOX_CORE=../A7R5-Toolbox/core \
../a7r5-rea/.venv/bin/python -B firmware/r5/build.py \
  --inputs ../stock-400-inputs/inputs.json \
  --a7cr-dat /path/to/A7CR_2.01_BODYDATA.DAT \
  --donor-cache ../a7cr-201-donor \
  --version 4.39 \
  --output ../build-r5-out \
  --stage all
```

### Step 3: Copy Cleanly to Slot 1 SD Card & Flash

**⚠️ macOS Pitfall**: Never drag `BODYDATA.DAT` in Finder—Finder creates a hidden `._BODYDATA.DAT` AppleDouble sidecar file that causes the camera updater to reject the file as an invalid version. Copy cleanly via Terminal to the **Slot 1** SD root:

```sh
# Replace /Volumes/UNTITLED with your Slot 1 mount point (check via diskutil list)
rm -f /Volumes/UNTITLED/BODYDATA.DAT /Volumes/UNTITLED/._BODYDATA.DAT
cp -X ../build-r5-out/package/BODYDATA.DAT /Volumes/UNTITLED/BODYDATA.DAT
xattr -c /Volumes/UNTITLED/BODYDATA.DAT
sync && diskutil eject /Volumes/UNTITLED
```

Insert into **SLOT 1** with a full battery and run `MENU → Setup → Setup Option → Version → Software Update`. For recovery or downgrading a custom version number (e.g., `4.54 → 0.00 → 4.11`), use RP2040-Zero MODE5 via [`ArakiW/a7r5-rea`](https://github.com/ArakiW/a7r5-rea).

---

## Standalone Host Tests (No Camera or External Samples Required)

```sh
# 1. Upstream runtime, CP generation, and LensWB host checks
python3 -B firmware/r5/run_checks.py --output /tmp/r5-host-checks

# 2. In-Camera Ultra HDR engine (ASan + UBSan)
clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror \
  -DR5_UHDR_HOST_TEST -Ifirmware/r5/ap -Ifirmware/r5/ap/shared -Ifirmware/r5/common \
  firmware/r5/tests/test_ultrahdr.c firmware/r5/ap/shared/r5_uhdr_engine.c firmware/r5/ap/r5_uhdr_runtime.c \
  -lm -o /tmp/test_ultrahdr && /tmp/test_ultrahdr

# 3. Panasonic-style Pro Tools (ASan + UBSan)
clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror \
  -DR5_PRO_HOST_TEST -DR5_UHDR_HOST_TEST -Ifirmware/r5/ap -Ifirmware/r5/ap/shared -Ifirmware/r5/common \
  firmware/r5/tests/test_pro_tools.c firmware/r5/ap/r5_pro_tools.c firmware/r5/ap/shared/r5_uhdr_engine.c \
  -lm -o /tmp/test_pro_tools && /tmp/test_pro_tools

# 4. Custom Focus Confirm Sound + CP Gain Guard (ASan + UBSan)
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

## Credits & License

- Upstream firmware baseline: [`Hearts-Ace/sony-a7r5-custom-firmware`](https://github.com/Hearts-Ace/sony-a7r5-custom-firmware)
- Companion flashing & recovery workbench: [`ArakiW/a7r5-rea`](https://github.com/ArakiW/a7r5-rea) (forked from [`Liwenru88/a7r5-rea`](https://github.com/Liwenru88/a7r5-rea))
- Dedicated Ultra HDR technical repository: [`ArakiW/a7r5-ultrahdr`](https://github.com/ArakiW/a7r5-ultrahdr)
- Community research pioneers: [`Erlla/sony-a7m4-custom-firmware`](https://github.com/Erlla/sony-a7m4-custom-firmware), [`Aestate/A7R5-Toolbox`](https://github.com/Aestate/A7R5-Toolbox), [`DavidBuchanan314/ILCE-7M4-RE`](https://github.com/DavidBuchanan314/ILCE-7M4-RE), [`ma1co/Sony-PMCA-RE`](https://github.com/ma1co/Sony-PMCA-RE)
- License: See [`LICENSE`](LICENSE) and [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
