# 资源、字体与许可（RESOURCES）

本文档列出 CSE 技术演示**实际随仓库/APK/发行目录分发**的资源、来源、哈希与许可，以及仅用于构建的工具链。第三方组件的逐项声明见根目录 `THIRD_PARTY_NOTICES.md`。所有 SHA-256 均为 2026-12-17 对仓库当前文件重新计算的结果（仓库内**没有**单独的字体下载记录文件；如需复核，按第 6 节命令重算）。

- 资源根：`resources/`（桌面端随构建复制到 `dist/windows/resources/` 与 `build/.../resources/`；Android 端整体打进 APK 的 `assets/resources/`）
- 运行期只读这些本地资源；**无网络访问、无远程字体/音频/图片下载**
- 字体与音频都是离线打包；Android APK 不申请任何权限

---

## 1. 一览表

| 资源 | 文件（相对仓库根） | 许可 | 来源 | 生成/获取方式 |
| --- | --- | --- | --- | --- |
| 正文中文可变字体 | `resources/fonts/NotoSansSC-VF.ttf`（17,772,300 B） | SIL OFL 1.1 | Google Fonts / Noto CJK 上游；OFL 文本见 `resources/fonts/NotoSansSC-OFL.txt` | 原样分发，未改动字体文件 |
| 展示中文标题字体 | `resources/fonts/ZCOOLKuaiLe-Regular.ttf`（1,514,968 B） | SIL OFL 1.1 | Google Fonts / ZCOOL KuaiLe 上游；OFL 文本见 `resources/fonts/ZCOOLKuaiLe-OFL.txt` | 原样分发，未改动字体文件 |
| 音频（5 个 WAV） | `resources/audio/theme_loop.wav` 等 | **CC0-1.0**（本项目原创） | 本仓库 `tools/cse_generate_audio.py` 程序化合成 | 运行脚本重新生成；纯数学合成，无采样、无外部素材 |
| Android 启动图标 | `android/res/mipmap-xxxhdpi/ic_launcher.png`（87,163 B，432×432） | **CC0-1.0**（本项目原创） | 本仓库 `tools/cse_generate_icon.py` 程序化绘制（Pillow） | 运行脚本重新生成 |
| 场景数据 | `resources/data/demo_scene.json`（4,905 B） | 本项目原创数据 | 手工编写 | 见 `docs/DATA_FORMAT.md` |
| 对话数据 | `resources/data/demo_dialogue.json`（1,668 B） | 本项目原创数据 | 手工编写 | 见 `docs/DATA_FORMAT.md` |
| 引擎与演示代码 | `src/`（raylib 上游）、`engine/src/`、`tools/`、`scripts/`、`android/src/` | raylib：zlib；CSE 新增代码：见第 5 节 | 本仓库；raylib 为上游 Fork | — |
| 内置第三方（raylib 内） | `src/external/*`、NDK `android_native_app_glue` | 各自许可（MIT / public domain / MIT-0 / Apache-2.0 等） | 随 raylib 上游与 Android NDK | 详见 `THIRD_PARTY_NOTICES.md` |

---

## 2. 字体（SIL Open Font License 1.1）

### 2.1 Noto Sans SC（正文）

| 项目 | 值 |
| --- | --- |
| 文件 | `resources/fonts/NotoSansSC-VF.ttf` |
| 大小 | 17,772,300 字节 |
| SHA-256 | `A3041811A78C361B1DE50F953C805E0244951C21C5BD412F7232EF0D899AF0DA` |
| 许可 | SIL Open Font License, Version 1.1；许可全文：`resources/fonts/NotoSansSC-OFL.txt`（4,388 B，SHA-256 `1C05C68C34F9708415AADA51F17E1B0092D2CEA709BF4A94CD38114F9E73D7D9`） |
| 版权行（OFL 文件首行） | `Copyright 2014-2021 Adobe (http://www.adobe.com/), with Reserved Font Name 'Source'` |
| 上游来源 | Google Fonts — Noto Sans SC：<https://fonts.google.com/noto/specimen/Noto+Sans+SC> ；notofonts/noto-cjk：<https://github.com/notofonts/noto-cjk> |
| 用途 | `CSE_FACE_BODY`：HUD 正文、对话正文、按钮、自检页说明；由 `stb_truetype` 栅格化 |
| 修改情况 | **未修改**；仅原样复制进 `resources/fonts/`、Windows 发行目录与 APK assets |

说明：该文件是可变字重 TTF（文件名 `-VF`）；CSE 的 `stb_truetype` 使用默认实例（不切换字重轴），只用到其默认字形轮廓。OFL 文本中的 “Reserved Font Name 'Source'” 约束的是修改后版本的命名；本项目未修改/未重命名字体文件本身，仅随附原始 OFL 文本分发。

### 2.2 ZCOOL KuaiLe（展示/标题）

| 项目 | 值 |
| --- | --- |
| 文件 | `resources/fonts/ZCOOLKuaiLe-Regular.ttf` |
| 大小 | 1,514,968 字节 |
| SHA-256 | `812A6FC1FE54B6D73A419245C32DFEBA8AA33104D5BE90D1CF6AF082007CB71D` |
| 许可 | SIL Open Font License, Version 1.1；许可全文：`resources/fonts/ZCOOLKuaiLe-OFL.txt`（4,398 B，SHA-256 `538078469839B4A2E7AD22BEF4EBE41681A4E53749BB2A072144024F1D6D703D`） |
| 版权行（OFL 文件首行） | `Copyright 2018 The ZCOOL KuaiLe Project Authors (https://github.com/googlefonts/zcool-kuaile)` |
| 上游来源 | Google Fonts — ZCOOL KuaiLe：<https://fonts.google.com/specimen/ZCOOL+KuaiLe> ；googlefonts/zcool-kuaile：<https://github.com/googlefonts/zcool-kuaile> |
| 用途 | `CSE_FACE_DISPLAY`：标题、目标标题、说话人、按钮文字、自检页标题等展示文字 |
| 修改情况 | **未修改**；原样分发 |

### 2.3 OFL 合规要点（当前做法）

- 两份 OFL 1.1 全文分别与字体放在同一目录（`resources/fonts/`）；Windows 构建会整目录复制到 `dist/windows/resources/fonts/`（以及 `build/windows/.../resources/fonts/`），Android 打包会把整个 `resources/` 复制到 APK 的 `assets/resources/fonts/`，因此**字体与许可文本始终随行**。
- 字体文件本身未改名、未修改；未使用保留字体名发布修改版。
- 不以字体本身单独售卖；随软件/APK 一并分发。
- 若后续替换字体或裁剪子集（例如只保留演示用字），属于修改字体：需保留 OFL 文本、遵守 Reserved Font Name、在文档里记录改动与新的哈希，并重新验证中文字形覆盖（自检的 `font` 项与 `docs/AI_GUIDE.md` 的“换字体/裁剪”提示）。

---

## 3. 原创音频（CC0-1.0）

全部音频由 `tools/cse_generate_audio.py` 用 Python 标准库纯数学合成（正弦/三角波、确定性噪声、包络），**不含任何采样或第三方素材**。脚本注释明确声明输出 WAV 为原创作品、以 **CC0-1.0** 发布（放弃著作权，进入公有领域）。

| 文件 | 时长 | 格式 | 大小（字节） | SHA-256 | 用途 |
| --- | ---: | --- | ---: | --- | --- |
| `resources/audio/theme_loop.wav` | 24.00 s | 32 kHz 单声道 16-bit PCM WAV | 1,536,044 | `5169004638DC6DC6777CCE0E1F43ED52F5584743717AB3E324B1736C99368891` | 主题循环音乐（`LoadMusicStream`，`looping=true`，`UpdateMusicStream` 每帧续流） |
| `resources/audio/attack.wav` | 0.26 s | 同上 | 16,684 | `5CAC6C07177E630ECDCCAF8CFADA4218B93D6B1FB3D6264333ED8548259AA210` | 主角挥击音效 |
| `resources/audio/ui_click.wav` | 0.12 s | 同上 | 7,724 | `B802E8BE38406B82CAE648797385024DFD3A3F20150D4928C4D21E4E67625CCE` | 对话推进/选项/自检请求点击音效 |
| `resources/audio/save.wav` | 0.55 s | 同上 | 35,244 | `9F597509AF8812F90F260D8F360B829339EC4AD6C74350B466185799926EF95D` | 存档、读档、截图成功的提示音（读档复用同一文件） |
| `resources/audio/selftest.wav` | 0.70 s | 同上 | 44,844 | `D0BA48A1E43AD4432A6B16535F28638E34529F4663CDF0B9C81A0296369BE00B` | 自检开始时播放 |

- 脚本内随机种子固定（主题空气层 `random.Random(20261217)`、挥击噪声 `random.Random(4242)`），合成公式确定；预期可复现。**本次文档没有重跑生成器覆盖现有文件**；哈希为当前磁盘文件实测。
- 重新生成：`python tools\cse_generate_audio.py`（会覆盖 `resources/audio/` 下 5 个文件；需要 Python 3；无第三方依赖）。重生成后请重算哈希并更新本表，再跑一次自检确认音频仍能加载。
- 运行期使用（`engine/src/cse_audio.c`）：音乐音量 = `demo->volume * musicGain`（默认 0.55）；音效音量 = `0.62 * sfxGain`；`flags` 的 bit0/bit1 分别控制音乐与音效开关。`theme_loop.wav` 被当作流式 `Music` 加载，其余为 `Sound`。
- 音频文件也随 APK assets 分发（CC0 无署名义务；本表即为来源记录）。

---

## 4. 原创图标（CC0-1.0）与数据

| 资源 | 详情 |
| --- | --- |
| `android/res/mipmap-xxxhdpi/ic_launcher.png` | 432×432 RGB PNG，87,163 字节；SHA-256 `07090B7F44EE1A5A5AAF47C438775D182092A363BE6E89504C99341D15C1D8A4`；由 `tools/cse_generate_icon.py` 程序化绘制（深空渐变 + 裂隙晶体 + 金辉 + 光环），Pillow 生成。脚本声明原创、**CC0-1.0**。仅用于 Android 启动图标（`android:icon="@mipmap/ic_launcher"`）。 |
| 重新生成 | `python tools\cse_generate_icon.py`（依赖 Pillow；覆盖同一路径）。不同 Pillow/图像库版本下 LANCZOS 重采样与 PNG 压缩结果可能不逐字节一致；重生成后重算哈希并重打包。当前文件哈希为现有文件实测。 |
| `resources/data/demo_scene.json` / `demo_dialogue.json` | 本项目原创数据（文案为技术演示内容，角色名“观测员 · 岚”等为演示原创；《破裂的世界》为项目方的游戏设定，演示未使用其正式剧情/资产）。字段与许可见 `docs/DATA_FORMAT.md`。 |

---

## 5. 代码与上游许可

| 对象 | 许可 / 状态 | 说明 |
| --- | --- | --- |
| raylib 6.x（Fork 基线） | **zlib**；全文见根 `LICENSE`（`Copyright (c) 2013-2026 Ramon Santamaria (@raysan5)`） | 本仓库为非官方 Fork；原版 README 保留为 `README_UPSTREAM.md`。Fork 改动见 `docs/ARCHITECTURE.md` 第 8 节（`CMakeLists.txt`、`src/raylib.h`、`src/platforms/rcore_desktop_win32.c`）。按 zlib 要求：不得歪曲来源、修改版需明确标注、保留许可声明。本仓库保留原 LICENSE 与版权声明，并在 README/THIRD_PARTY_NOTICES 中标明 Fork 与改动文件。 |
| raylib 内置第三方 | 各自许可（MIT / public domain / MIT-0 / Apache-2.0 / zlib 等） | 见 `THIRD_PARTY_NOTICES.md` 与 `src/external/*` 文件内声明。 |
| CSE 新增代码（`engine/`、`android/src/`、`tools/`、`scripts/`、`docs/` 等） | **尚未单独声明对外许可** | 根 `LICENSE` 是 raylib 上游的 zlib 文本；CSE 薄层与脚本目前没有单独的版权/许可文件。对外分发或接受外部贡献前，请由项目所有者明确 CSE 新增代码的许可与版权归属，并在 `THIRD_PARTY_NOTICES.md`/`README` 更新。不要擅自假定为 zlib 或 MIT。 |
| Android 系统库（EGL、GLESv2、OpenSLES、log、android、m、dl） | 平台系统组件，不随 APK 打包（仅动态链接到设备系统库） | APK 只包含 `libmain.so`；不打包 NDK 运行时共享库。 |

---

## 6. 复核命令

在仓库根执行：

```powershell
# 字体 / OFL / 音频 / 图标的 SHA-256 与大小
Get-FileHash resources\fonts\*,resources\audio\*,android\res\mipmap-xxxhdpi\ic_launcher.png -Algorithm SHA256 |
    Select-Object @{n='File';e={Resolve-Path -Relative $_.Path}}, Hash | Format-Table -AutoSize
Get-ChildItem resources\fonts,resources\audio,resources\data -File |
    Select-Object @{n='File';e={Resolve-Path -Relative $_.FullName}}, Length | Format-Table -AutoSize

# 许可文本首行（核对版权方）
Get-Content resources\fonts\NotoSansSC-OFL.txt -TotalCount 4
Get-Content resources\fonts\ZCOOLKuaiLe-OFL.txt -TotalCount 4

# 音频格式（Python 标准库；应输出 1 声道 / 2 字节 / 32000 Hz / 帧数）
python -c "import wave,glob; [print(f, (w:=wave.open(f)).getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()) for f in glob.glob('resources/audio/*.wav')]"
```

APK 内的资源字节是否与仓库一致由 `tools/cse_android_package.py` 的 `asset_bytes_match` 检查项校验（见 `reports/android_apk_validation.json`）。

---

## 7. 仅用于构建/生成、不随 APK 分发的工具

| 工具 | 版本/位置（本机） | 用途 | 许可/分发说明 |
| --- | --- | --- | --- |
| Android NDK | r28c（`28.2.13676358`），`.tools/android-ndk`；下载缓存 `.tools/downloads/android-ndk-r28c-windows.zip`（748,118,221 B，SHA-256 `6BEC98AC2354D8A919760889A1A41D020132E5E8CFA1B1FE51610A72C36A466B`，本次实测） | 编译 `libmain.so`、打包验证用的 llvm-nm/llvm-readelf | **仅构建工具，不随 APK 分发**（NDK 内含 `native_app_glue` 源码被静态编译进 `libmain.so`，属 Apache-2.0，见 `THIRD_PARTY_NOTICES.md`；NDK 其余工具链/许可文件不进 APK）。若再分发 NDK 本体，须遵守 NDK 包内各自许可。 |
| Android SDK Platform | `C:\Android\android-sdk`，Build-Tools `35.0.0`，Platform `android-35` | aapt2/aapt、d8、zipalign、apksigner、android.jar | 仅构建工具；不进 APK |
| JDK | Temurin 17.0.20.1（`C:\Android\jdk-17`） | javac/java 运行 d8、apksigner、keytool | 仅构建工具；不进 APK |
| Visual Studio 2022 Build Tools | 17.14.60.43110（MSVC + CMake 3.31.6-msvc6 + NMake + vcvars64） | Windows 构建；Android 构建也用其 CMake/NMake 驱动 NDK 交叉编译 | 仅构建工具 |
| Python | 3.12.9（`C:\tools\Python312`） | 生成音频/图标；`tools/cse_android_package.py` 打包；验证脚本 | 仅构建/开发工具；不进 APK（APK 内无 Python） |
| Pillow（Python 包） | 仅 `cse_generate_icon.py` 需要 | 绘制启动图标 | 仅开发工具；当前未在仓库内固定版本/哈希，重生成前请记录环境 |
| CMake / NMake | 由 VS Build Tools 提供 | 构建 | 仅构建工具 |
| Git / PowerShell 7（`pwsh`） | 开发环境 | 版本管理/脚本执行 | 仅开发工具 |

> APK 中**没有** NDK、Python、JDK、SDK 工具、测试代码、`engine/tests`、`reports/`、`docs/` 或 keystore；只有 `classes.dex`（`NativeLoader`）、`lib/arm64-v8a/libmain.so`、`AndroidManifest.xml`、`resources.arsc`、图标与 `assets/resources/`（字体+OFL、音频、数据）。

---

## 8. 已知缺口 / 待办

1. **CSE 新增代码的许可未单独声明**：对外发布前需项目所有者决定（见第 5 节）。
2. **APK 内未附 `THIRD_PARTY_NOTICES.md` 文本**：OFL 文本已随字体进入 assets；raylib（zlib）与内置第三方（含 Apache-2.0 的 `android_native_app_glue`）的声明目前只在仓库根文件里。若公开发布 APK，建议把本文件与 `THIRD_PARTY_NOTICES.md` 一并放入 `assets/` 或应用内“关于”页；zlib 要求在“文档或随附材料”中致谢，当前 README/本文件满足仓库分发，但 APK 单独流转时缺少随附声明。
3. **字体下载原始 URL 未在仓库中留档**：本文件给出上游项目页；若需要严格溯源，请补充下载记录（日期、URL、HTTP 元数据）并与第 2 节哈希对应。当前哈希可证明文件未被改动。
4. **Pillow 版本未固定**：图标重生成可能跨环境不同字节；如需可复现构建，请固定 Pillow 版本或直接以现有图标为唯一来源，不重跑脚本。
5. **音频重生成未在本次验收流程中自动执行**：若改 `cse_generate_audio.py`，需手动重生成、更新哈希并重打 APK。
