# 技术存档：原 README（项目放弃前的版本）

> **存档说明（2026-12-17）**：这是项目被判定为失败并放弃之前的技术 README 原文，仅作存档。
> 当时的状态表、快速开始、验收口径、AI 交接说明仍可供查阅（尤其是想知道“这个引擎到底做了什么、做到什么程度”的读者），但**不再代表项目的当前计划**。
> 作者已停止 CSE 研究并转向 Godot；完整的前因后果与复盘见根目录 [`README.md`](../README.md)。
>
> 以下状态快照只对应代码提交 `25ef656f`（2026-12-17），之后没有继续开发、正式验收或 K90 真机测试。

---

# 适配云服务器的游戏引擎 · CSE（Cloud-Software Engine）

**在无 GPU 的 Windows 云服务器上运行的纯 CPU 游戏引擎底座与《破裂的世界》技术演示。**

本仓库是基于 [raysan5/raylib](https://github.com/raysan5/raylib) 6.x 的非官方 Fork：raylib 继续负责 Windows 窗口、输入、计时与音频；**所有游戏像素由自研 CSE 纯 CPU 渲染管线计算**（RGB565 颜色 + D16 深度软光栅、预乘 RGBA 叠层、SSE2 合成、GDI 呈现）。同一套场景、对话、状态机与分层结果同时用于 Windows 桌面和 Android arm64（GLES 2.0）技术演示。

> **一句话定位**：这不是完整 RPG，也不是通用商业引擎，而是一个**可运行、可试玩、可继续开发的纯 CPU 技术里程碑**。后续 AI 请先读 [`AGENTS.md`](../AGENTS.md) 与 [`docs/AI_GUIDE.md`](AI_GUIDE.md)。

![Windows 技术演示 · 裂隙观测台](../reports/dev_bench.png)

---

## 1. 当前状态（2026-12-17）

| 项目 | 状态 | 证据 / 说明 |
| --- | --- | --- |
| Windows 引擎与可交互技术演示 | ✅ 已构建、可运行 | [`dist/windows/cse_demo.exe`](../dist/windows/cse_demo.exe)（附 `resources/`）；约 8,200 行 C 源码/头文件（37 个文件），见 [`engine/src`](../engine/src) |
| 应用内自检 | ✅ **11 / 11 通过** | [`reports/selftest.json`](../reports/selftest.json)、[`reports/selftest.png`](../reports/selftest.png)（真实窗口、音频与呈现，非模拟） |
| Windows 性能硬门槛（正式验收） | ⚠️ **未完成正式验收** | 开发期安静环境短测曾达标（约 103 FPS 平均 / 92 FPS 最差 1 秒 / p95 12.2 ms / 慢帧 0%）；但 **3 轮正式基准、profile 归档与 30 分钟 soak 尚未跑完**。当前 `reports/dev_bench.json` 是一次受并行构建干扰的 FAIL 记录（平均 71.57 FPS、p95 27.89 ms），不能作为通过结论 |
| 自动化测试（CTest） | ⚠️ **9 / 10 通过（当前磁盘实测）** | 10 个测试程序位于 [`engine/tests`](../engine/tests)；`cse_test_overlay` 还有 3 条断言失败（圆角抗锯齿计数、1px 线邻行、RGB565 合成期望值），其余 9 个通过。最终修正与回归尚未完成 |
| Android APK | ✅ 已用最新源码重建并完成**主机侧**验证 33 / 33；⚠️ 真机未测 | [`dist/cse-demo-android-arm64-v8a.apk`](../dist/cse-demo-android-arm64-v8a.apk)、[`reports/android_apk_validation.json`](../reports/android_apk_validation.json) |
| 面向后续 AI 的说明书 | ✅ 已落盘 | [`AGENTS.md`](../AGENTS.md)、[`docs/AI_GUIDE.md`](AI_GUIDE.md)（约 98 KB）；配套架构、数据格式、验收、Android、许可文档均见 [`docs/`](../docs) |
| 桌面键鼠完整流程人工验证 | ⚠️ 未完成真实桌面自动化 | 逻辑已有单元/集成测试覆盖；因桌面自动化审批超时，未做真实鼠标/键盘全流程手测 |
| 独立代码审查 | ⚠️ 未完成 | 审查代理因额度中断，只有探测记录，没有最终审查报告；Android GLES 路径仍有未经真机验证的残余风险 |
| Git 状态 | 已提交并推送到本仓库 `master` | 历史调研 README 已被本文件替换；构建缓存、NDK、临时文件不入库 |

**诚实结论**：核心引擎、桌面演示、Android 主机侧打包、AI 文档已落盘；**正式 Windows 验收、测试全绿、30 分钟稳定性与 K90 真机验证仍未闭环**。不要把“可运行”当作“已正式验收”。

---

## 2. 它现在能做什么

技术演示《破裂的世界 · 裂隙观测台》（仅 960×540 逻辑分辨率）：

- 固定斜俯视场景“裂隙观测台”：预渲染星空/星云/裂隙/棋盘石板/符文环/崖体背景，**零逐帧背景重绘**。
- 12 个程序化 Q 版低模角色（主角岚、史莱姆、盗贼、魔像、骑士、法师），CPU 骨骼变换 + 每顶点单骨骼刚性绑定/分件蒙皮；两骨权重混合在数据结构中预留但演示模型未使用。
- 7 个动态道具（晶体、旗帜）、4 个地面预警区、96 个粒子、主角挥击斩击特效。
- 中文 HUD、分支对话、状态提示、自检结果页；全部使用 OFL 开源中文字体。
- 键鼠/触屏两套布局；移动、攻击、对话推进、分支选项、自检、存/读档、截图。
- 原创合成主题循环（24 s）与 5 个音效，经 raylib/miniaudio 播放。
- 无窗口自检/基准/CSV/分项 profile；结果页与场景可保存 PNG。
- 自研软光栅 + 缓存架构；开发期 960×540 短测达到约 100 FPS 量级（安静主机、非正式结果）。

**不包含**：正式 RPG 剧情/关卡、HP/伤害/背包/任务/敌人 AI、日历/好感度、编辑品/热重载、多场景切换、网络/联机、高 DPI 适配。Android 版是复用同一数据/状态层的技术演示，**未在真机或模拟器上运行过**。

---

## 3. 快速开始

### 3.1 直接运行 Windows 预构建版（无需编译）

要求：Windows 10/11 x64、无需 GPU 或显卡驱动；预构建目录包含 EXE 与 `resources/`（如系统缺少新版 MSVC 运行库，可安装微软官方 VC++ 2015–2022 x64 Redistributable，或直接用源码重新构建）：

```powershell
cd dist\windows
.\cse_demo.exe
```

也可以在仓库根运行：`.\dist\windows\cse_demo.exe`（会读取仓库根的 `resources/`）。

| 输入 | 动作 |
| --- | --- |
| `W A S D` / 方向键 | 屏幕方向移动（世界方向自动换算） |
| 空格 / `J` | 挥击（0.44 s 冷却，带斩击特效与音效） |
| `E` / `Enter` | 推进对话；分支节点需先选选项；末尾循环 |
| `1` / `2` / `3` 或鼠标点选项 | 选择对话分支 |
| `F5` / `F9` 或点击“存档/读档” | 存档 / 读档（`saves/cse_demo.sav`，默认相对当前工作目录） |
| `F1` 或点击“自检” | 进入 11 项自检结果页（可返回、重跑、保存结果页 PNG） |
| `F12` | 快速保存帧截图到 `screenshots/` |
| `Esc` | 结果页返回演示 / 演示模式退出 |
| 鼠标点击卡片 / 按钮 | 推进对话、选分支、自检/存读档 |

Android 触屏布局使用：左下虚拟摇杆、右下“挥击/对话”圆钮、顶部按钮、直接点对话卡/分支；桌面可用 `--mobile-preview` 预览。

### 3.2 命令行入口

```powershell
# 在仓库根执行
.\dist\windows\cse_demo.exe --help

# 自检：真实窗口 + 音频 + 呈现；写 JSON 与结果页 PNG
.\dist\windows\cse_demo.exe --selftest --resources resources `
  --report reports\selftest.json --screenshot reports\selftest.png

# 单轮开发基准（正式基准需按 docs/ACCEPTANCE.md 做 3 轮 + 30 分钟 soak）
.\dist\windows\cse_demo.exe --benchmark --seconds 15 --warmup 3 `
  --resources resources --report reports\benchmark_run1.json --screenshot reports\benchmark_run1.png

# 分项 profile（信息性，不参与阈值判定）
.\dist\windows\cse_demo.exe --benchmark --profile --seconds 8 --warmup 2 --no-thresholds `
  --resources resources --report reports\profile.json --screenshot reports\profile.png *> reports\profile.txt
```

完整选项：`--demo`（默认）、`--benchmark`、`--selftest`、`--seconds N`、`--warmup N`、`--label TEXT`、`--report PATH`、`--screenshot PATH`、`--csv PATH`、`--resources DIR`、`--save PATH`、`--soak`、`--no-thresholds`、`--mobile-preview`、`--profile`、`--help`。

### 3.3 Android APK（仅 arm64-v8a）

- APK：[`dist/cse-demo-android-arm64-v8a.apk`](../dist/cse-demo-android-arm64-v8a.apk)
- 大小：**16,401,736 字节**；SHA-256：`ced5502a5ef5cbab943458dac9698003fbbcfe556a65f064d3aedaf23200cf60`
- 包名 `com.cloudocean.cse`，版本 0.1.0；minSdk 29 / targetSdk 35；**仅 `lib/arm64-v8a/libmain.so`**；无任何 Android 权限（离线、无网络、无遥测）
- 调试签名（alias `androiddebugkey`，**不可用于应用商店/正式发布**；签名为 v2 + v3；keystore 在 `build/android-signing/debug.keystore`，不在仓库中，重建脚本会保留/生成）
- 资源（字体、数据、音频）已打进 APK 的 `assets/resources/`，可离线安装：

```powershell
adb install -r dist\cse-demo-android-arm64-v8a.apk
```

- **真机状态**：`device_runtime_tested=false`。没有连接 K90 至尊版或任何模拟器；安装、启动、GLES 画面、触屏、音频、自检、结果页截图与帧率全部**尚未真机验证**。用后置相机/系统截图或应用内“保存截图”留存证据，路径为应用外部目录 `/sdcard/Android/data/com.cloudocean.cse/files/screenshots/`，报告写入同目录 `reports/selftest_latest.json`。手测清单见 [`docs/ACCEPTANCE.md`](ACCEPTANCE.md) 第 5 节与 [`docs/ANDROID.md`](ANDROID.md)。

---

## 4. 构建与测试

依赖：VS 2022 Build Tools（MSVC x64、CMake、Ninja/NMake）、Python 3.12（脚本）；Android 还需 NDK r28c、Android SDK（platform 35、build-tools 35.0.0）与 JDK 17。本机路径可通过脚本参数/环境变量调整，详见 [`docs/ANDROID.md`](ANDROID.md)。

```powershell
# Windows 便携版：build\windows → dist\windows\cse_demo.exe + resources\
pwsh -File scripts\build_windows.ps1
# 清理重建：-Clean；同时编译测试：-BuildTests

# Android：ASCII staging（因中文仓库路径）、NDK r28c、NMake、打包、调试签名、静态校验
pwsh -File scripts\build_android.ps1 -Clean
# 产物：dist\cse-demo-android-arm64-v8a.apk、reports\android_apk_validation.json

# 自动化测试（独立目录 build\tests；不弹窗、不需要 GPU）
ctest --test-dir build\tests -C Release --output-on-failure

# 完整 Windows 正式验收：重新 configure/build → CTest → selftest → profile → 3 轮基准 → 30 分钟 soak
pwsh -File scripts\run_windows_acceptance.ps1 -Soak
```

`scripts/run_windows_acceptance.ps1` 默认期望产物：`reports/acceptance_summary.json`、`reports/ctest.txt`、`reports/selftest.json/.png`、`reports/profile.txt/.json/.png`、`reports/benchmark_run1..3.json/.png/.txt`、`reports/soak_30min.json/.png/.txt/.csv`。**这些正式报告目前尚未全部生成**；在生成且 `formal_windows_acceptance_complete=true` 之前，Windows 正式结论为“未验收”。

手动编译（不使用脚本）：

```powershell
$cmake = "D:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
& $cmake -S . -B build\engine -G "Visual Studio 17 2022" -A x64 `
  -DPLATFORM=Win32 -DOPENGL_VERSION=Software -DBUILD_EXAMPLES=OFF -DBUILD_SHARED_LIBS=OFF -DBUILD_CSE_ENGINE=ON
& $cmake --build build\engine --config Release --target cse_demo -- /m:1 /p:TrackFileAccess=false
```

> 构建脚本和测试会写 `build/`、`dist/windows/`、日志与临时文件；这些不是源代码，不纳入 Git（`dist/windows` 与 APK 作为发布产物已纳入）。不要提交 `.tools/`（NDK，约 2.9 GB）、`build/`、`saves/`、`screenshots/`。

---

## 5. 架构一眼看懂

```
resources/data/*.json ──► cse_data（校验、两遍解析对话跳转）
                              │
                    CseDemo 状态机（cse_demo.c）
     update：输入/移动/攻击/对话/存档/自检事件 → build_layers：
         ├─ batch：屏幕空间三角形（模型 CPU 投影/蒙皮/剔除/深度）
         ├─ decals：预乘 RGBA 叠层（阴影 + 地面预警区缓存）
         └─ foreground：粒子/斩击 + 预渲染 UI 缓存（HUD/对话/自检页）+ 动态控件
                              │
        ┌─────────────────────┴──────────────────────┐
        ▼ Windows（无 GPU）                            ▼ Android arm64（GLES 2.0）
  CseSoft：RGB565 背景副本 → decals 合成         3 张 RGBA 纹理（bg 一次上传，decals/fg 每帧更新）
  → 定点 half-space 软光栅（RGB565 + D16）        → 贴图 + 三角形批次（z=-z01 映射深度）
  → foreground 合成 → SSE2 转 BGRA → GDI BitBlt   → 可触屏输入 → EGL 呈现
```

- **Windows 渲染所有权在 CSE**：新增的 raylib 钩子 `SetSoftwareRendererPresenter()` 仅让 raylib 把软件后端的呈现与 `WM_PAINT` 交给 CSE 的 DIB 呈现器；窗口、输入、时钟、音频仍走 raylib。
- **每帧预算**（开发期 profile 典型量级，最终以 `reports/profile.txt` 为准）：总帧约 9.7–10.8 ms；三角形光栅约 3.4–3.6 ms、分层构建约 3.3–3.7 ms、foreground 合成约 0.9–1.0 ms、present 约 1.1–1.6 ms；每帧约 7,400–7,900 个屏幕三角形。
- **优化纪律**：先治理逐帧 CPU 工作 → 缓存/预计算 → SIMD → 合批/减提交 → 减面/减粒子 → 降分辨率（最后手段）。热路径禁止每帧 malloc、同步 I/O、首次字形栅格化、日志与阻塞。
- **raylib Fork 改动仅 3 处**（`src/raylib.h`、`src/platforms/rcore_desktop_win32.c`）：新增 presenter setter、SwapScreenBuffer 委托、WM_PAINT 委托；其余上游文件未改。细节见 [`docs/ARCHITECTURE.md`](ARCHITECTURE.md)。

模块与文件：

| 模块 | 文件（`engine/src/`） | 作用 |
| --- | --- | --- |
| 公共/JSON/数据 | `cse_common.*`, `cse_json.*`, `cse_data.*`, `cse_save.*` | 错误/时钟/颜色/UTF-8；严格 JSON；场景/对话；带 CRC 的存档 |
| 字体/叠层/图形 | `cse_font.*`, `cse_overlay.*`, `cse_raster.*`, `cse_image.*` | STB TTF 中文；预乘 RGBA 叠层与 SSE2 合成；RGB565 软光栅；PNG |
| 内容与演示 | `cse_backdrop.*`, `cse_mesh.*`, `cse_models.*`, `cse_demo.*` | 程序化背景；CPU 骨骼/蒙皮；角色/道具；状态机与全部玩法演示 |
| 基准/自检/平台 | `cse_bench.*`, `cse_selftest.*`, `cse_platform.*` | 帧时/分位/最差 1 秒/慢帧/JSON/CSV；11 项自检；系统信息 |
| 后端与入口 | `cse_soft.*`, `cse_audio.*`, `cse_app_desktop.c`, `cse_app_android.c` | GDI 呈现；音频与原创 WAV；桌面 CLI/交互；Android GLES/触控/截图 |
| 测试 | `engine/tests/*` | 10 个 CTest 程序（纯逻辑，无窗口/GPU） |
| Android 壳 | `android/` | NativeActivity 包装、清单、字符串、图标 |

数据格式（场景/对话/存档/容量上限/校验规则）见 [`docs/DATA_FORMAT.md`](DATA_FORMAT.md)。**内容可以数据驱动修改**：`resources/data/demo_scene.json`（角色/道具/预警区/粒子/UI 文案）与 `demo_dialogue.json`（对话节点/分支）。

---

## 6. 验收口径与性能

冻结的 Windows 硬门槛（与 `cse_bench_default_thresholds()` 一致）：

| 指标 | 门槛 | 定义 |
| --- | --- | --- |
| 平均 FPS | ≥ **60** | 总帧数 / 测量时长（不含 warmup） |
| 最差 1 秒 | ≥ **45 FPS** | 按帧起始时间滑动 1 秒窗口内最少帧数，仅统计完整窗口 |
| p95 帧耗时 | ≤ **20 ms** | 帧耗时升序最近秩（ceil(0.95×N)） |
| 慢帧（> 33.333 ms） | ≤ **1%** | 严格大于 33,333,333 ns 的帧占比 |
| 30 分钟 soak 内存 | 稳态增长 ≤ **8 MB** | `PrivateUsage`，elapsed ≥ 300 s 后首个每秒采样为基线，到结束的增长；要求存在基线标记 |

附加条件：音频就绪且音乐正在播放、present 失败数为 0、窗口可见、截图成功。测量期间不能并行构建/测试/下载/压测；桌面会话必须解锁、窗口置顶可见。

**当前开发期数据（非正式验收，禁止作为达标引用）**：

- 安静环境短测：平均约 103 FPS、最差 1 秒 92 FPS、p95 约 12.2 ms、慢帧 0%。
- 并行构建干扰下的复测：平均 71.57 FPS、p95 27.89 ms → FAIL，说明对主机负载敏感。
- 以上原始数值在 `reports/dev_*.json`；当前文档以此为准，不对未运行的正式验收作任何预填。

正式验收步骤、报告字段、人工试玩与 K90 真机 check sheet 见 [`docs/ACCEPTANCE.md`](ACCEPTANCE.md)。报告格式：`cse.benchmark.v1`、`cse.selftest.v1`、`cse.android_apk_validation.v1`、`cse.windows_acceptance.v1`。

---

## 7. 给后续 AI 的交接说明（重要）

如果你是没有本会话历史的 AI 编码代理/工程师，**按这个顺序读**：

1. **[`AGENTS.md`](../AGENTS.md)** — 自动入口、写入边界、硬规则、每步验证命令、提交前检查单。先读它，不要跳过。
2. **[`docs/AI_GUIDE.md`](AI_GUIDE.md)** — 面向 AI 的完整开发说明书：如何构建、改数据、加内容、加模块、控制性能、测试、验收、Android 构建、常见坑、回退与已知 TODO。
3. [`docs/ARCHITECTURE.md`](ARCHITECTURE.md)（改渲染/缓存/上游前）、[`docs/DATA_FORMAT.md`](DATA_FORMAT.md)（改 JSON/存档前）。
4. [`docs/ACCEPTANCE.md`](ACCEPTANCE.md)（性能结论与验收口径）、[`docs/ANDROID.md`](ANDROID.md)（Android 构建/真机）、[`docs/RESOURCES.md`](RESOURCES.md) 与 [`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md)（资源/许可）。
5. 当前状态以本 README 第 1 节和磁盘上真实 `reports/` 为准；**若文档其他位置仍写“待验收/待回填”，以磁盘实际报告为准；没有报告就是未验收。**

必须守住的规则（详见 AGENTS.md）：

- ❌ 不伪造/手改性能、测试、APK 验证结果；不把开发期短测、Android 主机侧静态验证说成正式通过或真机通过。
- ❌ 不在 Windows 热路径引入 GPU/OpenGL/Direct3D、shader、逐像素实时阴影/后处理；不每帧 malloc/同步 I/O/首次栅格化。
- ❌ 不放松门槛、不删除检查项来“通过”；不要并行跑基准。
- ✅ 改 `engine/src` 后重编译 + 测试 + `--selftest` + 短基准；改数据后跑数据测试与自检；涉及 Android 就重新打 APK 并核对 `reports/android_apk_validation.json`。
- ✅ 无上下文 AI 从当前仓库继续时，先跑 `git status --short`、`git log --oneline -5`，再按 `AGENTS.md` 第 3 节命令复现状态；不要覆盖别人的未提交修改。

### 当前已知问题 / 下一步（交接 TODO）

1. **修完 `cse_test_overlay` 的 3 条失败断言**并重跑全部 CTest，确认 10/10；判断是测试期望问题还是叠层边缘/合成真实 bug，修 engine 则全套回归。
2. **跑正式 Windows 验收**：`pwsh -File scripts\run_windows_acceptance.ps1 -Soak`（需安静主机、约 35–40 分钟）；产出 `reports/benchmark_run1..3.json`、`profile.txt`、`soak_30min.json`、`acceptance_summary.json` 并按真实结果回填 `docs/ACCEPTANCE.md` 第 8 节与 README。
3. **K90 真机手测**：安装 APK，核对 GLES 画面、触屏、自检 11 项、保存截图、音频与性能；当前完全未测。
4. **独立代码审查**：重点审计 Android GLES 路径、触摸状态机、生命周期/暂停恢复、截图时机、光栅边界/溢出，以及桌面交互完整流程。
5. **继续做游戏**：按 [`docs/AI_GUIDE.md`](AI_GUIDE.md) 的数据/模块扩展指南，在保持无 GPU 性能预算的前提下逐步添加正式关卡、战斗、日历/好感等玩法（当前演示刻意不含这些）。

---

## 8. 目录结构

```
.
├─ README.md                 ← 你正在读的总览（先读）
├─ AGENTS.md                 ← 后续 AI 代理自动入口 / 硬规则 / 检查单
├─ docs/                     ← AI_GUIDE、ARCHITECTURE、DATA_FORMAT、ACCEPTANCE、ANDROID、RESOURCES
├─ engine/
│  ├─ src/                   ← CSE 引擎与桌面/Android 入口（C11）
│  ├─ tests/                 ← 10 个 CTest 源程序与 CMake
│  └─ CMakeLists.txt
├─ resources/
│  ├─ data/                  ← demo_scene.json、demo_dialogue.json（可数据驱动修改）
│  ├─ fonts/                 ← Noto Sans SC VF、ZCOOL KuaiLe + OFL 许可
│  ├─ audio/                 ← 原创合成 WAV（主题循环 + 音效）
│  └─ README.md              ← 资源使用/修改说明
├─ android/                  ← AndroidManifest、NativeLoader.java、资源、自制图标
├─ scripts/
│  ├─ build_windows.ps1      ← 可复现 Windows 构建 → dist/windows
│  ├─ build_android.ps1      ← ASCII staging + NDK r28c + NMake → APK + 静态验证
│  └─ run_windows_acceptance.ps1 ← 正式验收编排（CTest/selftest/profile/3 轮/可选 30 分钟 soak）
├─ tools/                    ← cse_android_package.py、cse_generate_audio.py、cse_generate_icon.py
├─ dist/
│  ├─ windows/               ← 预构建 exe + resources（可直接运行）
│  └─ cse-demo-android-arm64-v8a.apk ← 仅 arm64-v8a 调试签名 APK（主机侧已验证，真机未测）
├─ reports/                  ← 自检/基准/开发期记录/Android 主机侧验证（正式验收报告尚未全部生成）
├─ src/                      ← raylib 6.x 上游源码（仅 2 个文件有 CSE presenter 小改动）
├─ CMakeLists.txt            ← 上游 raylib 构建；新增 BUILD_CSE_ENGINE 开关
└─ licenses / LICENSE        ← 上游 zlib 许可等；详见 THIRD_PARTY_NOTICES.md
```

注：`.tools/`（本机 Android NDK 缓存）、`build/`、`saves/`、`screenshots/` 为本地工具/构建/运行产物，被 `.gitignore` 排除，不在仓库内。

---

## 9. 许可与致谢

- **raylib**：zlib 许可（见上游 [`LICENSE`](../LICENSE)）；本 Fork 保留上游版权与许可，仅新增 CSE presenter 钩子（3 处）与 `BUILD_CSE_ENGINE` 构建开关。
- **CSE 新增源码/脚本/文档**：在无额外声明时按与上游一致的 **zlib** 许可提供（供学习与继续开发；第三方内容按下述各自许可）。
- **字体**：Noto Sans SC（OFL 1.1）与 ZCOOL KuaiLe（OFL 1.1），许可文本在 `resources/fonts/*-OFL.txt`；来源、版本与 SHA-256 见 [`docs/RESOURCES.md`](RESOURCES.md)。
- **音频与图标**：`tools/cse_generate_audio.py` 与 `tools/cse_generate_icon.py` 程序化生成，原创，CC0-1.0。
- **第三方组件**：raylib 内置 stb、miniaudio、rlsw、Android native app glue 等声明见 [`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md)。
- **Android NDK/SDK/JDK**：仅作为本机构建工具，不随仓库或 APK 分发。
- **真机/素材来源**：REDMI K90 至尊版为预期目标机，目前未连接、未验证；未使用任何未授权商业素材。

---

## 10. 相关链接

- 上游 raylib：<https://github.com/raysan5/raylib>（本 Fork 基线 commit `13c0b0b0`）
- 本仓库：<https://github.com/SkipTopic/cloud-server-game-engine>
- AI 入口：[`AGENTS.md`](../AGENTS.md) · [`docs/AI_GUIDE.md`](AI_GUIDE.md)
- 验收现状：[`docs/ACCEPTANCE.md`](ACCEPTANCE.md) 第 8 节 · Android 主机验证报告 [`reports/android_apk_validation.json`](../reports/android_apk_validation.json)

*README 最后更新：2026-12-17（Asia/Shanghai）。状态仅对应当时磁盘真实产物；后续修改请同步更新本文件、`docs/ACCEPTANCE.md` 与 `reports/` 真实证据，禁止手改报告或夸大为正式验收通过。*
