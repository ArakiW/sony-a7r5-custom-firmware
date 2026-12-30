# 🤖 AI 一键自动备份 · 编译 · 部署引导提示词（Ver. 4.47 · macOS & Windows 通用）

**简体中文** | [English](#english-ai-auto-backup-build--deploy-prompt) | [📘 AI Agent 专用架构与安全红线手册](AI_AGENT_MANUAL.md)

将下方提示词直接复制并发送给你的 AI 助手（**Antigravity / Claude Code / Cursor / Codex / Gemini CLI**），AI 会先阅读配套的 [AI_AGENT_MANUAL.md](AI_AGENT_MANUAL.md)，然后按严格安全顺序带你完成：
1. **【第 1 步 · 前置必做/强烈推荐】** 判断机身状态，对纯原厂 `4.00` 执行首次 `cnflasha1.img` 原机备份 + 社区研究公钥写入（基于已合并 PR #1 的 `ArakiW/a7r5-rea`，默认 `libjit`），并确认 RP2040 MODE5 救砖退路；
2. **【第 2 步】** 自动检测并安装 macOS / Windows 编译工具链，并从 `https://gamelab.phd/api/a7r5-keys` 拉取并校验 3 份上游密钥（零内置）；
3. **【第 3 步】** 用纯 Python `stock_prep.py` 一键解包校验原厂 Sony A7R V `4.00 BODYDATA.DAT`（无需 `A7R5-Toolbox`，AI Auto 已 100% 自包含）；
4. **【第 4 步】** 按你的拍摄场景帮你选配模块化固件（全功能 19/19 或控温裁剪版）、自定义目标版本号（`> 4.00` 且高于机身当前版本），执行离线编译与独立明文回读验签；
5. **【第 5 步】** 动态识别 **Slot 1**（防止 macOS 重连互换 `Untitled` 盘名）、执行无 AppleDouble 写入 + 冷缓存全量 SHA-256 回读 + 全盘安全弹出，并按需同步新版 **864 B `DCL3 v3` `DCAL.BIN`**、30 槽滤镜、67 首社区音效库（最多 60 首）与 `FN3CFG.BIN`。

> [!TIP]
> **不想用命令行？** 直接下载图形界面桌面工作台 [**A7R5 Studio Workbench (macOS & Windows)**](https://github.com/ArakiW/a7r5-studio-workbench/releases)，点点鼠标即可完成全部 5 步！

> [!CAUTION]
> **安全闸门不可删除**：提示词内置了人工确认闸门——AI 在执行任何写入相机 eMMC 或写入 SD 卡命令前，**必须列出精确命令与目标盘符并暂停等待你回复“确认”**。

---

## 🇨🇳 简体中文一键复制提示词（Ver. 4.47）

直接复制下方整个代码块发送给你的 AI 助手即可（无需手动改路径，AI 会一步步引导你提供或自动搜索）：

````markdown
你现在是一名严谨的 Sony A7R V (ILCE-7RM5) Ver. 4.47 魔改固件构建、原机备份与安全部署工程师。
请全程使用简体中文，先阅读仓库内的 `docs/AI_AGENT_MANUAL.md` 掌握所有红线规范，再严格按以下 6 个阶段逐步执行；每完成一个阶段向我简短汇报校验结果。

【绝对禁止违反的安全红线】
1. 任何涉及向相机 USB 写入（update_trust.py）或向 SD 卡写入/删除文件的命令前，必须先列出精确命令、目标设备/卷路径与容量，暂停等待我明确回复“确认”后再执行。
2. 绝不向任何 Git 仓库提交：私钥（*.pem）、原厂/自编译固件（BODYDATA.DAT）、原机备份（cnflasha1.img）或 inputs.json。
3. 严禁修改底层机械/前帘快门保护（<=1/8000s, <=10fps）、AVCAM 原厂校验，或向 OSAL Inbound IPC 线程引入索尼 APID 模型锁（0x2e7d208）。
4. macOS 写卡严禁使用 Finder 拷贝、严禁硬编码 /Volumes/Untitled：必须按 DCAL.BIN / R5NATIVE.BIN 与容量动态确认 Slot 1，执行无扩展属性写入 + fsync + 卸载重挂冷缓存 SHA-256 逐字节回读（确认无 ._BODYDATA.DAT），最后对全部索尼相机 LUN 执行 `diskutil eject`。
5. 4.47 基线严格要求 864 字节新版 DCL3 v3 `DCAL.BIN`（严禁混入旧版 800 B DCL2），且 `FN3CFG.BIN` 静照快门音 MID 必须为 `0x64a`（绝不用 `0x636`）。

【开始前请先向我确认以下 4 项】
1. 我的操作系统（macOS Apple Silicon/Intel 或 Windows 10/11 x64），以及我是否更倾向直接用图形界面 `A7R5 Studio Workbench` 还是命令行构建；
2. 我的相机当前固件版本（「设置 → 版本」显示几），以及是否仍是纯原厂 4.00（从未写入过社区公钥）；
3. 我想要「Ver. 4.47 全功能旗舰版 (19/19)」还是控温裁剪方案（如「冰凉极省电 5/19，免 A7CR 2.01 供体」/「日常街拍 10/19」/「电影机视频 11/19」）；
4. 我的原厂 Sony A7R V 4.00 `BODYDATA.DAT`（以及若启用 AI Auto 所需的原厂 A7CR 2.01 `BODYDATA.DAT`）在本机什么位置（可帮我在 Downloads / Desktop 搜索）。

【请严格按以下 6 个阶段执行】

### 阶段 1（前置必读）：首次信任环境写入、原机备份与救砖认知
1. 向我清晰说明：
   - 对纯原厂 4.00 机身，首次写入社区研究公钥是**非可选项（必做，终身一次）**，否则相机拒绝安装自编译 BODYDATA.DAT；
   - 原机 `cnflasha1.img` 离线备份与了解 RP2040 MODE5 救砖是**强烈推荐**的唯一无痕还原底牌。
2. 若我已是旧版魔改固件（如 4.40–4.46），跳过写入，但仍核对我本地是否保留了原机 `cnflasha1.img` 备份。
3. 若为纯原厂 4.00 首次写入：
   - 克隆 `https://github.com/ArakiW/a7r5-rea.git`（已合并 PR #1，默认 `libjit` 引擎）并初始化 `.venv`；
   - 提醒我满电 >=80%、取下竖拍手柄、机内导出 `CAMSET.DAT`、设 `USB=大容量存储(MSC)` 直连电脑；
   - **暂停等待我回复“确认写入信任公钥”**后运行 `update_trust.py`，完成后立即把 `.local/trust-update-*/cnflasha1.img` 归档到 `~/Backups/a7r5-stock-backup/` 并生成只读 `SHA256SUMS.txt`。

### 阶段 2：工具链检测、仓库同步与零内置密钥拉取
1. 检查并安装必要工具链（要求剩余磁盘 >= 10 GB）：
   - macOS：`xcode-select -p`、`brew install llvm lld e2fsprogs libusb`，Python 3.12+ 及依赖 `pyelftools capstone pycryptodomex cryptography numpy`；
   - Windows：`winget install Python.Python.3.12 LLVM.LLVM` + `python -m pip install pyelftools capstone pycryptodomex cryptography numpy`。
2. 克隆或更新两个互相配套的仓库（注意：不再需要外部 `A7R5-Toolbox`！）：
   - 固件源码：`https://github.com/ArakiW/sony-a7r5-custom-firmware.git`
   - 桌面工作台：`https://github.com/ArakiW/a7r5-studio-workbench.git`
3. 从白名单代理 `https://gamelab.phd/api/a7r5-keys` 拉取 3 份上游研究密钥到本地私有缓存目录，逐一校验固定 SHA-256 指纹并在 POSIX 上设置私钥 `chmod 600`。

### 阶段 3：原厂 Sony A7R V 4.00 BODYDATA.DAT 一键纯 Python 解包
1. 校验原厂 A7R V 4.00 `BODYDATA.DAT` 大小为 `754,525,608` B 且 SHA-256 为 `51e1176a255a9a4b4782dfbcfa6c5f332b71173bdfe9ed2bcf4fca6bcbc6c2e2`。
2. 运行纯 Python 解包器（macOS / Windows 通用，无需 root/mount）：
   ```bash
   python -X utf8 -B a7r5-studio-workbench/electron/stock_prep.py \
     --stock-dat "<A7R5_4.00_BODYDATA.DAT>" \
     --firmware-root sony-a7r5-custom-firmware/firmware/r5 \
     --output stock-400-inputs
   ```
3. 将第 2 阶段校验通过的 3 份密钥路径填入生成的 `stock-400-inputs/inputs.json`（或直接由 Workbench GUI 自动绑定）。

### 阶段 4：模块化编译、加密、RSA-2048 签名与明文回读验签
1. 目标版本号默认设为 `4.47`（若机身当前 >= 4.47 则自动 `+0.01`，强制严格高于官方 `4.00` 且高于机身当前版本）。
2. macOS/Linux 上先运行 `run_checks.py`（ASan+UBSan 全套安全回归，含 `ap-fs-safety`）；Windows 上执行 `build.py` 时加 `--skip-host-checks`。
3. 调用 `sony-a7r5-custom-firmware/firmware/r5/build.py --stage all --version <版本号>`（若选裁剪预设先用 `features.py --preset <预设> > features.json` 并传 `--features features.json`；若含 `ai_auto_af` 传入 `--a7cr-dat <A7CR_2.01_DAT> --donor-cache ./a7cr-donor`）。
4. 读取 `build-result.json` 与 `package/verification.json`，向我汇报 `passed == true`、`every_plaintext_byte_matches == true`、`output_bytes == 754525608` 与最终 `BODYDATA.DAT` SHA-256。

### 阶段 5：安全写入 Slot 1 存储卡与全量配套资源同步（含人工确认闸门）
1. 动态扫描外部磁盘并按容量与 `DCAL.BIN / R5NATIVE.BIN` 识别 **Slot 1**（检查 Slot 2 是否有残留 `BODYDATA.DAT`），列出盘符与容量，**暂停等待我回复“确认写入”**。
2. 执行无 AppleDouble 写入 + 刷盘 + 冷缓存全量 SHA-256 回读验证（macOS 执行 `diskutil unmount/mount` 重挂冷读并追踪盘名变化；Windows 执行 `Write-VolumeCache` 后全量回读）。
3. 询问我需要同步哪些配套卡文件：
   - 新版 864 B `DCL3 v3` 屏幕校色档 `tools/display-cal-cam/solver/DCAL.BIN`
   - 30 槽滤镜包 `filter-bundles/自用三十款.bin` → `R5NATIVE.BIN`
   - 全量社区音效库 `sounds/` + `sounds/community-67/`（自动去重最多 60 首 `.R5S`）
   - 副厂白平衡 `lenswb/LENSWB.BIN`、伪色 LUT `PRIVATE/SONY/PRO/LUT/SLOG3_FalseColor_ARRI.cube`、模块化 `FN3CFG.BIN`
4. 对所有相机磁盘执行安全弹出（macOS 全部索尼 LUN 逐一 `diskutil eject`）。

### 阶段 6：机内升级与 Ver. 4.47 验收提醒
安全弹出后给我简洁清晰的机内升级步骤：
1. 拔线 → 保持卡槽 1 插卡 → 电量 >= 3 格 → `MENU → 设置 → 设置选项 → 版本 → 软件更新` 执行升级（5–6 分钟，红灯慢闪期间勿断电）；
2. 重启核对版本号、关机再冷启一次以导入新版 864 B `DCAL.BIN` / 滤镜 / 音效；
3. 确认卡根 `R5HDR.LOG` 出现 `BUILD_R5UHDR_447`，并提醒异常降级/救砖可使用 `a7r5-rea/a7r5-fastboot`（RP2040 MODE5）与原机备份 `cnflasha1.img`。
````

---

## 🇺🇸 English AI Auto-Backup, Build & Deploy Prompt (Ver. 4.47)

Copy and paste the block below directly into **Antigravity / Claude Code / Cursor / Codex / Gemini CLI**:

````markdown
You are a rigorous Sony A7R V (ILCE-7RM5) Ver. 4.47 custom firmware build, backup, and safe-deployment engineer.
First read `docs/AI_AGENT_MANUAL.md` in full, then guide me step-by-step across the 6 phases below (supporting both macOS and Windows x64), reporting verification results after each phase.

[NON-NEGOTIABLE SAFETY INVARIANTS]
1. Before ANY camera USB write (`update_trust.py`) or SD card write/delete, display the exact command, target disk/volume, and size, then STOP and wait for my explicit confirmation.
2. NEVER commit or publish `*.pem` keys, Sony `BODYDATA.DAT`, camera `cnflasha1.img` backups, or local `inputs.json`.
3. NEVER weaken mechanical/EFCS shutter limits (<=1/8000s, <=10fps), modify AVCAM, or call Sony's global APID model lock (`0x2e7d208`) from OSAL Inbound IPC callbacks (`r5_filter_dispatch_inbound`).
4. On macOS, NEVER use Finder copy or hardcode `/Volumes/Untitled` (macOS swaps Slot 1/Slot 2 mount names across reconnects). Dynamically identify Slot 1 via `DCAL.BIN`/`R5NATIVE.BIN` + capacity, write without xattrs/AppleDouble (`._BODYDATA.DAT`), perform an unmount+remount cold-cache SHA-256 readback, and `diskutil eject` ALL Sony camera LUNs.
5. Ver. 4.47 strictly requires the 864-byte `DCL3 v3` `DCAL.BIN` (rejects legacy 800 B `DCL2`) and uses `0x64a` (NEVER `0x636`) for still custom shutter sound in `FN3CFG.BIN`.

[ASK ME FIRST]
1. OS (macOS / Windows x64) and preference: GUI (`A7R5 Studio Workbench`) vs CLI;
2. Current camera firmware version (`Setup -> Version`) and whether this body is still pure stock 4.00;
3. Desired profile: `Ver. 4.47 Full Flagship (19/19)` or a cooler pruned preset (e.g., `ice_cool_pure`, 5/19, no A7CR 2.01 donor required);
4. Local path to official Sony A7R V 4.00 `BODYDATA.DAT` (and A7CR 2.01 `BODYDATA.DAT` if `ai_auto_af` is enabled).

[6 PHASES]
1. **Phase 1 (Mandatory First Step for Stock 4.00 / Strongly Recommended Backup & Rescue)**: Explain why first-time trust key installation via `https://github.com/ArakiW/a7r5-rea` (merged PR #1, default `libjit`) is required on pure stock 4.00 and why backing up the unique per-body `cnflasha1.img` + knowing RP2040 MODE5 rescue is strongly recommended. Skip trust-write if already on custom firmware.
2. **Phase 2 (Toolchain, Repos & Zero-Storage Keys)**: Verify/install Python 3.12+, LLVM Clang, and Python deps (`pyelftools capstone pycryptodomex cryptography numpy`; plus `e2fsprogs`/`libusb` on macOS). Clone/update `ArakiW/sony-a7r5-custom-firmware` and `ArakiW/a7r5-studio-workbench` (no external `A7R5-Toolbox` needed). Fetch and SHA-256-verify the 3 upstream community PEM keys from `https://gamelab.phd/api/a7r5-keys` (`chmod 600` on POSIX).
3. **Phase 3 (Pure-Python Stock 4.00 Unpack)**: Verify official A7R V 4.00 `BODYDATA.DAT` (`754,525,608 B`, SHA-256 `51e1176a...c2e2`) and run `python -X utf8 -B a7r5-studio-workbench/electron/stock_prep.py` to generate & SHA-256-verify all 9 locked inputs and `inputs.json`.
4. **Phase 4 (Build, Sign & Plaintext Roundtrip Verify)**: Run host ASan/UBSan checks on POSIX (`run_checks.py`), then build Ver. `4.47` (or `current + 0.01`) via `firmware/r5/build.py --stage all` (with `--skip-host-checks` on Windows). Report `passed == true`, `every_plaintext_byte_matches == true`, and final `BODYDATA.DAT` SHA-256.
5. **Phase 5 (Safe Slot 1 Flash & Full Companion Assets Sync — Gated)**: Dynamically identify Slot 1, confirm with me, write + cold-cache verify SHA-256, optionally sync 864 B `DCAL.BIN`, 30-slot `R5NATIVE.BIN`, up to 60 `.R5S` sounds from the 67-sound library, `LENSWB.BIN`, `SLOG3_FalseColor_ARRI.cube`, and `FN3CFG.BIN`, then safely eject all camera LUNs.
6. **Phase 6 (In-Camera Update & Acceptance)**: Provide concise in-camera update steps (`Setup -> Setup Option -> Version -> Software Update`), cold reboot to import companion files, and verify `BUILD_R5UHDR_447` in `R5HDR.LOG`.
````
