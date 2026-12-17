# 验收说明（ACCEPTANCE）

本文档冻结 CSE 技术演示的验收口径：Windows 性能/稳定性/自检/测试的指标定义、命令、报告位置与判定；Android 的验收范围与真机手测 check sheet；以及**未覆盖项与诚实声明**。任何口径变更必须同时改 `engine/src/cse_bench.c`（实现）、`engine/tests/test_bench.c`（测试）、`scripts/run_windows_acceptance.ps1`（编排）与本文件，并重跑全套——不能在看到结果后临时改阈值。

- 文档日期：2026-12-17；对应代码：CSE `0.1.0`，raylib `6.5-dev` Fork
- 正式验收入口：`scripts/run_windows_acceptance.ps1 -Soak`（**唯一**完整验收流程）
- 正式结论只看 `reports/` 下真实生成的文件；`reports/dev_*` 是开发期快照，不是验收依据
- 当前状态速览：见第 8 节“结果记录（正式报告写入区）”。文档编写时 Windows 正式多轮 + 30 分钟尚未完成；**不要把开发期短测或本文档中的“待写入”当作通过结论**。

---

## 1. 验收对象与冻结口径

| 项目 | 冻结值 |
| --- | --- |
| 产品 | CSE 技术演示（《破裂的世界》技术演示，非正式 RPG 关卡/剧情/战斗） |
| Windows 运行环境 | 无 GPU 的 Windows x64 云主机（参考机：Xeon Platinum，2 物理核 / 4 逻辑线程，8 GB 内存，无硬件 GPU；实测报告记录 `cpu_model`/`physical_cores`/`logical_cores`/`total_ram_mb`） |
| 分辨率/窗口 | **960×540 真实可见窗口**（`InitWindow(960,540,...)`；基准/自检置顶；`window_visible=true`、`present_failures=0`） |
| 音频 | 音频设备就绪且主题音乐流正在播放：`audio_ready=true` 且 `music_playing=true` |
| 演示负载 | 固定场景（12 角色 / 7 道具 / 4 预警区 / 96 粒子 / 中文 HUD+对话框 + 主题音乐 + GDI 呈现）；`--benchmark` 自动演出：主角固定初始位、自动挥击（0.9 s 首击，之后每 1.45 s，持续 0.44 s）、对话每 3.6 s 在无选项节点间轮换、无用户输入、**不限帧**（`SetTargetFPS(0)`，无 sleep/VSync） |
| 预热 | 正式 3 轮：`--warmup 3`；30 分钟：`--warmup 5`；预热帧真实渲染/发声/呈现但不计入统计 |
| 测量时长 | 正式 3 轮：`--seconds 15` × 3 轮；30 分钟：`--seconds 1800`；profile：`--seconds 8`（仅信息） |
| 采样环境 | 已解锁的交互式桌面会话；窗口可见、未最小化、置顶；**无其他重负载**（不并行构建/测试/打包/下载/压测）；建议显示缩放 100%、接通音频输出；不要锁屏、切换用户或断开 RDP |
| 统计实现 | `engine/src/cse_bench.c`（`cse_bench_analyze` / `cse_bench_default_thresholds` / `CSE_BENCH_SLOW_FRAME_NS`） |

### 1.1 冻结阈值（`cse_bench_default_thresholds()`）

| 指标 | 门槛 | 判定代码 | 报告 JSON 字段（`metrics` / `thresholds` / `checks`） |
| --- | --- | --- | --- |
| 平均 FPS | **≥ 60.0** | `averageFps + 1e-9 >= 60.0` | `average_fps` / `min_average_fps` / `checks.average_fps` |
| 最差 1 秒 | **≥ 45.0 FPS** | `worstSecondFps + 1e-9 >= 45.0` | `worst_one_second_fps` / `min_worst_second_fps` / `checks.worst_one_second_fps` |
| p95 帧耗时 | **≤ 20.0 ms** | `p95Ms <= 20.0 + 1e-9` | `p95_ms` / `max_p95_ms` / `checks.p95_ms` |
| 慢帧比例（> 33.333333 ms） | **≤ 1.0%** | `slowFrameRatio <= 0.01 + 1e-9` | `slow_frame_ratio` / `max_slow_frame_ratio` / `checks.slow_frame_ratio` |
| 音频 | `audioReady && musicPlaying` | 由 `report.audioReady`、`report.musicPlaying` 合成 | `audio_ready`、`music_playing` / `checks.audio` |
| 呈现/窗口 | `presentFailures == 0 && presentedFrames == frameCount`；`windowVisible` | `report.presentFailures`、`presentedFrames`、`windowVisible` | `presented_frames`、`present_failures`、`window_visible` / `checks.presentation`、`checks.window_visible` |
| 内存稳态（仅 `--soak`） | 存在 ≥300 s 基线标记，且 `end − baseline ≤ 8.0 MB` | `checkMemoryStability && hasSteadyMemoryGrowth && steadyGrowthMB <= 8.0` | `process_memory.*` / `check_memory_stability`、`max_steady_memory_growth_mb` / `checks.memory_stability` |
| 截图 | 请求了 `--screenshot` 时必须成功写 PNG，否则 `pass=false` | `screenshotSaved` | `screenshot`、`notes`（失败时 `pass=false`） |
| 未中止 | 预热/测量期间未关闭窗口、未溢出中止 | `aborted` | `notes`（`ABORTED...`） |

**`report.pass`** = 未中止 且 上述 4 项性能全过 且 `audio` 且 `presentation` 且 `windowVisible` 且 内存判定通过 且 截图成功（若请求）。任何一项失败 → `pass=false`，进程退出码 1（除非 `--no-thresholds`）。

### 1.2 指标的精确定义（与实现逐条对应）

**帧样本**：每个被测帧记录 `wallStart = cse_time_ns()` 与 `durationNs = wallEnd − wallStart`；`wallEnd` 在 `cse_demo_update + audio 更新 + cse_demo_build_layers + render + BeginDrawing/EndDrawing（含 present）` 之后、循环内内存采样等之前/之后取（记忆采样只在部分帧发生；实现上在 `cse_bench_add_frame()` 之前取 `wallEnd`）。`durationNs` 包含该帧全部 CPU 工作与 GDI 呈现；**不含**预热帧、测量结束后的截图/PNG 编码、JSON/CSV 写入、资源释放、进程启动。`--profile` 时测量循环内额外计时（会略抬高总帧），不用于判定。

1. **平均 FPS** = `frameCount / elapsedSeconds`，其中 `elapsedSeconds = Σ durationNs / 1e9`（即所有被测帧耗时之和，不是墙钟起止差）。测量循环条件是 `recorder.totalNs < seconds*1e9`，因此实际 `elapsed_seconds` 会略大于等于请求秒数（多出最后一帧）。
2. **分位数**（`percentile_sorted`，最近秩 nearest-rank）：把 N 个帧耗时升序排序；`rank = max(1, min(N, ceil(p*N)))`；`pXX_ms = sorted[rank-1] / 1e6`。报告含 `p50_ms`、`p90_ms`、`p95_ms`、`p99_ms`、`p99_9_ms`、`max_ms`。p95 即 `ceil(0.95*N)` 名（例：N=1000 → 第 950 名，1 起算）。
3. **最差 1 秒 / 最好 1 秒**（滑动窗口，按**帧起始时间**）：
   - 设 `prefix[i] = Σ_{k<i} durationNs[k]`（第 i 帧的起始时刻），`totalNs = prefix[N]`。
   - 对每个起点 `start`（0..N-1）且 `prefix[start] + 1e9 <= totalNs`（**只统计完整落在测量内的 1 秒窗口**）：`end` 为满足 `prefix[end] − prefix[start] < 1e9` 的最大下标（即起始时刻落在 `[prefix[start], prefix[start]+1s)` 内的帧数），`framesInWindow = end − start`。
   - `worstSecondFps = min(framesInWindow)`，`bestSecondFps = max(framesInWindow)`；`worst_one_second_start_seconds = prefix[start_worst]/1e9`。
   - 这是“任意以某个帧起始时刻为起点的完整 1 秒窗口内，**起始**帧数的最少值”；不是固定墙钟分桶，也不是“1 秒内完成的帧数”。窗口边界上跨越的帧按起始时刻归属。45 的门槛意味着：任一完整 1 秒窗口至少包含 45 个帧起始（等价该秒平均帧耗不高于约 22.2 ms）。若测量总长不足 1 秒（没有完整窗口），`worst = best = round(averageFps)`（仅用于极短调试；正式测量 ≥15 s）。
4. **慢帧**：`durationNs > 33,333,333`（**严格大于** 33.333333 ms；等于不算）。`slow_frame_count` = 个数；`slow_frame_ratio = slow / frameCount`；`slow_frame_threshold_ms` 写入 33.33333（显示值）。另统计 `frames_over_50ms`（`> 50,000,000 ns`）与 `frames_over_100ms`（`> 100,000,000 ns`），仅信息，不直接参与阈值。
5. **尾段平均**：`last_five_seconds_avg_fps` / `last_minute_avg_fps` = 起始时刻落在测量最后 5 秒 / 最后 60 秒内的帧的 `帧数 / Σ耗时`（`avg_fps_over_range`）；测量不足 5 s/60 s 时等于全程平均。仅信息。
6. **音频**：`audioReady = IsAudioDeviceReady()`（`InitAudioDevice()` 后）；`musicPlaying = IsMusicStreamPlaying(music)`（`cse_audio_music_playing`：音频就绪且 `theme_loop.wav` 流已加载且正在播）。`audio_ready`/`music_playing` 在报告写盘前重新取值（测量全程每帧 `cse_audio_update()` 续流）。**不验证**扬声器实际可闻/音量大小/音质。
7. **呈现**：`cse_soft_present()` 每帧由 `EndDrawing()` 触发（经 `SetSoftwareRendererPresenter` 回调）；只有 `IsWindowVisible(hwnd) && !IsIconic(hwnd)` 时才 `BitBlt`，成功才 `lastPresentOk=true`。`presentFailures` = 测量期间 `lastPresentOk==false` 的帧数；`presentedFrames = frameCount − presentFailures`；`checks.presentation = (presentFailures==0 && presentedFrames==frameCount)`。测量结束后 `report.windowVisible = IsWindowVisible(hwnd) && !IsIconic(hwnd)` 再取一次。
8. **内存**：`cse_platform_process_memory_mb()` = Windows `GetProcessMemoryInfo` 的 `PROCESS_MEMORY_COUNTERS_EX.PrivateUsage / 1048576`（MB，进程私有提交内存；**不是**工作集，也不是整机内存；无 GPU 显存项）。
   - `start_mb`：测量循环开始前记录；`end_mb`：循环结束后记录；`peak_mb`：start、end 与测量中每 ≥1 秒采样（`nextMemSample` 从 0 起、步长 1 s，取 `elapsed = recorder.totalNs/1e9` 时采样）的最大值。
   - **soak 基线**：`elapsed ≥ 300 s` 的**首个**每秒采样记为 baseline（`has_steady_marker=true`）；`steady_growth_mb = end_mb − baseline`。`memory_stability` 判定 = 非 soak 时恒 true（不检查）/ soak 时 `has_steady_marker && steady_growth_mb ≤ 8.0`。`report.pass` 只在 soak 时实际要求内存项（`memoryOk` 同样要求 `hasSteadyMemoryGrowth`）。
   - 报告 `checks.memory_stability` 的**写入值**与 `report.pass` 的 `memoryOk` 有细微差别（`checks` 里非 soak 为 true；soak 且无基线时 `checks` 可能显示 true 而 `pass=false`）——判定以 `report.pass` 与 `pass` 的合取条件为准；soak 报告请同时看 `has_steady_marker` 与 `steady_growth_mb`。

### 1.3 退出码（`cse_app_desktop.c` `main`）

| 模式 | 0 | 1 | 2 | 3 |
| --- | --- | --- | --- | --- |
| `--demo` | 正常退出 | — | demo/soft 初始化失败 | 场景/对话数据加载失败 |
| `--benchmark` | `pass=true`（或 `--no-thresholds`） | `pass=false` | 分析/报告/初始化失败 | 数据加载失败 |
| `--selftest` | 自检全过且截图/JSON 写成功 | 自检失败或截图/JSON 写失败 | demo/soft 初始化失败 | 数据加载失败 |

> 未知或不完整 CLI 参数会打印帮助并以 **0** 退出（`parse_options` 失败 → `main` 返回 0）；脚本必须检查报告文件是否存在/内容，而不能只看退出码。`--benchmark` 报告 `notes` 为 `ABORTED...` 时即使报告存在也 `pass=false`。

---

## 2. 报告文件位置（固定命名）

正式验收（`scripts/run_windows_acceptance.ps1 -Soak`）写出/覆盖以下文件；**路径与名称为冻结约定**，文档、脚本、验收人共用：

| 文件 | 生成步骤 | 关键内容 |
| --- | --- | --- |
| `reports/acceptance_configure.log` | 步骤 1 重新 configure `build/engine` | CMake 配置输出（`BUILD_CSE_ENGINE=ON`、PLATFORM=Win32、OPENGL_VERSION=Software 等） |
| `reports/acceptance_build.log` | 步骤 1 构建 `cse_demo` 与 `cse_tests` | MSBuild 输出；失败时先看这里 |
| `reports/ctest.txt` | 步骤 2 CTest | 10 个 `cse_test_*` 的通过/失败与耗时；`ctest -N` 注册数为 0 时写列表并记 `ctest_not_registered` 失败 |
| `reports/selftest.json`、`reports/selftest.png`、`reports/selftest_console.txt` | 步骤 3 应用内自检 | schema `cse.selftest.v1`；11 项检查、`pass`、截图路径；PNG 为结果页 |
| `reports/profile.json`、`reports/profile.png`、`reports/profile.txt` | 步骤 4 分项 profile（信息性，**不作门禁**） | `profile.txt` = stdout：基准摘要 + 各阶段 ms + build_layers 细分（µs）+ 光栅统计（三角形/测试/着色像素/overdraw）；不是 pass/fail 依据 |
| `reports/benchmark_run1.json`、`.png`、`.txt` | 步骤 5 第 1 轮 | schema `cse.benchmark.v1`；`label=win32-2c4t-960x540-run1`；`--seconds 15 --warmup 3`；控制台摘要 |
| `reports/benchmark_run2.json`、`.png`、`.txt` | 步骤 5 第 2 轮 | 同上，`run2` |
| `reports/benchmark_run3.json`、`.png`、`.txt` | 步骤 5 第 3 轮 | 同上，`run3` |
| `reports/soak_30min.json`、`.png`、`.txt`、`soak_30min_frames.csv` | 步骤 6（仅 `-Soak`） | schema `cse.benchmark.v1`；`--soak --seconds 1800 --warmup 5`；`label=win32-2c4t-960x540-soak30`；CSV 列 `index,start_seconds,duration_ms,fps`；`process_memory.has_steady_marker` 与 `steady_growth_mb` 为内存判定核心 |
| `reports/android_apk_validation.json` | `scripts/build_android.ps1` 的打包验证（独立于 Windows 验收） | schema `cse.android_apk_validation.v1`；`apk_sha256`、签名、ABI、资源哈希、ELF/符号/依赖库、manifest、`device_runtime_tested=false`、`checks[]`、`passed_checks/total_checks/pass` |
| `reports/acceptance_summary.json` | 步骤 7 汇总 | schema `cse.windows_acceptance.v1`；`parameters`、`build/tests/selftest/profile/benchmark_runs/soak`、`overall_pass_executed_steps`、`formal_windows_acceptance_complete`、`failures[]`、`finished_utc` |

其它可能存在的文件：`reports/reviews/independent_review.md`（独立审查报告，非验收门禁）；`reports/selftest_page_<时间戳>.png`、`reports/selftest_latest.json`（交互自检页“保存截图”产物）；`reports/benchmark.json`/`benchmark.png`（未指定 `--report` 时的默认名，非正式固定名）；`reports/dev_*`（开发期快照）；`reports/archive/`（若验收人归档旧报告）。

**正式判定以 `reports/acceptance_summary.json` 为准**：`formal_windows_acceptance_complete == true` 才表示“3 轮（≥15 s）+ 30 分钟 soak + CTest + selftest + profile 已全部执行且通过”。`overall_pass_executed_steps` 只代表已执行的步骤通过（短测/跳过项也能为 true），**不能单独当完整验收**。

### 2.1 `cse.benchmark.v1` 关键字段

- 元数据：`schema`、`label`、`started_utc`、`platform`、`renderer`、`cpu_model`、`physical_cores`、`logical_cores`、`total_ram_mb`、`resolution:[w,h]`、`warmup_seconds`、`requested_seconds`
- 状态：`audio_ready`、`music_playing`、`window_visible`、`presented_frames`、`present_failures`
- 内存：`process_memory.{start_mb,end_mb,peak_mb,steady_growth_mb,has_steady_marker}`
- 其它：`screenshot`、`notes`
- `thresholds.{min_average_fps,min_worst_second_fps,max_p95_ms,max_slow_frame_ratio,check_memory_stability,max_steady_memory_growth_mb}`
- `metrics.{frame_count,elapsed_seconds,average_fps,worst_one_second_fps,worst_one_second_start_seconds,best_one_second_fps,p50_ms,p90_ms,p95_ms,p99_ms,p99_9_ms,max_ms,slow_frame_threshold_ms,slow_frame_count,slow_frame_ratio,frames_over_50ms,frames_over_100ms,last_five_seconds_avg_fps,last_minute_avg_fps}`
- `checks.{average_fps,worst_one_second_fps,p95_ms,slow_frame_ratio,audio,presentation,window_visible,memory_stability}` 与 `pass`

### 2.2 `cse.selftest.v1` 字段与 11 项检查

`timestamp_utc`、`platform`、`duration_ms`、`passed`、`failed`、`total`、`pass`、`screenshot`、`screenshot_message`、`checks[{id,title,pass,detail}]`。

| # | id | title | 通过条件（当前实现） |
| ---: | --- | --- | --- |
| 1 | `data_scene` | 场景数据 | 角色数 1..24、预警区 ≤8、`modelCount == actorCount`（当前 detail 显示 12 角色/7 道具/4 预警区） |
| 2 | `data_dialogue` | 分支对话数据 | 节点数 >0、start 有效、跳转目标均在范围内（当前 6 节点/1 分支点） |
| 3 | `json_parser` | 严格 JSON 解析 | 合法样例解析正确；尾逗号/重复键/坏转义等被拒 |
| 4 | `rgb565` | RGB565 色彩通道 | 红/绿/蓝编码、解码、alpha 混合符合预期 |
| 5 | `raster` | CPU 深度光栅 | 64×64 样例中近三角形遮挡远三角形，深度/颜色/统计正确 |
| 6 | `font` | 中文 TTF 字体 | “破裂的世界”5 个汉字在正文 32 px 均有像素，宽度 >100 px |
| 7 | `overlay` | 透明叠层合成 | 圆角面板+中文合成后 alpha 像素与混合像素 >5000 |
| 8 | `save` | 存档往返与校验 | 写/读一致；篡改载荷被 CRC32 拒绝（`CSE_ERR_CHECKSUM`）；临时文件删除 |
| 9 | `audio` | 音频设备与循环 | `audioReady && musicLoaded && musicPlaying` |
| 10 | `frame_render` | 演示帧与呈现 | 平台渲染成功（`lastPresentOk` 或 GL 无错误）+ `batch.count > 0` + `backdrop.pixels != NULL` |
| 11 | `platform` | 目标平台与 ABI | `sizeof(void*)==8`；Android 额外要求 `__aarch64__` |

自检 `pass = (failed == 0)`；`duration_ms` 是 11 项检查执行耗时（不含初始化/截图/写 JSON）。Windows 结果页/自检 CLI 见 `cse_app_desktop.c`；Android 见 `cse_app_android.c`（`platform` 文案为 `Android arm64-v8a · GLES 2.0`；`frame_render` 用 `g_lastGlOk && batch.count>0`）。

### 2.3 `cse.android_apk_validation.v1` 字段（主机侧静态验证）

`timestamp_utc`、`apk`、`apk_size_bytes`、`apk_sha256`、`package`（`com.cloudocean.cse`）、`version_name`（`0.1.0`）、`version_code`、`min_sdk`（29）、`target_sdk`（35）、`application_label`（含“破裂的世界”）、`launchable_activity`（`com.cloudocean.cse.NativeLoader`）、`abis`（`["arm64-v8a"]`）、`permissions`（空）、`signature_schemes`（v2/v3 true、v1 false）、`signer_certificate_sha256`、`signing`（debug key，非发布）、`native_library`（`libmain.so` 与 `cse_app_android.c` 的 SHA-256）、`checks[]`、`passed_checks`、`total_checks`、`pass`、`device_runtime_tested`（`false`）、`physical_device_note`。

`checks[]` 由 `tools/cse_android_package.py` 运行时输出（以 `reports/android_apk_validation.json` 实际内容为准），覆盖：aapt2 编译/链接、javac、d8、zipalign（签名前后）、apksigner 签名/校验（v2+v3、APK Signing Block）、清单（package/version/minSdk/targetSdk/label/launchable activity/`extractNativeLibs=true`/`gles2_feature`/无权限）、zip 完整性、只含 `lib/arm64-v8a/libmain.so`、必需条目（manifest/dex/arsc/字体+OFL/音频/数据）、资源逐字节与仓库一致（`asset_bytes_match`）、DEX magic、ELF 为 AArch64 共享库、入口符号（`ANativeActivity_onCreate`、`android_main`、`__wrap_fopen`）、`DT_NEEDED`（含 `libEGL.so`、`libGLESv2.so`、`libOpenSLES.so`）、`libmain.so` 非陈旧（`native_library_newer_than_sources`）等。**这些全部是主机侧静态验证，不包含任何真机/模拟器运行。**

> 具体检查项数量/名称以当前 `tools/cse_android_package.py` 与 `reports/android_apk_validation.json` 为准；文档不预先断言总检查数（`total_checks` 可能随脚本增强变化）。`assets/resources/` 下每个文件（当前 11 个：2 数据 + 2 字体 + 2 OFL + 5 音频）都会做字节比对。

---

## 3. Windows 正式验收流程

### 3.1 前置条件

- 主机：Windows x64、无 GPU 云主机（见第 1 节）；桌面会话**已解锁**（不是锁屏/断开的 RDP 会话/服务会话）；屏幕分辨率足以容纳 960×540 客户区；显示缩放 100%（未针对高 DPI 验证）。
- 软件：仓库完整、`resources/` 存在；Visual Studio 2022 Build Tools（MSVC x64 + 自带 CMake 3.31.6）；Python 3（仅 Android 打包用）；音频设备可用（云电脑需有可用音频输出/虚拟声卡；`audio` 检查失败则无法通过）。
- 环境安静：关闭/暂停其他编译、测试、打包、下载、同步、压测；关掉会抢占前台/全屏的软件；不要在远程桌面里最小化/断开（窗口需保持可见；脚本会把基准/自检窗口置顶）。
- 报告目录：`reports/` 可写；旧正式报告如需保留先归档（例如 `reports/archive/<时间戳>/`），避免新旧混用。

### 3.2 标准命令

```powershell
# 在仓库根；完整正式验收（约 30 分钟采样 + 构建/测试/自检/3 轮/profile，总时长约 35–40 分钟）
pwsh -File scripts\run_windows_acceptance.ps1 -Soak
# 退出码 0 且 reports\acceptance_summary.json 中 formal_windows_acceptance_complete=true 才算完整通过。
```

- 默认参数：`-Runs 3 -Seconds 15 -Warmup 3 -ProfileSeconds 8`；`-Soak` 追加 1800 s + 5 s 预热。其它开关：`-SkipBuild`、`-SkipTests`（仅用于排障，**不能**产生 `formal_windows_acceptance_complete=true`）。
- 验收脚本输出示例（实际数值由运行产生）：`CTEST: PASS`、`SELFTEST: PASS`、`PROFILE: captured`、`BENCHMARK run1..3: avg=… worst1s=… p95=… slow=… -> PASS/FAIL`、`SOAK: PASS/FAIL`、`WINDOWS ACCEPTANCE: overall=PASS formal_complete=True failures=`。
- 逐项失败排障：build → `reports/acceptance_configure.log`、`reports/acceptance_build.log`；CTest → `reports/ctest.txt`；selftest → `reports/selftest_console.txt`+`selftest.json`；profile → `reports/profile.txt`；各轮 → `reports/benchmark_runN.txt`/`.json`；soak → `reports/soak_30min.txt`/`.json`；汇总 `acceptance_summary.json` 的 `failures[]`。

### 3.3 判定与复核（验收人/lead 逐项做）

1. `acceptance_summary.json`：`overall_pass_executed_steps=true`、`formal_windows_acceptance_complete=true`、`failures=[]`；`tests.registered` = 10、`tests.pass=true`；`selftest.passed_checks=11/total_checks=11`；`benchmark_runs` 3 条均 `pass=true`、`exit_code=0`；`soak.executed=true`、`soak.pass=true`。
2. 逐份打开 `reports/benchmark_run1..3.json`：核对 `metrics.average_fps ≥60`、`worst_one_second_fps ≥45`、`p95_ms ≤20`、`slow_frame_ratio ≤0.01`、`audio_ready=true`、`music_playing=true`、`window_visible=true`、`present_failures=0`、`presented_frames==frame_count`、`checks.*` 全 true、`pass=true`；记录三轮的最小/最大/中位数（报告里看，不靠记忆）。
3. 打开 `reports/soak_30min.json`：`requested_seconds=1800`、`warmup_seconds=5`、`metrics.frame_count`/`elapsed_seconds ≈1800`、四项性能全部通过、`process_memory.has_steady_marker=true`、`steady_growth_mb ≤8.0`、`checks.memory_stability=true`、`pass=true`；查看 `soak_30min_frames.csv` 的慢帧/周期尖峰；`last_minute_avg_fps` 与全程平均无明显衰减。
4. 打开 `reports/selftest.json`：`pass=true`、`passed=11`、`failed=0`、`checks` 全 true、`screenshot` 指向存在的 PNG；查看 `reports/selftest.png` 结果页正常（11 项、绿勾、中文清晰、无溢出）。
5. 查看 `reports/benchmark_run1..3.png` 与 `soak_30min.png`（或 `profile.png`）：画面正常（非黑屏/花屏/UI 缺失）；`profile.txt` 分项合理、无异常阶段（仅信息）。
6. 打开 `reports/ctest.txt`：10/10 Passed。人工试玩交互演示（见 3.4）。
7. Android：核对 `reports/android_apk_validation.json` 的 `pass=true`、`apk_sha256` 与 `dist/cse-demo-android-arm64-v8a.apk` 实测一致、`device_runtime_tested=false`；真机 check sheet 另行手填（第 6 节）。
8. 把结论与证据路径写入最终报告；**只写实际看到的值**，未执行的项写“未执行”，未通过的项写“未通过 + 失败项”，不用平均值掩盖失败项。

### 3.4 人工交互试玩（Windows，建议纳入验收）

- 启动 `dist\windows\cse_demo.exe`（或验收用的 `build\engine\engine\Release\cse_demo.exe`）；确认 960×540 窗口、中文标题/任务/徽标/提示、12 角色+7 道具+4 预警区+粒子可见；窗口被遮挡后恢复重绘正常（`WM_PAINT`）。
- 操作：WASD 移动（含边界钳制）、空格/J 挥击（有挥砍弧线与音效）、E/点击推进对话、到 `howto` 分支后用鼠标或 1/2 选择、F5 存档→移动/攻击→F9 读档（位置/对话节点/音量恢复）、F1 自检→返回演示、F12 截图（`screenshots/` 出现 PNG）、Esc 退出。
- 音频：主题循环可闻；存/读档提示音与挥击/点击音效可闻（云电脑无声卡时记录为环境限制；`--benchmark` 的 `audio` 会失败）。
- 可选：`--mobile-preview` 预览移动布局（仅桌面预览，不代表真机验证）。

---

## 4. 30 分钟稳定性流程（soak）

### 4.1 命令

```powershell
# 方式 A（推荐；完整验收的一部分）
pwsh -File scripts\run_windows_acceptance.ps1 -Soak
# 方式 B（单独跑 soak，报告路径与验收脚本一致；需在已构建好的 build\engine 上执行）
.\build\engine\engine\Release\cse_demo.exe --benchmark --soak --seconds 1800 --warmup 5 `
    --label win32-2c4t-960x540-soak30 --resources resources `
    --report reports\soak_30min.json --screenshot reports\soak_30min.png --csv reports\soak_30min_frames.csv
# 控制台输出重定向（验收脚本会写 reports\soak_30min.txt）：
#   *> reports\soak_30min.txt
```

### 4.2 流程与判定

1. 预热 5 s（真实渲染/音频/呈现，不计入）；测量目标 1800 s（按 `Σ durationNs` 计；实际 `elapsed_seconds` 约 1800.x s）。
2. 全程同一自动演出负载（与 3 轮基准相同）；窗口置顶且必须保持可见、未最小化、桌面未锁屏；**期间不要操作该窗口、不要运行其他重任务、不要断开远程桌面**。
3. 内存：每 ≥1 s 采一次 `PrivateUsage`；`elapsed ≥300 s` 的首个采样为 baseline；`steady_growth_mb = end − baseline`；要求 `has_steady_marker=true` 且 ≤8.0 MB；`peak_mb` 亦记录供参考。
4. 全程性能：平均/最差 1 秒/p95/慢帧比例同样按第 1.2 节定义在全 1800 s 样本上计算；还输出 `last_five_seconds_avg_fps`、`last_minute_avg_fps` 供观察衰减；`soak_30min_frames.csv` 可逐帧复核。
5. `--soak` 令 `thresholds.check_memory_stability=true`；`pass` 要求内存项通过（与 3 轮基准的全部其他要求相同）。任何一项失败 → `pass=false`、退出码 1。
6. 若中途窗口被关闭/最小化/锁屏导致 `presentFailures`/`windowVisible` 失败，或脚本中断：报告 `notes` 可能显示 `ABORTED`/`pass=false`；**不要手改**，归档该轮并整轮重跑（soak 不能拼接/续跑）。
7. 验收脚本的 soak 判定 = 进程退出码 0 且报告 `pass=true`；`acceptance_summary.json` 里 `soak.metrics` 是摘要（含 `steady_memory_growth_mb`、`has_steady_marker`、`last_minute_avg_fps` 等）。
8. 结束后核对 `reports/soak_30min.png`（收尾画面）、`reports/soak_30min.json`、CSV 慢帧；不要删除 CSV（它是复核 30 分钟尾部的原始证据，约 18 万行/几 MB）。

### 4.3 时间与资源预期

- 正式完整验收：构建（增量/首次数分钟）+ CTest（约 10–30 s）+ selftest（数秒）+ profile（8 s 测量 + 预热）+ 3×（3 s 预热 + 15 s 测量 + 收尾）+ soak（5 s 预热 + 1800 s 测量 + 收尾），外加每轮窗口创建/销毁/报告写入。整体约 35–40 分钟，期间请勿安排其他工作。
- 30 分钟 CSV 规模：约 10–11 万帧（按 60–100 FPS 估）× 8 B 记录内存 ≈ 1 MB 级；帧耗时数组会扩容；分析阶段临时分配 sorted/prefix 各 N×8 B；对 8 GB 主机无压力。内存采样/CSV 写入发生在测量循环内（CSV 在测量结束后写），不会逐帧写盘。

---

## 5. Android 验收范围

### 5.1 本期范围（主机侧已完成的部分）

| 项目 | 状态/证据 |
| --- | --- |
| 交叉编译 `libmain.so`（arm64-v8a、android-29、Release、NDK r28c、NMake） | 由 `scripts\build_android.ps1` 实跑验证；日志 `build\android-signing\logs\build_android.log`（以及 staging `%TEMP%\cse-android\logs\` 的 `cmake_configure.log`/`cmake_build.log`/`package.log`） |
| 打包/对齐/调试签名（v2+v3，v1 关闭） | `dist\cse-demo-android-arm64-v8a.apk`；`reports\android_apk_validation.json` 的签名/对齐检查 |
| APK 静态验证（包名/版本/ABI/权限/资源哈希/ELF/符号/依赖库/清单） | `reports\android_apk_validation.json`（`pass=true` 时 `passed_checks==total_checks`）；`device_runtime_tested=false` |
| 真机安装/运行/触屏/自检/截图/音频/性能 | **未验证**（K90 至尊版未连接；无模拟器运行）→ 见 5.2 手测 |

**主机侧验证能说明**：交叉编译与链接成功、APK 结构/签名/ABI/资源与仓库一致、JNI 包装类可加载 `libmain.so` 的静态线索（`NativeLoader` 继承 `NativeActivity`、`System.loadLibrary("main")`、`android.app.lib_name=main`）、入口符号与系统库依赖齐全。**不能说明**：GLES 画面正确、触屏可用、自检在真机能过、能截图、音频能响、性能达标、不同 Android 版本/机型兼容。

### 5.2 真机手测 check sheet（REDMI K90 至尊版；待执行）

> 执行人：用户/验收人。填写设备信息、APK SHA-256、每项结果（PASS/FAIL/未测）与证据（截图/日志/路径）。AI 不得代填或假设结果。

**设备与构建信息**

| 项 | 记录 |
| --- | --- |
| 设备型号 / 系统版本（HyperOS/Android） | 待填 |
| APK | `dist\cse-demo-android-arm64-v8a.apk` |
| APK SHA-256（应与 `reports/android_apk_validation.json` 的 `apk_sha256` 一致） | 待填 |
| 主机 adb / 驱动 / 连接方式 | 待填 |
| 测试日期/执行人 | 待填 |

**手测步骤与判定**

| # | 步骤 | 操作 / 命令 | 通过标准 | 结果 | 证据 |
| ---: | --- | --- | --- | --- | --- |
| 1 | 连接与识别 | `adb devices`；确认设备授权 | 设备列出且状态 `device` | 待测 | |
| 2 | 安装 | `adb install -r dist\cse-demo-android-arm64-v8a.apk`（首次可 `adb install`） | `Success`；若签名不符先卸载旧版再装（记录） | 待测 | |
| 3 | 启动与横屏 | `adb shell am start -n com.cloudocean.cse/.NativeLoader` 或点图标 | 应用启动、横屏全屏、无崩溃/黑屏；画面内容与 Windows 演示同构图（可能 letterbox） | 待测 | 截图 |
| 4 | 画面正确性 | 目视：背景/12 角色/7 道具/4 预警区/粒子/中文 HUD/对话框/Avatar | 无花屏/错位/倒置/透明异常/严重锯齿或预乘发黑；中文清晰无 `?`（字体全） | 待测 | 截图 |
| 5 | 摇杆移动 | 按住左下摇杆上下左右；观察主角移动、朝向、边界钳制 | 主角跟手移动，不出竞技场，其他角色不动 | 待测 | 录屏/描述 |
| 6 | 挥击 | 点/按住右下“挥击” | 主角挥剑（0.44 s 动画+挥砍弧线）；有音效；键盘无 | 待测 | |
| 7 | 对话推进 | 点“对话”按钮或对话框卡片 | 非分支节点推进；分支节点提示先选选项（不跳过） | 待测 | |
| 8 | 分支选择 | 到 `howto` 后点选项 1/2 | 跳到对应节点（`engine`/`end`）；到 `end` 再推进回 `intro` | 待测 | |
| 9 | 存档 | 移动+推进对话后点“存档” | 顶部 toast 显示“已存档”；无崩溃 | 待测 | |
| 10 | 读档 | 彻底杀掉进程（最近任务划掉/`adb shell am force-stop com.cloudocean.cse`）后重开，点“读档” | 位置/对话节点恢复（音量/flags 同步）；toast 显示已读档 | 待测 | |
| 11 | 自检 | 点顶部“自检” | 进入结果页；11 项全 PASS（含 `audio`、`frame_render`、`platform`=Android arm64-v8a · GLES 2.0）；`duration` 正常 | 待测 | 截图 |
| 12 | 保存截图（结果页） | 点“保存截图” | 页面提示“截图已保存到应用外部目录 screenshots/”或明确失败原因；无崩溃 | 待测 | |
| 13 | 拉取截图/报告 | `adb pull /sdcard/Android/data/com.cloudocean.cse/files/screenshots <本地目录>`；`adb pull /sdcard/Android/data/com.cloudocean.cse/files/reports/selftest_latest.json <本地文件>` | PNG 可打开、显示自检结果页；JSON `pass=true`、`passed=11`、`platform` 含 Android；路径/文件名含时间戳 | 待测 | 文件 |
| 14 | 重新自检 / 返回演示 | 结果页点“重新自检”“返回演示”；在演示页按系统返回键 | 重新跑自检；返回演示正常；再按返回退出应用不崩溃 | 待测 | |
| 15 | 音频 | 主题音乐循环可闻；挥击/点击/存档/自检音效可闻 | 有声音、不爆音、音量合理（若设备静音/媒体音量为 0 先排除） | 待测 | |
| 16 | 生命周期 | 切到后台再回前台；锁屏解锁；旋转（应保持横屏） | 恢复后画面/输入/音频正常，无崩溃（若异常记录现象） | 待测 | 录屏/日志 |
| 17 | 日志检查 | `adb logcat -d -s raylib:V > k90_logcat.txt`；崩溃另抓 `adb logcat -d -b crash` | 无 `FATAL`/`AndroidRuntime` 崩溃；有 `CSE selftest: PASS (11/11)` 日志行；记录 warnings | 待测 | 日志 |
| 18 | 性能观感（非量化） | 交互试玩 1–2 分钟 | 无明显卡顿/输入延迟（**不构成性能达标结论**；Android 无基准） | 待测 | |
| 19 | 覆盖安装（可选） | 重打同一 keystore 的 APK 后 `adb install -r` | 可覆盖安装且数据保留；若失败记录签名/版本原因 | 待测 | |
| 20 | 卸载/清理（可选） | `adb uninstall com.cloudocean.cse` | 卸载成功；外部目录 `screenshots/`、`reports/` 是否随卸载清除记录即可 | 待测 | |

**拉取路径说明**：`externalDataPath` 通常为 `/storage/emulated/0/Android/data/com.cloudocean.cse/files`（等价 `/sdcard/Android/data/...`）；不同系统/多用户可能不同。应用结果页会显示保存消息；若路径不确定：`adb shell ls -R /sdcard/Android/data/com.cloudocean.cse/files` 或 `adb shell dumpsys package com.cloudocean.cse | Select-String dataDir` 辅助定位。iOS/其他品牌不在范围。应用内部存档在 `/data/user/0/com.cloudocean.cse/files/cse_demo.sav`（非 root/非 debuggable 不可直接 pull；用步骤 10 的界面行为验证即可）。

**主机侧重验命令**（任何 Android 改动后）：

```powershell
pwsh -File scripts\build_android.ps1 -Clean
# 或仅重新打包/验证（复用 staging 已构建的 libmain.so；源码比库新会被拒绝）：
pwsh -File scripts\build_android.ps1 -SkipBuild
# 查看报告：
Get-Content reports\android_apk_validation.json -Raw -Encoding UTF8 | ConvertFrom-Json | Select-Object pass,passed_checks,total_checks,apk_size_bytes,apk_sha256,device_runtime_tested
Get-FileHash dist\cse-demo-android-arm64-v8a.apk -Algorithm SHA256
```

详细构建依赖/参数/包结构/路径/风险见 `docs/ANDROID.md`。

---

## 6. 未覆盖项与诚实声明

**本验收/本期交付明确未覆盖：**

1. **Android 真机/模拟器运行**：安装、启动、GLES 画面、触摸、自检、截图、音频、生命周期、性能均未在真机或模拟器上执行；`reports/android_apk_validation.json` 仅为主机侧静态验证；`device_runtime_tested=false`。K90 至尊版真机结果由用户手测并记录，**当前不宣称“已适配/已通过”**。
2. **Android 性能**：未定义也未测量 Android 帧率/帧耗时/内存阈值；`SetTargetFPS(60)` 只是交互上限。
3. **其他硬件/环境**：只针对当前参考机（2 核 4 线程/8 GB/无 GPU）；未覆盖 4–6 核/16 GB 升级机、其他 CPU/云厂商、其他 Windows 版本、32 位 Windows、ARM Windows、虚拟机/容器、无音频设备、高 DPI/多显示器、不同显示缩放、锁屏/RDP 断连、Windows 睡眠/休眠、长期（>30 分钟）运行。
4. **正式 Windows 三轮 + 30 分钟**：本文档编写时以 `reports/` 实际文件为准；若报告尚未生成/未全绿，则 Windows 验收**尚未完成**（见第 8 节状态与 `acceptance_summary.json` 的 `formal_windows_acceptance_complete`）。
5. **游戏完整性**：无 HP/伤害/命中/敌人 AI/背包/任务/正式剧情/关卡；自动化测试与基准只覆盖技术演示与引擎底层；没有覆盖真实玩家长时间游玩、平衡性、内容量、本地化（仅中文）、辅助功能。
6. **性能统计边界**：只测 960×540 自动演示负载，不代表加入更多角色/特效/玩法后的性能；不测冷启动时间、安装包大小对启动的影响、首次运行字体缓存预热耗时；不测多实例/多窗口；GDI 呈现性能与桌面窗口合成器/驱动/远程桌面状态相关，报告中 `present+raylib` 只反映本次环境。
7. **音频**：只检查设备就绪与音乐流播放；不验证实际声压/音质/延迟/不同声卡/蓝牙；静音环境会使 `audio` 失败但无法区分“设备存在但用户静音”。
8. **视觉正确性**：没有自动像素级截图回归/黄金图对比；截图由人目检；Windows 与 Android 的 RGB565 还原/混合可能有 ±1 级差异（未做跨平台逐像素一致性承诺）。
9. **安全/健壮性**：JSON/存档面向本地可信输入；未做模糊测试/恶意输入防护/内存安全审计/签名校验（CRC 仅完整性）；未做断网（应用本无网络）、权限、隐私合规评估；无代码覆盖率门槛。
10. **交互自动化**：CTest 不含真实窗口/音频/GDI E2E；`--selftest` 是真实链路但非交互；交互演示（移动/对话分支/存读档/F1/F12/WM_PAINT）需人工试玩（3.4）。
11. **兼容/许可**：CSE 新增代码许可未声明、APK 未内嵌完整 notices、字体下载原始记录未留档；见 `THIRD_PARTY_NOTICES.md` 第 5 节。
12. **raylib 上游同步**：只验证当前 Fork 状态，不代表与上游最新 `master` 的兼容性。

**诚实声明模板（写入最终交付/验收结论时按实际修改）：**

> 截至 <日期>，CSE 技术演示在 <主机，CPU/核数/内存/无 GPU> 上完成 Windows 正式验收：3 轮 960×540 基准（平均 FPS / 最差 1 秒 / p95 / 慢帧比例分别为 <实际值>）与 30 分钟稳定性采样（私有内存稳态增长 <值> MB）<均通过/存在未通过项>；应用内自检 11/11<通过/…>；CTest <实际结果>。Android 仅完成主机侧 arm64-v8a APK 构建、调试签名与静态校验（`passed_checks/total_checks`、APK SHA-256 <值>），**未在 REDMI K90 至尊版真机或模拟器上运行**，安装/触屏/自检/截图/音频/性能待用户真机手测；不宣称 Android 已通过验收。`reports/dev_*` 为开发期快照，不作为验收依据。完整口径、未覆盖项与证据见 `docs/ACCEPTANCE.md` 与 `reports/`。

---

## 7. 口径变更管理

- 阈值/统计公式/慢帧定义/内存口径/最差 1 秒算法/报告路径均为**冻结口径**；修改需：更新 `cse_bench.c`（实现）与 `cse_bench.h`（宏）→ 更新 `engine/tests/test_bench.c` 等测试 → 更新 `scripts/run_windows_acceptance.ps1` → 更新本文件与 README/AI_GUIDE → 重跑全部正式验收并归档旧报告 → 在最终报告注明“口径已变更，旧报告不可比”。
- 不得在看到结果后放宽阈值/删除检查（`audio`/`presentation`/`window_visible`/`memory_stability`/截图）；不得用 `--no-thresholds` 的 profile 或短测替代正式 3 轮 + soak。
- 新增自检项/改变自检总数（当前 11）→ 更新 `docs/ACCEPTANCE.md` 2.2 表、`README.md`、`AI_GUIDE.md`、`AGENTS.md` 的“11/11”文字与 `scripts/run_windows_acceptance.ps1` 的读取（脚本读 JSON 的 `passed/total`，不硬编码 11，但文档需一致）。
- 新增/重命名正式报告文件 → 同步脚本、本文件第 2 节、README、AI_GUIDE、AGENTS。

---

## 8. 结果记录（正式报告写入区）

> **说明**：本节由验收人/lead 在正式运行**之后**依据 `reports/` 实际文件回填；在报告写入前保持“待验收/待写入”。任何 AI 不得预填或推测数值。文档编写时只确认了表中“状态”列所述事实（以磁盘文件时间戳/内容为准），验收完成后请更新“状态/数值/证据”列并保留报告文件。

### 8.1 正式 Windows 验收（`scripts/run_windows_acceptance.ps1 -Soak`）

| 证据文件 | 状态（文档编写时） | 数值/结论（验收后回填） |
| --- | --- | --- |
| `reports/acceptance_summary.json` | 待正式验收生成 | `formal_windows_acceptance_complete=` ／ `failures=` |
| `reports/ctest.txt` | 待正式验收生成；独立 `build/tests` 在 2026-12-17 实测 **9/10 通过**（`cse_test_overlay` 3 条断言失败：圆角抗锯齿计数、1px 线邻行、RGB565 合成期望值；其余 9 个测试通过） | 通过数 9/10（待修完/重跑） |
| `reports/selftest.json` / `.png` | 开发期已有 11/11 通过快照（`selftest.json` 时间戳 2026-12-17T09:09:37Z，11/11 PASS）；**正式报告以验收脚本重跑为准** | `passed= / total=` |
| `reports/benchmark_run1.json` | 待正式验收生成 | avg / worst1s / p95 / slow / pass |
| `reports/benchmark_run2.json` | 待正式验收生成 | 同上 |
| `reports/benchmark_run3.json` | 待正式验收生成 | 同上 |
| `reports/profile.txt`（及 `profile.json`/`.png`） | 待正式验收生成 | 各阶段 ms / 光栅统计（信息性） |
| `reports/soak_30min.json`（及 `.png`/`.csv`） | 待正式验收生成 | 平均/最差1秒/p95/慢帧、`steady_growth_mb`、`has_steady_marker`、`pass` |

### 8.2 Android 主机侧验证

| 证据文件 | 状态（文档编写时） | 数值/结论（验收后回填） |
| --- | --- | --- |
| `reports/android_apk_validation.json` | ✅ 已生成（2026-12-17T09:22:23Z）：**33/33 PASS**，`device_runtime_tested=false` | `pass=true`；`apk_size_bytes=16401736`；`apk_sha256=ced5502a5ef5cbab943458dac9698003fbbcfe556a65f064d3aedaf23200cf60`；`signer_certificate_sha256=b626d27fe25323da1d8095cf7b5cf507846ee288ae03ee145283fda7e616bb96`；v2+v3；无权限；仅 arm64-v8a |
| `dist/cse-demo-android-arm64-v8a.apk` | ✅ 已由最新源码重建、打包、签名并静态校验 | 16,401,736 字节；SHA-256 与报告一致（`ced5502a…cf60`）；`lib/arm64-v8a/libmain.so` SHA-256 `d7b6cdc8…57f70`；`cse_app_android.c` 源码 SHA-256 `491c24ad…c73423` 与报告一致 |
| 真机手测（第 5.2 节 check sheet） | **未执行**（K90 未连接） | 由用户/验收人填写 |

### 8.3 开发期记录（**非验收依据**，仅用于说明短测波动/开发进展；文件可能被后续重跑覆盖）

- `reports/dev_selftest.json`：开发期自检 11/11 PASS（2026-12-17T08:22:58Z）。
- `reports/dev_mobile.json`：`--mobile-preview` 开发短测：108 帧 / 1.21 s，平均 89.36 FPS、最差 1 秒 88 FPS、p95 13.40 ms、慢帧 0、`pass=true`（warmup 1.0 s；非正式）。
- `reports/dev_bench.json`：文档编写期间被重跑并覆盖；当前磁盘版本（`started_utc 2026-12-17T09:11:01Z`，3.0 s 测量）为 216 帧、平均 71.57 FPS、最差 1 秒 71 FPS、p95 27.89 ms、慢帧 0、`checks.p95_ms=false`、`pass=false`。更早的短测快照曾全部通过（平均约 103 FPS、p95 约 12.2 ms），说明开发短测对主机负载非常敏感（该轮并非正式验收，且当时主机同时有构建/测试任务）。**这正说明为什么正式验收必须在安静主机上按固定流程多轮 + soak 进行。**
- `reports/dev_bench_frames.csv`：较早一次 252 帧 / 5 s 的逐帧记录（与当前 `dev_bench.json` 不是同一轮，不可配对）。
- 结论：以上 dev 数据**不用于**判定任何门槛；“Windows 是否达标”只看 8.1 的正式报告。

### 8.4 最终结论（验收人/lead 填写）

- Windows 正式验收：**未完成**——`acceptance_summary.json`、`benchmark_run1..3.json`、`profile.txt`、`soak_30min.json` 均未生成；开发期短测曾达标，但当前 `reports/dev_bench.json` 为受并行负载干扰的 FAIL 记录；不构成通过结论。CTest 当前 9/10（`cse_test_overlay` 待修）。
- Android：**仅主机侧**构建/打包/静态验证 **33/33 PASS**（APK SHA-256 `ced5502a…cf60` 与报告一致）；K90 真机未连接、未安装、未运行；`device_runtime_tested=false`，触屏/GLES/自检/截图/音频/性能全部待手测。
- 遗留风险/未完成项：见第 6 节与 `docs/AI_GUIDE.md` 第 14 节；最终交付时按实际结果更新。根 README 的失败复盘、第 8 节与本节为截至 2026-12-17 的当前状态快照（项目现已放弃并按失败作品归档，正式验收不再继续）。
