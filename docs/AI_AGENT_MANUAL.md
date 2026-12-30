# 🤖 AI Agent 专用操作手册（A7R5 Custom Firmware Ver. 4.47 & Studio Workbench）

> **目标读者**：Claude Code、Cursor、Antigravity、Codex、Gemini CLI 等 AI 编程/部署代理。  
> **人类用户请先看**：[桌面刷写台仓库 A7R5 Studio Workbench](https://github.com/ArakiW/a7r5-studio-workbench) · [固件源码仓库 sony-a7r5-custom-firmware](https://github.com/ArakiW/sony-a7r5-custom-firmware) · [一键复制 AI 启动指令](AUTO_DEPLOY_PROMPT.md)

---

## 1. 三仓库架构与精确职责（不要混淆）

| 仓库 | URL | 职责 | 什么时候用 |
|---|---|---|---|
| **① 首次信任与救砖工具** | `https://github.com/ArakiW/a7r5-rea` | 纯原厂 `4.00` 首次读取并备份 `cnflasha1.img` + 写入社区研究公钥（已合并 PR #1，默认 `--engine libjit`）；含 `a7r5-fastboot` RP2040 MODE5 救砖与 `restore-usb.command` | **第 1 步（原厂首次必做；原机备份强烈推荐）**；已刷过魔改机身跳过 |
| **② 固件源码与全量卡资源** | `https://github.com/ArakiW/sony-a7r5-custom-firmware` | Ver. `4.47`（基线 R5 `4.85` + `DCL3 v3`）完整 AP/CP/AVCAM/MPR 源码、模块化构建器 `firmware/r5/build.py`、100% 自包含 AI Auto 配方（免 `A7R5-Toolbox`）、864 B `DCAL.BIN`、67 首 `.R5S` 音效、30/15 槽滤镜包、中英说明书 | 本地命令行编译、审阅固件代码、同步配套资源 |
| **③ 跨平台桌面刷写台** | `https://github.com/ArakiW/a7r5-studio-workbench` | Electron + React（macOS arm64/x64 & Windows x64）图形化 5 步向导、19 模块热功耗裁剪、内置纯 Python 原厂 `4.00` 解包器 `electron/stock_prep.py`、零内置密钥拉取、冷缓存防坏刷卡台、3 页 Fn 可视化编辑器 | **绝大多数 Mac/Windows 用户首选入口**（Release 附免安装全量包） |

---

## 2. 绝对禁止违反的安全红线（Hard Safety Invariants）

1. **零私钥 / 零原厂固件入库**：严禁将 `*.pem`、索尼 `BODYDATA.DAT`、`cnflasha1.img`、`nflasha*` 或含用户本机路径的 `inputs.json` 提交到任何 Git 仓库、Release 压缩包或公开日志。
2. **所有真机写入必须经过人工确认闸门**：在执行 `update_trust.py`（改写相机 eMMC）或写入 SD 卡（`BODYDATA.DAT`）前，**必须列出精确命令、目标设备/卷路径与大小**，暂停等待用户明确确认。
3. **机械快门与原厂硬件保护不可碰**：
   - `AVCAM` 分区必须 100% 逐字节原厂；
   - 机械/前帘快门永久硬锁 `<= 1/8000 s` 且 `<= 10 fps`；
   - 电子快门 `1/25600 s` 必须强耦合 `RAW 12-bit`（`14-bit` 封顶 `1/16000 s`）；
   - 原厂电池温控 / 充放电 / 低电关机保护不可破坏。
4. **OSAL Inbound IPC 线程 100% 无锁铁律（Ver. 4.47 根治死锁的关键）**：
   - 严禁在 `r5_filter_dispatch_inbound` 及其任何可达函数（`r5_uhdr_inbound`、`r5_pro_inbound`、`r5sound_inbound` 等）或媒体/LiveView 绘制回调中调用索尼全局 APID 模型锁 `0x2e7d208`（`r5_ui_native_model_lock`）或任何内部抢该锁的原厂 getter（`r5_native_drive_mode_get` `0x1bfa8a8`、`r5_native_pxshift_mode_get` `0x1c348ac`、`r5_native_file_format_get` `0x1c451d4` 等），否则与主线程形成 AB-BA 死锁（表现：能对焦、无法拍照/进菜单/关机）。
5. **固件版本号硬规则**：
   - 目标 `--version` 格式必须为 `X.YY`（`4.01`–`9.99`），严格高于官方基线 `4.00` 且严格高于机身当前已装版本；
   - 若要降级（例如 `4.80 → 4.47` 或回退官方 `4.00`），必须使用 `a7r5-rea/a7r5-fastboot` 的 RP2040-Zero **MODE5** 强制升级。

---

## 3. 必需外部素材与校验指纹（严禁猜路径或跳过校验）

### 3.1 上游社区签名密钥（零内置，按需从白名单拉取）
- **优先拉取地址**（Cloudflare 只读白名单代理）：`https://gamelab.phd/api/a7r5-keys`
  - 清单：`https://gamelab.phd/api/a7r5-keys/manifest.json`
  - `research-public.pem`（`451 B`，SHA-256 `7f65b296987df665da217de514e785f75238e686ddd18952fa425fc47e8c858a`）
  - `sony-original-public.pem`（`451 B`，SHA-256 `8281413b5607446939613e07d020b2c7d8ee2371349099de56bc8288f7be0a43`）
  - `research-signing-private.pem`（`1703 B`，SHA-256 `3c64a0897fca201a5c14f887250e4c830b621a5063a35197e8e38282f6841c0d`，POSIX 上必须 `chmod 600`）
- **备用源**：`ArakiW/a7r5-rea` 仓库 `a7r5-dat-tool/keys/`。

### 3.2 原厂固件输入（由用户自行从索尼官网合法获取）
- **Sony ILCE-7RM5 (A7R V) Ver. `4.00` `BODYDATA.DAT`（必填）**
  - 大小：`754,525,608` 字节
  - SHA-256：`51e1176a255a9a4b4782dfbcfa6c5f332b71173bdfe9ed2bcf4fca6bcbc6c2e2`
  - 纯 Python 一键解包（macOS & Windows 通用，无需 `mount` / `7z`）：
    ```bash
    python -X utf8 -B electron/stock_prep.py \
      --stock-dat "<A7R5_4.00_BODYDATA.DAT>" \
      --firmware-root "<path/to/firmware/r5>" \
      --output "<stock-400-inputs>"
    ```
    自动生成并逐字节校验全部 9 项输入与 `stock-400-inputs/inputs.json`。
- **Sony ILCE-7CR Ver. `2.01` `BODYDATA.DAT`（可选）**
  - 仅在启用 `ai_auto_af`（AI Auto 自动主体识别）时需要；`firmware/r5/af_port/af_recipes.json.xz` 已 100% 自包含，**不再需要外部 `A7R5-Toolbox`**！
  - 若使用 `--features` 裁剪掉 `ai_auto_af`（例如 `ice_cool_pure` 预设），则完全不需要 A7CR 供体。

---

## 4. 关键数据结构与真机验收规范（AI 修改/调试必读）

| 文件 / 模块 | 精确规范（Ver. 4.47） | 常见踩坑 |
|---|---|---|
| **`DCAL.BIN`** | **864 字节 `DCL3` v3**（`magic="DCL3", ver=3`），12 路 VPH 硬件校色，ΔE₀₀=0.40 | **旧版 800 B `DCL2` 会被 4.47 拒收！** 必须同步 `tools/display-cal-cam/solver/DCAL.BIN` |
| **`FN3CFG.BIN`** | `320` 字节 v3 + IEEE CRC-32；静态自定义快门音 MID = **`0x64a`**，LocalSend = **`0x649`** | **绝不能使用 `0x636`**（索尼原厂 `MENU_ID_INVALID` 哨兵，会破坏录像提示音并被 `r5_fn_pages.c` 拒绝） |
| **`*.R5S` 音效** | 放入 Slot 1 SD 卡根目录，冷启动导入，**机内上限 `60` 首**（`R5SOUND_MAX_FILES = 60`） | 全量社区包有 67 首，一键同步时自动去重并保留前 60 首 |
| **eMMC 持久化目录** | `/usr/data/lut/`（挂载于 `/dev/nflasha30`，经 `r5_lut_mount_guard` 校验） | 含 `PROTOOLS.BIN`（24 B `R5PT` v2）、`UHDR_CFG.BIN`、`STACK_CFG.BIN` 等 |
| **日志埋点（排错唯一依据）** | `A:/R5HDR.LOG`、`B:/R5HDR.LOG`、`R5SOUND.LOG`、`R5LSEND.LOG`、`R5AIRDROP.LOG` | 4.47 启动首行必现 `BUILD_R5UHDR_447`；双卡隔离看末参盘符 `0x41='A'` / `0x42='B'`；超 48 张看 `FSTACK_CAP48` / `FSTACK_TRUNC` |
| **构建资源红线** | AP Extra RX ≤ `21,984 B`（当前 `21,738 B`）；AP BSS ≤ `131,072 B`（当前 `125,204 B`） | 新增 AP 代码优先放 Main RX（50 KiB+ 富余）；修改 C/Py 后必须重跑 `freeze_sources.py --write` 与 `run_checks.py` |

---

## 5. 跨平台安全写卡与排错铁律（macOS & Windows）

### macOS（极易踩坑，AI 务必严格遵守）
1. **绝不硬编码 `/Volumes/Untitled` vs `/Volumes/Untitled 1`**：双卡相机每次重连 USB，macOS 都可能互换盘名！必须动态校验目标卷是否含 `DCAL.BIN` / `R5NATIVE.BIN` 及容量（CFexpress A ~477 GiB vs SD ~235 GiB）来确认 **Slot 1**。
2. **检查卡槽 2 不能残留旧 `BODYDATA.DAT`**：若卡槽 2 也有旧 `BODYDATA.DAT`，先询问用户后清理。
3. **禁止 Finder 拷贝，必须冷缓存真回读 + 全盘弹出**：
   - 使用无扩展属性写入（`cp -X` 或 Python `os.write` + `os.fsync` + `fcntl(F_FULLFSYNC)` + `xattr -c` + 删 `._BODYDATA.DAT` + `sync`）；
   - 通过 `diskutil unmount <dev>` → `diskutil mount <dev>`（重查 `Mount Point`）执行**冷缓存 SHA-256 全量回读**，防止 macOS 页缓存伪通过导致刷卡 7-7 闪红灯；
   - 必须对全部索尼相机 LUN（Slot 1、Slot 2、`PMHOME`）执行 **`diskutil eject`**（禁止只 `unmount`）。

### Windows 10/11 (x64)
1. 工具链：`winget install Python.Python.3.12 LLVM.LLVM` + `python -m pip install pyelftools capstone pycryptodomex cryptography numpy`；
2. 构建：`build.py` 在 Windows 下会自动跳过 `e2fsck` 并改用纯 Python 逐字节 ext2 回读校验，务必加 `--skip-host-checks`（ASan 主机测试仅在 POSIX 跑）；
3. 写卡：优先使用 `A7R5 Studio Workbench.exe`（自动执行 `fsync` + `Write-VolumeCache` + 全量 SHA-256 回读 + 安全弹出）。

---

## 6. 标准编译与验证命令速查（供 AI 直接调用）

```bash
# 1. 校验 19 模块耦合与 6 套预设
python -X utf8 -B firmware/r5/features.py --dump-catalog

# 2. 修改源码后刷新 sources.lock.json 并跑主机 ASan+UBSan 全套回归（macOS/Linux）
python -X utf8 -B firmware/r5/freeze_sources.py --write
python -X utf8 -B firmware/r5/run_checks.py --output ./checks-out

# 3. 完整编译 Ver. 4.47 满血版（含 AI Auto）
python -X utf8 -B firmware/r5/build.py \
  --inputs stock-400-inputs/inputs.json \
  --a7cr-dat "<A7CR_2.01_BODYDATA.DAT>" \
  --donor-cache ./a7cr-donor-cache \
  --version 4.47 \
  --output ./build-447-out \
  --stage all

# 4. 冰凉极省电裁剪版（5/19 模块，免 A7CR 2.01 供体）
python -X utf8 -B firmware/r5/features.py --preset ice_cool_pure > ice.json
python -X utf8 -B firmware/r5/build.py \
  --inputs stock-400-inputs/inputs.json \
  --features ice.json \
  --version 4.47 \
  --output ./build-ice-out \
  --stage all
```
