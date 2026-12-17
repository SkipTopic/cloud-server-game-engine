# AGENTS.md — 给后续 AI 编码代理的自动入口

> 你正在 **CSE（Cloud-Software Engine）** 仓库工作：`D:\未来\纯cpu渲染游戏引擎`。
> 这是 raylib 6.x（`6.5-dev`）的非官方 Fork + 自研纯 CPU 引擎薄层，用于在**无 GPU 的 Windows 云服务器**（参考机：2 物理核 / 4 逻辑线程 / 8 GB）上开发《破裂的世界》技术演示；Android 端（仅 arm64-v8a，GLES 2.0）复用同一份数据/状态/渲染层代码。
> **先读 [`docs/AI_GUIDE.md`](docs/AI_GUIDE.md)** —— 那是写给没有本会话历史的你的完整开工说明书；本文件只列硬规则与检查单。
>
> **⚠️ 项目已放弃（2026-12-17，最终状态）**：作者认为 CSE 是一次**失败且多此一举**的尝试，已停止研究并转向 **Godot**。本仓库仅作失败复盘与技术存档，**不再维护**。除非用户明确要求“恢复 CSE / 继续这个引擎实验”，**不要按下面的流程继续开发、优化、验收或打包**；下面所有规则与命令只作为历史存档参考。完整前因后果见根目录 [`README.md`](README.md)。
>
> **当前状态（2026-12-17）**：Windows 预构建演示 + 自检 11/11、Android 主机侧验证 33/33 已落盘；**Windows 正式 3 轮 + 30 分钟 soak 未跑；CTest 当前 9/10（`cse_test_overlay` 3 条失败）；K90 真机未测；独立审查未完成**。以根目录 `README.md` 的失败复盘与第 8 节和 `reports/` 实际文件为准。

## 0. 开工前必读（按顺序）

| 顺序 | 文件 | 什么时候读 |
| ---: | --- | --- |
| 1 | `AGENTS.md`（本文件） | 每次会话开始 |
| 2 | [`docs/AI_GUIDE.md`](docs/AI_GUIDE.md) | **必读**：思维模型、模块、构建/运行/测试/基准命令、扩展步骤、性能预算、常见坑、回退 |
| 3 | [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | 改渲染/数据流/缓存/线程/raylib Fork 前 |
| 4 | [`docs/DATA_FORMAT.md`](docs/DATA_FORMAT.md) | 改 `resources/data/*.json`、存档字段前 |
| 5 | [`docs/ACCEPTANCE.md`](docs/ACCEPTANCE.md) | 跑基准、写性能结论、真机验收前 |
| 6 | [`docs/ANDROID.md`](docs/ANDROID.md) | 改 Android 后端/打包/真机交接前 |
| 7 | [`docs/RESOURCES.md`](docs/RESOURCES.md)、[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) | 动字体/音频/图标/许可前 |
| 8 | `engine/tests/README.md`（若存在）、`scripts/*.ps1`、`README.md` | 跑测试/验收、了解当前状态 |

先跑一遍 `git status --short` 与 `git log --oneline -5`，确认工作区里是否有他人（或上一轮）未提交的改动；**不要覆盖或回退不属于你的改动**。当前正式验收状态以 `reports/` 下真实报告为准，文档中标注“待写入/待验收”的结论不要提前改成通过。

## 1. 硬规则（MUST / MUST NOT）

### 1.1 诚实与证据

- **禁止伪造、手改或“估算”任何验证结果**。性能数字只能来自 `cse_demo.exe --benchmark` 真实写出的报告；自检/测试/APK 验证同理。不得修改 `reports/*.json` 里的指标或把 FAIL 改 PASS。
- 只引用**真实存在**的文件与真实运行结果；报告尚未生成时写“待验收/由脚本生成”，不要编造数值。`reports/dev_*` 是开发期快照，**不能**当正式验收依据。
- **Android 真机未连接**：只能声称主机侧构建/打包/静态验证（`reports/android_apk_validation.json`）。安装、触屏、自检页、截图、音频、性能在 REDMI K90 至尊版上**尚未验证**；未实际跑过就不写“已通过/已适配”。`device_runtime_tested=false`。
- 没有运行过的命令不要写“已验证”；结论要注明日期、主机、命令、证据文件。遇到失败如实记录原始错误（含退出码）。
- 不夸大：这是**技术演示**，不是《破裂的世界》正式关卡/剧情/战斗/存档系统；未实现的规则不要描述为已实现。

### 1.2 无 GPU 性能纪律（Windows）

- Windows 端**禁止**引入 GPU 依赖、OpenGL/Direct3D/Vulkan、shader、GPU 纹理/后处理、实时逐像素光照、实时阴影贴图/后处理泛光/抗锯齿管线。CSE 在 Windows 上拥有每个像素：raylib 只提供窗口/输入/计时/音频与呈现钩子。
- 硬门槛（960×540 真实可见窗口 + 音频就绪 + 音乐播放）：**平均 ≥ 60 FPS；最差 1 秒 ≥ 45 FPS；p95 ≤ 20 ms；> 33.333 ms 慢帧 ≤ 1%**；30 分钟 soak 内存稳态增长 ≤ 8 MB（`PrivateUsage`）。口径细节见 `docs/ACCEPTANCE.md`。
- 热路径（每帧 `cse_demo_update` / `cse_demo_build_layers` / 光栅 / 合成 / 呈现）**不得**：每帧 `malloc/realloc/free`、同步磁盘 I/O、首次字体栅格化（新文字/新字号要预热）、运行时创建大缓存、打印日志、阻塞睡眠、创建线程。分配与烘焙放到 `cse_demo_init()` / `bake_*` / `*_init()`。
- 优化顺序（基于实测 profile，见 `docs/AI_GUIDE.md` 第 9 节）：**先治理逐帧 CPU 工作 → 缓存/预计算 → SIMD → 合批/减提交 → 减面/减粒子 → 降分辨率（最后手段）**。不要先加花哨效果再“优化”；不要放松阈值来通过。
- 性能相关改动必须：`--profile` 对比前后分项、跑 3 轮正式口径（或至少 `--benchmark` 短测确认趋势）、核对 `worst_one_second_fps`/`p95`/`slow_frame_ratio`；给出改前/改后数据与主机条件。**测量期间不要并行跑编译/测试/下载/其他重任务**（短测对负载非常敏感）。
- 保持 `< 16.67 ms` 平均帧预算的余量：当前开发期短测总帧约 9.7–10.8 ms（典型量级；最终以 `reports/profile.txt` 为准）；任何新增内容都要先算“每帧新增多少三角形/像素/合成行”。

### 1.3 边界与安全

- 不改坏可回退性：不删 `build/android-signing/debug.keystore`（同一 debug 签名身份用于覆盖安装）；不删 `.tools/`（NDK 缓存，重下 700+ MB）；不 `git clean -xdf`、不 `git reset --hard`、不 `git push --force`。
- **不要 `git commit` / `git push`，除非用户或 lead 明确要求**；不要把 `build/`、`.tools/`、keystore、大型生成物加入提交。`dist/` 与 `reports/` 是交付物，是否入库按任务要求。
- 不新增第三方依赖/库/素材；不升级 raylib 或 `src/external`；若必须改 raylib Fork（仅 3 处钩子可行），必须重放补丁、更新 `docs/ARCHITECTURE.md` 第 8 节并重跑全部验证。
- Android：只 `arm64-v8a`、不 32 位、不做 iOS/模拟器/ARM 翻译假设；不加 Android 权限；不引入网络/遥测；不要改 `applicationId`（`com.cloudocean.cse`）、`minSdk 29` / `targetSdk 35`，除非任务明确要求并同步验证/文档。
- 不将测试输出、临时文件、截图写进 `resources/`（会被打进 APK）或仓库根；临时文件放 `build/` 或 `%TEMP%`。
- 当前任务若指定了写入范围，严格遵守；发现范围外 bug 先报告（lead/owner），不要越界修改。

### 1.4 数据与兼容性

- 修改 `resources/data/*.json` 遵循 `docs/DATA_FORMAT.md`：UTF-8 字节上限（中文 3 字节）、上限 24 角色/32 道具/8 预警区/24 对话节点/3 选项；改完跑 `cse_test_data` + `--selftest`。
- 新增字段先改结构体/解析/校验/默认值/测试/文档；存档字段变更必须升 `CSE_SAVE_FORMAT_VERSION` 并处理旧版本（当前只读 v1/72 B 载荷，**无迁移代码**）；`dialogueNode` 是节点索引，调整节点顺序会使旧档语义漂移。
- 不要假设未知 JSON 字段会报错（当前静默忽略）；拼错字段请用自检的数量/状态核对。

### 1.5 代码风格

- C11；文件内 `static` 限定内部符号；公开 API 以 `cse_` 前缀、类型 `Cse*`、宏 `CSE_*`；头文件 `#ifndef CSE_XXX_H` + `extern "C"`；`engine/src/` 下新文件按模块命名 `cse_xxx.c/.h`。
- 4 空格缩进、Allman 风格大括号（与现有文件一致）；一屏函数；避免全局可变状态（唯一例外：`cse_audio.c` 的 `g_audio`、`cse_overlay.c` 的静态 LUT 等既有设计）。
- 错误处理：可失败 API 返回 `CseResult`/`bool`，经 `cse_set_error(err, errCap, ...)` 给中文可读原因；范围校验用 `CSE_CLAMP`/显式上下界；字符串用 `snprintf` 并检查截断；不引入未定义行为（有符号溢出、越界、未初始化）。
- 热路径：整型/固定点优先、避免函数指针分发、避免在循环里做 `snprintf`/`malloc`/浮点除（除非已测）；用 `float` 做几何可接受，光栅内层保持整数。
- 新代码必须 MSVC（`/W3 /O2 /utf-8`）与 Android clang（`-O2 -Wall -Wextra`）都能编过；平台条件用 `#if defined(_WIN32)` / `#if defined(__ANDROID__)`；`engine/src` 中不要直接 `#include <windows.h>` 而不做 `CloseWindow/Rectangle/ShowCursor/DrawText*` 宏避让（参考 `cse_soft.h`，或只在 `.c` 内 `WIN32_LEAN_AND_MEAN` + `NOMINMAX` 并避免与 raylib 符号同 TU）。
- 注释与用户可见文案：文档中文；代码注释沿用既有英文风格即可；源码按 UTF-8 处理（MSVC `/utf-8`），中文字符串字面量可直接写；`snprintf` 缓冲区上限按字节算。
- 不改无关格式/不改上游文件；每次改动聚焦任务，附带测试或明确说明未测原因。

## 2. 目录与写入边界

| 目录 / 文件 | 作用 | 默认可否改（无明确任务时） |
| --- | --- | --- |
| `engine/src/` | CSE 核心、桌面/Android 入口 | 仅在任务要求改引擎时；改后必须重编译 + 测试 + 自检 + 基准/验收 |
| `engine/tests/` | CTest 测试套件 | 加功能必须加/改测试；修 bug 先写回归测试 |
| `resources/data/` | 场景/对话 JSON | 可改（遵守 DATA_FORMAT）；改后读 `resources/README.md` 流程 |
| `resources/fonts/`、`audio/` | 第三方字体/原创音频 | 原则上不动；替换需更新 `docs/RESOURCES.md`、哈希、许可、APK |
| `android/`（含 `res/`、`src/`、`AndroidManifest.xml`） | Android 壳与图标 | 仅在 Android 任务中改；改后重打包 + 静态验证 + 真机待测说明 |
| `tools/cse_android_package.py`、`tools/cse_generate_*.py` | 打包/生成脚本 | 仅在对应任务中改；改后重跑并核对报告 |
| `scripts/` | 构建/验收脚本 | 仅脚本任务；改后必须实际运行验证 |
| `src/`、`src/external/`、根 `CMakeLists.txt` | raylib 上游与 Fork 钩子 | **默认不改**；改动必须记录在 `docs/ARCHITECTURE.md` 第 8 节并全套回归 |
| `reports/` | 验收证据（固定文件名） | 只允许由脚本/程序真实写出；不手改；`reports/reviews/` 等子目录按任务 |
| `docs/`、`README.md`、`AGENTS.md`、`THIRD_PARTY_NOTICES.md`、`resources/README.md` | 文档 | 可改；改动需与代码/脚本/报告一致，不夸大 |
| `build/`、`.tools/`、`dist/`、`saves/`、`screenshots/` | 构建/工具/交付/运行产物 | 不手改构建缓存；`dist/` 交付物只由构建/打包脚本写；`saves/`、`screenshots/` 是运行产物 |

## 3. 每步验证命令（速查；完整说明与选项见 `docs/AI_GUIDE.md`）

在仓库根用 PowerShell 7（`pwsh`）或 Windows PowerShell 5.1。`cmake` 可能不在 PATH：用 VS 自带 CMake（`scripts/*.ps1` 会自动定位），或先 `Import-Module ...`/在 “x64 Native Tools” 环境里跑。

```powershell
# 1) 构建 Windows 便携目录（默认 build\windows → dist\windows\cse_demo.exe + resources\；不改 build\engine、不跑测试）
pwsh -File scripts\build_windows.ps1                 # 首次或清理重建：加 -Clean；连测试一起编：-BuildTests
# 产物：dist\windows\cse_demo.exe（及 dist\windows\resources\）；日志：build\windows\logs\

# 2) 交互演示（960×540，60 FPS 上限；WASD/方向键移动、空格/J 挥击、E/Enter 对话、1/2/3 选项、F5 存档、F9 读档、F1 自检、F12 截图、Esc 退出）
.\dist\windows\cse_demo.exe
# 也可用现有开发构建（正式验收脚本使用它）：.\build\engine\engine\Release\cse_demo.exe

# 3) 无窗口单元/集成测试（CTest；独立构建目录 build\tests，或随验收脚本在 build\engine 里跑）
#    若尚未配置 build\tests（下方完整命令见 engine/tests/README.md）：
#    $cmake -S . -B build/tests -G "Visual Studio 17 2022" -A x64 -DPLATFORM=Win32 -DOPENGL_VERSION=Software -DBUILD_EXAMPLES=OFF -DBUILD_SHARED_LIBS=OFF -DBUILD_CSE_ENGINE=ON
#    $cmake --build build/tests --config Release --target cse_tests -- /p:TrackFileAccess=false
ctest --test-dir build\tests -C Release --output-on-failure
#    正式验收脚本在 build\engine 里执行 ctest：ctest --test-dir build\engine -C Release --output-on-failure（输出存 reports\ctest.txt）

# 4) 应用内自检（真实窗口+音频+呈现；写 reports\selftest.json/.png；期望 11/11 PASS、退出码 0）
.\build\engine\engine\Release\cse_demo.exe --selftest --resources resources --report reports\selftest.json --screenshot reports\selftest.png

# 5) 单轮基准（真实窗口、不限帧、自动演出；期望报告 pass=true、退出码 0）
.\build\engine\engine\Release\cse_demo.exe --benchmark --seconds 15 --warmup 3 --label win32-2c4t-960x540-run1 --resources resources --report reports\benchmark_run1.json --screenshot reports\benchmark_run1.png

# 6) 分项 profile（打印 update/audio/build_layers/... 各阶段与光栅统计；--no-thresholds 仅用于采集，不作门禁）
.\build\engine\engine\Release\cse_demo.exe --benchmark --profile --seconds 8 --warmup 2 --label win32-profile-instrumental --resources resources --report reports\profile.json --screenshot reports\profile.png --no-thresholds *> reports\profile.txt

# 7) 正式验收（构建 → CTest → selftest → profile → 3 轮基准；加 -Soak 才做 30 分钟并置 formal_complete）
pwsh -File scripts\run_windows_acceptance.ps1 -Soak
# 仅快速回归（非正式结论）：pwsh -File scripts\run_windows_acceptance.ps1 -Runs 1 -Seconds 5 -Warmup 1 -ProfileSeconds 3 -SkipTests

# 8) Android 重建 + 打包 + 静态验证（ASCII staging、NMake、NDK r28c；耗时数分钟；主机侧验证，不安装/不真机运行）
pwsh -File scripts\build_android.ps1 -Clean        # 仅重新打包：-SkipBuild
# 产物：dist\cse-demo-android-arm64-v8a.apk、reports\android_apk_validation.json
```

- 修改数据后的最小验证：`cse_test_data`（或全部 CTest）→ `--selftest` → 短基准看 profile/通过情况。
- 修改 `engine/src` 后：重新构建（`scripts\build_windows.ps1` 或验收脚本的 build/engine）→ 全部 CTest → selftest → 基准 → 若涉及 Android 则 `scripts\build_android.ps1`。
- **正式验收的结论只看** `scripts\run_windows_acceptance.ps1 -Soak` 产出的 `reports/selftest.json`、`reports/benchmark_run1..3.json`、`reports/profile.txt`、`reports/soak_30min.json`、`reports/android_apk_validation.json` 与 `reports/acceptance_summary.json`（`formal_windows_acceptance_complete=true` 才算完整）。
- 运行验收/基准时保证：桌面会话未锁屏、窗口可见且未最小化（脚本会置顶）、无其他重负载（不要再并行编译/测试/打包/下载）；否则 `window_visible`/`present_failures` 或时延会失真。

## 4. 修改数据的标准流程

1. 读 `docs/DATA_FORMAT.md` 与 `resources/README.md`；只改 `resources/data/demo_scene.json` / `demo_dialogue.json`（或复制 `resources/` 到别处用 `--resources` 试验）。
2. 遵守类型/范围/字节上限/ID 唯一性/跳转目标存在性；注意 `anim` 才决定模型（`archetype` 仅元数据）、`kind` 拼错的道具/预警区不会绘制或按友方处理、`ui` 12 字段全必需。
3. 跑 `ctest --test-dir build\tests -C Release --output-on-failure -R cse_test_data`（或全部 CTest）+ `--selftest`，核对自检里“N 角色 / N 道具 / N 预警区”“N 节点 · N 分支点”。
4. 改了对话节点顺序/数量 → 提醒旧存档 `dialogueNode` 索引会漂移；必要时清 `saves/cse_demo.sav`。
5. 跑短基准/`--profile` 确认性能没退化；改了内容规模要重新跑正式验收并更新报告与文档（不要沿用旧报告）。
6. 若数据格式本身扩展：同步 `engine/src/cse_data.c/.h`、`engine/tests/test_data.c`、`docs/DATA_FORMAT.md`，并在最终说明里写“需重跑验收”。

## 5. 提交前检查单（每个任务收尾逐项打勾）

- [ ] 只改了自己范围内、任务要求的文件；`git status --short` 里没有临时文件/构建产物/截图/密钥。
- [ ] 没有 `git commit`/`git push`（除非明确要求）；没有改 `src/` 上游（除非记录在 `docs/ARCHITECTURE.md` 第 8 节）。
- [ ] 构建通过：`scripts\build_windows.ps1`（或验收脚本 build/engine）无错误；修改涉及的 Android 目标经 `scripts\build_android.ps1` 重建。
- [ ] CTest 全绿（当前 10 个 `cse_test_*`；以 `engine/tests/README.md` 为准），有实际输出/日志证据。
- [ ] `--selftest` 11/11 PASS 且 `reports/selftest.json` 时间戳是新的（若改了资源/引擎）。
- [ ] 性能：`--profile` 分项与预期一致；正式验收重跑或明确标注“未重跑/待重跑”；没有伪造/手改报告；报告里的 `pass`、`formal_windows_acceptance_complete` 是程序写的真实值。
- [ ] `reports/` 中旧报告与新一轮报告不混用；新报告路径符合固定命名；需要时清理过期的临时文件（不要删正式证据）。
- [ ] 文档同步：`README.md`（状态/命令）、`docs/ARCHITECTURE.md`（结构/API/Fork）、`docs/DATA_FORMAT.md`（数据/存档）、`docs/AI_GUIDE.md`（做法）、`docs/ACCEPTANCE.md`（口径/报告）、`docs/ANDROID.md`（打包/真机）、`docs/RESOURCES.md` 与 `THIRD_PARTY_NOTICES.md`（新资源/许可）。
- [ ] 诚实声明：Android 真机未测就写未测；Windows 正式结论以 `acceptance_summary.json` 为准；未验证项、已知风险、残余 TODO 写清楚。
- [ ] 给 lead/用户的报告：列出改动文件、实际运行的命令与结果（含退出码）、证据文件路径、未完成/待核实事项。

## 6. 遇到不确定或失败时

- 需求与其他人的写入范围冲突、发现范围外 bug、验收失败原因不明 → 先报告并给证据，不擅自改别人的文件、不放松门槛、不编造“已通过”。
- 一时无法解决的性能/平台问题：在 `docs/AI_GUIDE.md` 的“已知限制/TODO”或任务报告里写清复现命令、环境、数据；不要留错误结论在 README。
- 用户要求“先给结论”时，把“已验证”与“尚未验证/待验收”分开写；正式结论只引用 `reports/` 里真实生成且可复核的文件。

---

*本文件与 `docs/AI_GUIDE.md` 由 CSE 文档任务维护；若代码/脚本行为变化，先改文档再交付。*
