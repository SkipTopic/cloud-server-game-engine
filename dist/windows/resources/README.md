# resources/ — 运行期资源目录

本目录是 CSE 技术演示的**全部运行期资源**。运行时只从本地读取，不联网。许可、来源、完整哈希与复核命令见 [`docs/RESOURCES.md`](../docs/RESOURCES.md) 与 [`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md)。

## 目录布局

```
resources/
├─ data/
│  ├─ demo_scene.json       场景：相机/调色板/UI 文案/12 角色/7 道具/4 预警区/96 粒子
│  └─ demo_dialogue.json    分支对话：6 节点、1 个分支点（howto）
├─ fonts/
│  ├─ NotoSansSC-VF.ttf         正文可变字体（SIL OFL 1.1，17,772,300 B）
│  ├─ NotoSansSC-OFL.txt        对应 OFL 全文（必须与字体一起分发）
│  ├─ ZCOOLKuaiLe-Regular.ttf   展示/标题字体（SIL OFL 1.1，1,514,968 B）
│  └─ ZCOOLKuaiLe-OFL.txt       对应 OFL 全文
└─ audio/                    全部由 tools/cse_generate_audio.py 合成（CC0-1.0，32 kHz 单声道 16-bit）
   ├─ theme_loop.wav         24.00 s 主题循环
   ├─ attack.wav             0.26 s 挥击
   ├─ ui_click.wav           0.12 s 点击
   ├─ save.wav               0.55 s 存档/读档/截图
   └─ selftest.wav           0.70 s 自检提示
```

- 根目录只有这三个子目录；**任何放进本目录的文件都会被复制进 `dist/windows/resources/` 并打进 APK 的 `assets/resources/`**（`tools/cse_android_package.py` 会对所有文件做逐字节哈希比对），不要放临时文件、备份、大文件或未授权素材。
- 桌面构建（`engine/CMakeLists.txt` 的 POST_BUILD）与 Android 打包都会整目录复制 `resources/`。`--resources DIR` 可以指向另一个目录，但该目录必须同样包含 `data/`、`fonts/`、`audio/` 三个子目录且文件名一致。

## 程序实际读取的固定文件名（不要改）

| 用途 | 相对 `resources/` 的路径 | 读取位置 |
| --- | --- | --- |
| 场景数据 | `data/demo_scene.json` | `cse_app_desktop.c` `load_scene_bundle()`；`cse_app_android.c` `main()` |
| 对话数据 | `data/demo_dialogue.json` | 同上 |
| 正文字体 | `fonts/NotoSansSC-VF.ttf` | `cse_demo_init()` → `cse_fonts_init()` |
| 标题字体 | `fonts/ZCOOLKuaiLe-Regular.ttf` | 同上 |
| 主题音乐 | `audio/theme_loop.wav` | `cse_audio_init()`（`LoadMusicStream`，循环播放） |
| 挥击音效 | `audio/attack.wav` | `cse_audio_init()` → `cse_audio_play_attack()` |
| 点击音效 | `audio/ui_click.wav` | `cse_audio_init()` → `cse_audio_play_click()` |
| 存/读档提示音 | `audio/save.wav` | `cse_audio_init()`（存档、读档、截图成功共用） |
| 自检提示音 | `audio/selftest.wav` | `cse_audio_init()` → `cse_audio_play_selftest()` |

- **字体缺失** → `cse_demo_init()` 失败，程序退出码 2（桌面）；Android 打日志后退出。两份 TTF 都不能少。
- **音频缺失** → `cse_audio_init()` 返回失败/`audioReady=false`：交互模式静音继续；基准报告 `audio` 项为 false、整体不通过；自检 `audio` 项失败。可把音频当作“性能验收的硬依赖”对待。
- `*-OFL.txt` 不参与程序逻辑，但**必须随字体保留**（OFL 合规要求；Android 静态验证的 `required_entries` 明确要求它们在 APK 中）。

## 改数据（不改代码）

1. 只改 `data/demo_scene.json` / `data/demo_dialogue.json`；字段、范围、默认值、字节上限见 [`docs/DATA_FORMAT.md`](../docs/DATA_FORMAT.md)。
2. 特别注意：`ui` 的 12 个字段全部必需（包括画面上暂不显示的 `hint_mobile`、`interactive_label`）；字符串上限按 **UTF-8 字节** 算（汉字 3 字节）；未知字段会被静默忽略，拼错字段名不会报错。
3. 改完的最短验证：
   ```powershell
   ctest --test-dir build\tests -C Release --output-on-failure -R cse_test_data
   .\build\engine\engine\Release\cse_demo.exe --selftest --report reports\selftest.json --screenshot reports\selftest.png
   ```
   （`build/engine/...` 是现有开发构建目录；用 `scripts/build_windows.ps1` 重建的产物在 `dist\windows\cse_demo.exe`。正式验收入口是 `scripts\run_windows_acceptance.ps1`。）
4. 想保留原演示并试验新数据：把本目录整体复制到别处（例如 `build\myresources\`），改副本，然后 `cse_demo.exe --resources <副本路径>`；不要直接改坏 `resources/` 后再忘记恢复。
5. 改角色/道具/对话数量后，重新看一遍性能：12 角色 + 7 道具是当前基准的测量负载；加内容会同时增加几何、光栅与 UI 缓存内存（对话每多一个节点 ≈ 2 MB 已触页内存）。见 `docs/AI_GUIDE.md` 第 9 节。

## 字体与图标

- 两份字体为原样分发的开源字体（OFL 1.1），**未改名、未修改**；OFL 文本与字体同目录、一起打包。若替换字体或做子集裁剪，请更新 `docs/RESOURCES.md` 的哈希/来源并重跑自检（`font` 项）与 Android 资源校验。当前字体总大小约 19.3 MB，字体文件会被整体读入内存（`cse_font.c`），换更大的字体会直接抬高内存基线与 APK 体积。
- Android 启动图标不在本目录：`android/res/mipmap-xxxhdpi/ic_launcher.png`（`tools/cse_generate_icon.py`，CC0-1.0）。

## 音频重新生成

```powershell
python tools\cse_generate_audio.py     # 覆盖 resources/audio/ 下 5 个 WAV（纯标准库，固定随机种子）
```

重生成后：重算 SHA-256 并更新 `docs/RESOURCES.md` 第 3 节；重跑自检/基准确认音频加载与音乐循环正常；重新执行 Android 打包（APK 的 `asset_bytes_match` 要求 APK 内资源与仓库逐字节一致，旧 APK 会因此校验失败）。

## 哈希速查（2026-12-17 实测，SHA-256）

| 文件 | SHA-256 |
| --- | --- |
| `fonts/NotoSansSC-VF.ttf` | `A3041811A78C361B1DE50F953C805E0244951C21C5BD412F7232EF0D899AF0DA` |
| `fonts/ZCOOLKuaiLe-Regular.ttf` | `812A6FC1FE54B6D73A419245C32DFEBA8AA33104D5BE90D1CF6AF082007CB71D` |
| `fonts/NotoSansSC-OFL.txt` | `1C05C68C34F9708415AADA51F17E1B0092D2CEA709BF4A94CD38114F9E73D7D9` |
| `fonts/ZCOOLKuaiLe-OFL.txt` | `538078469839B4A2E7AD22BEF4EBE41681A4E53749BB2A072144024F1D6D703D` |
| `audio/theme_loop.wav` | `5169004638DC6DC6777CCE0E1F43ED52F5584743717AB3E324B1736C99368891` |
| `audio/attack.wav` | `5CAC6C07177E630ECDCCAF8CFADA4218B93D6B1FB3D6264333ED8548259AA210` |
| `audio/ui_click.wav` | `B802E8BE38406B82CAE648797385024DFD3A3F20150D4928C4D21E4E67625CCE` |
| `audio/save.wav` | `9F597509AF8812F90F260D8F360B829339EC4AD6C74350B466185799926EF95D` |
| `audio/selftest.wav` | `D0BA48A1E43AD4432A6B16535F28638E34529F4663CDF0B9C81A0296369BE00B` |

复核：`Get-FileHash resources\fonts\*,resources\audio\* -Algorithm SHA256`。更完整的许可说明见 [`docs/RESOURCES.md`](../docs/RESOURCES.md)。
