# 写给 AI 的说明书（AI_GUIDE）— 在无 GPU 环境下使用、扩展、对接 CSE

> 读者：**没有本会话历史**、接下来要在这个仓库里做开发/改数据/跑验收/接 Android 的 AI 编码代理或工程师。
> 读完本文你应当能：独立构建并运行演示；改场景/对话/UI/存档；新增角色或 C 模块；按实测 profile 判断性能预算；正确跑测试与验收；避开本仓库已经踩过的坑；在出问题时安全回退。
> 配套：`AGENTS.md`（硬规则/检查单）、`docs/ARCHITECTURE.md`（实现细节）、`docs/DATA_FORMAT.md`（字段/范围/存档）、`docs/ACCEPTANCE.md`（冻结口径/报告）、`docs/ANDROID.md`（构建/真机）、`docs/RESOURCES.md`（许可/哈希）。

> **当前状态快照（2026-12-17，接手前先看根 README 与磁盘报告）**：Windows 预构建演示、自检 11/11、Android 主机侧 33/33 验证已完成；**Windows 正式 3 轮 + 30 分钟 soak 尚未跑，当前 `build/tests` CTest 为 9/10（`cse_test_overlay` 3 条断言失败），K90 真机完全未测，独立审查未完成**。正式验收脚本与报告口径见 `docs/ACCEPTANCE.md`；不要把本文的“期望/示例”当作已通过结果。
>
> **⚠️ 项目已放弃（最终状态）**：作者认为本项目是一次失败、性价比极低且多此一举的尝试，已停止 CSE 研究并转向 **Godot**。本文只作为技术存档；除非用户明确要求恢复，**不要依据本文继续开发、优化、验收或打包**。前因后果见根目录 [`README.md`](../README.md)。

---

## 1. 30 秒速览

- **CSE 是什么**：raylib 6.x（`6.5-dev`）Fork 上的**纯 CPU 引擎薄层**。Windows 无 GPU 云服务器上：raylib 只管窗口/输入/计时/音频与“呈现回调”，**所有像素由 CSE 自己算**（RGB565 颜色 + D16 深度软光栅、预乘 RGBA 叠加层、SSE2 合成、GDI `BitBlt` 显示）。Android 复用同一份 `CseDemo` 数据/状态/分层结果，用 GLES 2.0 贴图+画三角形（不是软件渲染）。
- **当前交付**：960×540 可交互技术演示《破裂的世界 · 裂隙观测台》：12 个程序化低模角色（CPU 骨骼变换 + 每顶点单骨骼刚性绑定、分件蒙皮；两骨权重混合在数据结构/变换代码中预留但演示模型未使用）、7 个动态道具、4 个地面预警区、96 个粒子、中文 HUD/分支对话、存读档、原创音频/字体；基准/自检/profile/CSV/截图；arm64-v8a 调试签名 APK（仅主机侧验证，K90 真机未测）。
- **不是**：正式 RPG（无 HP/伤害/背包/任务/敌人 AI）、不是通用引擎（单场景、固定容量、无编辑器/热重载）、不是 GPU 渲染演示。
- **三条铁律**：① 无 GPU 且必须 960×540 达标（≥60 平均 / ≥45 最差 1 秒 / p95 ≤20 ms / 慢帧 ≤1%，30 分钟内存增长 ≤8 MB）；② 只报告真实跑出来的结果，不编造、不手改报告；③ Android 真机没测就写没测，不把“主机侧打包通过”说成“真机可用”。
- **最常用的三件事**：改 `resources/data/*.json` → 跑 `ctest` + `--selftest`；加功能 → 新模块 + 测试 + `--profile` + 验收；交付 → 看 `reports/` 固定报告与 `scripts/run_windows_acceptance.ps1 -Soak`。

仓库根：`D:\未来\纯cpu渲染游戏引擎`（路径含中文，Windows 原生构建没问题；Android 构建必须走 ASCII staging，见第 12 节）。所有相对路径命令默认在仓库根执行。

---

## 2. 思维模型

### 2.1 两条渲染路径，同一份“层”

```
                 ┌───────────────────── CseDemo（engine/src/cse_demo.c）─────────────────────┐
输入/时间 ──► cse_demo_update()  ──►  cse_demo_build_layers()  ──►  batch（屏幕三角形）
                                                                    decals（阴影+预警区，RGBA 预乘）
                                                                    foreground（fx+UI 缓存+动态控件）
                 └──────────────────────────────────────────────────────────────────────────┘
                                  │                                              │
             Windows（无 GPU）    ▼                                              ▼        Android（arm64 + GLES2）
              CseSoft: backdrop RGB565 副本 → decals 合成                      3 张 RGBA 纹理 + 三角形批次
                       → 自研光栅（RGB565+D16）→ foreground 合成               （decals/fg 每帧 UpdateTexture）
                       → RGB565→BGRA SSE2 → GDI BitBlt                        → 预乘混合贴图 → EndDrawing
```

- **`cse_demo_build_layers()` 不碰屏幕**。它只产出数据结构；Windows 与 Android 各自负责最后一步。加内容时尽量只改“产出层”的地方，两条呈现路径自动受益（Android 端新增的屏幕坐标交互除外）。
- **逻辑画布永远是 960×540**，不是窗口尺寸。桌面 1:1 窗口；Android 用 `scale=min(w/960,h/540)` 居中 letterbox，触控坐标反变换回逻辑坐标。所有布局、命中区域、缓存尺寸都按 960×540 写死；不要随意改分辨率（验收冻结 960×540；Android 命中区/UI 缓存/背景都会错位）。
- **预计算是性能的核心**：背景、HUD、每个对话节点、预警区属性、阴影遮罩、字形、模型网格都在 `cse_demo_init()` 烘一次；每帧只做：蒙皮投影（~1.5 ms）+ 整数光栅（~3.5 ms）+ 若干内存拷贝/行带合成（~2 ms）+ 呈现（~1.1 ms）。**每加一点“每帧新算”的东西，都要从 ~6 ms 的余量里扣。**

### 2.2 数据流一句话

`demo_scene.json` + `demo_dialogue.json` → `CseSceneConfig`/`CseDialogue`（定长数组，校验严格）→ `CseDemo` 初始化烘焙/建模/预热 → 每帧 `update`（状态机）→ `build_layers`（只读状态+时间）→ 呈现。存档是独立的 92 字节二进制 `CSESAVE1`，只有 `demo_save()`/`demo_load()` 碰它。

### 2.3 改代码前先问自己

1. 这是**数据**能解决的吗？（加角色/换配色/改文案/调对话 → 只改 JSON，别动 C。）
2. 这会进入每帧热路径吗？进入的话，**新增多少三角形/像素/合成行/分配**？先算账，再写代码，再用 `--profile` 验证。
3. Windows 与 Android 都能编译吗？（`engine/src` 是否包含 raylib 头？是否用了 Win32 API/GDI/SSE2 而未加平台宏？）
4. 存档/数据兼容性会不会坏？（`dialogueNode` 是索引；存档只读 v1/72 B 载荷。）
5. 有没有测试？自检项要不要加？文档要不要同步？验收报告要不要重跑？

---

## 3. 架构与模块职责（地图）

更详细的函数表、内存表、线程模型见 `docs/ARCHITECTURE.md`。这里只列你改代码最常碰的文件。

| 文件（`engine/src/`） | 职责 | 你什么时候改它 |
| --- | --- | --- |
| `cse_common.h/.c` | 错误码 `CseResult`、`cse_set_error`、`cse_time_ns`、日志、RGB565/hex/UTF-8 工具 | 加公共工具时 |
| `cse_platform.h/.c` | CPU/内存信息、进程内存 `PrivateUsage`、UTC 时间戳、建目录、拷贝 | 新平台/内存口径 |
| `cse_json.h/.c` | 严格 JSON 解析器（拒绝重复键/尾逗号/坏转义/深嵌套；单文件 ≤16 MiB） | 数据格式扩展需要新语法时（慎） |
| `cse_data.h/.c` | 场景/对话结构体 + 校验 + 限制宏（`CSE_MAX_*`） | **加数据字段/新数据类型必改** |
| `cse_save.h/.c` | `CSESAVE1` 存档、CRC32、原子写、严格读 | **加存档字段必改**（见 DATA_FORMAT 5.5） |
| `cse_math.h/.c` | 向量/矩阵、`cse_camera_project/unproject_ground` | 改相机/投影/几何 |
| `cse_overlay.h/.c` | RGBA 预乘叠加层、矢量图元、字体 mask、整屏/行带合成（SSE2 + 标量尾部） | 改 UI/特效/合成/新图元 |
| `cse_font.h/.c` | 两份 TTF、2048 槽字形缓存、测量、`draw_wrapped`、`prewarm` | 加字体/调文字/新字号 |
| `cse_image.h/.c` | `stb_image_write` 写 PNG | 截图/导出 |
| `cse_raster.h/.c` | RGB565 + D16 固定点半空间光栅、统计 | **性能核心**；改光栅要跑 profile+验收 |
| `cse_backdrop.h/.c` | 程序化静态背景（天空/星云/远岛/平台/岩石） | 改场景美术/相机参数影响背景 |
| `cse_mesh.h/.c` | `CseTriBatch`、`CseSkinnedMesh`、`cse_model_pose/emit`、`cse_prop_emit`、道具生成 | 加动作/新模型/道具/蒙皮 |
| `cse_models.c` | 6 种角色程序化建模（`build_hero/mage/knight/rogue/slime/golem`）、`mb_*` 构建器 | **加新角色外观/风格** |
| `cse_demo.h/.c` | 演示状态机、布局、缓存烘焙、层构建、存读档调用、`state_to_json` | 加玩法/UI/状态/缓存 |
| `cse_bench.h/.c` | 逐帧记录、统计、阈值、JSON/CSV、摘要 | 改统计口径（需同步 ACCEPTANCE + 测试） |
| `cse_selftest.h/.c` | 11 项自检、结果页、自检 JSON | 加自检项/改结果页 |
| `cse_audio.h/.c` | raylib 音频封装（音乐流/音效/音量/flags） | 加音效/音乐 |
| `cse_soft.h/.c`（仅 Win32） | DIB + RGB565→BGRA + GDI 呈现 + 软截图；`SetSoftwareRendererPresenter` 回调 | 改 Windows 呈现/截图 |
| `cse_app_desktop.c` | `main`、CLI、交互/基准/自检三模式循环 | 加 CLI 选项/改基准流程/桌面交互 |
| `cse_app_android.c` | `android_main`、触摸、GLES 呈现、自检页、Android 截图 | 改 Android 输入/呈现/生命周期 |

其它关键路径：`resources/data/`（数据）、`resources/fonts|audio/`（资源）、`engine/tests/`（CTest）、`scripts/`（构建/验收）、`tools/cse_android_package.py`（打包+静态验证）、`android/`（Manifest、`NativeLoader.java`、图标）、`reports/`（固定证据）、`docs/`（文档）。

**依赖方向（保持它）**：`cse_core`（所有除 `cse_soft.c`/`cse_app_desktop.c`/`cse_app_android.c` 外的 `.c`）**不依赖 raylib**，因此测试可无窗口、无音频、无 GPU 运行。`cse_audio.c`、`cse_soft.c`、两个 app 入口依赖 raylib。新增纯逻辑模块放 `cse_core`；只有需要窗口/音频/GL 的代码才放 app/平台层。

---

## 4. 构建、运行、测试、基准、自检

> `cmake` / `ctest` 在本机默认不在 PATH；`scripts/*.ps1` 会自动定位 Visual Studio 2022 Build Tools 自带的 CMake。手工命令可用下面方式补 PATH（本机实测路径；换机器用 `vswhere` 找）：
> ```powershell
> $vsCmake = "D:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
> $env:Path = "$vsCmake;$env:Path"
> cmake --version   # 3.31.6-msvc6
> ```
> 也可在 “x64 Native Tools Command Prompt for VS 2022” 里执行手动命令。

### 4.1 Windows 构建

```powershell
# 推荐：独立构建目录 build\windows → 自动复制到 dist\windows\（cse_demo.exe + resources\）
pwsh -File scripts\build_windows.ps1                 # 增量；首次/大改后加 -Clean
pwsh -File scripts\build_windows.ps1 -BuildTests      # 同时构建全部目标（含 engine\tests 的 cse_tests）
# 参数：-Clean、-BuildTests、-Configuration Release|Debug|RelWithDebInfo|MinSizeRel、-BuildDir <dir>
# 日志：build\windows\logs\{build_windows,cmake_configure,msbuild_build}.log
# 产物：dist\windows\cse_demo.exe、dist\windows\resources\（EXE 的 SHA-256 会打印在脚本输出里）
```

- 脚本用 `-G "Visual Studio 17 2022" -A x64`，配置参数：`-DBUILD_CSE_ENGINE=ON -DBUILD_EXAMPLES=OFF -DPLATFORM=Win32 -DOPENGL_VERSION=Software -DBUILD_SHARED_LIBS=OFF`，MSBuild 带 `/p:TrackFileAccess=false`（规避本机 TRK0002）。
- **不要省略 `-DPLATFORM=Win32 -DOPENGL_VERSION=Software`**：上游默认 `PLATFORM=Desktop` / `OPENGL_VERSION=OFF`；而 `engine/CMakeLists.txt` 只在 `WIN32 AND PLATFORM STREQUAL "Win32"` 时创建 `cse_win`/`cse_demo`，否则会出现“MSB1009 cse_demo.vcxproj 不存在”。（脚本已包含。）
- 现有开发构建目录：`build\engine\engine\Release\cse_demo.exe`（正式验收脚本 `run_windows_acceptance.ps1` 使用的就是它，并把 `reports/acceptance_build.log` 写到 `reports/`）。`build\windows` 与 `build\engine` 互不影响；验收脚本不会自动重新 configure `build\engine`。
- 手工等价命令（仅 `cse_demo`）：
  ```powershell
  cmake -S . -B build\windows -G "Visual Studio 17 2022" -A x64 -DBUILD_CSE_ENGINE=ON -DBUILD_EXAMPLES=OFF -DPLATFORM=Win32 -DOPENGL_VERSION=Software -DBUILD_SHARED_LIBS=OFF
  cmake --build build\windows --config Release --target cse_demo -- /p:TrackFileAccess=false
  ```
- 运行目录：`cse_demo.exe` 默认按**当前工作目录**找 `resources/`、写 `saves/`、`reports/`、`screenshots/`。在 `dist\windows\` 里双击/运行可直接用（那里有 resources/）；从仓库根运行 `.\dist\windows\cse_demo.exe` 也能找到 `resources/`（或显式 `--resources resources`）。**建议始终从仓库根或 `dist\windows\` 运行**；在别处运行需带 `--resources` 且确保输出目录可写。

### 4.2 运行交互演示

```powershell
.\dist\windows\cse_demo.exe                          # 或 .\build\engine\engine\Release\cse_demo.exe
.\dist\windows\cse_demo.exe --resources resources --save saves\my_demo.sav
.\dist\windows\cse_demo.exe --mobile-preview         # 桌面窗口内预览 Android 触屏布局与按钮（调试用）
```

| 操作 | 桌面输入 | Android 触屏 |
| --- | --- | --- |
| 移动 | `W/A/S/D` 或方向键 | 左下摇杆（中心 74,454，半径 52） |
| 挥击 | `Space` 或 `J`；0.44 s 冷却 | 右下“挥击”按钮（884,468，半径 40，按住触发一次） |
| 推进对话 | `E`、`Enter` 或点击对话框卡片 | “对话”按钮（884,384，半径 30）或点对话框卡片 |
| 选分支 | 点击选项或 `1`/`2`/`3` | 点击选项按钮 |
| 存档 / 读档 | `F5` / `F9`，或顶部“存档/读档”按钮 | 顶部“存档/读档”按钮 |
| 自检 | `F1` 或“自检”按钮 | 顶部“自检”按钮；结果页有 返回演示/重新自检/保存截图 |
| 截图 | `F12` → `screenshots/demo_<时间戳>_NN.png`；自检页“保存截图” → `reports/selftest_page_<时间戳>.png` + `reports/selftest_latest.json` | 结果页“保存截图” → 外部目录 `screenshots/selftest_<时间戳>.png` + `reports/selftest_latest.json` |
| 退出 | `Esc`（或关窗口） | 系统返回键（自检页先回演示，再按退出） |

- 交互模式用 `SetTargetFPS(60)`，所以看到的约 60 FPS 是**被限速的**，不能拿来当性能数字；性能只看 `--benchmark`。
- 默认存档 `saves/cse_demo.sav`；自检会临时写 `saves/cse_selftest_tmp.sav` 后删除。
- 若窗口不可见/被最小化，GDI present 会失败（基准判失败）；交互模式只是看不到画面。

### 4.3 测试（CTest；无窗口、无音频、无 GPU）

10 个测试，定义在 `engine/tests/CMakeLists.txt`（聚合目标 `cse_tests`，每个测试一个独立 exe，只链接 `cse_core` + `cse_test_support`）：

| CTest 名称 | 源文件 | 覆盖要点 | 超时 |
| --- | --- | --- | ---: |
| `cse_test_json` | `test_json.c` | 合法类型/嵌套/数字边界、转义/代理对/中文、重复键、尾随内容、非法 token、深度上限、`parse_file` | 60 s |
| `cse_test_data` | `test_data.c` | 真实 `demo_scene.json`/`demo_dialogue.json` 全字段校验；坏版本/缺字段/重复 id/未知跳转/选项超限等拒绝 | 60 s |
| `cse_test_common` | `test_common.c` | RGB565 全 65536 往返与混合、hex、CRC32 向量、UTF-8 边界、时间、mat4/相机投影反投影 | 60 s |
| `cse_test_save` | `test_save.c` | 往返、CRC 防篡改、坏魔数、版本、载荷大小、截断/尾随、20 B 头 + 72 B 载荷布局、默认值 | 60 s |
| `cse_test_overlay` | `test_overlay.c` | 图元/裁剪/alpha、预乘 `composite_over`（SSE2 4px 与标量尾）、`composite_rgb565`、`blend_mask` | 60 s |
| `cse_test_font` | `test_font.c` | 两个真实 TTF 加载、中文逐字有像素、宽度、`draw`/`draw_wrapped` | 120 s |
| `cse_test_raster` | `test_raster.c` | 精确覆盖、深度遮挡与顺序无关、越界/退化/NaN、`begin_frame` 重置统计 | 60 s |
| `cse_test_bench` | `test_bench.c` | 已知耗时序列验证 average/分位数/最差 1 秒/慢帧/阈值、recorder 扩容、JSON/CSV 写入 | 60 s |
| `cse_test_mesh` | `test_mesh.c` | `CseTriBatch`、6 种 anim 映射、12 个真实模型顶点/面/骨索引、pose/emit 输出 | 120 s |
| `cse_test_demo` | `test_demo.c` | 无窗口初始化、缓存/布局、移动/边界、对话推进/分支/回绕、点击按钮、攻击冷却、存读档、坏档拒绝、`state_to_json` | 300 s |

运行方式（两种任选，工作目录都必须是仓库根；CTest 已为每个测试设置 `WORKING_DIRECTORY` 为仓库根）：

```powershell
# 方式 A（正式验收用）：由 run_windows_acceptance.ps1 在 build\engine 中运行，日志进 reports\ctest.txt
pwsh -File scripts\run_windows_acceptance.ps1 -Runs 1 -Seconds 5 -Warmup 1 -ProfileSeconds 3   # 会重建 build\engine 并跑 ctest（非正式结论）
# 方式 B：独立测试构建目录 build\tests（不影响 build\engine / build\windows）
cmake -S . -B build\tests -G "Visual Studio 17 2022" -A x64 -DPLATFORM=Win32 -DOPENGL_VERSION=Software -DBUILD_EXAMPLES=OFF -DBUILD_SHARED_LIBS=OFF -DBUILD_CSE_ENGINE=ON
cmake --build build\tests --config Release --target cse_tests -- /m:1 /p:TrackFileAccess=false
ctest --test-dir build\tests -C Release --output-on-failure          # 期望 10/10 通过；-R cse_test_data 只跑一个；-N 列出测试
```

- **重要**：`build\engine\CMakeCache.txt` 只有在 `engine\tests\CMakeLists.txt` 已存在时 configure 才会注册测试；`scripts\run_windows_acceptance.ps1` 现在**每次都会重新 configure `build\engine`**、分别构建 `cse_demo` 与 `cse_tests`、用 `ctest -N` 解析 `Total Tests`（0 个会判 `ctest_not_registered` 失败）并把日志写到 `reports\acceptance_configure.log` / `reports\acceptance_build.log`。若你手工在 `build\engine` 跑 CTest，先自行重新 configure 并 `cmake --build build\engine --config Release --target cse_tests`，用 `ctest --test-dir build\engine -N` 确认注册了 10 个 `cse_test_*`，不要被“0 个测试”骗过。
- 测试临时文件只写 `build/tests/tmp_*`（独立构建时）并在结束时清理；测试读真实 `resources/`（字体/data），所以不能把测试拷到别处跑而不同时带 `resources/`。`cse_test_demo` 不初始化窗口/音频，但会构建完整 demo 状态与层。
- 当前测试结果与耗时：以 `reports/ctest.txt`、`engine/tests/README.md` 为准；如果改了逻辑，先跑全部 CTest 再跑真实自检/基准。
- 加测试：在 `engine/tests/` 新建 `test_xxx.c`，用 `test_util.h` 的 `TEST_CHECK`/`TEST_CHECK_INT` 等宏，在 `engine/tests/CMakeLists.txt` 调 `cse_add_cse_test(cse_test_xxx test_xxx.c 60 "unit")`；同步更新本表与 `engine/tests/README.md`、`AGENTS.md`/README 中的数量。测试总数目前为 **10**。

### 4.4 应用内自检（真实窗口 + 音频 + 呈现）

```powershell
.\build\engine\engine\Release\cse_demo.exe --selftest --resources resources --report reports\selftest.json --screenshot reports\selftest.png
# 交互版：F1 → 自检页 → “保存截图”写 reports\selftest_page_<stamp>.png + reports\selftest_latest.json
```

- 11 项检查（固定顺序，来自 `cse_selftest_run()`）：`data_scene`、`data_dialogue`、`json_parser`、`rgb565`、`raster`、`font`、`overlay`、`save`、`audio`、`frame_render`、`platform`。报告 schema `cse.selftest.v1`：`passed/failed/total/pass/duration_ms/timestamp_utc/platform/screenshot/screenshot_message/checks[]`（每项 `id/title/pass/detail`）。
- 退出码：自检全部通过且截图/JSON 写成功 = 0；否则 1；初始化/资源失败 = 2；数据加载失败 = 3。
- CLI 自检会真实打开窗口、初始化音频、渲染 4 帧预热、跑检查、渲染结果页并 `EndDrawing` 呈现后再从 DIB 存 PNG。`frame_render` 要求 `soft.lastPresentOk && batch.count > 0`；`audio` 要求音频设备就绪且主题音乐在播（无声卡/音频服务不可用时会失败，这是环境问题，不是假装通过）。
- 加自检项：`cse_selftest_run()` 里 `st_add(...)`；`CSE_SELFTEST_MAX_ITEMS=16`，但结果页 `cse_selftest_draw_page()` 目前只排 **12 项（2 列×6 行）**；超过 12 项需同步改页面布局/行高。新项若涉及时间/随机，务必确定性。
- 注意：`--selftest` 写死的临时存档是 `saves/cse_selftest_tmp.sav`（相对 cwd），结束后删除。

### 4.5 基准、profile、CSV

```powershell
# 单轮正式口径基准（真实窗口、SetTargetFPS(0) 不限帧、自动演出、测量前后有预热/冷却逻辑见下）
.\build\engine\engine\Release\cse_demo.exe --benchmark --seconds 15 --warmup 3 --label win32-2c4t-960x540-run1 --resources resources --report reports\benchmark_run1.json --screenshot reports\benchmark_run1.png
# 分项 profile（stdout 重定向到 reports\profile.txt；--no-thresholds 仅让退出码恒 0，报告 pass 仍按阈值计算）
.\build\engine\engine\Release\cse_demo.exe --benchmark --profile --seconds 8 --warmup 2 --label win32-profile-instrumental --resources resources --report reports\profile.json --screenshot reports\profile.png --no-thresholds *> reports\profile.txt
# 30 分钟 soak（关键：--soak 打开内存稳态判定；建议 warmup 5）
.\build\engine\engine\Release\cse_demo.exe --benchmark --soak --seconds 1800 --warmup 5 --label win32-2c4t-960x540-soak30 --resources resources --report reports\soak_30min.json --screenshot reports\soak_30min.png --csv reports\soak_30min_frames.csv
```

全部 CLI 选项（`cse_app_desktop.c` `print_help()` 为准）：

| 选项 | 说明 |
| --- | --- |
| `--demo`（默认）/`--benchmark`/`--selftest` | 模式；`--selftest` 未显式给 `--report/--screenshot` 时默认写 `reports/selftest.json/.png` |
| `--seconds N` / `--warmup N` | 基准测量秒数（默认 15）/预热秒数（默认 3）；`--selftest` 不使用 |
| `--label TEXT` | 写入报告 `label`（建议 `win32-2c4t-960x540-run1` 风格） |
| `--report PATH`、`--screenshot PATH`、`--csv PATH` | 输出路径（默认 `reports/benchmark.json`、`reports/benchmark.png`；CSV 可选；父目录自动创建） |
| `--resources DIR` | 资源根（默认 `resources`） |
| `--save PATH` | 交互模式存档路径（默认 `saves/cse_demo.sav`） |
| `--soak` | 打开内存稳态检查（`check_memory_stability=true`，要求存在 300s 后基线且增长 ≤8 MB） |
| `--no-thresholds` | 基准不达标也返回 0（报告中的 `pass`/`checks` 仍按真实阈值计算；不要用它当验收） |
| `--mobile-preview` | 以移动端布局/触屏控件渲染（桌面预览 Android 版式；也可用于基准测移动 UI 的 CPU 负载） |
| `--profile` | 打印分项计时与光栅统计到 stdout（见第 10 节） |
| `--help`/`-h` | 打印帮助（注意：给未知/不完整参数也会打印帮助并以 **0** 退出；脚本里务必检查报告文件与退出码） |

基准行为（`run_benchmark()`）：

- 预热循环：真实帧（update + audio + build_layers + render + `BeginDrawing/EndDrawing` 呈现），**不计入**统计；`--profile` 下也不计 profile。
- 测量循环：**不限帧、无 sleep/VSync**；输入为空 → `benchmarkMode=true`：主角固定在数据初始 `(x,z,rot_deg)`，自动挥击（首次 0.9 s，之后每 1.45 s 一次，持续 0.44 s），对话卡片每 3.6 s 在“无选项节点”间轮换；音频流每帧更新；每帧末统计内存（≥1 s 一次）。
- 测量结束后才截图（避免截图/PNG 编码进入被测帧）；随后 `cse_bench_analyze()` 判定、写 JSON/CSV、打印摘要、释放资源、`CloseWindow()`。
- 退出码：`0` = `pass`（或 `--no-thresholds`）；`1` = `!pass`；`2` = 报告/IO/初始化失败；`3` = 数据加载失败。`--selftest` 退出码见 4.4。
- 指标定义、判定与报告字段详见 `docs/ACCEPTANCE.md`；**不要**只凭 stdout 的 “RESULT: PASS” 或平均值，必须核对 JSON 的 `checks`/`pass` 与 `acceptance_summary.json`。

### 4.6 正式验收（一条龙）

```powershell
pwsh -File scripts\run_windows_acceptance.ps1 -Soak
# 等价默认参数：-Runs 3 -Seconds 15 -Warmup 3 -ProfileSeconds 8
# 可选：-SkipBuild（跳过 build/engine 的增量构建）、-SkipTests、-Runs/-Seconds/-Warmup/-ProfileSeconds
```

步骤（`scripts/run_windows_acceptance.ps1`，已读源码核对）：

1. **每次重新 configure** `build\engine`（`-G "Visual Studio 17 2022" -A x64 -DPLATFORM=Win32 -DOPENGL_VERSION=Software -DBUILD_EXAMPLES=OFF -DBUILD_SHARED_LIBS=OFF -DBUILD_CSE_ENGINE=ON`，日志 `reports\acceptance_configure.log`）；分别构建 `cse_demo` 与 `cse_tests`（`/m:1 /p:TrackFileAccess=false`，日志 `reports\acceptance_build.log`）。`-SkipBuild` 时跳过。
2. 若 `engine\tests\CMakeLists.txt` 存在且未 `-SkipTests`：先 `ctest --test-dir build\engine -N` 解析 `Total Tests`（0 个 → `ctest_not_registered` 失败），再 `ctest --test-dir build\engine -C Release --output-on-failure`，日志 `reports\ctest.txt`。
3. 自检：`--selftest ... --report reports\selftest.json --screenshot reports\selftest.png`，控制台 `reports\selftest_console.txt`。
4. profile：`--benchmark --seconds 8 --warmup 2 --label win32-profile-instrumental --report reports\profile.json --screenshot reports\profile.png --profile --no-thresholds`，stdout `reports\profile.txt`（**仅供参考，不作门禁**）。
5. 3 轮基准：`--seconds 15 --warmup 3 --label win32-2c4t-960x540-run1..3 --report reports\benchmark_run1..3.json --screenshot reports\benchmark_run1..3.png`，控制台 `reports\benchmark_run1..3.txt`。
6. `-Soak`：`--benchmark --soak --seconds 1800 --warmup 5 --label win32-2c4t-960x540-soak30 --report reports\soak_30min.json --screenshot reports\soak_30min.png --csv reports\soak_30min_frames.csv`，控制台 `reports\soak_30min.txt`。
7. 汇总：`reports\acceptance_summary.json`（`schema: cse.windows_acceptance.v1`，含 `overall_pass_executed_steps`、`formal_windows_acceptance_complete`、`failures[]`、`tests.registered`、各轮摘要）。

**`formal_windows_acceptance_complete=true` 的条件**（脚本第 195 行）：所有已执行步骤通过 **且** `-Runs >= 3` **且** `-Seconds >= 15` **且** 实际执行了 soak **且** 实际执行了 tests 且未 `-SkipTests`。只跑短测/不带 `-Soak`/带 `-SkipTests` 的汇总不能称为完整正式验收。完整定义/口径/未覆盖项见 `docs/ACCEPTANCE.md`。

---

## 5. 怎么改/加数据（数据驱动开发）

**字段表、范围、默认值、字节上限、完整示例在 `docs/DATA_FORMAT.md`**；这里只给“改数据时的心智模型 + 可直接抄的片段”。

### 5.1 硬限制（改之前先记）

| 项 | 限制 |
| --- | --- |
| 角色 / 道具 / 预警区 | 1..24 / 0..32 / 0..8 |
| 对话节点 / 每节点选项 | 1..24 / 0..3 |
| 粒子 | 0..256 |
| 字符串 | **UTF-8 字节数**上限（中文 3 字节）：`ui.title` 63、`ui.subtitle` 95、`ui.objective_line` 159、`ui.hint_desktop` 255、对话 `text` 511、选项 `text` 127、`speaker` 63、`id` 31 |
| `ui` 字段 | 12 个**全部必需**（`hint_mobile`、`interactive_label` 当前不绘制但也必须给） |
| 颜色 | `"#RRGGBB"`，6 位十六进制，无 alpha |
| 未知识别 | 未知字段被**静默忽略**；未知 `anim` 回退 `hero`；未知 prop `kind` 不绘制；非 `"danger"` 的 telegraph `kind` 一律当友方区；非数组的 `props` 会报错，拼错键名则静默当没写 |

### 5.2 加一个角色（纯数据；复用现有 6 种外观/动作）

在 `resources/data/demo_scene.json` 的 `actors` 末尾加（注意逗号）：

```json
{ "id": "druid_moss", "archetype": "druid", "anim": "loop_cast", "x": -1.2, "z": 2.4,
  "rot_deg": -15.0, "scale": 0.98, "phase": 0.7, "color": "#9BE564" }
```

- 外观/动作由 `anim` 决定（`hero`/`loop_cast`/`loop_guard`/`loop_scout`/`loop_slime`/`loop_golem`）；`archetype` 仅元数据、不生效。`color` 是主题强调色，不是整体染色。
- 角色数上限 24；`actors` 至少 1 个；**第一个 `movable:true` 的 actor 是主角**（把新角色加在主角后面；不要给 NPC 加 `movable:true`）。
- 角色不会自动避让/碰撞；请把 `(x,z)` 摆在 `arena_radius` 内且视觉上不重叠。
- 加角色会立刻增加每帧三角形与光栅像素 → 必须重跑 profile/基准（见第 9、10 节）。只加 1 个角色大致是“+1/12 的几何与光栅三角形份额”，但具体以实测为准。

### 5.3 加/改道具、预警区、粒子

```json
// props 末尾：一个悬浮水晶
{ "kind": "crystal", "x": 2.0, "z": 3.2, "y": 1.3, "scale": 0.9, "rot_deg": 20.0, "phase": 1.1, "color": "#8CF4FF" }
// telegraphs 末尾：一个危险区
{ "id": "danger_front", "kind": "danger", "x": 0.8, "z": 2.6, "radius": 1.2, "period": 3.2, "phase": 0.4, "color": "#FF6B5A" }
```

- prop 只有 `crystal`（6 棱双锥+卫星碎片）与 `banner`（旗杆+飘动布面+纹章）；banner 的 `y` 是基座高度、`rot_deg` 生效；crystal 的 `y` 是浮动中心、`rot_deg` 不参与（自转由 time 驱动）。
- telegraph 是纯视觉：没有伤害判定；`"danger"` 走红/黄警示扫掠，其余当友方环。半径越大像素缓存越大（按半径与相机烘焙）；最多 8 个。
- particles：`count` 与 `speed` 在 `particles` 对象存在时**必需**；`count` 直接加每帧矢量图元绘制量（粒子是最容易吃 build_layers 的旋钮之一）。

### 5.4 改对话/加分支

```json
// 在 nodes 数组里加一个节点（放在任意位置；注意已有的 next 引用）
{ "id": "shop_hint", "speaker": "观测员 · 岚",
  "text": "这里以后会接商店与背包。现在它只是数据驱动的一个分支示例。",
  "choices": [
    { "text": "知道了", "next": "end" },
    { "text": "再听一遍", "next": "shop_hint" }
  ] }
```

- 每个节点的 `next` 或 `choices[].next` 指向的 id 必须存在（前向引用、回跳、自环都允许）；`next: null` 或省略 = 结束，运行时推进/选中会**回绕到 `start`**（不是停住）。
- 有 `choices`（非空）时节点级 `next` 被忽略；`choices` 最多 3 个；空数组等于无选项。
- 正文自动换行后**最多显示 2 行**，超出的文字不会显示；请把每段控制在 2 行内（按当前 18px/宽度 790px 或带选项 520px 估算；实测更可靠）。
- **`dialogueNode` 在存档里是数组索引**：插入/删除/重排节点后，旧存档可能恢复到错误节点（越界才会回退 `start`）。改结构后请删除 `saves/cse_demo.sav` 或自行迁移。
- 新增 `id` 必须唯一且非空；`start` 必须存在；`speaker` 的首字符会成为头像圆圈里的字。
- 基准模式只显示无选项节点（每 3.6 s 轮换），所以“加了分支”不会影响基准负载；但改文字可能触发新字形（若字号不在预热列表里会首帧栅格化）—— 对话正文 18px/16px、选项 16px/15px、说话人 18/17px 已预热。

### 5.5 其它数据改动

- **配色**：改 `palette` 字段；改 `camera` 会重烘背景（注意 `origin`、`scale`、`arena_radius` 与主角活动范围/预警区位置耦合）。
- **换一份完整数据**：把 `resources/` 复制到 `build\myresources\`（或任意目录），改副本，`cse_demo.exe --resources build\myresources`。Android 固定读 APK 内 assets 的 `resources/`，要换数据必须重打包。
- **验证**：`ctest -R cse_test_data`（独立 `build\tests`）→ `--selftest` 看数量 → 短 `--benchmark`/`--profile` 看是否掉帧 → 正式验收重跑。不要只“肉眼看起来对”。

---

## 6. 内容/功能扩展指南（改动代码时）

### 6.1 新角色外观/动作风格（加第 7 种 `anim`）

以加 `"loop_druid"` 为例（当前 6 种风格：`HERO/CAST/GUARD/SCOUT/SLIME/GOLEM`）：

1. **`engine/src/cse_mesh.h`**：在 `CseAnimStyle` 末尾加 `CSE_ANIM_DRUID`（放在 `CSE_ANIM_GOLEM` 之后；不要打乱已有枚举值——虽然不持久化，但 `kShadowRadiusByStyle[]` 用枚举作下标，需同步）。
2. **`engine/src/cse_mesh.c`**：
   - `cse_anim_style_from_name()` 加 `if (strcmp(name, "loop_druid") == 0) return CSE_ANIM_DRUID;`（放在 fallback 之前；否则未知回退 `hero`）。
   - `cse_model_pose()` 的 `switch (model->style)` 加 `case CSE_ANIM_DRUID:`；如果什么都不写，会走 `default: break;` —— 仍能渲染，但只有根骨骼（静态站姿 + bob=0）。至少给 `torsoX/torsoY/headY/arm*/weapon*/cape*` 一些正弦量，参考 `case CSE_ANIM_CAST` 的写法。`attackPhase` 只在 HERO 分支使用。
3. **`engine/src/cse_models.c`**：仿照 `build_mage()`/`build_knight()` 写 `static void build_druid(CseCharacterModel *m, uint32_t accent)`：
   - 开头调 `standard_pivots(m)`、`model->boneCount = CSE_MAX_BONES`（看 `cse_model_build()` 的现有结构：它已经设好 `style/boneCount/standard_pivots()`，你的 `build_*` 只管调用 `mb_*` 填网格——照抄 `build_mage` 的签名与用法）。
   - 用 `mb_sphere(m, bone, I4(), V(x,y,z), V(rx,ry,rz), segments, rings, color)`、`mb_box`、`mb_octa`、`mb_frustum`、`mb_cloth` 等；骨骼索引 0..8 与 `standard_pivots()` 对应（见 `cse_mesh.c` 276–295 行的骨骼合成：0 root、1 躯干、2 头、3 左臂、4 右臂、5 左腿、6 右腿、7 右手/武器、8 披风）。
   - `mb_face()` 已按固定主光烘焙明暗、按 `localCenter` 自动翻面；不要在这里加逐顶点光照。
   - 在 `cse_model_build()` 的 switch 里加 `case CSE_ANIM_DRUID: build_druid(model, actor->color ? actor->color : 0x9BE564); break;`。
4. **`engine/src/cse_demo.c`**：`kShadowRadiusByStyle[6]` 改为 7 项并补一个半径（约 0.45–0.60 × scale）；否则越界读下标（UB）。
5. **数据**：`anim: "loop_druid"`；`archetype` 随便写（如 `druid`）。
6. **测试**：`engine/tests/test_mesh.c` 的 anim 映射/12 角色模型断言（加一条映射并新增角色或替换一个现有角色）；如果改动了现有 12 个角色数量，`test_demo.c` 的初始 actorCount 断言也要改。
7. **验证**：CTest → `--selftest`（`frame_render` 的三角形数会变）→ `--profile` 看 geometry/raster 增量 → 基准 → Android 重打包（若进演示数据）。
8. **约束**：每个模型顶点 ≤ 65535；面数直接乘 1（每面 3 顶点独立存储）；每个面每帧都要蒙皮+投影+背面剔除；`mb_sphere` 的 `segments/rings` 是主要面数来源。保持 Q 版低模：优先 6–11 段、3–6 环；不要引入纹理/法线贴图/实时阴影。

### 6.2 改 HUD / 对话框 / 加按钮 / 新界面

要点：**静态 UI 一律在初始化预渲染成整屏 `CseOverlay`，每帧只合成行带**。

- 布局：`cse_demo_compute_layout()`（`cse_demo.c`）给出所有面板/按钮/对话卡片/选项矩形；`CseUiLayout` 定义在 `cse_demo.h`。改位置 → 同步桌面行带（见下）与 Android 手写命中区（若动摇杆/攻击/对话按钮）。
- 静态 HUD：`draw_static_hud(demo, fg, layout, benchmarkMode)`；它在 `bake_ui_caches()` 里对 `uiHud[0]`（交互）与 `uiHud[1]`（自动/基准）各画一次。所有文字用 `ov_text()` → `cse_fonts_draw()`；图元用 `cse_ov_*`。
- 对话层：`draw_dialogue_layer()` 对每个节点画进 `uiDialogue[node]`；`nodeIndex=-1` 的兜底画进 `uiReady`。
- 每帧合成：`cse_demo_build_layers()` 里：
  ```c
  memcpy(demo->foreground.pixels, demo->fx.pixels, 960*540*4);
  if (demo->mobileUi) cse_ov_composite_over_rows(hud, &demo->foreground, 0, 100);
  else { cse_ov_composite_over_rows(hud, &demo->foreground, 0, 160); cse_ov_composite_over_rows(hud, &demo->foreground, 516, 540); }
  cse_ov_composite_over_rows(dialogueLayer, &demo->foreground, cardY-2, cardY+cardH+3);
  draw_dynamic_overlay(...);
  ```
  **改了 HUD 的纵向范围，必须同步行带**（否则新内容不显示或白做合成；越界行会被 clamp）。桌面底部行带是 516..540；移动端只有 0..100。
- 动态层：`draw_dynamic_overlay()` 只画 toast + 触控控件（移动布局）；这些每帧实时栅格/矢量绘制。不要把大量文字/面板放这里——放缓存。
- 加可点击按钮：
  1. `CseUiLayout` 加 `CseUiRect btnFoo`；`cse_demo_compute_layout()` 给出桌面/移动两套坐标。
  2. `draw_static_hud()` 画出来（可用 `draw_button_ov()`）。
  3. `cse_demo_update()` 的 `if (local.pointerClicked)` 处理链里加 `point_in_rect(px,py,&layout.btnFoo)` 分支（顺序：先按钮，再选项，再对话框卡片）；置 `demo->events` 或改状态。
  4. Android 触摸：非摇杆/攻击/对话区域的触摸在 `cse_app_android.c` 里走 `TOUCH_UI` → `pointerDown/pointerClicked` 传给 `cse_demo_update()`，所以布局内按钮**自动可用**；只要它不落在摇杆/攻击/对话三个圆形命中区内。若新增圆形热区，必须同时改 `cse_app_android.c` 的 `jx/jy/jr`、`ax/ay/ar`、`tx/ty/tr` 与 `cse_demo_compute_layout()` 的对应字段。
  5. 若按钮要触发新事件：`CseDemoEvents` 加字段 → 桌面 `run_interactive()`/`dispatch_demo_audio()`、Android `main()` 循环里消费（注意两处都要改）。
  6. 自检页按钮：改 `cse_selftest_buttons()`；桌面 `run_interactive()` 里 `point_in_rect_app(...)` 与 Android `run_selftest_android` 所在循环里 `point_in_rect_touch(...)` 都要加分支。
- 新文字/新字号：加到 `prewarm_all_text()` 的 `uiStrings[]`/`bodySizes[]`/`displaySizes[]`；对话新增文本已在 init 时按节点统一预热（`bodySizes 11..20`、`displaySizes` 13..32 去 12）；但**新界面用新字号**必须自己预热（或把字号加进列表）。字形缓存每 face 只有 2048 槽的直接映射，太多不同 `(codepoint, px)` 会互相顶替导致重复栅格化；不要无限加字号。
- 新整屏页面（类似自检页）：参考 `cse_selftest_draw_page()`：`cse_ov_clear(overlay)` → 画背景/图元/文字 → 结果存进一个 `CseOverlay` → 每帧 `cse_ov_composite_over_rows()` 或整屏合成。若页面是静态的，应在进入页面时画一次；只有动态数值才每帧画。
- **改 UI 需要重跑自检/截图**，用 `reports/*.png` 或 `--screenshot` 肉眼确认布局没溢出/遮挡；Android 端还需重新打包并列入真机手测（因为你无法在本机看到真机画面）。

### 6.3 加玩法状态机（HP、背包、任务…）

当前 `CseDemo` 只有位置/朝向/攻击计时/对话节点/音量/flags/时间；`cse_demo_update()` 是一个顺序过程式状态机。扩展建议：

1. **新建独立模块**（例如 `cse_combat.c/.h` 或 `cse_inventory.c/.h`）承载纯规则，不依赖 raylib、不碰渲染；结构体由 `CseDemo` 持有（或指针），在 `cse_demo_init()` 初始化、`cse_demo_update()` 调用、`cse_demo_shutdown()` 释放。
2. 输入映射：`CseDemoInput` 加字段（`cse_demo.h`）→ 桌面 `run_interactive()` 从 raylib 键鼠填、Android `main()` 从触摸填 → `cse_demo_update()` 消费。保持 `benchmarkMode` 分支的负载/行为确定（见第 9 节“基准是固定负载”）。
3. 事件：`CseDemoEvents` 加 `sfxHit`/`sfxHurt` 等；桌面 `dispatch_demo_audio()` 与 Android 循环里分别消费（目前两处是手写的 if 链，没有统一 dispatcher；可以抽一个 `cse_demo_dispatch_audio(CseAudio*, CseDemo*)` 到共享 `.c` 减少两处漂移，但注意 Android 构建没有 `cse_soft`/`cse_app_desktop`）。
4. 渲染：命中数字/血条等若是静态样式，做成缓存或小图元；动态数值文字每帧 `cse_fonts_draw()` 会产生栅格化开销（数字已预热但会走覆盖混合）——控制数量，测 profile。
5. 测试：`test_demo.c` 风格做无窗口状态测试（初始化 demo 不建窗口即可调用 update/build_layers；只依赖 `cse_core`）；对规则模块单独写单元测试（新 `test_xxx.c` + CMake 注册）。
6. 存档：只有需要持久化的状态才进 `CseSaveData`；按 6.4 升版本。
7. 文档：更新本文件、`ARCHITECTURE.md` 的“演示状态机”与模块表、`DATA_FORMAT.md`（若数据/存档变化）、`ACCEPTANCE.md`（若基准负载/口径变化）。

> 设计提醒：现在 `benchmarkMode=true` 时 `cse_demo_update()` 直接跳过输入/对话/指针逻辑，只推进自动攻击与时间。加玩法后要保持“基准模式 = 确定、可重复、不依赖用户输入”的自动演出；否则验收数字不可比。

### 6.4 加存档字段（也见 `docs/DATA_FORMAT.md` 5.5）

必须一起改的文件：`engine/src/cse_save.h`（`CseSaveData`、`CSE_SAVE_FORMAT_VERSION`、flags 宏）→ `engine/src/cse_save.c`（`SavePayload` 布局、`cse_save_defaults`、`cse_save_equal`、`cse_save_write` 范围校验、`cse_save_read` 校验/迁移、`ensure_parent_directory` 不用动）→ `engine/src/cse_demo.c`（`demo_save()`/`demo_load()` 填/取/校验）→ `engine/tests/test_save.c` → `engine/src/cse_selftest.c` 的 `st_save()` → `docs/DATA_FORMAT.md` 第 5 节与校验清单 → 重新跑 CTest/selftest/验收。

- 当前版本只有 v1（72 B 载荷、头 20 B、总 92 B、CRC 只覆盖载荷）。加字段就升到 v2，并在 `cse_save_read()` 里保留读取 v1 的分支（按旧布局读入 → 新字段填默认值）；不要假装旧档能读。
- 记住 `reserved` 与对齐填充（偏移 60..63）都在 CRC 覆盖内，`memset(&payload,0,...)` 保证确定性；如果手写序列化，改为显式写偏移并更新 `payloadSize` 校验。
- 加字段后 `cse_save_equal()` 必须比较新字段，否则往返测试会漏；`test_save.c` 要加“旧版本迁移”和“新字段默认值”用例。
- 存档不是安全边界：CRC 只防损坏/误改，不防伪造；不要存敏感数据。

### 6.5 场景切换（当前不支持；若要做）

当前所有缓存（背景/UI/预警区/阴影/模型/字体预热）都假设**单一场景 × 固定相机**，并在 `cse_demo_init()` 一次完成。最小可行路径：

1. 把场景/对话加载改为可重入：`cse_demo_shutdown()` 后重新 `cse_scene_load()`/`cse_dialogue_load()`/`cse_demo_init()`（省内存、逻辑简单），而不是运行时热替换；`CseDemo` 当前持有指向调用方 `CseSceneConfig/CseDialogue` 的指针，注意生命周期。
2. 存档 `sceneId` 已支持区分场景；对话 `dialogueNode` 索引只在同一对话文件内有效。
3. 过渡帧/加载黑屏可复用 `--benchmark` 外的普通循环或加一个加载状态；不要在 `build_layers` 热路径里读 JSON/搭缓存。
4. Android 端资源都在 APK assets，无法运行时下载新场景；换场景 = 换打包数据。
5. 这是结构性改动（涉及 `cse_demo` 的缓存生命周期与两个 app 入口、验收负载定义），先和 lead/用户确认范围；不要在没测试的情况下直接改。

---

## 7. 新增 C 模块 / API 的流程

以新增一个纯逻辑模块 `cse_economy`（示例）说明。原则：**纯逻辑进 `cse_core`（无 raylib）→ 可无窗口测试；平台/呈现依赖进 app 层。**

1. **设计接口**：在 `engine/src/cse_economy.h` 写清职责、数据所有权、失败语义；不要暴露内部静态函数。
   ```c
   #ifndef CSE_ECONOMY_H
   #define CSE_ECONOMY_H
   #include "cse_common.h"
   #ifdef __cplusplus
   extern "C" {
   #endif
   #define CSE_MAX_WALLET_ITEMS 16
   typedef struct CseWallet { int32_t coins; uint16_t items[CSE_MAX_WALLET_ITEMS]; } CseWallet;
   CseResult cse_wallet_from_scene(const CseSceneConfig *scene, CseWallet *out, char *err, size_t errCap);
   bool cse_wallet_spend(CseWallet *wallet, int32_t cost);
   #ifdef __cplusplus
   }
   #endif
   #endif
   ```
2. **实现**：`engine/src/cse_economy.c`；`static` 内部函数；入参判空；范围校验；失败用 `cse_set_error()`；**不 include raylib / windows.h / SSE intrinsics**（除非按平台宏隔离并确认 CTest 也编）。
   - 热路径 API 不要 `malloc`；固定容量结构由调用方持有。
   - 需要读 JSON 就复用 `cse_json.h`；需要时间用 `cse_time_ns()`；不要自己新写解析器。
3. **接入构建**：在 `engine/CMakeLists.txt` 的 `CSE_CORE_SOURCES` 加入 `src/cse_economy.c`（纯逻辑）；如果是 Win32/Android 专用（如新呈现后端）则加到 `cse_win`/`cse_main` 的源列表，并加对应平台宏守卫。不要新建独立 CMake 工程。
4. **接入演示（若需要）**：`cse_demo.h` 的 `CseDemo` 加字段；`cse_demo_init()` 初始化（失败要 `cse_demo_shutdown` 安全）；`cse_demo_update()` 调用；`cse_demo_shutdown()` 释放；`cse_demo_state_to_json()` 暴露给测试/调试。若影响画面，遵守第 6.2/6.3 的缓存与 UI 规则。
5. **写测试**：`engine/tests/test_economy.c`（用 `test_util.h` 的宏）；`engine/tests/CMakeLists.txt` 加 `cse_add_cse_test(cse_test_economy test_economy.c 60 "unit")`；更新测试总数（当前 10 → 11）、本文件表、`engine/tests/README.md`、`AGENTS.md`/README 里的数量。覆盖正常、边界、失败路径。
6. **验证**：
   ```powershell
   pwsh -File scripts\build_windows.ps1            # 或验收脚本（会重建 build/engine）
   ctest --test-dir build\tests -C Release --output-on-failure
   .\build\engine\engine\Release\cse_demo.exe --selftest --report reports\selftest.json --screenshot reports\selftest.png
   # 涉及每帧逻辑/渲染 → 还要跑 --profile 与基准/正式验收；涉及 Android 可达代码 → scripts\build_android.ps1
   ```
7. **同步文档**：`docs/ARCHITECTURE.md` 模块/API 表；`docs/AI_GUIDE.md`（若新增开发套路）；`docs/DATA_FORMAT.md`（若涉及数据/存档）；`docs/ACCEPTANCE.md`（若改基准/自检/验收口径）；`README.md` 当前完成情况（若用户可见）。
8. **自检项（可选）**：`cse_selftest_run()` 加 `st_add`；注意结果页目前只排 12 项（当前 11 项，只剩 1 个空位）；超过就改 `cse_selftest_draw_page()` 的 2×6 布局与 `CSE_SELFTEST_MAX_ITEMS`/行高。若加的是耗时/IO 项，确认测量不会拖慢自检页面或影响基准（自检本身不是性能门禁）。
9. **Android 可达性**：`cse_core` 自动进 Android 构建；若用了 POSIX/Win32 条件或 raylib，确保 `cse_app_android.c` 的链接清单足够（`log android EGL GLESv2 OpenSLES m dl`）；用 `scripts\build_android.ps1` 真编译验证，不要只靠 MSVC 编译就断言 Android 可编。若进入 APK 资源，更新打包校验的 `REQUIRED_ENTRIES`（如需要）。
10. **收尾**：跑 `git diff --stat` 自查；跑 AGENTS.md 的提交前检查单；在给 lead 的最终回复里列出：文件、命令、退出码、证据路径、未完成/需重跑项。

**禁止**：
- 不要为了一个功能新增第三方库、改 raylib 上游实现、引入 C++/脚本运行时、或把逻辑塞进 `cse_raster.c`/`cse_overlay.c` 的底层循环（它们是性能核心，改动需单独 profile 评审）。
- 不要让 `cse_core` 依赖 raylib（会破坏无窗口测试）；不要在头文件里 `#include <windows.h>`（会与 raylib 的 `CloseWindow/Rectangle/ShowCursor/DrawText*` 冲突，见第 12 节）。
- 不要绕过 `cse_set_error()` 静默失败；不要在热路径加日志/分配。

---

## 8. Android 对接要点（给改 Android 的 AI）

完整构建/打包/真机交接见 `docs/ANDROID.md`；这里是对接代码的关键事实：

- **入口**：`engine/src/cse_app_android.c` 的 `main()`（实际是 NDK 的 `android_main`；由 `android_native_app_glue` 与 `NativeLoader.java` 的 `NativeActivity` 拉起）。`libmain.so` 是 APK 唯一 native 库。
- **资产路径**：`resources/data/demo_scene.json` 等相对路径。Android 上 `fopen` 被链接选项 `-Wl,--wrap=fopen` 包装（raylib 的 `__wrap_fopen` 从 `AAssetManager` 读 assets；写模式落到 `internalDataPath`）。所以**读取 assets 用 `fopen/fread` 即可**（不要 `mmap`/直接 `open` 系统调用；不要用 `fopen(..., "wb")` 去写 assets——写会去内部目录）。CSE 的 `cse_json_parse_file`、`cse_fonts_init`、`cse_audio` 都走 `fopen`，因此自动工作。**必须保留 `-Wl,--wrap=fopen` 于 `cse_main` 的最终链接**（`engine/CMakeLists.txt` 已有）。
- **存档/日志/截图路径**：
  - 存档：`cse_demo.sav`（相对）→ 实际 `internalDataPath/cse_demo.sav`（如 `/data/user/0/com.cloudocean.cse/files/cse_demo.sav`）；`--save` 在 Android 不存在。
  - 自检截图：`<externalDataPath>/screenshots/selftest_<时间戳>.png`；自检 JSON：`<externalDataPath>/reports/selftest_latest.json`。
  - `externalDataPath` 通常 `/storage/emulated/0/Android/data/com.cloudocean.cse/files`（拉取命令见 `docs/ANDROID.md` / `docs/ACCEPTANCE.md`）。
- **呈现**：`android_render()` 是唯一出口；顺序、混合、深度约定见 `docs/ARCHITECTURE.md` 3.7。关键：`decals/fg` 是**预乘 alpha**，用 `BeginBlendMode(BLEND_ALPHA_PREMULTIPLY)`；三角形不透明、`glDepthMask(GL_TRUE)`、`GL_LEQUAL`、`rlVertex3f(x, y, -z)`；UI 行带已由 CPU 合成进 `foreground`，GLES 端只整张贴。
- **输入**：触屏命中区是 `cse_app_android.c` 里的手写常量（摇杆 74,454/52；攻击 884,468/40；对话 884,384/30），必须与 `cse_demo_compute_layout()` 移动布局一致。触摸状态按 `id` 跟踪 10 槽；`TOUCH_UI` 只按下当帧发 click；`input.moveX/Y` 是相对摇杆中心/34 的归一化向量。Android 的 `pointerX/Y` 用逻辑坐标。
- **截图**：在 `android_render()` 里画完 fg、`rlDrawRenderBatchActive()` 之后、**`EndDrawing()` 之前**调 `LoadImageFromScreen()` → `ExportImage()`；`EndDrawing()` 交换后 back buffer 内容未定义。桌面端相反：在 `EndDrawing()`（present 写入 DIB）之后从 `cse_soft.dibBits` 读。两套不要混。
- **自检页**：Android 通过顶部“自检”按钮（`requestSelftest`）进入；`cse_selftest_run(..., "Android arm64-v8a · GLES 2.0", frameOk)`，`frameOk = g_lastGlOk && demo->batch.count > 0`。`platform` 项由 `selftest` 自检检查 64 位 + `__aarch64__`。
- **生命周期/返回键**：`IsKeyPressed(KEY_BACK)` 在自检页先回演示，再按退出；窗口关闭走 `WindowShouldClose()`。`InitWindow(1280,720,...)` 在 Android 只用于选横屏方向，实际 surface 用屏幕尺寸；`sensorLandscape`。
- **权限**：Manifest 不申请任何权限（`no_permissions` 检查项）；不要加网络/存储权限。截图写在应用专属外部目录，无需存储权限。
- **只 arm64-v8a**：`ANDROID_ABI=arm64-v8a`、`ANDROID_PLATFORM=android-29`（minSdk 29 / target 35）；不要加 armeabi-v7a/x86。
- **验证边界**：`scripts\build_android.ps1` 只证明“能交叉编译、能打包、包结构与签名静态正确”。**GLES/触屏/音频/截图/生命周期在真机上从未运行**——任何“Android 已可用”的表述都给 lead/用户确认后再写。
- 新增 Android 需要的文件/资源：`resources/` 整个进 APK assets；`android/res` 进资源；`tools/cse_android_package.py` 的 `REQUIRED_ENTRIES`/`required` 列表按需更新；重打包后报告里的 `asset_bytes_match` 要求 APK 内每个资源与仓库逐字节一致。

---

## 9. 性能预算与优化顺序（从实测 profile 得出）

### 9.1 基准工作负载与参考数字

测量对象：`--benchmark`，960×540 真实可见窗口，`SetTargetFPS(0)`，无 sleep/VSync，自动演出（12 角色 + 7 道具 + 4 预警区 + 96 粒子 + 中文 HUD/对话框 + 主题音乐 + GDI 呈现）；主机 2 物理核 / 4 逻辑线程 / 8 GB / 无 GPU（Xeon Platinum）。

**开发期 `--profile` 实测（4 s 短测量级；最终以 `reports/profile.txt` 为准）**，每帧平均：

| 阶段（profile 输出名） | 耗时（ms） | 占比（约） | 说明 |
| --- | ---: | ---: | --- |
| `update` | ≈ 0（低于分辨率） | ~0% | 状态机/输入/对话逻辑很轻 |
| `audio` | ≈ 0.006 | ~0.1% | `UpdateMusicStream` 等 |
| `build_layers` | **3.3–3.7** | ~34% | 见下方细分 |
| ├ `geometry` | 1.25–1.74 | ~15% | 12 角色 9 骨骼分件变换（每顶点单骨骼刚性绑定）+ 投影 + 背面剔除 + 7 道具动态三角形 |
| ├ `shadows` | ≈ 0.15 | ~1.5% | 12 个阴影遮罩平移合成 |
| ├ `telegraphs` | 0.62–0.81 | ~7% | 4 个预警区缓存逐像素混合 |
| ├ `particles` | 0.36–0.38 | ~3.6% | 96 个粒子的矢量/辉光绘制 |
| ├ `slash` | ≈ 0.03 | ~0.3% | 挥砍弧线（仅攻击期间） |
| └ `UI 缓存合成` | 0.68–0.71 | ~6.8% | fx 整屏拷贝 + HUD/对话框行带合成 + toast/触控 |
| `clear/copy` | 0.23–0.29 | ~2.5% | 背景 RGB565 1 MB 拷贝 + 深度 1 MB 清零 |
| `decals` | 0.44–0.46 | ~4.4% | 整屏 decals 预乘合成到 RGB565（SSE2） |
| `triangles` | **3.4–3.6** | ~34% | 屏幕三角形光栅（边函数 + D16 深度 + RGB565 写入 + 统计） |
| `foreground` | 0.94–1.01 | ~9.5% | 整屏 foreground 预乘合成到 RGB565（SSE2） |
| `present+raylib` | 1.07–1.16 | ~11% | `BeginDrawing/EndDrawing` + RGB565→BGRA SSE2 + GDI `BitBlt` |
| **总帧（prof）** | **≈ 9.7–10.8** | 100% | 不含截图；`--profile` 的计时开销略抬高总帧 |

光栅统计（每帧）：提交屏幕三角形 **≈ 7,420–7,870** 个；像素测试 **≈ 549k**；通过深度/着色 **≈ 98.5k**（≈ **0.19×** 屏幕 518,400 像素，即最终覆盖/重绘量约 0.19 屏；测试/着色比约 5.6:1，说明包围盒内不少像素被边函数或深度拒绝）。`build_layers` 的 `geometry` 与 `triangles` 合计约占每帧 2/3——**这是优化的主战场，不是 update/audio**。

> 这些是**开发期短测**量级，用于定位成本结构，不是验收结论；正式数据以 `reports/benchmark_run1..3.json`、`reports/profile.txt`、`reports/soak_30min.json` 为准。开发期短测对机器负载敏感：文档编写期间观察到同一开发机的 `dev_bench` 快照被重跑后 p95 从约 12.2 ms 变成约 27.9 ms（未通过；当时主机同时有构建任务），所以正式采样必须在安静主机上按固定流程跑。

### 9.2 预算怎么算

- 60 FPS 平均 = **16.67 ms/帧**；p95 ≤ 20 ms；最差 1 秒 ≥ 45 FPS（即任一完整 1 秒窗口内至少 45 帧 → 该秒平均帧耗 ≤ 22.2 ms）；慢帧（>33.33 ms）≤ 1%。
- 当前典型 ~10.2 ms → 相对 60 FPS 有 **~6.4 ms 余量**（相对 p95 上限 ~9.8 ms）。但：p95 看尾部、最差 1 秒看整秒，**不能把平均余量全部花光**；工程上建议新功能让总帧稳定在 ~12–13 ms 内（保留 ~20% 抖动余量），并保证 3 轮全部 pass、最差 1 秒 ≥ 50 FPS 更安心（工程建议，不是验收阈值）。
- 由当前 profile 粗算的边际成本（线性外推，量级估算，**未单独实测**）：
  - 每 +1,000 屏幕三角形 ≈ 光栅 **+0.45 ms**（3.5 ms / 7.5k，含对应像素测试）+ 几何 **+0.20 ms**（1.5 ms / 7.5k）≈ **+0.65 ms**；三角形越小/越集中，光栅增量越低；越大/重叠越多越高。
  - 每新增一整屏 RGBA 预乘叠加（960×540）合成到 RGB565 ≈ **+0.45–0.50 ms**（参考 decals 0.45 ms）；整屏 RGBA 拷贝/清空 ≈ 0.2–0.3 ms；每帧 `UpdateTexture` 在 Android 是额外 2×2.07 MB 上传（未在 Windows profile 内）。
  - 每 +1 个现有风格角色（约 1/12 几何）≈ 几何 +0.1–0.15 ms、光栅 +0.25–0.3 ms（若平均面数）；实际按模型面数与覆盖像素算。加角色前先看 `--profile` 的 `submitted` 三角形增量。
  - 每 +1 条整屏 UI 行带（10% 屏幕行）≈ +0.05 ms 量级。
  - 每 +1 次整屏逐像素 CPU 计算（例如新做全屏后处理/实时阴影）≈ 0.5–2 ms，**禁止**。
- 内存预算：初始化后稳态；30 分钟 soak 只允许 ≤ 8 MB 增长（基线取 elapsed ≥300 s 的首个每秒样本）。每个对话节点缓存 ≈ 2 MB（当前 6 节点已触页 ≈ 12.4 MB；最多 24 节点）；新增持久大缓存要一次性在 init 分配、不得逐帧增长；用 `--soak` 或至少 `--benchmark --soak --seconds 60+` 观察 `steady_memory_growth_mb`（<300 s 时 `has_steady_marker=false`、`memory_stability` 不生效，**短测不能证明内存稳态**）。

### 9.3 优化顺序（按实测收益/风险排序；不要跳步）

1. **治理逐帧 CPU 工作（最大头）**
   - 目标：减少每帧三角形数（`submitted`）、像素测试数（`pixelsTested`）与逐像素混合量。
   - 手段：按角色/道具做粗粒度剔除（整个角色在视口外/被遮挡时不发面——目前 `cse_model_emit()` 是逐面剔除）；减少每帧动态道具/粒子数量；把不随相机/状态变化的东西移到初始化（例如静态道具若不需要旋转可预投影，但当前有浮动动画）；避免无意义的重绘（UI 缓存已是行带；确认新 UI 不要整屏合成）。
   - 不要先把 update/audio 当借口——它们几乎为 0。
2. **缓存/预计算**
   - 已做：背景、HUD、每个对话节点、预警区像素属性、阴影遮罩、字形预热、静态模型网格、调色板/布局。
   - 可扩展：初始化时把更多“每帧算但结果相对静态”的量缓存起来（例如道具/角色某些不随 `time` 变化的部件、角色粗包围盒）；缓存必须 init 分配且内存受控（soak 阈值 8 MB；总私有内存当前 ~62 MB，8 GB 主机余量充足，但不能逐帧增长）。
   - 新文字/新字号必须预热；字体缓存是 2048 槽直接映射，别无限增字号/字符集。
3. **SIMD**
   - 现状：SSE2 已用于 `rgb565_to_bgra_sse2()`（呈现转换）与 `cse_ov_composite_rgb565()` / `composite_over_pixels()`（整屏/行带合成）；光栅内层、`blend_direct()`、矢量图元是标量。
   - 下一步候选：光栅 span（一次处理 4–8 个像素的边函数/深度测试/写色，注意保持 1/16 像素定量与共享顶点无裂缝语义、严格深度 `<`、统计计数）；预警区/阴影混合的 SSE2；`cse_ov` 矢量图元（粒子/触控）向量化；RGB565 解码 LUT 已有 65536 项（注意 LUT 首次构建在首次合成时，不在测量前？——`cse_ov_composite_rgb565()` 的 LUT 首次调用在 init 后首帧合成，预热可考虑；通常远在测量循环前）。
   - 必须保留标量尾部与 `#if defined(CSE_OVERLAY_SSE2)`/`__SSE2__` 守卫；非 x86 平台（Android 不上传前的 CPU 合成本身仍在 `cse_demo_build_layers()` 里跑！——Android 也执行 overlay 合成，`CSE_OVERLAY_SSE2` 只在 x86 定义，Android 自动走标量路径；**别让 Android 依赖 x86 intrinsics**）。改 SIMD 后必须验证标量路径（测试/Android 构建）也正确。
   - 不要为了 SSE 改变数学语义（如 255 除法舍入）；测试有已知像素计数/往返，改后跑全套。
4. **合批 / 减少提交与状态**
   - Windows 端没有“draw call”概念，合批的等价物是：减少三角形 setup、减少整屏/整行带操作、合并重复绘制。
   - 当前 7.4–7.9k 三角形一次性提交到 `batch`，无纹理/状态切换；`CseTriBatch` 无每帧分配。进一步：把同色相邻三角形合并成更大三角形/条带（注意深度与光照已烘焙进顶点色——合并会丢明暗；只适用于纯色平面）；减少小三角形数量（球体减面比合批更直接）；预计算静态几何的屏幕坐标（如果相机不动，静态角色/道具的投影结果不变——但蒙皮/浮动动画需要每帧）。
   - 若引入空间索引/分块剔除，保持数据驱动、无每帧分配。
5. **减面 / 减特效**
   - `cse_models.c` 的 `mb_sphere(... segments, rings ...)`：如 11×6 → 9×4 可显著减面（具体看模型与轮廓质量）；道具 `prop_banner` 的 5×4 网格、crystal 的 6 棱+卫星碎片；粒子 `count`、`fill_glow` 次数；预警区缓存半径。
   - 验收负载是固定的：改模型/粒子数量等于换基准负载，必须重新跑 3 轮 + soak 并保留旧报告为历史，不可新旧混用。
6. **降分辨率（最后手段，且不能当验收手段）**
   - 像素成本随面积下降（640×360 ≈ 44% 像素）；但验收冻结 960×540，UI/触控/字体/背景/缓存全按 960×540 烘焙；降分辨率不是达标路径。仅可在开发分支做“成本—收益”实验，结论写文档，不合入验收配置。
7. **其它（低优先/暂不做）**：多线程渲染（深度缓冲竞争、叠加层顺序、单线程计时口径会变；参考机仅 2 核 4 线程、音频线程已占核；收益/风险比差）；C++/JIT；换渲染器（非本任务）。

### 9.4 禁止清单（性能相关）

- ❌ GPU/OpenGL/D3D/Vulkan/shader/GPU 纹理/GPU 后处理（Windows）；实时逐像素光照、动态阴影、SSAO、泛光、MSAA 等。
- ❌ 每帧 `malloc/free`、每帧文件 I/O、每帧首次栅格化新字形/新 TTF、每帧创建/销毁纹理/缓存、每帧写日志/`printf`。
- ❌ 在热路径调用 `snprintf`、`cse_json_*`、`cse_fonts_init`、背景/模型重建。
- ❌ 用 `SetTargetFPS(0)` 或睡眠在演示里“制造”流畅；基准必须真实窗口 + 真实呈现（present 失败/窗口不可见直接判失败）。
- ❌ 改统计口径/阈值/去掉 `audio`/`present`/`window`/`memory` 检查来让结果通过；`--no-thresholds` 只能用于 profile 采集。
- ❌ 把 `reports/dev_*`、`profile.json`（`--no-thresholds` 那次）当正式 pass；正式看 `benchmark_run1..3` + `soak_30min` + `acceptance_summary.json`。
- ❌ 与其他构建/测试/压测并行跑基准后声称结果有效。

---

## 10. 如何分析 profile 与回归门槛

### 10.1 读 `reports/profile.txt`

`--profile` 会在基准摘要之外打印三段（`cse_app_desktop.c` 345–361 行）：

```
CSE profile (avg over <N> frames): update <a> ms | audio <b> ms | build_layers <c> ms | clear/copy <d> ms | decals <e> ms | triangles <f> ms | foreground <g> ms | present+raylib <h> ms | total(prof) <t> ms
CSE profile build_layers detail (us): geometry <g1> | shadows <g2> | telegraphs <g3> | particles <g4> | slash <g5> | ui <g6>
CSE raster stats/frame: submitted <n>, rasterized <n>, pixels tested <n>, inside <n>, shaded <n> (overdraw <x>x of 518400)
```

以及 `cse_bench_print_summary()` 的：`frames / average / worst 1s / p95 frame / slow >33.333ms / distribution (p50,p90,p99,p99.9,max) / audio/present / memory / RESULT`。

分析步骤：

1. **先看总帧与 `average`/`worst 1s`/`p95`/`max`**：平均达标但 p95 超 → 尾部尖峰（查 CSV 的 duration 分布、GC/分配、调度/后台任务、首次字形/缓存、窗口事件）；worst 1s 低 → 某 1 秒内有连续慢帧或长停顿；max 很大但 p99 正常 → 一次性抖动（记录并复测，不要忽略）。
2. **看阶段占比**：`triangles` 与 `build_layers` 谁涨了；`build_layers detail` 定位 geometry/shadows/telegraphs/particles/slash/ui；`clear/copy`、`decals`、`foreground` 是整屏成本（与屏幕像素数正相关）；`present+raylib` 是转换 + GDI（对窗口可见性/桌面合成敏感）。`update`/`audio` 通常可忽略。
3. **看光栅统计**：`submitted` 三角形数（几何量）；`pixels tested`（包围盒总测试量）；`inside`（边函数通过）；`shaded`（写色 = 实际重绘/覆盖）；`shaded/518400` 即 overdraw 倍率。`shaded` 高 → 减面/剔除/减少重叠；`tested` 远大于 `shaded` → 小三角形 setup/包围盒浪费，优先合批/减面或优化光栅内层；`tested` 接近 518400 或超过 → 覆盖接近整屏，考虑是否有看不见的东西仍在画。
4. **对比基线**：改动前先存一份 `profile.txt`/`profile.json`（复制到 `build/` 或按任务归档，不要覆盖正式报告）；用同一口径（相同 `--seconds/--warmup`/主机/无并行负载）对比；阶段增量与预期（三角形/像素/行带变化）是否吻合；不吻合就查是不是多做了绘制/合成/分配。
5. **验证回归**：重跑 `scripts\run_windows_acceptance.ps1 -Soak`（正式）或至少短轮；确认 3 轮全部 `pass=true`、退出码 0、`acceptance_summary.json` 的 `formal_windows_acceptance_complete=true`；检查 `soak_30min.json` 的 `steady_memory_growth_mb` ≤ 8 且 `has_steady_marker=true`；检查 `reports/ctest.txt`、`selftest.json`。旧报告要么保留为历史（不同文件名/归档），要么被新报告替换并同步文档；**不要新旧混引**。

### 10.2 读逐帧 CSV

`--csv` 输出列：`index,start_seconds,duration_ms,fps`（`start_seconds` 是累计耗时而非墙钟时间；`duration_ms` 是帧耗时；`fps=1000/duration_ms`）。用途：

```powershell
# 慢帧（>33.333ms）明细与数量（PowerShell 近似；精确统计以 JSON 为准）
Import-Csv reports\soak_30min_frames.csv | Where-Object { [double]$_.duration_ms -gt 33.333333 } |
    Sort-Object { [double]$_.duration_ms } -Descending | Select-Object -First 20
# 按 60 秒分桶看平均帧耗时/最差帧，找漂移或周期性尖峰
```

（注意：`reports/dev_bench_frames.csv` 是较早一次 252 帧/5 s 的开发记录，与当前 `dev_bench.json` 不是同一轮，不可配对引用。）

### 10.3 回归门槛（工程判断，不替代验收）

- **硬门禁**（同 `docs/ACCEPTANCE.md`）：平均 ≥60 FPS、最差 1 秒 ≥45 FPS、p95 ≤20 ms、慢帧 ≤1%、`audioReady && musicPlaying`、`presentFailures==0`、`windowVisible`、soak 内存增长 ≤8 MB 且基线存在（仅 soak）；`pass` 是全部合取。
- **工程护栏（建议）**：在参考机上总帧典型值不应比上一版基线高出 >10–15%（超出需解释并补偿）；新增功能后 `p99`/`max` 不应显著恶化；3 轮结果离散度（avg/p95 的最大-最小）不应扩大；profile 阶段增量应与设计相符；`--profile` 的 `total(prof)` 只作相对比较（带计时开销），**不作为 pass/fail**。
- 任何性能相关提交，请在最终报告中附：改动、主机、命令、改前/改后 `average`/`worst 1s`/`p95`/`max`/慢帧、profile 分项对比、是否重跑 soak、报告路径。**改动了基准工作负载**（角色/道具/粒子/UI/模型数量或内容）要明确说明“与旧报告不可比”，并重跑全部 3 轮+soak。

---

## 11. 测试与验收清单（速查）

**代码/数据改动后**：

- [ ] `ctest --test-dir build\tests -C Release --output-on-failure` → 10/10（或新总数全绿）；或验收脚本的 `reports\ctest.txt` 全绿。
- [ ] `--selftest` → `reports\selftest.json` 的 `pass=true`、`passed=total=11`（或新总数）、`screenshot` 文件存在且能打开；退出码 0。
- [ ] 涉及资源/数据：`data_scene`/`data_dialogue` 的 detail 数量正确；字体/音频加载正常。
- [ ] 涉及每帧渲染：`--profile` 对比；至少 1 轮 `--benchmark` 完整 15s 看 `pass`；正式交付跑 `run_windows_acceptance.ps1 -Soak`。
- [ ] 涉及 Android 可编译代码/资源/Manifest/图标：`scripts\build_android.ps1 -Clean`（或 `-SkipBuild` 仅重打包）成功；`reports\android_apk_validation.json` 全 PASS、`apk_sha256` 与 APK 一致；重新核对 `docs/ANDROID.md` 的 APK 大小/哈希/结构（若变了要更新）。
- [ ] 文档同步：README 当前状态、本文件、ARCHITECTURE、DATA_FORMAT、ACCEPTANCE、ANDROID、RESOURCES/NOTICES（按改动范围）。
- [ ] 报告文件均为程序/脚本真实生成；没有手工编辑的 JSON；没有把旧轮次报告与新轮次混用。

**正式验收（由 lead/验收人执行）**：

- [ ] `scripts\run_windows_acceptance.ps1 -Soak` 退出码 0，`reports\acceptance_summary.json` 中 `overall_pass_executed_steps=true`、`formal_windows_acceptance_complete=true`、`failures=[]`。
- [ ] `reports\selftest.json`（11/11）、`reports\benchmark_run1..3.json`（各自 `pass=true`）、`reports\soak_30min.json`（`pass=true`，`has_steady_marker=true`，`steady_growth_mb ≤ 8`）、`reports\profile.txt`、`reports\android_apk_validation.json` 存在且数值/时间戳为最新。
- [ ] 截图人工查看：`reports\selftest.png`、`benchmark_run1..3.png`、`soak_30min.png`（或 `profile.png`）显示正常画面（非黑屏/花屏/文字截断）。
- [ ] 交互演示人工试玩：移动/挥击/对话分支/存读档/F1 自检/截图/退出；窗口缩放/遮挡恢复（WM_PAINT）；音频可闻（若环境有音频输出）。
- [ ] Android 真机（K90）手测按 `docs/ACCEPTANCE.md` 的 check sheet 执行并记录；未测项如实写“未测”。真机结果不由本仓库主机侧脚本伪造。

详细口径、指标定义、30 分钟流程、Android check sheet、未覆盖项与诚实声明见 `docs/ACCEPTANCE.md`。

---

## 12. 常见坑（每个都实际踩过或代码里明确存在）

### 12.1 中文路径与 Android 构建

- **现象**：在含中文的仓库路径（`D:\未来\纯cpu渲染游戏引擎`）直接对 Android 跑 CMake/Ninja/NMake，会挂起、崩溃或找不到文件。
- **原因**：NDK 工具链/NMake/CMake 的部分中间步骤对非 ASCII 路径处理不良。
- **正确做法**：用 `scripts\build_android.ps1`：它把源码与 NDK 镜像到 ASCII staging（默认 `%TEMP%\cse-android`，必须是 ASCII 且在 `%TEMP%`），导入 VS x64 环境（`vcvars64.bat`），用 VS 自带 CMake + **`NMake Makefiles`** + NDK r28c toolchain（`-DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DCMAKE_BUILD_TYPE=Release -DBUILD_CSE_ENGINE=ON -DBUILD_EXAMPLES=OFF`）构建 `cse_main`，再在 ASCII staging 运行 `tools\cse_android_package.py`（aapt2/javac/d8/zipalign/apksigner），最后把 APK/报告拷回仓库。
- 不要手工在仓库路径下直接 `cmake -DANDROID_ABI=arm64-v8a ...` 期望成功；要手工复现就复制到 ASCII 目录（例如 `C:\cse-android-manual`）并镜像 NDK。`-StagingRoot` 必须 ASCII，否则脚本直接拒绝。
- Windows 原生构建（VS 生成器）在中文路径下可用（`build\windows`、`build\engine` 已实测）。

### 12.2 MSVC 符号冲突（windows.h vs raylib.h）

- **现象**：`CloseWindow`、`Rectangle`、`ShowCursor`、`DrawTextA/W`、`DrawTextExA/W` 等名字重复定义/宏展开错误。
- **原因**：`<windows.h>` 把这些名字定义成宏/函数，raylib.h 也声明同名 API。
- **做法**：`engine/src/cse_soft.h` 在包含 `windows.h` 前把它们 `#define` 成 `CloseWindowWin32`/`RectangleWin32`/`ShowCursorWin32`/`DrawText*Win32` 等；包含 `cse_soft.h` 的 `cse_app_desktop.c` 再 `#undef` 回来以使用 raylib 的 `CloseWindow()`/`Rectangle` 等。`cse_soft.c` 自己也按这个顺序包含。
- 新文件不要随便 `#include <windows.h>`；如果必须（平台层），放在 `.c` 里、先定义 `WIN32_LEAN_AND_MEAN`/`NOMINMAX`，且**不要在同一 TU 再包含 raylib.h**（或按上述宏避让）。MSVC 还有 `min/max` 宏（`NOMINMAX` 解决）、`DrawText` 等；碰到链接/编译错误先查符号冲突。

### 12.3 截图时机：EndDrawing 前 vs 后

- **Android**：必须在 `EndDrawing()` **之前**、画完 fg 且 `rlDrawRenderBatchActive()` 之后调 `LoadImageFromScreen()`；`EndDrawing()` 交换缓冲后 back buffer 内容不保证。代码在 `android_render()` 末尾。
- **Windows**：`cse_soft_save_png()` 读的是 `soft->dibBits`，由 `cse_soft_present()` 在 `EndDrawing()` 内（presenter 回调）写入。因此必须在 `EndDrawing()` **之后**截；`run_selftest_cli()`/`run_benchmark()` 都是先 `BeginDrawing(); EndDrawing();` 再截图。若在 `EndDrawing()` 前调 `save_png`，拿到的是上一帧/空缓冲（首帧可能全黑）。
- 基准截图在测量循环**结束后**才拍（避免 PNG 编码/读回进入被测帧）；不要把截图加进每帧循环。
- Windows 下 `--screenshot`/自检截图需要 DIB 已 present；若窗口不可见/最小化，`cse_soft_present()` 不执行 BitBlt 但 DIB 内容仍被转换（`rgb565_to_bgra_sse2` 在 BitBlt 之前），截图内容仍是最新光栅；但 `lastPresentOk=false` 会让基准/自检 `presentation`/`frame_render` 失败。保持窗口可见、不要锁屏/最小化。

### 12.4 Android assets 路径与 `--wrap=fopen`

- 资源固定相对路径 `resources/...`；APK assets 中是 `assets/resources/...`，raylib 的 `__wrap_fopen` 会去掉前缀从 `AAssetManager` 打开。你不需要在 Android 代码里写 `assets/` 前缀；也不要改成绝对路径。
- 写文件（存档/截图/JSON）：`__wrap_fopen` 对非只读模式把相对路径落到 `internalDataPath/<path>`；所以 `cse_demo.sav`、`cse_selftest_tmp.sav` 都写内部目录。截图用 `externalDataPath` 绝对路径 + `ExportImage`（走普通 fopen/write，不受 wrap 影响）。自检 JSON 写 `<externalDataPath>/reports/selftest_latest.json`。
- `-Wl,--wrap=fopen` 必须在最终共享库链接上；`engine/CMakeLists.txt` 的 `cse_main` 已带，且 raylib 的 CMake 对 Android 目标 PUBLIC 传播。删掉它 → `fopen("resources/...")` 找不到 → 启动资源加载失败。
- assets 只读；不要试图在 APK 内写文件。Android 资源更新必须重新打包 APK（无热更新/下载）。
- `libmain.so` 必须可被 `System.loadLibrary("main")` 找到（APK 中 `lib/arm64-v8a/libmain.so`）；不要改 `OUTPUT_NAME "main"` 或加 `lib` 前缀（CMake 会自动加 `lib`）。
- `android_main` 入口：`cse_app_android.c` 用 `#if defined(__ANDROID__)` 包住；`GetAndroidApp()` 来自 raylib 的 `rcore_android.c`（`extern struct android_app *GetAndroidApp(void);`）。不要在别处重复定义。

### 12.5 raylib 版本（6.5-dev Fork）与 API

- 这是 `6.5-dev`（不是 5.x/6.0 release）：`raylib.h` 的 `RAYLIB_VERSION "6.5-dev"`；rlgl 6.0；上游 APIs 可能与你记忆中的 5.x 不同。**不要凭记忆写 raylib API**；以 `src/raylib.h`、`src/rlgl.h` 与实际编译为准。
- 本 Fork 专有：`SetSoftwareRendererPresenter()`（Windows 软件后端）；CSE 依赖它。若用官方 raylib 替换而不重放补丁，软呈现/`WM_PAINT` 会失效。
- Windows 构建必须 `PLATFORM=Win32` + `OPENGL_VERSION=Software`（`GRAPHICS_API_OPENGL_SOFTWARE`）。`PLATFORM=Desktop` 会走 GLFW/OpenGL，不符合无 GPU 约束且不会生成 `cse_demo`。
- Android 构建依赖上游 `rcore_android.c` 的 `GetAndroidApp()`、`--wrap=fopen`、`native_app_glue`；不要假设这些在别的 raylib 版本里行为相同；同步上游后重跑。
- `InitWindow` 在 Windows 的 960×540 是真实客户区尺寸；没有 DPI 缩放/高 DPI 适配（未验证高 DPI 环境）。在 125%/150% 缩放的桌面上窗口可能被系统缩放——验收环境应保持 100% 缩放（未覆盖项见 ACCEPTANCE）。
- `SetTargetFPS(0)` 才是不限帧（基准）；`SetTargetFPS(60)` 是演示限速。不要拿交互模式的帧率当性能。
- 不要用 raylib 的 `DrawText`/`LoadFont`/`DrawTexture` 在 Windows 上画东西——CSE 不用 raylib 的 framebuffer（`SwapScreenBuffer` 被 presenter 接管，raylib 自己的 rlsw 像素不会显示）。Windows 端所有绘制必须走 CSE 的 raster/overlay；Android 端走 `android_render()` 的 GLES。

### 12.6 像素格式与预乘 alpha

- 叠加层 `CseOverlay.pixels` 内存字节序是 **R,G,B,A**（`uint8_t*` 视角），**预乘**：`rgb = src_rgb + dst_rgb*(255-a)/255`。不要把它当 straight alpha 再混一次，也不要用 `0xRRGGBBAA` 的 32 位视角读写（小端下是 `0xAABBGGRR`）。
- `cse_ov_blend_pixel`/`blend_bytes`/`blend_direct` 都按 `src*alpha + dst*(255-alpha)` 维护预乘；图元 alpha 写入时 `dst.a = div255(alpha*255 + dst.a*(255-alpha))`。`cse_fonts_draw` 用 straight 颜色经 `cse_ov_blend_mask` 正确转成预乘。
- 合成到 RGB565（`cse_ov_composite_rgb565`）用 `out = src + div255(dst565→8bit * (255-a))`；SSE2 版本与标量尾部必须一致（测试有边界）。改公式会改变截图观感与自检像素数。
- `CseRaster.color` 是 **RGB565**（小端 `uint16_t`）；`CseScreenTri.color` 也是 RGB565；Android 端 `cse_rgb_from_rgb565()` 转 8 位再 `rlColor4ub`；Windows 端光栅直接写 RGB565，present 时 SSE2 转 BGRA。
- `CseRaster.depth` 是 D16（0 近 / 0xFFFF 远），`begin_frame` 清 0xFF；深度测试严格 `<`。`cse_camera_project` 的 `depth ∈ [0,1]`（0.5 附近），光栅把 z 转 Q32 并 clamp 到 `[0, 0.99998]`。Android 用 `rlVertex3f(x,y,-z)` + `GL_LEQUAL` + 清深度 1.0 表达同一顺序；不要改成 `-z` 以外符号或 `GL_LESS`。
- Windows DIB 是 **top-down 32bpp BGRA**（`biHeight = -height`）；`cse_soft_save_png()` 从 DIB 取 `[2,1,0]` 转 RGBA；不要直接用 `CseOverlay.pixels` 当 BGRA 或 vice versa。
- 图片/背景都是 RGB565 量化后的颜色；不要微调 8 位颜色后期待画面完全一致。
- 预乘 alpha 在 GLES 端：`BeginBlendMode(BLEND_ALPHA_PREMULTIPLY)`；若误用普通 `BLEND_ALPHA`，半透明 UI 边缘会发亮/发黑（真机上才能看到——本机未验证，改动时保持与 Windows 语义一致并列入真机手测）。

### 12.7 叠加层合成与 SIMD 的细节

- SSE2 按 **4 像素/组**处理，尾部标量；alpha=0 的 4 像素整组跳过。新增图元/合成路径要保持 4 字节对齐访问或使用 `_mm_loadu_si128`（现有代码用 unaligned load/store）。
- `cse_ov_composite_over_rows()` 必须传合法行范围（函数会 clamp，但传错会漏画/多画）；桌面 HUD 行带（0..160、516..540）与移动 HUD（0..100）是硬编码——改布局/加内容时同步。
- `cse_ov_composite_rgb565()` 的 LUT 是函数内 `static` 首次调用时构建（65536 项）；首次调用的那一帧会多花一点时间（通常发生在预热/初始化后的第一帧，不在测量内；若你改了初始化流程，确认预热帧仍存在）。
- 叠加层清空 `cse_ov_clear()` 是整屏 `memset` 2 MB；decals/fx 每帧清，foreground 用 `memcpy(fx)` 覆盖——不要每帧 `calloc` 临时层。
- `composite_over` 的 SSE2 数学用 `x + ((x + (x>>8) + 128)>>8)` 近似 `/255`；测试若对比逐像素结果，注意与标量 `div255` 一致（都是同一近似），不要混用浮点 alpha。

### 12.8 基准/报告/测量

- `--profile` 会抬高总帧（每帧多 8 次 `cse_time_ns` + build_layers 内 6 次）；只用于分项占比与前后对比，不当作 pass/fail。profile 跑时带了 `--no-thresholds`，所以退出码 0 不代表达标；看 `profile.json` 的 `pass`。
- 正式 3 轮基准必须各自独立 `pass=true`；不要用 `average` 单指标。`worst_one_second_fps` 是整数帧数（45 即阈值），`p95` 是最近秩（`ceil(0.95*N)`），慢帧严格 `> 33,333,333 ns`。细节见 ACCEPTANCE。
- `SetWindowState(FLAG_WINDOW_TOPMOST)` 在基准/自检里把窗口置顶；但仍可能被锁屏/最小化/RDP 断连/其他全屏窗口遮挡，导致 `window_visible=false` 或 present 失败。**在交互式已解锁的桌面会话中跑**；不要通过服务/无桌面会话运行。
- 测量期间不要并行跑构建、CTest、Android 打包、下载、其他压测——本机 2 核 4 线程，后台任务会直接抬 p95（开发期已观察到短测 p95 从 ~12 ms 到 ~28 ms 的波动）。也不要边跑基准边操作窗口/拖拽/最小化。
- 报告路径：基准默认 `reports/benchmark.json`，`--selftest` 默认 `reports/selftest.json`；正式固定 `reports/benchmark_run1..3.json`、`reports/soak_30min.json`、`reports/selftest.json`、`reports/android_apk_validation.json`。`dev_*` 是开发期快照，**会变/会被覆盖**，不要当验收证据；`dev_bench_frames.csv` 与 `dev_bench.json` 不是同一轮（前者 252 帧/5 s，后者是另一次短测）。
- 报告 JSON 由程序/脚本写出，**不要手工编辑**；如果一次运行失败/被中断，报告里 `notes` 可能写 ABORTED 或 `pass=false`，如实保留并重跑，不要覆盖成 PASS。
- `--benchmark` 期间 `cse_demo_update()` 走 benchmarkMode：主角固定在数据初始位（不移动/不响应输入），自动攻击；交互模式里玩家移动/对话会改变绘制内容与性能——两者不可直接比较。
- `--seconds` 很短（<1 s）时最差 1 秒会退化为 `round(average)`（无完整 1s 窗口）；正式测量 ≥15 s。`--soak` 才有内存稳态判据；非 soak 报告里 `memory_stability=true` 只是“未启用检查”，不代表已验证 30 分钟。
- 内存口径是 Windows `PROCESS_MEMORY_COUNTERS_EX.PrivateUsage`（MB），不是工作集；`start/end/peak` 见 `process_memory`。soak 的 baseline 在 `elapsed ≥ 300 s` 首个每秒采样，`steady_growth_mb = end - baseline`；`has_steady_marker=false` 时 `memory_stability` 会失败（代码里 `memoryOk` 要求 `hasSteadyMemoryGrowth`）。
- 退出码：别只看 `$LASTEXITCODE` 或 stdout；`run_windows_acceptance.ps1` 会读 JSON 的 `pass`。未知 CLI 参数会打印帮助并以 0 退出（`main` 里 `parse_options` 失败 `return 0`）——脚本写错参数可能“静默成功”，务必确认产物存在与内容。

### 12.9 数据/存档/UI 的坑（汇总）

- **UTF-8 字节上限**：中文 3 字节；`ui.title` 63 字节 ≈ 21 个汉字；`text` 511 字节 ≈ 170 个汉字但**只显示 2 行**。超限报错带 `max N bytes`。
- **未知字段静默忽略**；`props`/`telegraphs` 拼错键名 → 当没写；`kind` 拼错 → 不绘制/当友方区；`anim` 拼错 → 回退主角模型。改完用自检数量/画面核对。
- **`ui` 的 12 个字段全部必需**（含不显示的 `hint_mobile`、`interactive_label`）。
- **`archetype` 不生效**（模型由 `anim` 决定）；**第一个 `movable:true` 才是主角**；重复 actor id 报错；telegraph id 不查重。
- **`dialogueNode` 是索引**：增删/重排对话节点会让旧存档语义漂移；`next:null` 回绕到 `start` 而不是停住；有 `choices` 时节点 `next` 被忽略；基准只显示无选项节点。
- **存档头是 20 字节**（`SAVE_HEADER_SIZE 16u` 宏是过时的、未使用）；总 92 字节；CRC 只覆盖 72 B 载荷；`reserved` 与 60..63 填充在 CRC 内；当前只读 v1；`flags` bit2 HUD 只存不用。
- **字形缓存 2048 槽直接映射**：新字号/大量新字符可能互相顶替；新文字/字号要预热；`prewarm_all_text()` 目前正文 11..20、展示 13..32（缺 12）；对话正文固定两行。
- **UI 行带**：桌面 HUD 只合成 `[0,160)` 与 `[516,540)`；移动 HUD `[0,100)`；对话框 `cardY-2..cardY+cardH+3`。新内容超出这些行不会显示。
- **Android 触控命中区写死在 `cse_app_android.c`**（摇杆 74,454/52；攻击 884,468/40；对话 884,384/30），必须与移动布局同步；自检页按钮用 `cse_selftest_buttons()` 两处共用。
- **自检结果页最多排 12 项**（2 列×6 行），`CSE_SELFTEST_MAX_ITEMS=16` 只是存储上限；加项超过 12 要改布局。
- **`--resources DIR`** 需要 DIR 下同时有 `data/`、`fonts/`、`audio/` 与固定文件名；`--save` 只影响交互模式存档；`--selftest` 的临时存档写死 `saves/cse_selftest_tmp.sav`。
- **`resources/` 里多放的文件会进 APK 并参与逐字节校验**；别放临时文件/备份/未授权素材。
- **字体 OFL 文本必须随字体**（`*-OFL.txt` 在 `resources/fonts/`；Android `required_entries` 检查）。换字体/裁剪后更新哈希、许可、APK。
- **存档原子写**：Windows 先写 `<path>.tmp` 再 `MoveFileExA` 替换；中断时最多留下 `.tmp`；不要手动删正在写的 `.tmp`。Android 直接写 `internalDataPath`。
- `--save` 在 Android 不存在（写死 `cse_demo.sav`）；`saves/` 目录在桌面自动创建（`ensure_parent_directory`），但路径过长（`.tmp` ≥1200 字节）会写失败。

### 12.10 文本/资源/渲染观感

- 中文标题/正文用的是**两种字体**：展示字 ZCOOL KuaiLe（偏可爱手写，笔画粗）、正文 Noto Sans SC；缺字回退 `?`。新加汉字若在字体子集里没有会显示 `?`（当前字体是全量/大字符集，但换字体/裁剪时注意）。
- 描边/圆角/发光都是程序化图元（`cse_ov_*`），没有 SVG/图片；`fill_glow` 是近似叠加；`fill_round_rect` 边缘按覆盖率抗锯齿（`float_coverage`）。
- 预警区/阴影是**烘焙进缓存**的像素；改半径/位置/颜色/相机后需重启进程（重新 init）；没有热更新。
- `cse_soft` 的 `BitBlt` 只在 `IsWindowVisible && !IsIconic` 时执行；`WM_PAINT` 只由 raylib 窗口过程在需要重绘时调用 presenter 重贴——窗口被其他窗口遮住再恢复时依赖 `WM_PAINT` 重绘；如遇“拖动窗口/遮挡后残影”，先检查 presenter 注册与 `WM_PAINT` 分支（Fork 改动），这属已知需人工交互验证的区域。
- 色彩：Windows GDI DIB 与最终像素按 RGB565→8 位还原；Android 用 `cse_rgb_from_rgb565()` 按 `*255/31` 还原，与 Windows SSE2 的“复制高位”可能差 ±1；截图/观感允许细微差异，不要写逐像素跨平台相等测试（没做，也不承诺）。

---

## 13. Android 真机交接（概要；详细命令/check sheet 见 `docs/ANDROID.md` 与 `docs/ACCEPTANCE.md`）

**当前状态**：`dist\cse-demo-android-arm64-v8a.apk` 由 `scripts\build_android.ps1` 在主机上交叉编译/打包/调试签名，`reports\android_apk_validation.json` 做静态校验；**REDMI K90 至尊版未连接，APK 从未在真机/模拟器运行**。`device_runtime_tested=false`。

交接时给用户/验收人的步骤（他们执行，不由 AI 声称结果）：

1. 在已解锁 Windows 主机上 `adb devices` 确认设备（需开启 USB 调试；`adb` 来自 Android SDK platform-tools）。
2. 安装：`adb install -r dist\cse-demo-android-arm64-v8a.apk`（首次安装可去掉 `-r`）；若提示签名不一致 → 旧版是别的 keystore 签的，`adb uninstall com.cloudocean.cse` 后重装（会清应用数据/存档）。**保留 `build/android-signing/debug.keystore`**，之后升级都必须用它签。
3. 启动：`adb shell am start -n com.cloudocean.cse/.NativeLoader`（或桌面点“破裂的世界 · CSE”图标）；确认横屏、画面正常、有声音。
4. 触屏手测：左下摇杆移动、右下挥击、右下对话、点选分支、顶部存档/读档（杀进程重开读档验证）、顶部自检进入结果页（11 项全 PASS）、在结果页点“保存截图”、返回键行为。
5. 拉取：`adb pull /sdcard/Android/data/com.cloudocean.cse/files/screenshots <本地目录>`、`adb pull /sdcard/Android/data/com.cloudocean.cse/files/reports/selftest_latest.json <本地文件>`（若 externalDataPath 不同，以 `adb shell` 实际路径为准；保存成功时结果页会显示提示）。
6. 日志：`adb logcat -d -s raylib:V > logs\k90_logcat.txt`（raylib 日志 tag 是 `raylib`；CSE 的 `TraceLog` 走它）；崩溃时另抓 `adb logcat -d -b crash`。
7. 记录到验收 check sheet（设备型号/系统版本/APK sha256/结果/截图路径）；未通过的项如实记录，不修改 APK/报告来“修好”。
8. 性能：Android 端未接入基准/未测帧率；`SetTargetFPS(60)` 交互上限不代表真机性能。不要在文档中写“K90 已达 60 FPS”。

**风险提示（真机未验证项）**：GLES 画面是否与 Windows 一致（预乘 alpha、深度方向、纹理格式/过滤、letterbox）；触摸坐标/命中区/多指状态；`LoadImageFromScreen` 截图与保存路径（外部目录权限/可见性）；`internalDataPath/cse_demo.sav` 存读档；音频初始化/焦点/静音；返回键/生命周期/切后台；刘海/挖孔/宽高比；`sensorLandscape` 旋转；不同 Android 版本的 NativeActivity 行为。详见 `docs/ANDROID.md` 的“真机未测清单”。

---

## 14. 已知限制与 TODO（截至本文档编写时）

**功能边界**

- 这是技术演示，不是正式游戏：无 HP/伤害/命中/敌人 AI/背包/任务/剧情/关卡切换/音量设置 UI/按键重绑定；攻击与预警区只是表现层。
- 单场景、固定 960×540、固定相机参数（相机不能运行时移动/缩放；改配置需重启）。
- 硬容量：24 角色 / 32 道具 / 8 预警区 / 24 对话节点 / 3 选项 / 256 粒子；超出需改结构体/缓存/测试/验收。
- 对话文本最多显示 2 行；无滚动/分页/打字机效果。
- Windows：无纹理映射三角形、无半透明三角形、无抗锯齿（除图元/字形覆盖率）、无 mipmap、D16 深度、无多线程；高 DPI 未适配/未验证；仅 x64（`cse_selftest` 的 `platform` 项要求 64 位）。
- Android：仅 arm64-v8a；真机完全未测（见上）；无 Android 基准；模拟器未验证（x86 模拟器不能跑 arm64-only APK，除非系统转译）。
- 无网络/云同步/多人；无 iOS/32 位。
- 输入仅键盘+鼠标（桌面）/触摸（Android）；无手柄。

**验证/交付缺口**

- Windows 正式三轮+30 分钟验收报告由 `scripts\run_windows_acceptance.ps1 -Soak` 生成；截至 2026-12-17 尚未生成正式报告（仅 `reports/dev_*` 与自检报告；当前 dev 基准为受并行负载干扰的 FAIL 记录），不要照抄旧 dev 数字或当成通过。
- 自动化测试当前 `build/tests` 实测 9/10：`cse_test_overlay` 的 3 条断言（圆角抗锯齿计数、1px 线邻行、RGB565 合成期望）仍失败，需修复后重跑并确认是测试预期还是叠层实现问题。
- Android 主机制包通过 ≠ 真机通过：安装/触屏/自检/截图/音频/性能全部待 K90 真机手测。
- APK 内未附第三方许可全文（OFL 除外）；README 已声明 CSE 新增源码默认按 zlib 提供，但完整 notices 仍需后续打包进 APK；见 `THIRD_PARTY_NOTICES.md` 第 5 节。
- 字体下载原始记录未留档（哈希已记录）；Pillow 版本未固定（图标重生成可能不同字节）。
- `reports/dev_*` 开发快照与 `reports/dev_bench_frames.csv` 非同一轮；无正式 profile 归档以外的历史性能数据库。
- 无长期（>30 分钟）稳定性数据；无其他硬件/其他 Windows 版本/远程桌面断连场景的数据。
- 游戏内自检页在 Windows 交互模式（F1）的“保存截图”路径与 Android 不同，未做自动化 E2E（人工验证）。

**工程 TODO（按价值排序，供后续 AI 参考；先与 lead/用户确认范围）**

1. 真机手测 K90（安装/触屏/自检/截图/日志/音频）并据结果修 Android GLES/触控问题；这是当前最大的未验证风险。
2. 若正式验收未全绿：按第 9/10 节定位（先看 `worst 1s`/`p95`/profile 分项；检查后台负载、窗口状态、桌面前台、CPU 频率/电源计划），优化后再跑完整验收。
3. 性能余量：光栅内层 SIMD/减面、粒子/预警区混合优化、geometry 粗剔除；每次用 `--profile` 量化并保持基准负载可比较。
4. 把自检/基准入口也接入 Android（或至少真机日志输出关键指标），并定义 Android 的验收范围（当前未定义性能门槛）。
5. 数据/存档迁移框架（版本化、旧档迁移、对话 id 化）；场景切换与多场景资源生命周期。
6. 许可证/合规收尾：CSE 新增代码许可、APK 内 notices、字体下载留档、Pillow 版本固定。
7. 测试扩展：截图回归（关键帧哈希/像素抽样）、Android 模拟器/真机冒烟、交互 E2E（F1/F12/存读档）自动化。
8. 文档/脚本持续同步：任何报告口径/路径/脚本参数变化都要同步 README、AI_GUIDE、ACCEPTANCE、ANDROID、AGENTS。

---

## 15. 如何安全回退

**先看清现场**（不要一上来 `git reset --hard`/`git clean -xdf`）：

```powershell
git status --short
git diff --stat
git log --oneline -5
```

本仓库的改写/新增结构（截至文档编写时；提交状态以 `git status` 为准）：

- 跟踪文件改动：`README.md`（项目说明，重写）、`CMakeLists.txt`（`BUILD_CSE_ENGINE` 开关）、`src/raylib.h`（presenter 声明）、`src/platforms/rcore_desktop_win32.c`（presenter 钩子）。
- 新增目录/文件：`engine/`、`resources/`、`scripts/`、`tools/cse_*.py`、`android/`、`dist/`、`reports/`、`docs/`、`AGENTS.md`、`THIRD_PARTY_NOTICES.md`；被 `.gitignore` 忽略的 `build/`、`.tools/`、`saves/` 等。
- 历史：上游 `13c0b0b0` 之上的 `707ed6e8` 是项目 README 提交；后续 CSE 改动可能尚未提交。**不要为了回退而丢弃别人的未提交工作**——先确认哪些是你自己的改动。

**回退场景**

| 场景 | 安全做法 |
| --- | --- |
| 只回退自己刚改的文件 | 动手前先备份（如 `Copy-Item <file> build\backup\<时间戳>\`）；回退用 `git checkout -- <你自己改的已跟踪文件>` 或从备份拷回；**不要**回退 `README.md`/`AGENTS.md`/`docs/` 等当前任务交付物，除非确定 |
| 新功能/新模块出错 | 删除你新增且仅你使用的文件（用 `Remove-Item -LiteralPath <确认过的绝对路径>`，先 `Test-Path`/`Get-Item` 核对）；从 `engine/CMakeLists.txt` 摘除源文件条目；重跑测试；不要删别人的既有模块 |
| raylib Fork 钩子出问题 | 保存当前 diff：`git diff -- CMakeLists.txt src/raylib.h src/platforms/rcore_desktop_win32.c > build\fork-hooks.patch`；需要回到纯上游时 `git checkout -- CMakeLists.txt src/raylib.h src/platforms/rcore_desktop_win32.c`（之后 `BUILD_CSE_ENGINE` 选项不存在，CSE 不再构建；`README_UPSTREAM.md` 是原版 raylib README）。恢复：`git apply build\fork-hooks.patch`。同时检查 `engine/` 与新入口是否还引用 `SetSoftwareRendererPresenter`（它们仍会引用，需一起回退/停用）。 |
| 想临时停用整个 CSE 薄层、只保留上游 raylib | 构建时 `-DBUILD_CSE_ENGINE=OFF`（或移除缓存重配）；不要删 `engine/`——文档/测试/脚本还在；`docs/`、`reports/` 保留。 |
| 构建目录坏了/想重来 | `build\windows` 可 `scripts\build_windows.ps1 -Clean` 重建；`build\tests` 可整目录删除后按 4.3 重新配置；`build\engine` 是验收用构建目录，重配/重建前先与 lead 确认（不要删 `reports\`）；`%TEMP%\cse-android` staging 可删（脚本 `-Clean` 只清 staging 内 `build/apkwork/out/logs`，不删 NDK/源码镜像/keystore）。 |
| 某轮基准/自检失败或有旧报告 | 不要手改 JSON；保留失败报告作为证据（重命名归档到 `reports/archive/<时间戳>/` 或由 lead 决定），用正确命令重跑；**不要用旧报告冒充新报告**；若只是环境抖动，记录主机负载/窗口状态并重跑，仍失败则如实报告。 |
| 数据改坏（JSON 报错/画面不对） | 从版本库/备份恢复 `resources/data/*.json`；用 `test_data`/`--selftest` 验证；旧存档若因对话变化失效，删 `saves\cse_demo.sav`（或 `--save` 换新路径）。 |
| Android APK 打坏了 | 重新跑 `scripts\build_android.ps1 -Clean`；`dist\` 内旧 APK 会被覆盖；报告随之更新。**千万不要删 `build\android-signing\debug.keystore`**（删了就没法覆盖升级旧安装，只能卸载重装且丢数据）；建议把 keystore 备份到仓库外安全位置（如 `build\backup\android-signing\`，注意不要提交到公开仓库）。 |
| 想回到上一个“已知良好”的构建 | `dist\windows\` 的 exe/resources 是从构建目录拷出的便携目录，可整体复制到 `build\backup\windows-<时间戳>\` 保存；`reports\` 的正式报告保留；必要时用 `scripts\build_windows.ps1 -Clean` 从头构建；不要把 `build\windows` 当唯一备份。 |
| 想同步 raylib 上游 | `git fetch upstream; git merge upstream/master`；重点检查 Fork 3 处钩子（`CMakeLists.txt`/`raylib.h`/`rcore_desktop_win32.c`）与 `src/external` 第三方版本；重放补丁 → 重编 → CTest → selftest → 验收 → Android 重打包；更新 `docs/ARCHITECTURE.md` 第 8 节与 `THIRD_PARTY_NOTICES.md`。**同步前先建分支/备份**。 |

**禁止的回退方式**：`git reset --hard`、`git clean -xdf`、`git push --force`、删除 `.tools/`（重下 NDK 748 MB）、删除 `build/android-signing/debug.keystore`、删除 `reports/` 正式证据、删除别人未提交的改动、回退文档以掩盖失败结果。

---

## 16. 一页速查

**命令**

| 目的 | 命令（仓库根） |
| --- | --- |
| 构建 Windows 便携版 | `pwsh -File scripts\build_windows.ps1`（`-Clean`、`-BuildTests`）→ `dist\windows\` |
| 交互演示 | `.\dist\windows\cse_demo.exe`（或 `build\engine\engine\Release\cse_demo.exe`） |
| 全部测试（独立目录） | `ctest --test-dir build\tests -C Release --output-on-failure` |
| 自检（真实窗口） | `.\build\engine\engine\Release\cse_demo.exe --selftest --resources resources --report reports\selftest.json --screenshot reports\selftest.png` |
| 单轮基准 | `... cse_demo.exe --benchmark --seconds 15 --warmup 3 --label win32-2c4t-960x540-run1 --resources resources --report reports\benchmark_run1.json --screenshot reports\benchmark_run1.png` |
| profile | `... cse_demo.exe --benchmark --profile --seconds 8 --warmup 2 --label win32-profile-instrumental --resources resources --report reports\profile.json --screenshot reports\profile.png --no-thresholds *> reports\profile.txt` |
| 正式验收 | `pwsh -File scripts\run_windows_acceptance.ps1 -Soak` → `reports\acceptance_summary.json` |
| 构建 Android APK | `pwsh -File scripts\build_android.ps1 -Clean`（`-SkipBuild` 仅重打包）→ `dist\cse-demo-android-arm64-v8a.apk` + `reports\android_apk_validation.json` |

**关键数字**：逻辑分辨率 960×540；60 FPS 平均 / 45 FPS 最差 1 秒 / p95 ≤20 ms / 慢帧 >33.333 ms ≤1%；soak 30 min 内存增长 ≤8 MB；当前典型帧 ~10 ms（raster ~3.5、geometry ~1.5、UI/decals/fg 合成 ~2、present ~1.1）；~7.5k 三角形/帧、~549k 像素测试/帧、~98.5k 着色/覆盖（0.19×）；当前 12 角色/7 道具/4 预警区/96 粒子/6 对话节点（≤24 上限）。

**最常改的地方**：数据 → `resources/data/`；UI → `cse_demo.c` `draw_static_hud`/`draw_dialogue_layer`/`cse_demo_compute_layout`/`bake_ui_caches`；模型 → `cse_models.c` + `cse_mesh.c`；光栅/合成 → `cse_raster.c`/`cse_overlay.c`（性能核心，谨慎）；存档 → `cse_save.c`（升版本）；测试 → `engine/tests/`；打包 → `scripts/` + `tools/cse_android_package.py`。

**证据路径**：`reports/selftest.json`、`reports/benchmark_run1..3.json`、`reports/profile.txt`、`reports/soak_30min.json`、`reports/android_apk_validation.json`、`reports/acceptance_summary.json`；`reports/dev_*` 仅开发期快照。

**出事了先看**：`git status`、`docs/ACCEPTANCE.md` 的未覆盖/诚实声明、`docs/AI_GUIDE.md` 第 12 节常见坑、第 15 节回退；仍不确定就带证据问 lead/用户，别编结果。
