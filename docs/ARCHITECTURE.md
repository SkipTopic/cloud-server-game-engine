# 架构说明（ARCHITECTURE）

本文档描述 CSE（Cloud-Software Engine）当前的**实际**架构：Windows 纯 CPU 渲染流水线、Android GLES 呈现后端、数据流、内存与缓存、线程模型、raylib Fork 的改动、构建目标与扩展点。配套阅读：`docs/AI_GUIDE.md`（如何改/扩展）、`docs/DATA_FORMAT.md`（数据与存档字段）。

- 版本：CSE `0.1.0`；基于 raylib `6.5-dev`（上游提交 `13c0b0b0` 的 Fork）
- 逻辑分辨率固定 **960×540**（`CSE_LOGICAL_WIDTH` / `CSE_LOGICAL_HEIGHT`，`engine/src/cse_demo.h`）
- 参考运行环境：Windows x64 无 GPU 云主机（2 物理核 / 4 逻辑线程 / 8 GB）；Android arm64-v8a（REDMI K90 至尊版，真机未验证）
- 写入范围提示：架构约束下，新增功能优先加“模块 + 数据 + 测试”，不要破坏下面的帧预算分层。

---

## 1. 一句话架构

> **raylib 负责窗口、输入、计时、音频和 Android 的 EGL/GLES 上下文；CSE 自己拥有 Windows 上每一帧的每一个像素。**
>
> 数据（JSON）→ `CseSceneConfig` / `CseDialogue` → `CseDemo`（初始化时烘焙背景、缓存、模型、UI）→ 每帧 `update` → `build_layers`（生成屏幕空间三角形批次 + 3 张 RGBA 叠加层）→ Windows 用自研软光栅 + GDI 呈现 / Android 用 3 张纹理 + 三角形批次走 GLES 2.0 → 屏幕；音频走 raylib/miniaudio；存档走自研 `CSESAVE1` 二进制。

当前**没有**：场景编辑器、运行时热重载、多场景管理/流式加载、GPU 渲染（Windows）、物理引擎、通用实体组件系统（ECS）、脚本语言、骨骼动画文件导入。游戏规则（HP/背包/任务/战斗判定）尚未实现，演示里的“攻击/预警区”只是表现层。

---

## 2. 平台与构建目标

```
仓库根 CMakeLists.txt（project(raylib)）
├─ add_subdirectory(src raylib)                 → 静态库 raylib.lib / libraylib.a
├─ option(BUILD_CSE_ENGINE OFF)                  → 打开后 add_subdirectory(engine)
└─ engine/CMakeLists.txt
   ├─ cse_core（STATIC，全平台）：数据/存档/数学/叠层/字体/光栅/图像/背景/网格/模型/演示/基准/平台
   ├─ Win32 且 PLATFORM=Win32：
   │   ├─ cse_win（STATIC）：cse_soft.c + cse_audio.c + cse_selftest.c
   │   └─ cse_demo.exe：cse_app_desktop.c + cse_win + cse_core + raylib + gdi32/user32/winmm/psapi
   │       └─ POST_BUILD 把 <repo>/resources 复制到可执行文件旁的 resources/
   ├─ ANDROID：
   │   └─ cse_main（SHARED，OUTPUT_NAME "main" → libmain.so）：cse_app_android.c + cse_audio.c + cse_selftest.c
   │       + cse_core + raylib；链接 log/android/EGL/GLESv2/OpenSLES/m/dl；
   │       链接选项 -Wl,-u,ANativeActivity_onCreate -Wl,--wrap=fopen；PIC ON
   └─ 若 engine/tests/CMakeLists.txt 存在则 add_subdirectory(tests)
```

| 目标 | 编译内容 | 链接 | 说明 |
| --- | --- | --- | --- |
| `raylib` | 上游 `src/*.c`；Win32 软件后端 `PLATFORM=Win32` + `OPENGL_VERSION=Software` → `GRAPHICS_API_OPENGL_SOFTWARE`；Android → `GRAPHICS_API_OPENGL_ES2` | 平台库 | CMake 选项：`-DPLATFORM=Win32 -DOPENGL_VERSION=Software -DBUILD_CSE_ENGINE=ON -DBUILD_EXAMPLES=OFF -DBUILD_SHARED_LIBS=OFF` |
| `cse_core` | `cse_common, cse_json, cse_data, cse_save, cse_math, cse_overlay, cse_font, cse_raster, cse_image, cse_backdrop, cse_mesh, cse_models, cse_demo, cse_bench, cse_platform` | 仅系统库；MSVC 下 `psapi` | MSVC：`/utf-8 /W3 /O2 /fp:fast` + Release LTO；非 MSVC：`-O2 -Wall -Wextra` |
| `cse_win` | `cse_soft.c`（Win32/GDI 呈现）、`cse_audio.c`（raylib 音频封装）、`cse_selftest.c` | `cse_core`、`raylib`、`gdi32`、`user32` | 仅 `WIN32 AND PLATFORM STREQUAL "Win32"` |
| `cse_demo.exe` | `cse_app_desktop.c`（main、CLI、桌面循环、基准） | `cse_win`、`cse_core`、`raylib`、`gdi32`、`user32`、`winmm`、`psapi` | 桌面交互/基准/自检唯一入口 |
| `cse_main` / `libmain.so` | `cse_app_android.c`（`android_main`）、`cse_audio.c`、`cse_selftest.c` | `cse_core`、`raylib`、Android 系统库 | 仅 Android；`libmain.so` 即 APK 里唯一 native 库 |
| `cse_tests`（`engine/tests/`） | 只链接 `cse_core` + 最小 `stb_image_write` 所需源，不含 raylib / cse_demo | — | 聚合目标；CTest 注册 10 个用例，见 `engine/tests/README.md` |

要点：

- CSE **没有**从源头另建一份构建系统；它作为 `engine/` 子目录挂在上游 CMake 上，用 `BUILD_CSE_ENGINE`（默认 OFF）开关，保证不启用时行为与上游一致。
- Windows 端 `cse_soft.c` 里 `#include "raylib.h"` 后用 `GetWindowHandle()` 取 `HWND`，自己建 DIB 与内存 DC；`StartDrawing`/`rlsw` 的帧缓冲完全不参与绘制（raylib 的 GLFW/OpenGL 未被使用）。
- Android 端不编译 `cse_soft.c`/`cse_app_desktop.c`；不链接 GDI。
- 详细构建命令（Windows / Android / 测试 / 验收）见 `README.md`、`docs/AI_GUIDE.md`、`docs/ANDROID.md`。

---

## 3. 渲染流水线（Windows 纯 CPU）

### 3.1 固定逻辑画布与两阶段

逻辑画布 960×540 固定（不是窗口动态尺寸）。`cse_demo_build_layers()` 只产出两类中间产物，**不做最终像素合成**：

1. `CseTriBatch batch`：屏幕空间三角形列表（`CseScreenTri`：3 顶点 `(x, y, z)` 浮点 + RGB565 颜色 + 保留字段，40 字节/个），已做完模型→骨骼蒙皮→世界→投影→背面剔除→视口外剔除。
2. 三张 960×540 的 RGBA8888 **预乘 alpha** 叠加层（`CseOverlay`，内存顺序 R,G,B,A）：
   - `decals`：角色阴影 + 地面预警区（位于角色之下）
   - `fx`：粒子与挥砍特效（每帧清空重画）
   - `foreground`：`fx` 复制后按行合成预渲染 HUD/对话框缓存 + 动态 toast/触控控件（位于角色之上）

最终呈现由 `cse_soft`（Windows）完成：

```
每帧（Windows，cse_app_desktop.c）
  cse_demo_update()           状态/输入/对话/存读档/攻击计时
  dispatch_demo_audio()       sfx 触发
  cse_audio_update()          UpdateMusicStream（音乐循环）
  cse_demo_build_layers()     batch + decals + foreground（含 fx 与 UI 行合成）
  BeginDrawing()              raylib 帧开始（几乎无工作）
    ...
  EndDrawing()                → SwapScreenBuffer() → 注入的 presenter 回调 → cse_soft_present()
  cse_soft_begin_frame(backdrop)        ① 背景副本：memcpy color←backdrop(RGB565 1MB) + memset depth=0xFF
  cse_soft_blend_overlay(decals)        ② decals 合成到 RGB565（cse_ov_composite_rgb565）
  cse_soft_draw_tris(batch)             ③ 屏幕三角形光栅：RGB565 颜色 + D16 深度（cse_raster_draw_tris）
  cse_soft_blend_overlay(foreground)    ④ foreground 合成到 RGB565
  （EndDrawing 内部）cse_soft_present() ⑤ RGB565→BGRA8888（SSE2）写入 top-down DIB → BitBlt 到窗口 DC
```

> 实际顺序：`render_demo_to_soft()` 先做 ①②③④，然后 `BeginDrawing(); EndDrawing();` 由 raylib 的 `SwapScreenBuffer()` 调 presenter 完成 ⑤。`cse_app_desktop.c` 的 `run_benchmark()` 里 `--profile` 分支把 ①–⑤ 拆开单独计时（见 6.2）。

分层顺序（下→上）：

| 层 | 载体 | 是否每帧全屏 | 说明 |
| --- | --- | --- | --- |
| 背景 | `CseBackdrop`（RGB565，静态） | 是（1 MB memcpy） | 初始化时程序化绘制：天空渐变、星云、裂隙极光、远岛、260 颗星、破碎浮空平台、岩石；不读图片 |
| decals | `CseOverlay` RGBA 预乘 | 是（`memset` 清零 + 局部绘制） | 角色阴影（烘焙 alpha 遮罩平移贴图）+ 预警区（烘焙属性缓存，逐帧按时间算 alpha/扫掠）；先于角色合成 |
| 3D 几何 | `CseTriBatch` 屏幕三角形 | 否 | 12 角色蒙皮三角形 + 7 道具动态三角形；写入 RGB565 color 与 D16 depth；**全不透明、纯色平涂、无纹理、无光照公式**（明暗在建模时按面法线和固定主光烘焙进顶点色） |
| foreground | `CseOverlay` RGBA 预乘 | 是（从 fx 整屏拷贝） | 动态粒子/挥砍 + 预渲染 UI 缓存按行合成 + 动态 toast/触控控件 |

### 3.2 背景（`engine/src/cse_backdrop.c`）

`cse_backdrop_build(backdrop, scene, camera)` 在 `cse_demo_init()` 中调用一次，输出 960×540 `uint16_t` RGB565：

- 全屏渐变 + 径向光晕 + 星云（`mix_rgb` / `smoothstep`）；
- `draw_rift_glow()`：若干条正弦极光带；
- 5 座 `draw_distant_island()` 远景浮岛；
- 260 颗星（哈希决定位置/亮度，部分带十字光晕）；
- 平台：128 个角度分箱的破碎边界（`boundary[]`）、石板网格、接缝、符文线、裂纹、岩石与垂下的岩体。所有随机量来自固定哈希（`hash_u32`/`hash_f`），**同一份数据+相机每次构建结果一致**。
- 调色板全部来自 `scene->palette`；相机 `origin_x/origin_y/scale/arena_radius` 决定构图。
- 耗时只在初始化；运行时只做 1 MB `memcpy` 到光栅颜色缓冲。修改相机/调色板/场地半径后需要重新运行（初始化自动重建）。

### 3.3 decals：阴影与预警区（`engine/src/cse_demo.c`）

初始化时烘焙、运行时只做轻量合成：

| 缓存 | 构建函数 | 结构 | 运行时函数 | 每帧工作 |
| --- | --- | --- | --- | --- |
| 角色阴影 | `bake_shadow_masks()` | `CseShadowMask{dx,dy,w,h,uint8_t *alpha}`，每个 actor 一个椭圆柔化遮罩（半径按 `kShadowRadiusByStyle[style] * scale`，约 0.45–0.60 × scale 世界单位） | `draw_shadow_mask()` | 按当前世界坐标投影取整，逐像素 `blend_direct(0x040513, alpha)` 写入 `decals`；alpha=0 跳过 |
| 预警区 | `bake_zone_caches()` | `CseZoneCache{x0,y0,w,h,danger,rgb,CseZonePixel *pixels}`，每像素存 `angleQ`(16 位量化角度)、`fill/ring/wedge/inner/halo/diamond/edgeHalf/innerMask` 八个 8 位覆盖率（12 字节/像素） | `draw_cached_telegraph()` | 由 `time` 算 `progress/pulse/urgency/sweepQ/spinQ`，对缓存像素按非零通道逐项 `blend_direct()`；危险区额外画扫掠边与虚线内环，友方区画旋转内环 |
| 两者共同 | — | — | `blend_direct()`（内联） | 直接对预乘 RGBA 叠加层做源 alpha 混合（`pd255` 快速除 255） |

- 预警区的颜色/半径/位置在烘焙时烘进像素；`period/phase` 与颜色在运行时参与 alpha 和角度计算。**修改预警区静态属性需重启进程**（无热更新）。
- 阴影只按初始位置烘焙形状；主角移动时阴影形状不变、位置随 `actor_world_position()` 投影平移；其他角色在交互模式不移动。若让 NPC 移动，阴影会自动跟随（形状不变），但**动态旋转/缩放**不会改变已烘焙的阴影尺寸。
- 缓存内存取决于预警半径与相机 scale（包围盒大小）；上限 8 个预警区。

### 3.4 屏幕三角形光栅（`engine/src/cse_raster.c`、`engine/src/cse_soft.c`）

`CseRaster`：`uint16_t *color`（RGB565，小端）、`uint16_t *depth`（D16，0=近，0xFFFF=远），另带统计 `CseRasterStats{trianglesSubmitted, trianglesRasterized, pixelsTested, pixelsInside, pixelsShaded}`。

`cse_raster_begin_frame(raster, background565)`：`color ← memcpy(background)`、`depth ← memset(0xFF)`、统计清零。

`raster_triangle()` 是固定点半空间光栅器（`cse_raster_draw_tris()` 逐三角形调用）：

1. 顶点 `(x,y,z)` 非有限值/全在视口外 → 丢弃。
2. 屏幕坐标量化到 1/16 像素（`lrintf(v*16)`，共享顶点量化一致 → 相邻三角形无缝）；叉积面积为 0 丢弃；负面积交换 v1/v2 统一为逆时针。
3. 面积过大（`> 0x7FFF0000`）直接丢弃（防 32 位边函数累加溢出）。
4. 边函数 `E_i(x,y)=A_i·x+B_i·y+C_i` 在亚像素整数坐标上递推（每行加 `dy`，每像素加 `dx`，内层只有整数加、按位或符号判断、一次深度比较）。
5. 像素中心在三角形内（`(e0|e1|e2) >= 0`）才测试深度：`zi=(zq>>16)`，`zi < depth[index]` 才写深度与颜色（**严格小于**；`begin_frame` 深度全 0xFFFF，因此深度恰为 0xFFFF 的像素不会通过）。
6. 深度平面 `z(x,y)` 由顶点 z 线性插值，转 Q32 定点后逐行/逐像素累加（`dzdx/dzdy` 限制在 ±0.3 后量化，起点裁剪到 `[0, 0.99998]`）。
7. 三角形**不接受纹理/光照/alpha**——颜色是三角形 `color` 字段（RGB565），由生成阶段按面预烘焙明暗。

**命令式填充率**：统计 `pixelsTested`（所有三角形包围盒内的像素中心测试数，含被深度拒绝的）、`pixelsInside`（边函数通过）、`pixelsShaded`（最终通过深度写入的像素）。`--profile` 会打印提交三角形数、测试/内点/着色像素及 overdraw 倍率（`pixelsShaded / 518400`）。开发期实测见 6.2。

呈现层（`cse_soft.c`）：

- `cse_soft_init()`：取 `HWND = GetWindowHandle()`；`CreateCompatibleDC`；`CreateDIBSection` 建 32bpp top-down DIB（`biHeight=-height`，`BI_RGB`，内存顺序 BGRA）；`SelectObject`；调用 `SetSoftwareRendererPresenter(soft_present_callback, soft)` 注册 CSE 专用 presenter；把光栅清成黑色后做一次转换，保证新窗口有确定帧缓冲。
- `rgb565_to_bgra_sse2()`：每轮 8 个 RGB565 像素，SSE2 拆 R5/G6/B5、复制高位到低位还原 8 位、组 BGRA、`_mm_storeu_si128`；尾部标量循环。同时用于 `cse_soft_present()` 的整屏转换（每帧 518,400 像素）。
- `cse_soft_present()`：`GetDC(hwnd)`；仅当 `IsWindowVisible(hwnd) && !IsIconic(hwnd)` 时 `BitBlt(targetDC, 0,0,960,540, memoryDC, 0,0, SRCCOPY)`；记录 `lastConvertNs/lastBlitNs/lastPresentNs`、`lastPresentOk`、`framesPresented`。不可见/最小化时返回 false（基准会判 `presentFailures` 并失败）。
- `cse_soft_save_png()`：从 DIB 的 BGRA 转 RGBA 后经 `cse_write_png_rgba()`（`stb_image_write`）写 PNG。它读取的是**最近一次 `present()` 之后的 DIB**；因此截图必须在 `EndDrawing()`（触发 present）之后调用，见 `docs/AI_GUIDE.md` 常见坑。
- `--profile` 计时与 `cse_soft_present()` 的 `last*Ns` 是两回事：`--profile` 的 `present+raylib` 包含 `BeginDrawing/EndDrawing` 与 GDI 呈现。

### 3.5 前景层与 UI 缓存（`engine/src/cse_demo.c`、`engine/src/cse_overlay.c`、`engine/src/cse_font.c`）

`cse_demo_build_layers(demo, benchmarkMode)` 的前半段产出几何，后半段产出前景：

```
cse_batch_clear(); cse_ov_clear(decals); cse_ov_clear(fx);
[geometry]  12 角色：cse_model_pose() → cse_model_emit()；7 道具：cse_prop_emit()      → batch
[shadows]   每个 actor：draw_shadow_mask()                                             → decals
[telegraphs]每个预警区：draw_cached_telegraph()                                         → decals
[particles] build_fx_particles()                                                         → fx
[slash]     build_slash_fx()（仅攻击计时 > 0 时）                                          → fx
[UI]        memcpy(foreground.pixels, fx.pixels, 960*540*4)                              → foreground
            cse_ov_composite_over_rows(uiHud[benchmark?1:0], foreground, 0..160) + (516..540)   （桌面）
            cse_ov_composite_over_rows(uiHud[benchmark?1:0], foreground, 0..100)                （移动布局）
            cse_ov_composite_over_rows(uiDialogue[nodeIndex] 或 uiReady, foreground, cardY-2 .. cardY+cardH+3)
            draw_dynamic_overlay()：toast + 触控控件（移动布局）
```

- **UI 预渲染缓存**（`bake_ui_caches()`，初始化一次）：`uiHud[0]`（交互版静态 HUD）、`uiHud[1]`（基准/自动版，右上角显示 `autoplay_label` 而不是 `stage_badge`）、`uiReady`（兜底对话）、`uiDialogue[0..nodeCount-1]`（每个节点一张完整对话框层，含说话人、正文、选项按钮和序号）。`draw_static_hud()` / `draw_dialogue_layer()` 只在烘焙时调用。
- 每帧 UI 只做整宽行带（rows）预乘 alpha 合成（`cse_ov_composite_over_rows` → `composite_over_pixels`，SSE2 一次处理 4 像素；源像素 alpha 为 0 时 4 像素整组跳过）。所以**运行时不排版、不栅格化文字、不分配内存**。
- 每帧动态层只有：toast（`toastTimer>0` 时才用字体画一次）、触控摇杆/按钮（移动布局）、粒子、挥砍线。注意粒子/触控是每帧实时矢量绘图（`cse_ov_fill_circle/draw_ring/draw_line/fill_glow/...`），是 build_layers 的主要可变成本之一。
- `build_slash_fx()` 用 `cse_ov_draw_line()` 画 3 层弧线（各 15 点）+ 地面闪光环（29 点），仅在主角挥击的 0.16–0.90 相位内出现。
- 字体（`cse_font.c`）：`stb_truetype` 直接读 TTF；两个 face：`CSE_FACE_BODY` = `NotoSansSC-VF.ttf`，`CSE_FACE_DISPLAY` = `ZCOOLKuaiLe-Regular.ttf`。每 face 2048 槽直接映射字形缓存（`CSE_GLYPH_CACHE_SIZE=2048`，键 `codepoint + px`），按需栅格化 8 位覆盖率位图，`cse_ov_blend_mask()` 以 straight RGBA 颜色 + 预乘写入叠加层；缺字回退 `?`；`\n` 换行、`\r` 忽略；`cse_fonts_draw_wrapped()` 按测量宽度贪心断行、最多 `maxLines` 行（对话框固定 2 行）。`cse_fonts_prewarm()` 在初始化时把 UI 文案、对话全部文本在多档字号（正文 11..20px；展示 13..32px 除 12 之外）预栅格化，避免运行期首次栅格化导致的慢帧。
- 叠加层像素格式：`CseOverlay::pixels` 是 `uint32_t*`，但按字节顺序 `[R,G,B,A]`（小端下等价 `0xAABBGGRR`），**预乘 alpha**：`C = S.rgb + D.rgb * (255−S.a)/255`；写入图元（`blend_bytes`/`blend_direct`）时按 `src*alpha + dst*(255-alpha)` 维护预乘不变式。`cse_ov_composite_rgb565()` 直接套用该公式：`out = src + dst*(255-a)/255`（SSE2 4 像素/轮 + 65536 项 RGB565→RGBA LUT；alpha=0 的 4 像素整组跳过）；标量尾部用 `div255`。
- 合成注意：`cse_ov_composite_over()`（SSE2）把 src 预乘像素直接加到 dst 预乘像素；`cse_ov_composite_over_rows()` 只处理 `[yStart,yEnd)` 行；`uiHud` 桌面端只合 `[0,160)` 与 `[516,540)` 两段，因为中间没有 HUD 内容（标题/按钮/徽标在顶部，底部提示一行）。改布局到这两段之外时必须同步改行带，否则不显示。

### 3.6 光栅提交：模型与道具（`engine/src/cse_mesh.c`、`engine/src/cse_models.c`）

- 模型是程序化生成的 `CseSkinnedMesh`：`CseSkinVertex`（位置 + 烘焙 RGB + `bone0/bone1/bone1Weight`），`CseTriIndex`，每面 3 个独立顶点（不做共享顶点索引复用）。9 根骨骼：`root, 1(躯干), 2(头), 3(左臂), 4(右臂), 5(左腿), 6(右腿), 7(右手/武器), 8(披风)`（`standard_pivots()` + `cse_model_pose()`）。
- `cse_model_pose()`：按 `style` + `time` + `phase` + `moveSpeed` + `attackPhase` 计算 9 个骨骼矩阵（行走摆臂/腿、待机呼吸、施法、史莱姆压扁回弹、魔像重摆、主角挥剑等；`attackPhase` 仅主角用）。每次调用重算，无缓存。
- `cse_model_emit()`：对每个面，把 3 个顶点用骨骼矩阵变换到世界空间（`CseSkinVertex` 预留了 `bone1/bone1Weight`，`cse_model_emit()` 也实现了两骨线性混合的代码路径；但**当前 12 个演示模型全部是每顶点单骨骼刚性绑定**：`mb_add_face()` 只传一个 `bone`，`bone1 = CSE_NO_BONE`、`bone1Weight = 0`，即“分件蒙皮”——头/躯干/四肢/武器/披风分别刚性跟随各自骨骼，不做权重混合）→ 背面剔除（`dot(normal, camera->viewToCamera) <= 0` 丢弃）→ `cse_camera_project` → 视口外剔除 → 写入 `batch`。**明暗在建模时烘焙**：`mb_face()` 用固定主光 `key_light()` 算 `0.64 + 0.48*ndl + 0.07*...` 乘基色，运行时只做骨骼变换和投影。
- 道具：`cse_prop_emit()` 按 `kind` 生成动态三角形（crystal：6 棱双锥 + 卫星碎片；banner：旗杆/横杆 + 5×4 网格飘动布面 + 金色纹章），逐面烘焙光照（`cse_emit_world_triangle(..., useBakedShade)`），双面/单面按面设定。
- `CseTriBatch`：初始容量 32768（约 1.31 MB），满时 `realloc` 翻倍；每帧 `cse_batch_clear()` 只把 `count` 置 0。
- 当前基准每帧约 **7,420–7,870** 个屏幕三角形（12 角色 + 7 道具，开发期 profile 量级）。

### 3.7 Android 呈现路径（`engine/src/cse_app_android.c`）

Android **不做 CPU 像素合成到屏幕**：复用同一份 `cse_demo_build_layers()` 产物，交给 GLES 2.0 显示。详见 `docs/ANDROID.md`。

```
每帧（android_main，native_app_glue 线程）
  触摸采样 → 映射到 960×540 逻辑坐标 → 构造 CseDemoInput → cse_demo_update()
  → 根据事件播放 sfx → cse_audio_update()
  → cse_demo_build_layers()（CPU：蒙皮/投影/阴影/预警区/粒子/UI 行合成）
  → android_render():
       update_view(): 渲染尺寸 → scale=min(w/960,h/540)，居中 letterbox（vx,vy,vw,vh）
       BeginDrawing(); rlDisableDepthTest/Mask/Scissor; rlDrawRenderBatchActive(); glViewport(0,0,screenW,screenH); 清色/清深度
       rlViewport(vx,vy,vw,vh); rlOrtho(0,960,540,0,0,1)
       ① 画 bgTex（整幅，RGBA8888，创建时由 backdrop RGB565 转一次）
       ② UpdateTexture(decalsTex, demo.decals.pixels); 预乘混合画 decalsTex
       ③ glDepthMask(true); 清深度；开深度测试 GL_LEQUAL；关混合；rlBegin(RL_TRIANGLES) 逐三角形 rlColor4ub + rlVertex3f(x,y,-z)；rlEnd(); rlDrawRenderBatchActive()
       ④ UpdateTexture(fgTex, demo.foreground.pixels); 预乘混合画 fgTex；rlDrawRenderBatchActive()
       ⑤ 若本帧需要截图：LoadImageFromScreen() → ExportImage(path)（必须在 EndDrawing 之前）
       EndDrawing()（交换缓冲）
       glGetError() 汇总到 g_lastGlOk
```

- 三张纹理：`bgTex`（初始化一次，`make_background_texture()` 把 RGB565 解码成 RGBA，不透明）、`decalsTex`、`fgTex`（RGBA8888 `LoadTextureFromImage`，`TEXTURE_FILTER_BILINEAR`，`TEXTURE_WRAP_CLAMP`）；两张叠加纹理每帧 `UpdateTexture` 整张上传（960×540×4 = 2.07 MB/张）。背景不更新。
- 三角形：`CseScreenTri.color` 是 RGB565，Android 端用 `cse_rgb_from_rgb565()` 还原成 8 位色给 `rlColor4ub`；深度用 `-z`（`rlOrtho(..., near=0, far=1)` 下 `z∈[0,1]` 映射到 NDC `[-1,+1]`，`-z` 使近处更小、`GL_LEQUAL` + 清深度 1.0 等价于“小 z 更近”）；不透明、关混合。
- 预乘叠加纹理用 `BeginBlendMode(BLEND_ALPHA_PREMULTIPLY)`（等价 `rlSetBlendMode(RL_BLEND_ALPHA_PREMULTIPLY)`）；全屏 quad 的 UV 是 960×540 逻辑坐标，`rlOrtho` 下与纹理 1:1。
- 逻辑画布的 letterbox：`GetRenderWidth()/GetRenderHeight()` 是实际渲染像素；`scale=min(sx,sy)`；窗口视口清成深色（`glClearColor(0.018,0.024,0.055,1)`）；触控坐标反变换 `lx=(raw.x-vx)/scale, ly=(raw.y-vy)/scale`。
- 触摸状态机：最多 10 个槽位；首次落点按区域归类（摇杆/攻击/对话/UI），按住时持续生效，消失即释放；`TOUCH_UI` 只在按下当帧发 `pointerClicked`。命中区域是**手写坐标**（摇杆中心 74,454 半径 52；攻击 884,468 半径 40；对话 884,384 半径 30），必须与 `cse_demo_compute_layout()` 的移动布局保持一致。
- 自检页（`uiMode=1`）：`cse_selftest_buttons()` 返回三个矩形（返回演示 60,474,150,40；重新自检 640,474,130,40；保存截图 782,474,130,40）；保存截图 → 下一帧渲染末尾在 `EndDrawing()` 前 `LoadImageFromScreen` 写 PNG 到 `<externalDataPath>/screenshots/selftest_<时间戳>.png`，同时写 `<externalDataPath>/reports/selftest_latest.json`。
- 返回键：`IsKeyPressed(KEY_BACK)`，在自检页先回演示，在演示页退出。
- 失败路径：三张纹理创建失败 → `cse_demo_shutdown` + `CloseWindow()`；`cse_scene_load`/`cse_dialogue_load`/`cse_demo_init` 失败 → 打日志并退出。

### 3.8 关键分辨率 / 像素格式约定（改代码前必须记牢）

| 数据 | 格式 | 备注 |
| --- | --- | --- |
| 光栅颜色 `CseRaster.color` | RGB565，`uint16_t`，小端 | 0xF800 红、0x07E0 绿、0x001F 蓝；`cse_rgb565_from_rgb` 截断高 5/6/5 位，`cse_rgb_from_rgb565` 用 `*255/31`、`*255/63` 还原（与 SSE2 的“复制高位”略有 ±1 舍入差异，属已知可接受） |
| 光栅深度 `CseRaster.depth` | D16，0 近 / 0xFFFF 远 | `begin_frame` 清 0xFF；写入 `zi < depth` 才通过 |
| 背景 `CseBackdrop.pixels` | RGB565，960×540 | 初始化一次 |
| 叠加层 `CseOverlay.pixels` | RGBA8888 **预乘**，内存顺序 R,G,B,A | 每像素 4 字节；小端 `uint32_t` 值 = `A<<24 | B<<16 | G<<8 | R`；**不是** `0xRRGGBBAA` |
| 屏幕三角形 `CseScreenTri` | 3×float(x,y,z) + RGB565 + 2B reserved | 屏幕坐标已是像素；z 是 `cse_camera_project` 的 depth |
| Windows DIB | 32bpp BGRA，top-down（`biHeight=-540`），`BI_RGB` | `cse_soft_present` 每帧 RGB565→BGRA；截图时再转 RGBA |
| PNG | 由 `cse_write_png_rgba()`（stb_image_write）写 RGBA，不透明 alpha=255 | 桌面截图读 DIB；Android 截图读 GL framebuffer（`LoadImageFromScreen`） |
| 存档 | 小端二进制，`CSESAVE1` 头 20B + 72B 载荷，CRC32 | 详见 `docs/DATA_FORMAT.md` 第 5 节 |

---

## 4. 数据流与状态

```
resources/data/demo_scene.json ──cse_json_parse_file──► CseJson DOM ──cse_scene_parse_json──► CseSceneConfig（定长结构）
resources/data/demo_dialogue.json ──cse_json_parse_file──► CseJson DOM ──cse_dialogue_parse_json──► CseDialogue（定长结构）
                                                                      （跳转名→索引解析、start 解析）
        │
        ▼ cse_demo_init(demo, &scene, &dialogue, resourcesRoot, savePath, mobileUi)
  camera = cse_camera_init(scene.camera)
  zoneCaches ← bake_zone_caches(scene, camera)      预警区像素属性缓存
  shadowMasks ← bake_shadow_masks(scene, camera)    角色阴影遮罩
  backdrop ← cse_backdrop_build(scene, camera)      静态 RGB565 背景
  fonts ← cse_fonts_init(NotoSansSC-VF.ttf, ZCOOLKuaiLe-Regular.ttf)
  models[0..actorCount) ← cse_model_build(actor)    每角色一个 CseCharacterModel
  prewarm_all_text()                                 多字号字形预热
  uiHud[0..1], uiReady, uiDialogue[0..nodeCount) ← bake_ui_caches()  整屏 UI 预渲染层
  heroIndex = 第一个 movable actor（否则 0）；hero 位置/朝向 ← actor 数据；dialogueNode ← dialogue.start
        │
        ▼ 每帧
  input（桌面轮询 / Android 触摸）→ cse_demo_update(demo, input, dt, benchmarkMode)
      更新 time/hero 位置与朝向/攻击计时/对话节点/toast；处理点击按钮/选项/对话框；处理 F5/F9 存读档；置 events
  cse_audio_update；按 events 播 sfx / 应用 flags
  cse_demo_build_layers(demo, benchmarkMode) → batch + decals + foreground
  render（桌面 CseSoft / Android GLES）
        │
        ├─ 存档：demo_save() → CseSaveData → cse_save_write() → saves/cse_demo.sav（Android: internalDataPath）
        └─ 读档：cse_save_read() → demo_load()（场景 id/坐标/节点范围校验）→ 恢复状态
```

关键状态（`CseDemo`，`engine/src/cse_demo.h`）：

| 字段 | 含义 |
| --- | --- |
| `scene`, `dialogue` | 指向调用方持有的只读配置（生命周期覆盖 demo） |
| `backdrop`, `fonts`, `models[]`, `batch`, `decals`, `foreground`, `fx`, `uiHud[]`, `uiDialogue[]`, `uiReady`, `zoneCaches[]`, `shadowMasks[]` | 初始化分配/烘焙的渲染资源 |
| `heroIndex`, `heroX/Z/YawRad`, `heroMove` | 可移动主角；`attackTimer`/`attackDuration`/`nextAutoAttack` 为攻击与自动节奏 |
| `dialogueNode` | 当前对话节点索引；`-1` 时走 `uiReady` 兜底 |
| `toast`, `toastTimer` | 提示条（存档/读档/截图/提示） |
| `saveFlags`, `volume` | 持久化设置：音乐/音效/（HUD 预留）与音量 |
| `time` | 累计秒；驱动动画、预警区、粒子、`playTimeMs`、基准自动对话轮换 |
| `lastInput`, `events` | 本帧输入快照与输出事件（`sfxAttack/sfxClick/sfxSave/sfxLoad/requestSelftest/flagsChanged`） |
| `layout` | 最近一次 `cse_demo_compute_layout()` 结果（桌面应用用 `cse_demo_update` 内部另算，移动/自检用） |
| `profileEnabled`, `profile` | `--profile` 时 `build_layers` 的分项累计纳秒 |
| `ready` | 初始化成功的守卫；`shutdown` 置 false |

**演示状态机**（当前全部逻辑在 `cse_demo_update()` 中，没有独立实体/组件系统）：

- 交互模式（`benchmarkMode=false`）：主角以 2.75 世界单位/秒在 `arena_radius−1.15` 内移动（基于相机 yaw 变换移动方向），朝向平滑跟随移动方向；攻击按 `Space/J`（触屏“挥击”按住触发一次，冷却 0.44s）；`E/Enter`/点击卡片推进对话；`1/2/3` 或点击选项选择分支；`F5` 存、`F9` 读；`F1` 或点“自检”发 `requestSelftest`；`Esc` 退出；`F12` 截图。没有 HP、伤害、冷却 UI、敌人 AI、命中判定、任务/背包。
- 基准/自动模式（`benchmarkMode=true`）：输入固定为空；`time` 驱动自动攻击（首次 0.9s，之后每 1.45s 触发一次 0.44s 挥击）；主角钉在数据初始位姿；对话卡片每 3.6s 在无选项节点间轮换。`cse_demo_state_to_json()` 可导出当前状态 JSON（供测试/调试）。
- 桌面窗口：交互模式 `SetTargetFPS(60)`；基准/自检 `SetTargetFPS(0)` 且 `SetWindowState(FLAG_WINDOW_TOPMOST)`；`SetExitKey(KEY_NULL)` 使 Esc 由应用自己处理。

---

## 5. 内存与缓存策略

### 5.1 固定分配一览（960×540）

| 资源 | 尺寸/数量 | 内存量级 | 分配时机 |
| --- | --- | --- | --- |
| 光栅颜色 + 深度 | 各 518,400 × 2 B | 各 ≈ 1.0 MB，共 ≈ 2.0 MB | `cse_raster_init`（`cse_soft_init` 内） |
| Win32 DIB | 518,400 × 4 B | ≈ 2.0 MB | `cse_soft_init` |
| 背景 `backdrop` | 518,400 × 2 B | ≈ 1.0 MB | `cse_backdrop_build` |
| 叠加层 `decals`、`foreground`、`fx` | 各 518,400 × 4 B | 各 ≈ 2.0 MB | `cse_ov_init`（demo init） |
| UI 缓存 `uiHud[2]`、`uiReady` | 3 × 2.0 MB | 已实际触页 ≈ 6.2 MB | `bake_ui_caches` |
| 对话缓存 `uiDialogue[24]` | 24 × 2.0 MB **地址空间**；实际只初始化/绘制 `nodeCount` 张（当前 6 张）→ 触页 ≈ 12.4 MB | 当前数据 ≈ 12.4 MB；满 24 节点 ≈ 49.8 MB | `bake_ui_caches` 逐个 `cse_ov_init`；未用节点仅 `calloc` 保留未触页 |
| 三角形批次 | 初始 32,768 × 40 B | ≈ 1.3 MB（通常不再增长） | `cse_batch_init` |
| 字体 TTF 文件 | NotoSansSC 17.77 MB + ZCOOLKuaiLe 1.51 MB | ≈ 19.3 MB | `cse_fonts_init` 读入内存用于 stb_truetype |
| 字形位图 | 每 face 2048 槽，按需 `calloc` | 取决于预热字数与字号（数值未逐项统计） | `prewarm_all_text` / 运行时首次使用 |
| 预警区缓存 | ≤ 8 个包围盒 × 12 B/像素 | 视半径/缩放而定（典型几十~几百 KB/个） | `bake_zone_caches` |
| 阴影遮罩 | 12 × 椭圆包围盒 × 1 B | 小（每张约几十×几十像素） | `bake_shadow_masks` |
| 模型网格 | 12 个模型，每面 3 顶点；顶点上限 65,535/模型 | 小（数百 KB 量级） | `cse_model_build` |
| 基准记录 | 每帧 8 B，`realloc` 翻倍；常规 15s 约 ~1.5k 帧；30min 约 ~18–20 万帧 → 数 MB 上限（开发机 ~100 FPS 时 30 分钟 ≈ 18 万帧 × 8 B ≈ 1.4 MB，另分析时临时分配 sorted/prefix 各同样大小） | 数 MB | `cse_bench_*` |

- 开发期 `reports/dev_bench.json` 记录的进程私有内存（PrivateUsage）：start 62.26 MB / end 62.39 MB / peak 62.39 MB（4 秒短测；**开发期快照，非正式验收**）。正式 30 分钟的内存结果见 `reports/soak_30min.json`（等待写入）。
- **设计取舍**：用“初始化烘焙 + 每帧少算”换内存和首帧成本。整屏 UI 缓存（每张 ≈ 2 MB）是主要内存开销；当前对话只有 6 个节点，24 个槽位是硬上限。扩大对话节点数会线性增加已触页内存（每节点 ≈ 2 MB），改之前先考虑内存余量（8 GB 主机上目前不紧张，但 30 分钟 soak 要求增长 ≤ 8 MB，缓存必须在初始化时一次性分配完，**不允许运行时增长**）。
- 稳态约束：主循环中不得出现随帧增长的分配（缓存、容器、字符串、对象池容量）；当前每帧唯一可能的动态分配是基准记录器扩容（第一阶段）与截图时的临时 RGBA 缓冲（测量结束后才发生）。`--profile` 的计时在测量循环内，但只累加整数纳秒，不分配。
- 进程退出：`cse_demo_shutdown()` 释放所有模型/叠加层/缓存/字体；`cse_soft_shutdown()` 取消 presenter 注册并释放 DIB/DC/光栅；`cse_audio_shutdown()` 释放声音/音乐并关闭音频设备；`CloseWindow()`。
- 失败清理：`cse_demo_init` 中途失败会调用 `cse_demo_shutdown`（对已部分初始化的字段安全）；`cse_soft_init` 各失败分支释放已建资源；`bake_*` 失败返回 false 触发错误路径。

### 5.2 性能来源（为什么快 / 成本在哪）

1. **背景、HUD、对话框、预警区属性、阴影、字形全部预计算**，每帧只做内存拷贝、行带 alpha 合成、少量直接混合。
2. **三角形批次是屏幕空间的**：CPU 端没有 GPU 顶点管线；每帧成本 = 蒙皮+投影（`build_layers` 的 geometry 项）+ 光栅（`triangles` 项）。像素只做整数边函数和一次深度比较，写入 RGB565；没有纹理采样、没有逐像素光照、没有混合（不透明）。
3. **SIMD 只用在两处**：RGB565→BGRA 转换（`rgb565_to_bgra_sse2`，SSE2）与叠加层合成（`cse_ov_composite_rgb565`、`composite_over_pixels`，SSE2）；光栅内层与矢量图元是标量。没有 AVX2/NEON 路径（Android 端只上传纹理，不做这些合成）。
4. **固定容量/无锁/单线程**，没有每帧 `malloc`、没有虚函数分发、没有字符串处理在热路径（除 toast 文本在出现时才绘制）。

---

## 6. 线程模型与计时

- **桌面**：raylib 初始化窗口后，全部逻辑（输入轮询、`cse_demo_update`、`build_layers`、光栅、叠加层合成、GDI `BitBlt`、存读档）都在**主线程**同步执行，无工作线程、无锁、无原子操作。音频混合在 raylib/miniaudio 的音频设备线程中播放；`cse_audio_update()` 每帧在主线程调 `UpdateMusicStream()` 喂流。GDI 调用（`GetDC/BitBlt/ReleaseDC`）在主线程。
- **Android**：`android_main()` 运行在 `android_native_app_glue` 创建的线程；EGL/GLES 调用、`UpdateTexture`、`LoadImageFromScreen` 都在该线程；触摸/按键事件由 glue 的 looper 传递给 raylib 的输入状态，应用通过 `GetTouchPointCount/GetTouchPosition` 轮询。音频由 raylib/miniaudio 内部线程播放（OpenSLES 等由 miniaudio 选择）。
- **计时**：`cse_time_ns()` = Windows `QueryPerformanceCounter` / POSIX `clock_gettime(CLOCK_MONOTONIC)` 转纳秒（`cse_common.c`）。`cse_bench_add_frame(recorder, wallStartNs, durationNs)` 记录**每帧开始与耗时**（`wallEnd - wallStart`，包含 update、audio、build_layers、render、present，以及循环内其它开销）。`cse_platform_utc_timestamp()` 用于报告时间戳（UTC）。
- **帧率控制**：交互桌面 `SetTargetFPS(60)`（raylib 帧限速）；基准/自检 `SetTargetFPS(0)` 完全不限速，无 sleep/VSync；Android 交互 `SetTargetFPS(60)`。基准的 `dt` 取真实帧间隔并钳制在 `[0.00005, 0.05]` 秒（交互/Android 为 `[0.0001, 0.05]`，`cse_demo_update` 内部再钳到 `[0, 0.10]`）——因此掉帧期间游戏状态不会“跳太多”。
- **无任何后台采样线程**：内存采样在主循环里每 ≥1 秒调一次 `GetProcessMemoryInfo`（基准模式）；`--profile` 的计时用主循环内 `cse_time_ns()` 夹取。

---

## 7. 模块与 API 表

头文件均在 `engine/src/`。所有公开函数 `extern "C"`、返回 `CseResult`/`bool`/值；错误信息通过 `err, errCap` 缓冲传出（`cse_set_error`）。`CSE_OK=0`，其余负值见 `cse_common.h`。

| 模块（文件） | 职责 | 主要公开 API |
| --- | --- | --- |
| `cse_common.h/.c` | 版本、错误码、错误串、时间/睡眠、日志、颜色/UTF-8 工具 | `cse_result_string`, `cse_set_error`, `cse_time_ns`, `cse_sleep_ms`, `cse_log_*`, `cse_rgb`, `cse_parse_hex_color`, `cse_rgb565_from_rgb`, `cse_rgb_from_rgb565`, `cse_rgb565_blend`, `cse_utf8_next`, `cse_utf8_encode` |
| `cse_platform.h/.c` | 平台信息、内存、UTC 时间、目录创建、文件拷贝 | `cse_platform_get_info`, `cse_platform_process_memory_mb`, `cse_platform_utc_timestamp`, `cse_platform_ensure_dir`, `cse_platform_copy_file` |
| `cse_json.h/.c` | 严格 JSON 解析/DOM | `cse_json_parse`, `cse_json_parse_file`, `cse_json_free`, `cse_json_type/is_null/bool/number/int/float/string/string_length/count/array_get/object_get` |
| `cse_data.h/.c` | 场景/对话 schema、校验、加载；硬限制宏 | `cse_scene_parse_json`, `cse_scene_load`, `cse_dialogue_parse_json`, `cse_dialogue_load`, `cse_dialogue_find_node`；`CSE_MAX_ACTORS=24`、`CSE_MAX_PROPS=32`、`CSE_MAX_TELEGRAPHS=8`、`CSE_MAX_DIALOGUE_NODES=24`、`CSE_MAX_DIALOGUE_CHOICES=3` |
| `cse_save.h/.c` | 存档结构、CRC32、原子写、严格读 | `cse_crc32`, `cse_save_defaults`, `cse_save_write`, `cse_save_read`, `cse_save_equal`；`CSE_SAVE_FORMAT_VERSION=1`、`CSE_SAVE_FLAG_*` |
| `cse_math.h/.c` | 向量/矩阵、相机投影/反投影、缩放 | `cse_v3*`, `cse_mat4_*`, `cse_camera_init`, `cse_camera_project`, `cse_camera_unproject_ground`, `cse_camera_ground_pixels_per_unit` |
| `cse_overlay.h/.c` | RGBA 预乘叠加层、矢量图元、文字 mask 混合、整屏/行带合成（SSE2 可选） | `cse_ov_init/shutdown/clear`, `cse_ov_blend_pixel`, `fill_rect/round_rect/stroke_round_rect/circle/ring/diamond/draw_line/fill_glow`, `cse_ov_blend_mask`, `cse_ov_composite_rgb565`, `cse_ov_composite_over`, `cse_ov_composite_over_rows` |
| `cse_font.h/.c` | 双 TTF 字体、字形缓存、测量、绘制、自动换行、预热 | `cse_fonts_init/shutdown`, `ascent`, `line_height`, `width`, `draw`, `draw_wrapped`, `glyph_has_pixels`, `prewarm`；`CSE_FACE_BODY/DISPLAY`、`CSE_ALIGN_*` |
| `cse_image.h/.c` | PNG 写出（stb_image_write） | `cse_write_png_rgba`, `cse_write_png_rgb565` |
| `cse_raster.h/.c` | RGB565 + D16 半空间光栅器、统计 | `cse_raster_init/shutdown`, `cse_raster_begin_frame`, `cse_raster_draw_tris`, `cse_raster_stats_reset` |
| `cse_backdrop.h/.c` | 程序化静态背景烘焙 | `cse_backdrop_build`, `cse_backdrop_shutdown` |
| `cse_mesh.h/.c` | 三角形批次、蒙皮网格、姿态、发射、道具生成 | `cse_batch_init/clear/free/push`, `cse_anim_style_from_name`, `cse_model_build/destroy/pose/emit`, `cse_prop_emit`, `cse_emit_world_triangle`；`CSE_MAX_BONES=9` |
| `cse_models.c`（无独立头文件，实现在 `cse_mesh.h` 之后） | 6 种程序化角色建模 + 9 骨骼 | 内部 `build_hero/build_mage/build_knight/build_rogue/build_slime/build_golem`、`mb_*`；对外仅 `cse_model_build()` |
| `cse_demo.h/.c` | 演示状态机、布局、缓存烘焙、层构建、导出状态 | `cse_demo_init/shutdown/update/build_layers/compute_layout/set_toast/state_to_json`；`CSE_LOGICAL_WIDTH/HEIGHT` |
| `cse_bench.h/.c` | 逐帧记录、统计、阈值判定、JSON/CSV 输出 | `cse_bench_default_thresholds`, `cse_bench_recorder_init/reset/free`, `cse_bench_add_frame`, `cse_bench_analyze`, `cse_bench_write_json`, `cse_bench_write_frames_csv`, `cse_bench_print_summary`；`CSE_BENCH_SLOW_FRAME_NS=33333333` |
| `cse_selftest.h/.c` | 11 项应用内自检、结果页绘制、JSON 输出 | `cse_selftest_run`, `cse_selftest_buttons`, `cse_selftest_draw_page`, `cse_selftest_write_json` |
| `cse_audio.h/.c` | raylib 音频封装（主题循环 + 4 音效 + 音量/开关） | `cse_audio_init/shutdown/update`, `play_attack/click/save/load/selftest`, `music_playing`, `set_volume`, `set_effects_enabled`, `apply_flags` |
| `cse_soft.h/.c`（Win32 only） | GDI 呈现、DIB、截图 | `cse_soft_init/shutdown`, `begin_frame`, `draw_tris`, `blend_overlay`, `present`, `save_png` |
| `cse_app_desktop.c`（入口） | CLI 解析、资源加载、交互/基准/自检模式循环 | `main()`；静态 `run_interactive`, `run_benchmark`, `run_selftest_cli`；选项见 README |
| `cse_app_android.c`（入口） | `android_main`：触摸、GLES 呈现、自检页、截图 | 静态 `android_render`, `android_save_screenshot`, `run_selftest_android`；`main` 实为 `android_main` 入口 |

依赖方向：`cse_common`/`cse_platform` 最底层 → `cse_json`/`cse_math` → `cse_data`/`cse_overlay`/`cse_save` → `cse_font`/`cse_raster`/`cse_image`/`cse_backdrop` → `cse_mesh` → `cse_models` → `cse_demo` → `cse_bench`/`cse_selftest`/`cse_audio`/`cse_soft` → 两个 app 入口。`cse_demo` 不依赖 raylib；`cse_audio`/`cse_soft`/`cse_selftest` 与 app 层依赖 raylib。**保持 `cse_core` 不依赖 raylib** 是测试可无窗口运行的关键。

---

## 8. raylib Fork 改动清单

上游基线：`13c0b0b0`（raylib `6.5-dev`，2026-12-16）。本 Fork 的全部源码改动只有 3 个文件 + 根 `CMakeLists.txt`（另加 README 文档与新增的 `engine/`、`resources/`、`android/`、`tools/`、`scripts/`、`docs/` 等目录）。当前改动未修改 raylib 的绘图、音频、输入实现，只加了一个“软件呈现回调”扩展点。

| 文件 | 改动 | 作用 |
| --- | --- | --- |
| `CMakeLists.txt` | 新增 `option(BUILD_CSE_ENGINE "Build the Cloud-Software Engine layer, demo, and tests" OFF)`；`if (BUILD_CSE_ENGINE) add_subdirectory(engine) endif()` | 让 CSE 作为可选子目录接入上游构建；不打开时与上游一致 |
| `src/raylib.h` | 新增声明 `RLAPI void SetSoftwareRendererPresenter(void (*present)(void *userData), void *userData);` | 暴露 CSE 专用呈现钩子（仅 Win32 软件后端有效） |
| `src/platforms/rcore_desktop_win32.c` | ① `PlatformData` 增加 `softwarePresenter` 函数指针与 `softwarePresenterUserData`；② 新增 `SetSoftwareRendererPresenter()` 存指针；③ `SwapScreenBuffer()` 在 `GRAPHICS_API_OPENGL_SOFTWARE` 分支最先检查 `platform.softwarePresenter != NULL`，有则调用并 `return`（跳过 `rlCopyFramebuffer`/GDI 拷贝）；④ `WndProc` 的 `WM_PAINT` 分支在 `softwarePresenter != NULL` 时 `BeginPaint → presenter → EndPaint`（窗口重绘/遮挡恢复由 CSE 自己贴图） | 把“最后一公里”的呈现从 raylib/rlsw 交给 CSE 的 `cse_soft_present()`（RGB565→BGRA + BitBlt）；窗口、消息循环、输入、计时、音频仍由 raylib 提供 |

- 现有 `cse_app_desktop.c` 在 `cse_soft_init()` 里注册 `soft_present_callback`，在 `cse_soft_shutdown()` 里注销为 `(NULL,NULL)`。自检/基准/交互三种模式都依赖它。
- 未改动 `src/platforms/rcore_android.c`：`--wrap=fopen` 资源重定向是上游 Android 后端已有机制，CSE 只在 `engine/CMakeLists.txt` 的 `cse_main` 链接选项里显式加上 `-Wl,-u,ANativeActivity_onCreate` 与 `-Wl,--wrap=fopen`（因为 `cse_main` 是直接链接 `raylib` 静态库的 SHARED 目标，需要确保 glue 的入口对象被拉入且本模块的 `fopen` 被包装；raylib 的 `src/CMakeLists.txt` 也对其 PUBLIC 传播 `-Wl,--wrap=fopen`）。
- Android 端 `cse_app_android.c` 通过 `extern struct android_app *GetAndroidApp(void);` 使用上游 `rcore_android.c` 导出的 `GetAndroidApp()` 来取 `activity->internalDataPath/externalDataPath/assetManager`。
- 同步上游：`git fetch upstream && git merge upstream/master`（`upstream` 指向 raysan5/raylib）。合并时重点检查上述 3 处钩子是否被上游改动影响；若 `SwapScreenBuffer`/`WM_PAINT`/raylib.h 声明变化，需重放补丁并重跑基准/自检/Android 静态验证。

---

## 9. 测试与自检架构

- **无窗口单元/集成测试**（`engine/tests/`）：只链接 `cse_core`（+ stb_image_write），不初始化 raylib 窗口/音频，可在无桌面会话的 CI 上跑。10 个 CTest 覆盖 JSON、数据校验、公共工具、存档、叠加层/字体、光栅、基准统计、网格、演示状态机与布局（详见 `engine/tests/README.md`）。
- **应用内自检**（`cse_selftest.c`）：在真实窗口 + 真实音频 + 真实渲染链路里跑 11 项：`data_scene`、`data_dialogue`、`json_parser`、`rgb565`、`raster`、`font`、`overlay`、`save`、`audio`、`frame_render`、`platform`；输出 JSON（`schema: cse.selftest.v1`）与结果页 PNG。桌面 `--selftest`（CLI，写固定报告路径并退出）与交互 `F1` 版（结果页可点“保存截图”）；Android 上通过触屏“自检”按钮进入同一结果页。
- **基准**：`--benchmark` 真实窗口、不限帧、自动演出；输出 `cse.benchmark.v1` JSON、可选逐帧 CSV、可选截图、可选 `--profile` stdout 分项。定义与口径见 `docs/ACCEPTANCE.md`。
- **APK 静态验证**：`tools/cse_android_package.py` 产出 `cse.android_apk_validation.v1` 报告（签名、ABI、资源字节、ELF、符号、依赖库、权限、manifest 等），不代表真机运行。

---

## 10. 扩展点

| 想做的事 | 推荐落点 | 约束 / 参考 |
| --- | --- | --- |
| 增删角色/道具/预警区/粒子、改配色/文案/相机 | 只改 `resources/data/*.json` | 遵守 `docs/DATA_FORMAT.md` 的类型/范围/字节上限；无需改 C |
| 换一份场景/对话 | 新建资源目录（复制 `resources/` 后替换 `data/`），桌面 `--resources DIR` | 程序固定读 `<resources>/data/demo_scene.json` 与 `demo_dialogue.json`，文件名不能改（除非改 `load_scene_bundle()` / Android `main`）；Android 固定读 APK assets 的 `resources/` |
| 新的角色外观/动作风格 | `cse_models.c` 增加 `build_xxx()`；`cse_mesh.h` 的 `CseAnimStyle` 加枚举；`cse_anim_style_from_name()` 加名字；`cse_model_build()` 加 switch；`kShadowRadiusByStyle[]` 加一项 | 顶点/面数直接进每帧几何与光栅成本；不要加纹理或逐顶点实时光照；`CSE_MAX_BONES=9` 固定 |
| 新道具类型 | `cse_mesh.c` 的 `cse_prop_emit()` 加分支与生成函数 | `props[].kind` 由 `char[20]` 约束；无碰撞/交互 |
| 改 HUD/对话框排版/新按钮 | `cse_demo_compute_layout()` + `draw_static_hud()`/`draw_dialogue_layer()`（烘焙）+ `cse_demo_update()` 指针命中 + Android 手写触控区域 + `prewarm_all_text()` | 改布局后同步：桌面行带（`cse_demo_build_layers` 的 `composite_over_rows` 范围）、Android 摇杆/按钮命中、自检页按钮；新增文字/字号要预热 |
| 新玩法状态（HP、背包、任务…） | 新 `cse_*.c` 模块或扩展 `CseDemo` 字段；在 `cse_demo_update()` 里推进，在 `build_layers` 里只读渲染 | 不要把游戏规则写进渲染/光栅层；状态若要持久化需扩展存档并升版本；先加测试 |
| 新存档字段 | `CseSaveData`/`SavePayload`、版本号、`demo_save/load`、测试、文档 | 见 `docs/DATA_FORMAT.md` 5.5；当前只接受 v1、72 字节载荷 |
| 新 C 模块 | `engine/src/cse_xxx.c/.h`；加入 `engine/CMakeLists.txt` 的 `CSE_CORE_SOURCES`（或 `cse_win`/`cse_main` 源列表）；加测试 | 步骤见 `docs/AI_GUIDE.md` 第 8 节；保持 `cse_core` 不依赖 raylib |
| 新界面/结果页 | `cse_selftest_draw_page()` 风格：用 overlay 图元 + 字体预渲染或按需绘制 | 结果页只在进入时构建/绘制；不要在每帧热路径调字体 |
| 新平台/后端 | 参考 `cse_soft.c`（自绘帧缓冲+presenter）或 `cse_app_android.c`（GLES 贴图） | Windows 端禁止引入 GPU/着色器；Android 复用 `CseDemo` 输出 |
| 改基准/验收 | `cse_bench.c`（统计）、`cse_app_desktop.c`（采样循环）、`scripts/run_windows_acceptance.ps1`（验收编排） | 改口径必须同步 `docs/ACCEPTANCE.md`、测试、报告 schema；不要放松阈值来“通过” |

---

## 11. 架构级已知限制（诚实清单）

1. **Windows 是纯软件光栅**：所有像素工作在主线程；高分辨率（>960×540）未做性能验证；无 mipmap/纹理过滤/抗锯齿（除字形/图元覆盖率外）；无半透明三角形排序；深度仅 D16。
2. **场景是单一固定画布**：不能运行时切场景、无场景图/相机移动；背景按相机参数烘焙，相机不能运行时变化。
3. **硬编码容量**：角色 ≤ 24、道具 ≤ 32、预警区 ≤ 8、对话节点 ≤ 24、选项 ≤ 3；超出需改宏并重测内存/性能。
4. **Android 路径只做过主机侧构建/打包/静态验证**（真机未连接）：GLES 呈现、触摸、截图、音频在真机上的实际行为**未验证**；详见 `docs/ANDROID.md` 与 `docs/ACCEPTANCE.md`。
5. **录音/音乐/音效仅验证“设备就绪 + 音乐流在播放”**，不验证用户实际听到的音质/音量；无声卡环境会自动降级为静音（`cse_audio_init` 返回 false，基准 `audio` 项失败）。
6. **数据/存档无热重载、无迁移框架**；`dialogueNode` 是索引，对话结构改动会使旧档语义漂移。
7. **无并发/无多线程渲染**：2 核 4 线程机器上渲染只用 1 线程；若未来并行化需处理深度缓冲竞争与叠加层顺序，当前未做。
8. **无安全边界**：本地可信 JSON/存档；存档 CRC 是完整性校验不是防篡改签名；无网络代码与权限。
9. **代码风格/架构是“薄层 + 模块函数”**，不是 ECS/插件系统；扩展玩法应新增清晰模块而不是把逻辑堆进 `cse_demo.c`。
10. **raylib 版本是 6.5-dev 的 Fork**：依赖 `SetSoftwareRendererPresenter`（本 Fork 专有）与 `GetAndroidApp()`；不能直接替换成官方 release 而不重放改动。与上游同步前先读第 8 节。
