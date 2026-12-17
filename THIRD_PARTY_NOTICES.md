# 第三方组件与许可声明（THIRD_PARTY_NOTICES）

本文件汇总 CSE 技术演示（`D:\未来\纯cpu渲染游戏引擎`，raylib 6.x 非官方 Fork + `engine/` 薄层）所依赖的第三方软件、资源与工具，以及它们在本仓库中的许可位置。**本文件是汇总说明，不替代各组件自带的完整许可文本**；完整文本在对应源文件/许可文件中保留。

- 文档日期：2026-12-17
- 适用产物：Windows 演示 `cse_demo.exe`（`dist/windows/`、`build/.../cse_demo.exe`）、Android APK `dist/cse-demo-android-arm64-v8a.apk`、仓库内源码与资源
- 资源清单与哈希：`docs/RESOURCES.md`；`resources/README.md`

---

## 1. raylib（Fork 基线）

| 项目 | 内容 |
| --- | --- |
| 名称 | raylib（本仓库为非官方 Fork，与 raylib 作者及官方无关） |
| 上游 | <https://github.com/raysan5/raylib>（Fork 基线提交 `13c0b0b0`，2026-12-16，raylib `6.5-dev`；版本宏见 `src/raylib.h`） |
| 版权 | Copyright (c) 2013-2026 Ramon Santamaria (@raysan5) 及 raylib 贡献者 |
| 许可 | **zlib**；完整文本见根目录 [`LICENSE`](LICENSE)（原文保留未改） |
| 本仓库使用方式 | 作为 `src/` 下的静态库 `raylib` 编译；保留上游 `README_UPSTREAM.md`、`LICENSE` 与全部版权/许可声明。CSE 对其源码的修改仅 3 个文件（`CMakeLists.txt`、`src/raylib.h`、`src/platforms/rcore_desktop_win32.c`；改动说明见 `docs/ARCHITECTURE.md` 第 8 节）。按 zlib 要求：未歪曲来源、修改版已在本文件与 README 中明确标注为修改版、未移除原许可声明。 |

raylib 的 `src/` 与 `src/external/` 目录保留了完整的第三方组件集合（含 Web/GLFW/RGFW 等本 CSE 目标**未启用**的组件）。以下按“是否编译进 CSE 的 Windows/Android 产物”分类。

---

## 2. 随 raylib 编译进 CSE 产物的内置第三方

> 说明：CSE 并未直接调用其中大部分加载器的 API，但默认配置的 raylib 会编译 `rtextures.c` / `rmodels.c` / `raudio.c` / `rtext.c` 等模块，其包含的单文件库随之进入静态库并被链接进最终二进制。它们各自在文件头部/尾部附带许可声明，本仓库**未修改**这些文件。

### 2.1 Windows 与 Android 共用的组件

| 组件 | 文件（`src/external/` 或 `src/`） | 许可（以文件内声明为准） | CSE 中的实际用途 |
| --- | --- | --- | --- |
| miniaudio v0.11.26 | `miniaudio.h` | **public domain 或 MIT-0**（二选一，见文件尾） | raylib 音频设备后端（`raudio.c`）；CSE 经 `cse_audio.c` 间接使用 |
| dr_wav | `dr_wav.h` | **public domain 或 MIT-0**（二选一） | WAV 音乐/音效解码（`theme_loop.wav`、`attack.wav` 等） |
| stb_truetype v1.28 | `stb_truetype.h` | **public domain 或 MIT**（二选一，见文件尾） | CSE 直接使用：`cse_font.c` 栅格化 Noto Sans SC / ZCOOL KuaiLe |
| stb_image_write v1.18 | `stb_image_write.h` | **public domain 或 MIT**（二选一） | CSE 直接使用：`cse_image.c` 写 PNG 截图；raylib 内部亦用 |
| stb_rect_pack v1.02 | `stb_rect_pack.h` | **public domain 或 MIT** | raylib 字体图集（CSE 不走 raylib 字体，但随 lib 编译） |
| stb_image v2.32 | `stb_image.h` | **public domain 或 MIT** | raylib 图像加载（CSE 截图/纹理创建不依赖它解码外部图片） |
| stb_image_resize2 v2.50 | `stb_image_resize2.h` | **public domain 或 MIT** | raylib `ImageResize` |
| stb_perlin | `stb_perlin.h` | **public domain 或 MIT** | raylib 噪声函数 |
| qoi | `qoi.h` | **MIT**（SPDX: MIT；Copyright (c) 2021 Dominic Szablewski） | raylib QOI 加载（未使用） |
| pep | `pep.h` | **CC0**（文件头：`2026 - CC0 - FOSS forever`，作者 ENDESGA 等） | raylib PEP 图像加载（未使用） |
| rltexgpu | `rltexgpu.h` | **zlib/libpng**（Copyright (c) 2013-2026 Ramon Santamaria） | raylib GPU 纹理上传辅助（Android 纹理上传路径会经过 raylib 的 rlgl，相关代码随 `rtextures.c` 编译） |
| tinyobj_loader_c | `tinyobj_loader_c.h` | **MIT**（Copyright (c) 2016-2019 Syoyo Fujita and many contributors） | raylib OBJ 加载（未使用，随 `rmodels.c` 编译） |
| cgltf / cgltf_write | `cgltf.h` / `cgltf_write.h` | **MIT**（Copyright (c) 2019-2026 Johannes Kuhlmann；见文件尾） | raylib glTF 加载（未使用，随 `rmodels.c` 编译） |
| vox_loader | `vox_loader.h` | **MIT**（Copyright (c) 2021 Johann Nadalutti） | raylib VOX 加载（未使用） |
| m3d | `m3d.h` | **MIT 风格许可**（Copyright (C) 2020 bzt；见文件尾） | raylib M3D 加载（未使用） |
| par_shapes | `par_shapes.h` | **MIT**（Copyright (c) 2019 Philip Rideout） | raylib 程序化形状（未使用） |
| glad（GL 加载器生成物） | `glad.h` | 生成器声明：**WTFPL 或 CC0-1.0，且 Apache-2.0**（SPDX 见文件头）；含 Khronos 注册表衍生内容 | 仅上游桌面 GL 后端使用；CSE 的 Windows 软件后端与 Android ES2 路径不启用桌面 GL 3.3+ 路径（文件仍随仓库保留） |

### 2.2 Windows 专用（`PLATFORM=Win32` + `OPENGL_VERSION=Software`）

| 组件 | 文件 | 许可 | 说明 |
| --- | --- | --- | --- |
| rlsw v1.6 | `src/external/rlsw.h` | **MIT**；Copyright (c) 2025-2026 Le Juez Victor (@Bigfoot71)，reviewed by Ramon Santamaria (@raysan5)（完整 MIT 文本在文件头注释内） | raylib 的纯 CPU OpenGL 1.1 风格软件光栅器；由 `src/rlgl.h` 在 `GRAPHICS_API_OPENGL_SOFTWARE` 下编译进 raylib。**CSE 的绘制不经过 rlsw**：`SetSoftwareRendererPresenter` 钩子让 raylib 的 `SwapScreenBuffer`/`WM_PAINT` 直接调用 CSE 的 `cse_soft_present()`；但 rlsw 目标代码仍被链接在二进制中（raylib 的软件后端依赖）。 |

Windows 还静态/动态链接系统库：`gdi32`、`user32`、`winmm`、`psapi`、`advapi32`/`shell32` 等（由 raylib/Windows SDK 隐式引入）；这些是操作系统组件，不随项目再分发。

### 2.3 Android 专用

| 组件 | 文件 / 来源 | 许可 | 说明 |
| --- | --- | --- | --- |
| glad（GLES2 加载器生成物） | `src/external/glad_gles2.h` | 生成器声明：**WTFPL 或 CC0-1.0，且 Apache-2.0**；含 Khronos 头文件衍生内容（见文件头 SPDX 与注释） | raylib 的 GLES 2.0 路径（`GLAD_GLES2_IMPLEMENTATION`）；CSE 的 Android 后端通过 raylib/rlgl 使用 GLES |
| Android Native App Glue | NDK r28c：`sources/android/native_app_glue/android_native_app_glue.c/.h`（由 NDK 提供，编译进 `raylib` 静态库与 `libmain.so`；`engine/CMakeLists.txt` 加入 include 路径并链接 `-Wl,-u,ANativeActivity_onCreate`） | **Apache License 2.0**（Copyright (C) 2010 The Android Open Source Project） | 提供 `android_main`/`ANativeActivity_onCreate` 生命周期与事件循环；`libmain.so` 的入口符号依赖它。Apache-2.0 要求随分发保留版权与许可声明（见第 5 节待办）。 |
| Android 系统库 | `libGLESv2.so`、`libEGL.so`、`libOpenSLES.so`、`liblog.so`、`libandroid.so`、`libm.so`、`libdl.so` | 设备系统组件（Android/AOSP 各自许可） | 仅**动态链接**，不随 APK 打包；`libmain.so` 的 `DT_NEEDED` 记录这些库名 |

Android `classes.dex` 中只有本项目原创的 `com.cloudocean.cse.NativeLoader`（继承 `android.app.NativeActivity`，`System.loadLibrary("main")`，约 308 字节源码），不含第三方 Java 库。构建使用的 D8（R8）来自 Android SDK Build-Tools，仅作为工具，不随 APK 分发。

### 2.4 仓库中保留、但 CSE 当前产物未启用的上游组件

`src/external/` 还包含 GLFW、RGFW、dr_mp3、dr_flac、jar_xm、jar_mod、stb_vorbis、qoa、qoaplay、miniaudio 的其它模块、sdefl、sinfl、rprand、cgltf 等。它们随上游 raylib 保留，各自许可见文件头/尾；CSE 的 Windows/Android 目标未启用或未链接对应代码路径（GLFW/RGFW 仅桌面 GL 平台使用；MP3/FLAC/XM/MOD 等默认未启用）。`examples/`、`projects/`、`tools/rexm/`、`tools/rlparser/` 等上游目录及其第三方内容同样保留各自许可，不参与 CSE 构建。

---

## 3. 本项目原创资源与代码

| 对象 | 许可 / 状态 | 位置 |
| --- | --- | --- |
| 音频：`resources/audio/*.wav`（5 个） | **CC0-1.0**（原创；由 `tools/cse_generate_audio.py` 程序化合成，脚本声明输出以 CC0-1.0 发布） | 见 `docs/RESOURCES.md` 第 3 节（哈希/时长/格式） |
| 图标：`android/res/mipmap-xxxhdpi/ic_launcher.png` | **CC0-1.0**（原创；`tools/cse_generate_icon.py` 程序化绘制） | 见 `docs/RESOURCES.md` 第 4 节 |
| 场景/对话数据：`resources/data/*.json` | 本项目原创；随仓库/演示分发，未单独标注开放许可 | `docs/DATA_FORMAT.md` |
| CSE 新增代码：`engine/**`、`android/src/**`、`tools/cse_*.py`、`scripts/**` | **尚未单独声明对外许可**（见第 5 节）。根 `LICENSE` 是 raylib 上游 zlib 文本，不应自动推定覆盖全部新增代码 | `README.md`、`docs/RESOURCES.md` 第 5 节 |
| 字体：Noto Sans SC VF、ZCOOL KuaiLe | **SIL OFL 1.1**（第三方；原样分发，未修改）；许可文本与字体同目录并随 Windows 发行目录/APK assets 分发 | `resources/fonts/*.ttf`、`resources/fonts/*-OFL.txt`；`docs/RESOURCES.md` 第 2 节 |
| 文档：`README.md`、`AGENTS.md`、`docs/**`、`THIRD_PARTY_NOTICES.md`、`resources/README.md` | 本项目原创；许可未单独声明 | 本仓库 |

---

## 4. 构建/开发工具（不随 APK 分发）

| 工具 | 许可/说明 |
| --- | --- |
| Android NDK r28c（`.tools/android-ndk`） | 仅构建工具；不随 APK 分发。NDK 自带组件的许可文本在其安装目录内（`NOTICE*` 等）；其中 `android_native_app_glue` 被静态编译进 `libmain.so`，属 Apache-2.0（见 2.3）。若再分发 NDK 本体，须遵守 NDK 包内许可。 |
| Android SDK（Build-Tools 35.0.0、Platform android-35） | 仅构建工具（aapt2、d8、zipalign、apksigner）；不进 APK |
| JDK 17（Temurin） | 仅构建工具；不进 APK |
| Visual Studio 2022 Build Tools / MSVC / CMake / NMake | 仅构建工具 |
| Python 3.12 + Pillow | 音频/图标生成与 APK 打包校验；不进 APK。Pillow 仅用于开发期生成图标，其许可不约束生成的 PNG 产物。 |
| PowerShell 7 / Git | 脚本运行/版本管理 |

---

## 5. 合规缺口与待办（诚实声明）

1. **CSE 新增代码没有单独许可**：仓库根 `LICENSE` 为 raylib 上游 zlib；`engine/`、`android/src/`、`tools/`、`scripts/` 的新增代码版权与许可未声明。对外发布或接受外部贡献前，请项目所有者明确并补充（例如新增 `LICENSE-CSE` 或在 README 说明），不要默认沿用 zlib。
2. **APK 未内嵌本声明**：OFL 文本已随字体进入 APK 的 `assets/resources/fonts/`（满足 OFL 的随附要求）；但 zlib（raylib）、MIT（rlsw/stb 等）、Apache-2.0（`android_native_app_glue`）的许可/版权声明目前只在仓库根与本文件中，**未打进 APK**。若 APK 会脱离仓库单独流转/公开分发，建议将 `THIRD_PARTY_NOTICES.md` 与 `LICENSE`（以及 `android_native_app_glue` 的 Apache-2.0 文本）放入 `assets/notices/` 或应用内“关于/许可”页，并重新打包。
3. **字体下载记录未留档**：`docs/RESOURCES.md` 给出上游项目页与当前文件 SHA-256；没有保存原始下载 URL/日期记录。哈希可证明当前文件与记录一致，但不能证明下载来源。
4. **Pillow 版本未固定**：图标重生成可能跨环境不同字节；当前图标哈希为现有文件实测。
5. **`src/external` 中未被 CSE 启用的组件**：本文件未逐一复制其许可全文，仅指向源文件内声明；完整合规审查（尤其若未来启用 glTF/OBJ/MP3/FLAC 等加载器）应在启用时补充对应声明。
6. **上游版本漂移**：同步 raylib 上游后，`src/external/` 的第三方清单/版本可能变化；合并后应重新核对本文件（特别是 rlsw、miniaudio、stb_*、glad、native_app_glue）。

---

## 6. 相关文件

| 文件 | 内容 |
| --- | --- |
| `LICENSE` | raylib 上游 zlib 许可全文（Copyright 2013-2026 Ramon Santamaria） |
| `README_UPSTREAM.md` | 原版 raylib README（保留上游说明） |
| `docs/RESOURCES.md` | 字体/音频/图标/数据的来源、哈希、格式、复核命令 |
| `resources/README.md` | 资源目录内部布局与“改资源”速查 |
| `resources/fonts/NotoSansSC-OFL.txt`、`resources/fonts/ZCOOLKuaiLe-OFL.txt` | 两份字体的 SIL OFL 1.1 全文与版权行 |
| `src/external/*` 对应文件 | 各内置第三方的完整许可声明（文件头/尾） |
| `docs/ARCHITECTURE.md` 第 8 节 | raylib Fork 的具体改动 |
