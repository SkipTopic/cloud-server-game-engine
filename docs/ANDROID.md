# Android 构建、打包与真机交接（ANDROID）

本文档说明 CSE 技术演示 Android 版（**仅 arm64-v8a、GLES 2.0、调试签名离线 APK**）的构建依赖、ASCII staging 原理、脚本用法、APK 包结构、签名与更新、外部截图/报告路径，以及**尚未执行的真机验证清单**。

- 适用产物：`dist/cse-demo-android-arm64-v8a.apk`；验证报告：`reports/android_apk_validation.json`
- 目标机：REDMI K90 至尊版（K90 Ultra，arm64，Android）；**真机未连接、APK 从未在真机/模拟器上运行**
- 当前结论：**仅主机侧构建 + 打包 + 静态验证**；`device_runtime_tested=false`。安装、触屏、自检、截图、音频、性能全部待用户真机手测（check sheet 见 `docs/ACCEPTANCE.md` 5.2）。
- 适用范围：只交付 Android arm64-v8a；**不做** 32 位 armeabi-v7a、不做 x86/x86_64 模拟器包、不做 iOS；不承诺真机性能。

---

## 1. 构建依赖（本机实测版本）

| 依赖 | 版本 / 位置 | 用途 |
| --- | --- | --- |
| Android NDK | **r28c**（`28.2.13676358`），仓库内 `.tools/android-ndk`；下载缓存 `.tools/downloads/android-ndk-r28c-windows.zip`（748,118,221 B；SHA-256 `6BEC98AC2354D8A919760889A1A41D020132E5E8CFA1B1FE51610A72C36A466B`） | NDK r28c CMake toolchain（clang 交叉编译 `libmain.so` + `android_native_app_glue`）、`llvm-nm`/`llvm-readelf` 静态校验 |
| Android SDK | `C:\Android\android-sdk`（或 `$env:ANDROID_HOME`）；Build-Tools **35.0.0**；Platform **android-35** | aapt2/aapt、`android.jar`、d8、zipalign、apksigner；原生编译 API 固定 `android-29` |
| JDK | Temurin **17.0.20.1**，`C:\Android\jdk-17`（或 `$env:JAVA_HOME`） | javac、java（d8/apksigner）、keytool |
| Visual Studio 2022 Build Tools | 17.14.60.43110；含 MSVC x64、CMake **3.31.6-msvc6**、NMake、`vcvars64.bat` | 提供 CMake/NMake 来驱动 NDK 工具链交叉编译（build_android.ps1 通过 `vswhere` 定位） |
| Python | 3.12.9（`python` 在 PATH） | 运行 `tools/cse_android_package.py`；自动下载/解压 NDK（urllib/zipfile） |
| PowerShell | Windows PowerShell 5.1 或 PowerShell 7（`pwsh`） | 运行 `scripts/build_android.ps1`（脚本 `#requires -Version 5.1`） |

- NDK 缺失时脚本会用 Python `urllib` 从官方地址下载：<https://dl.google.com/android/repository/android-ndk-r28c-windows.zip> 到 `.tools/downloads/` 并解压到 `.tools/android-ndk`（约 750 MB，耗时取决于网络；已有下载缓存会复用，已有不完整 NDK 目录会报错而不是覆盖）。
- 这些工具**都不随 APK 分发**（仅 `android_native_app_glue` 源码静态编译进 `libmain.so`，Apache-2.0，见 `THIRD_PARTY_NOTICES.md`）。Pillow 仅用于生成图标（`tools/cse_generate_icon.py`），构建 APK 不需要。
- 本机为什么必须 staging：仓库路径 `D:\未来\纯cpu渲染游戏引擎` 含中文，NDK 工具链/CMake/NMake 在非 ASCII 路径下会挂起或失败（不是代码问题）。脚本把源码与 NDK 镜像到 ASCII 临时目录再构建，见第 3 节。

---

## 2. 一键构建命令

```powershell
# 仓库根。完整清理重建（清理 staging 内 build/apkwork/out/logs，保留 NDK/源码镜像/keystore）→ 编译 → 打包 → 签名 → 静态校验
pwsh -File scripts\build_android.ps1 -Clean

# 仅重新打包/验证（复用 staging 已编译的 libmain.so；若源码比库新，打包器会以陈旧库原因拒绝）
pwsh -File scripts\build_android.ps1 -SkipBuild

# Windows PowerShell 5.1 亦可（脚本头 #requires -Version 5.1）
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_android.ps1 -Clean
```

脚本参数（`scripts/build_android.ps1` 头部帮助为准）：

| 参数 | 默认 | 说明 |
| --- | --- | --- |
| `-Clean` | 关 | 只清理 staging 内的 `build`、`apkwork`、`out`、`logs`（不删源码/NDK 镜像、不删 keystore、不删 `%TEMP%\cse-android` 整个目录） |
| `-SkipBuild` | 关 | 复用已构建的 staging `build\engine\libmain.so`，仅刷新源码镜像 + 重新打包验证；`libmain.so` 不存在会报错 |
| `-StagingRoot` | `%TEMP%\cse-android` | ASCII staging 根目录；**必须是 ASCII**（否则脚本直接拒绝）；建议放在系统临时目录或 `C:\cse-android` |
| `-NdkPath` | `<repo>\.tools\android-ndk` | 自定义 NDK 根目录；默认缺失时自动下载 r28c |
| `-SdkPath` | `$env:ANDROID_HOME`，否则 `C:\Android\android-sdk` | Android SDK 根 |
| `-JdkPath` | `$env:JAVA_HOME`，否则 `C:\Android\jdk-17` | JDK 17 根 |
| `-BuildToolsVersion` | `35.0.0` | Build-Tools 版本（需含 aapt2/aapt/zipalign/lib/apksigner.jar/lib/d8.jar） |
| `-Platform` | `android-35` | `android.jar` 平台（aapt2/javac）；NDK 原生编译 API 固定 `android-29`（= minSdk） |
| `-KeystorePath` | `build\android-signing\debug.keystore` | 持久 debug keystore；缺失时用 keytool 生成（见第 5 节） |
| `-ApkOutput` | `dist\cse-demo-android-arm64-v8a.apk` | 最终 APK（先输出到 staging `out\`，校验后拷回） |
| `-ReportOutput` | `reports\android_apk_validation.json` | 静态验证报告 |

**产物与日志**

| 路径 | 内容 |
| --- | --- |
| `dist\cse-demo-android-arm64-v8a.apk` | 最终调试签名 APK（唯一固定路径；不另起别名） |
| `reports\android_apk_validation.json` | 验证报告（`cse.android_apk_validation.v1`）；`apk_sha256` 与 APK 实测一致；`device_runtime_tested=false` |
| `build\android-signing\logs\build_android.log` | 整个脚本的 transcript（主日志） |
| `build\android-signing\debug.keystore` | 持久 debug 签名身份（**不要删/不要提交公开仓库**；建议另备份） |
| `%TEMP%\cse-android\logs\`（默认 staging） | `cmake_configure.log`、`cmake_build.log`、`package.log`、`capture_vcvars.cmd` 等分步日志 |
| `%TEMP%\cse-android\build\engine\libmain.so` | 交叉编译产物（staging 内） |
| `%TEMP%\cse-android\{src,android-ndk-r28c,apkwork,out}` | 源码镜像、NDK 镜像、打包工作目录、staging 输出 |

脚本成功结束时打印：APK 大小/SHA-256、报告检查数（`passed_checks/total_checks`）、`libmain.so` SHA-256、`cse_app_android.c` SHA-256、签名证书 SHA-256、keystore 路径/alias、签名方案（v2/v3/v1）、`device_runtime_tested=false` 提示、分步日志路径。失败时打印 `ANDROID BUILD FAILED: ...` 并以 1 退出（`finally` 中停止 transcript）。

---

## 3. 中文路径 staging 原理与完整流程

### 3.1 为什么需要 staging

- 仓库在 `D:\未来\纯cpu渲染游戏引擎`（非 ASCII）。NDK r28c 的 CMake toolchain、Ninja/NMake、Windows 路径转换在非 ASCII 路径下会挂起、崩溃或生成错误的依赖路径。
- 解决：不改仓库位置、不重命名仓库；**把需要编译的东西镜像到纯 ASCII 的 staging**（默认 `%TEMP%\cse-android`，实测即 `C:\Users\...\AppData\Local\Temp\cse-android`），在 staging 里配置/构建/打包，再把最终 APK 与报告拷回仓库。
- `StagingRoot` 会被正则 `^[\x20-\x7E]+$` 检查；含中文会被拒绝。脚本还拒绝把 staging 设为仓库本身、盘符根，或包含仓库的目录。

### 3.2 流程（`scripts/build_android.ps1` 实际步骤）

1. **预检**：定位 VS（`vswhere`）、VS 自带 CMake、`vcvars64.bat`、Python、SDK build-tools 组件（`aapt2.exe`、`aapt.exe`、`zipalign.exe`、`lib\apksigner.jar`、`lib\d8.jar`）、`android.jar`、JDK（`java/javac/keytool`）、打包脚本、NDK 必要文件。
2. **定位/下载 NDK**：`.tools/android-ndk` 完整则用；缺失则用 Python 下载到 `.tools/downloads/android-ndk-r28c-windows.zip`（复用 >700 MB 且为合法 zip 的缓存）→ 解压到 `.tools/_ndk_extract` → 移到 `.tools/android-ndk`；不完整目录直接报错不覆盖。
3. **镜像 NDK**：`robocopy /MIR` 到 `<staging>\android-ndk-r28c`（带 `.ndk-mirror.stamp` 版本+哈希标记，可复用；约 1–2 GB，首次耗时）。
4. **镜像源码**：`robocopy /MIR` 仓库 → `<staging>\src`，**排除** `.git`、`.tools`、`build`、`dist`、`reports`、`saves`、`examples`、`projects`、`logo`、`.github`、`tools`、`docs`、`node_modules`、`engine\tests`、`engine\build`，以及 `*.pdb/*.exe/*.obj/*.ilk/*.apk/*.zip`。必须存在：`CMakeLists.txt`、`CMakeOptions.txt`、`cmake/`、`src/`、`engine/CMakeLists.txt`、`engine/src/`、`android/AndroidManifest.xml`、`resources/`。镜像里若出现 `engine\tests` 会直接报错。
   - 因此 Android 构建**不包含测试、文档、工具目录**；`tools/cse_android_package.py` 由仓库路径直接执行；`android/src/com/cloudocean/cse/NativeLoader.java` 在镜像内（`android/` 未被排除），由打包脚本复制到工作目录编译。
5. **持久 keystore**：默认 `build\android-signing\debug.keystore`；缺失时 `keytool -genkeypair` 生成 PKCS12（详见第 5 节），存在则复用（**跨次构建签名身份稳定**）。
6. **导入 VS x64 环境**：调用 `vcvars64.bat` 并把环境变量导入当前进程（`nmake.exe`/`cl.exe` 必须在 PATH）。
7. **配置（NMake Makefiles + NDK toolchain）**：
   ```
   cmake -S <staging>\src -B <staging>\build -G "NMake Makefiles"
         -DCMAKE_TOOLCHAIN_FILE=<staging>\android-ndk-r28c\build\cmake\android.toolchain.cmake
         -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29
         -DCMAKE_BUILD_TYPE=Release -DBUILD_CSE_ENGINE=ON -DBUILD_EXAMPLES=OFF
         -DCMAKE_MAKE_PROGRAM=nmake
   ```
   日志 `<staging>\logs\cmake_configure.log`。使用 VS 自带 CMake 3.31.6 + NMake（不是 Ninja）；`engine/CMakeLists.txt` 的 `if (ANDROID)` 分支创建共享库 `cse_main`（`OUTPUT_NAME "main"` → `libmain.so`），链接 `cse_core`、`raylib`、`log android EGL GLESv2 OpenSLES m dl`，带 `-Wl,-u,ANativeActivity_onCreate` 与 `-Wl,--wrap=fopen`。
8. **编译**：`cmake --build <staging>\build --target cse_main` → `<staging>\build\engine\libmain.so`；日志 `<staging>\logs\cmake_build.log`。
9. **打包 + 签名 + 静态验证**：执行
   ```
   python tools\cse_android_package.py --source <staging>\src --library <staging>\build\engine\libmain.so
       --work-dir <staging>\apkwork --sdk <SDK> --jdk <JDK> --build-tools 35.0.0 --platform android-35
       --ndk <staging>\android-ndk-r28c --keystore <keystore>
       --out <staging>\out\cse-demo-android-arm64-v8a.apk --report <staging>\out\android_apk_validation.json
   ```
   日志 `<staging>\logs\package.log`。细节见第 4 节。
10. **拷回与一致性校验**：把 staging 的 APK/报告复制到仓库 `dist\` 与 `reports\`；校验 `APK SHA-256 == staging 副本 == report.apk_sha256`、`report.pass == true`、`report.native_library.sha256 == libmain.so 实测 SHA-256`；不一致直接失败（防止“报告与 APK 不是同一份”）。
11. **打印摘要**并退出 0；任何异常 → 打印 `ANDROID BUILD FAILED`、`exit 1`。

> **不要**直接在仓库中文路径下跑 `cmake -DANDROID_ABI=arm64-v8a ...` 或 `ninja`。要手工复现就按上面步骤在 ASCII 目录操作（或只用脚本）。`-SkipBuild` 仍会刷新源码镜像并检查 `libmain.so` 是否比源码新（陈旧库守卫），但**不会**重新编译。

---

## 4. `tools/cse_android_package.py`：打包、签名与静态验证

`scripts/build_android.ps1` 第 9 步调用（也可在 ASCII 工作目录单独运行；所有参数必填或无默认）。它**只做主机侧打包/验证**，不安装、不启动模拟器/真机（脚本注释与报告均明确 `device_runtime_tested=false`）。

流程：

1. **准备 ASCII 工作目录**（`--work-dir`，每次重建）：复制 `android/res`、`AndroidManifest.xml`、`resources/` → `assets/resources/`、`NativeLoader.java`、`libmain.so` → `lib/arm64-v8a/libmain.so`。
2. **aapt2**：`aapt2 compile --dir res -o compiled_res.zip`；`aapt2 link -o app-unsigned-raw.apk -I android.jar --manifest AndroidManifest.xml -R compiled_res.zip --java gen --auto-add-overlay -A assets`（链接 Android 资源、assets 与 R.java）。
3. **Java**：`javac`（`-source 8 -target 8`，类路径 `android.jar`）编译 `com.cloudocean.cse.NativeLoader` 与生成的 `R`；`d8 --release --min-api 29` 生成 `classes.dex`（工作目录 `obj/`、`bin/`）。
4. **组包**：把 aapt2 产物 + `classes.dex` + `lib/arm64-v8a/libmain.so` 打成 `app-unsigned.apk`（deflate）；`zipalign -f -p 4` 对齐（4 字节 zip 对齐 + `.so` 页对齐）。
5. **签名**：`java -jar apksigner.jar sign --ks <keystore> --ks-pass pass:android --key-pass pass:android --ks-key-alias androiddebugkey --v1-signing-enabled false --v2-signing-enabled true --v3-signing-enabled true --out <apk>`（v1 关闭，v2+v3 开启；minSdk 29 不需要 v1）。
6. **静态验证**（结果写入 `checks[]`，全部通过才 `pass=true`）：
   - `apksigner verify --verbose --print-certs`：验签 + 证书 SHA-256 + 签名方案；另外解析 APK Signing Block 的 block IDs 并用 `--min-sdk-version 29 --max-sdk-version 35` 扩展范围复核（强制校验 v2 块）；
   - `zipalign -c -p 4` 复核对齐；
   - `aapt dump badging`：package `com.cloudocean.cse`、versionName `0.1.0`、minSdk 29、targetSdk 35、label 含“破裂的世界”、launchable activity `com.cloudocean.cse.NativeLoader`、`native-code: 'arm64-v8a'` 仅此一个、`uses-gl-es: '0x20000'`、无 `uses-permission`；
   - 直接解析二进制 Manifest 复核 `extractNativeLibs=true`、`android:name="android.app.lib_name"` 值为 `main`、`android:debuggable` 状态等；
   - `zipfile` 完整性（CRC）、条目清单：仅 `lib/arm64-v8a/libmain.so` 一个 native 条目；必需条目（`AndroidManifest.xml`、`classes.dex`、`resources.arsc`、图标、字体+两份 OFL、5 个音频、2 个数据 JSON 等）；`assets/resources/` 下**每个**文件与仓库源文件 SHA-256 逐字节一致；`classes.dex` magic；`libmain.so` 为 ELF64 little-endian ET_DYN e_machine=AArch64；
   - NDK `llvm-nm -D`：导出 `ANativeActivity_onCreate`、`android_main`、`__wrap_fopen`；`llvm-readelf -d`：`NEEDED` 含 `libGLESv2.so`、`libEGL.so`、`libOpenSLES.so`；`llvm-readelf -h`：AArch64 共享库；
   - 构建来源/陈旧库检查：`libmain.so` 必须比被编译的源码（含 `cse_app_android.c` 等）新（`native_library_newer_than_sources` 等），报告写 `native_library.{sha256,android_app_source_sha256,...}`；
   - 报告字段见 `docs/ACCEPTANCE.md` 2.3；具体 check id/总数以 `reports/android_apk_validation.json` 与打包脚本当前版本为准。
7. 失败时仍会尽量写报告（含 `pipeline_aborted` 等）并返回非 0；脚本据 `report.pass` 判失败。

**这套验证能证明**：交叉编译/链接成功；APK 格式、签名、对齐、ABI、清单、权限、资源字节、入口符号、系统库依赖符合预期；报告的 `libmain.so` 与 APK 内的/源文件对应。
**不能证明**：真机可以安装/启动；GLES 画面正确；触屏/自检/截图/音频可用；性能达标；不同 Android 版本兼容。→ 待真机手测。

---

## 5. 签名与更新注意

| 项目 | 值 / 规则 |
| --- | --- |
| Keystore | `build\android-signing\debug.keystore`（持久；**缺失时自动生成**：PKCS12、RSA 2048、有效期 10000 天、alias `androiddebugkey`、storepass=`android`、keypass=`android`、`CN=CSE Debug, O=CloudOcean, C=CN`） |
| 签名方案 | APK Signature Scheme **v2 + v3** 开启，**v1（JAR）关闭**（minSdk 29 支持 v2；当前 APK 不依赖 v1；如未来 minSdk <24 才需要启用 v1） |
| 签名性质 | **调试签名**（公开的 debug 口令），只用于离线自用/验收安装；**不是发布签名**，不能上架应用商店/对外正式分发 |
| 证书指纹 | `reports/android_apk_validation.json` 的 `signer_certificate_sha256`、`apk_sha256`；`build_android.ps1` 摘要也会打印 |
| 覆盖安装 | 新 APK 必须用**同一 keystore** 签名才能 `adb install -r` 覆盖升级（默认脚本路径不变即满足）；**不要删除/重新生成 `build/android-signing/debug.keystore`**，否则签名变化 → 只能先 `adb uninstall com.cloudocean.cse` 再装（会丢失应用内部存档 `cse_demo.sav` 与外部截图/报告目录）。建议把 keystore 备份到仓库外安全位置或受保护的 `build/backup/`（不要把 keystore 提交到公开仓库；虽然是 debug 身份，也应视为签名私钥）。 |
| 升级安装失败 `INSTALL_FAILED_UPDATE_INCOMPATIBLE` | 旧安装是别的签名/或旧版 debug keystore 签的 → `adb uninstall com.cloudocean.cse` 后重装；记录并避免再次发生 |
| 版本号 | `versionCode=1`、`versionName=0.1.0`（`android/AndroidManifest.xml`）；测试升级可递增 `versionCode`（可选；同签名 `-r` 安装不强制要求更大 versionCode，但建议） |
| 重打包后的 APK 哈希 | 每次构建都可能变化（资源/时间戳/签名块）；以**当次** `reports/android_apk_validation.json` 的 `apk_sha256` 为准；文档中引用的旧哈希必须重新核对（文档禁止把旧 APK 哈希当最终值） |
| 不要做的事 | 不要用 debug keystore 发布；不要把 keystore 放进 APK；不要在 CI 日志里泄露正式 keystore 口令；不要改包名 `com.cloudocean.cse`（会变成另一个应用、存档/升级路径全变）；不要动 `versionCode` 却期望旧档可读之外的行为 |

---

## 6. APK 包结构（arm64-v8a）

打包器生成/校验的条目（最终以 `reports/android_apk_validation.json` 与对 `dist` APK 的实际检查为准；最终重建后此处应更新为实测条目数/大小）：

| 条目 | 说明 |
| --- | --- |
| `AndroidManifest.xml` | 二进制 AXML：package `com.cloudocean.cse`、versionCode 1 / versionName 0.1.0、minSdk 29 / targetSdk 35、`NativeLoader`（`android.app.NativeActivity`）为 launcher activity、`android.app.lib_name=main`、`extractNativeLibs=true`、`uses-feature glEsVersion=0x00020000 required=true`、无权限、`screenOrientation=sensorLandscape`、`allowBackup=false` |
| `classes.dex` | 仅本项目 `NativeLoader`（继承 `android.app.NativeActivity`，`System.loadLibrary("main")`）+ 资源 R 类（极小）；`d8 --release --min-api 29` 生成 |
| `resources.arsc` | 编译后的资源表（`app_name=破裂的世界 · CSE`、图标等） |
| `res/mipmap-xxxhdpi-v4/ic_launcher.png` | 原创启动图标（`android/res/mipmap-xxxhdpi/ic_launcher.png`，432×432，CC0） |
| `lib/arm64-v8a/libmain.so` | **唯一 native 库**：CSE core + 桌面无关模块 + `cse_app_android.c` + `cse_audio.c` + `cse_selftest.c` + 静态 raylib（GLES2 后端、raudio、glue）；`DT_NEEDED` 含 `libEGL.so`、`libGLESv2.so`、`libOpenSLES.so`、`liblog.so`、`libandroid.so`、`libm.so`、`libdl.so` 等系统库（不打包） |
| `assets/resources/data/demo_scene.json`、`assets/resources/data/demo_dialogue.json` | 与仓库 `resources/data/` 逐字节一致（2 个文件） |
| `assets/resources/fonts/NotoSansSC-VF.ttf`、`NotoSansSC-OFL.txt`、`ZCOOLKuaiLe-Regular.ttf`、`ZCOOLKuaiLe-OFL.txt` | 字体 + OFL 全文（4 个文件） |
| `assets/resources/audio/{theme_loop,attack,ui_click,save,selftest}.wav` | 原创音频（5 个文件） |
| APK Signing Block（非 zip 条目） | v2/v3 签名块（位于 central directory 之前）；v1 关闭 → **不应**出现 `META-INF/*.SF/*.RSA`（若出现说明打包配置退化，报告里的签名方案检查会反映） |

- assets 合计 `resources/` 全部 11 个文件（`resources/README.md` 不进 APK，因为它在 `resources/` 根下吗？——**注意：`resources/README.md` 位于 `resources/` 根目录，会被 `assets/resources/README.md` 一并打进 APK**；`asset_bytes_match` 与 `required_entries` 均按整个 `resources/` 树处理，`resources/README.md` 是仓库说明文档，不影响运行。实际条目以报告/zip 列表为准。）
- APK 中**不含**：测试、`docs/`、`reports/`、`tools/`、`scripts/`、NDK、JDK、Python、keystore、`engine/src` 源码。
- 体积：`libmain.so` 是主要部分（几 MB 级，Release 编译但未做 strip 以外的深度裁剪，可能含调试符号之外的静态数据）；字体（约 19.3 MB 未压缩？——打包时 assets 采用 deflate 压缩，字体压缩率有限，是 APK 体积大头）；`theme_loop.wav` 约 1.5 MB。当前最终 APK 大小/SHA-256 见 `reports/android_apk_validation.json` 与第 10 节。

---

## 7. 外部截图 / 报告 / 存档路径（Android）

| 产物 | 路径（设备上） | 说明 |
| --- | --- | --- |
| 自检截图（结果页“保存截图”） | `<externalDataPath>/screenshots/selftest_<YYYYMMDD_HHMMSS>.png` | 由 `android_render()` 在 `EndDrawing()` **之前** `LoadImageFromScreen()` → `ExportImage()` 写出；成功时结果页 `screenshot_message` 显示“截图已保存到应用外部目录 screenshots/”，并把路径写入 `selftest_latest.json` 的 `screenshot` |
| 自检 JSON | `<externalDataPath>/reports/selftest_latest.json` | 点“保存截图”时写（`cse_selftest_write_json`）；schema `cse.selftest.v1`，`platform` 为 `Android arm64-v8a · GLES 2.0` |
| 应用内部存档 | `<internalDataPath>/cse_demo.sav`（如 `/data/user/0/com.cloudocean.cse/files/cse_demo.sav`） | 相对路径 `cse_demo.sav` 经 `__wrap_fopen` 落到内部目录；`cse_save_write` 直接写（无 Windows 的 `.tmp` 原子替换）；自检临时存档 `cse_selftest_tmp.sav` 同目录，检查后删除 |
| glibc 日志 | logcat tag **`raylib`** | `TraceLog` → `__android_log_print(tag="raylib")`；CSE 的自检摘要 `CSE selftest: PASS (11/11), screenshot=...` 也在其中 |

- `externalDataPath` 通常为 `/storage/emulated/0/Android/data/com.cloudocean.cse/files`（也写作 `/sdcard/Android/data/com.cloudocean.cse/files`）；`internalDataPath` 通常 `/data/user/0/com.cloudocean.cse/files`。实际值由系统提供（`cse_app_android.c` 的 `android_get_storage_dir()` 取 `activity->externalDataPath`/`internalDataPath`），不同 OS/多用户可能不同。
- `externalDataPath` 是应用专属外部目录，**无需存储权限**（Manifest 不申请任何权限）；Android 11+ 通过 `adb pull` 或文件管理器通常可访问；部分 ROM 可能限制，需在设备上确认（待真机手测）。
- 拉取命令（主机有 adb 时）：
  ```powershell
  adb pull /sdcard/Android/data/com.cloudocean.cse/files/screenshots .\k90_screenshots
  adb pull /sdcard/Android/data/com.cloudocean.cse/files/reports/selftest_latest.json .\k90_selftest_latest.json
  # 不确定路径时：
  adb shell ls -R /sdcard/Android/data/com.cloudocean.cse/files
  adb logcat -d -s raylib:V > .\k90_logcat.txt
  adb logcat -d -b crash > .\k90_crash.txt
  ```
- 注意：卸载应用或清除数据会删除内部存档与（通常）外部目录下的截图/报告；需要留证时先 `adb pull`。
- 截图/报告**不写进 APK assets**，不影响 `asset_bytes_match`。

---

## 8. Manifest / 应用壳说明

- `android/AndroidManifest.xml`：`package="com.cloudocean.cse"`（`namespace`/applicationId 由包名决定；`aapt2 link` 用 `--manifest`，无 Gradle）；`versionCode=1`、`versionName=0.1.0`；`uses-sdk minSdkVersion=29 targetSdkVersion=35`；`uses-feature glEsVersion=0x00020000 required=true`；**无 `<uses-permission>`**；`application android:allowBackup=false android:extractNativeLibs=true android:icon=@mipmap/ic_launcher android:label=@string/app_name android:theme=@android:style/Theme.NoTitleBar.Fullscreen`；activity `com.cloudocean.cse.NativeLoader`，`exported=true`、`launchMode=singleTask`、`screenOrientation=sensorLandscape`、`clearTaskOnLaunch=true`、`configChanges=orientation|keyboardHidden|screenSize|screenLayout|smallestScreenSize|uiMode`；`meta-data android.app.lib_name=main`；`MAIN/LAUNCHER` intent-filter。
- `android/res/values/strings.xml`：`app_name=破裂的世界 · CSE`。
- `android/res/mipmap-xxxhdpi/ic_launcher.png`：432×432 原创图标（`tools/cse_generate_icon.py`，CC0）。
- `android/src/com/cloudocean/cse/NativeLoader.java`（308 字节）：
  ```java
  package com.cloudocean.cse;
  public class NativeLoader extends android.app.NativeActivity {
      static { System.loadLibrary("main"); }
  }
  ```
  真正的 `android_main` 在 `libmain.so` 的 `cse_app_android.c`；`NativeActivity` 读取 `android.app.lib_name=main` 加载 `libmain.so` 并调 `ANativeActivity_onCreate`（由 native_app_glue 提供，链接时 `-Wl,-u,ANativeActivity_onCreate` 强制拉入）。**不需要 Gradle/Android Studio 工程**；全部由 `aapt2 + javac + d8 + zip + zipalign + apksigner` 手工编排。
- 只支持横屏（`sensorLandscape`）；启动窗口 `InitWindow(1280,720,...)` 在 Android 仅用于选方向，实际 surface 用屏幕分辨率；逻辑画布 960×540 居中 letterbox。
- 最低 Android 10（API 29）；目标 Android 15（API 35）；K90 至尊版系统版本待记录。

---

## 9. 真机未测清单与风险（重要）

**未执行**（`device_runtime_tested=false`）：安装、启动、渲染画面、触摸输入、自检页、保存截图、拉取文件、音频播放、返回键/生命周期、性能。真机结果由用户按 `docs/ACCEPTANCE.md` 5.2 的 check sheet 手测填写。以下为需要在真机上重点观察的残余风险（代码审查视角，未实机验证）：

1. **GLES 画面是否正确**：`rlOrtho(0,960,540,0,0,1)` + `rlVertex3f(x,y,-z)` 的深度方向/裁剪；`GL_LEQUAL` + 清深度 1.0；`rlSetBlendMode(RL_BLEND_ALPHA_PREMULTIPLY)` 与 `BeginBlendMode(BLEND_ALPHA_PREMULTIPLY)` 是否按预期工作（预乘叠加发亮/发暗是最可能的问题）；纹理 RGBA8888 上传是否需要预乘/alpha 处理；`bgTex`/`decalsTex`/`fgTex` 的过滤/包裹/UV 是否倒置或偏移；`rlDisableDepthTest/DepthMask/ScissorTest` 状态恢复是否干净；`glGetError()` 是否在真机上报错。
2. **触摸映射**：`GetTouchPosition(i)` 在 Android 返回的坐标系（屏幕像素/物理像素/含状态栏偏移？）与 `GetRenderWidth/Height` 是否一致；letterbox 偏移/缩放下 `map_touch_to_logical()` 是否准确；多指（摇杆+攻击同时按）槽位跟踪；`GetTouchPointCount()` 在松开瞬间的语义；命中区域硬编码（74,454/52 等）在 20:9 等宽高比下的 letterbox 偏移后是否对齐画面（UI 是按逻辑 960×540 画的，按比例映射应一致，但需真机确认）；系统手势返回/导航条是否会拦截边缘触摸。
3. **自检页**：11 项在真机上是否全过——尤其 `audio`（`OpenSLES`/miniaudio 设备就绪 + `theme_loop.wav` 从 assets 读取 + 播放状态）、`frame_render`（`g_lastGlOk` 是否因某些合法 GL 状态/警告误报错误）、`data_scene`/`data_dialogue`（assets 路径/`__wrap_fopen`）、`font`/`overlay`（CPU 端，应与 Windows 一致）。
4. **截图**：`LoadImageFromScreen()` 在 GLES 真机上的像素格式/上下翻转（raylib `LoadImageFromScreen` 应为 top-left，但需确认）；`ExportImage` 写 `<externalDataPath>/screenshots/...` 的权限/目录创建是否成功（`externalDataPath` 非空）；PNG 是否正常、与屏幕一致；保存后 `selftest_latest.json` 的 `screenshot` 路径是否可 `adb pull`。
5. **存档**：`fopen("cse_demo.sav","wb")` 经 `__wrap_fopen` 写 `internalDataPath` 是否成功；杀进程重开读档；无 `.tmp` 原子替换（直接写），异常中断可能留下半截文件（读档会校验失败并提示，不会崩溃）。
6. **音频**：miniaudio 在 K90 上的后端选择（AAudio/OpenSLES）与音量/焦点；`SetMusicVolume`/`PlayMusicStream` 是否实际出声；切后台/来电后的恢复；`audio` 自检项若失败，结果页会显示原因（但不阻止其余项）。
7. **生命周期/返回键**：`NativeActivity` + glue 的 `WindowShouldClose`/`KEY_BACK` 行为；自检页按返回先回演示、再按退出；切后台/锁屏后 EGL context 丢失/恢复（raylib 处理）；`android:configChanges` 下旋转/分屏行为（应保持横屏）；刘海/挖孔安全区是否遮挡 UI（未做 insets 适配，可能被裁切——真机注意）。
8. **性能/发热**：未测帧率；CPU 端 `build_layers` 仍运行（overlay 合成在 ARM 上是标量路径，SSE2 不生效），但不上传前的画面生成耗时未知；`UpdateTexture` 每帧上传 2 张 2.07 MB 纹理的带宽在真机上的耗时未知；K90 性能预计足够，但**没有数据不写结论**。
9. **ABI/安装**：仅 arm64-v8a；x86 模拟器装不上（除非转译）；`extractNativeLibs=true` + `zipalign -p 4` 对 Android 10+ 安装的影响；目标设备需允许安装未知来源/ADB 安装（用户操作，不属 APK 权限）。
10. **平台硬编码**：`InitWindow(1280,720,...)` 与 `SetTargetFPS(60)`；触摸区域固定坐标；`GetAndroidApp()`/`externalDataPath` 假设；若真机出现布局/触摸偏差，先核对 `GetRenderWidth/Height` 与 `GetTouchPosition` 的实际值（可临时在 logcat 打印/加调试页，勿留在最终代码）。

---

## 10. 当前构建记录

> 最终 APK 已由最新源码经 `scripts/build_android.ps1` 重建、打包并静态验证；以下字段来自磁盘真实产物 `reports/android_apk_validation.json` 与 `dist/cse-demo-android-arm64-v8a.apk`（2026-12-17 实测）。**仅主机侧验证，真机未测。**

| 项目 | 最终值（2026-12-17 实测） |
| --- | --- |
| APK 路径 | `dist/cse-demo-android-arm64-v8a.apk` |
| APK 大小 | **16,401,736 字节** |
| APK SHA-256 | `ced5502a5ef5cbab943458dac9698003fbbcfe556a65f064d3aedaf23200cf60` |
| 验证报告 | `reports/android_apk_validation.json`：**pass=true，33/33 检查通过** |
| 签名证书 SHA-256 | `b626d27fe25323da1d8095cf7b5cf507846ee288ae03ee145283fda7e616bb96` |
| 签名方案 | v2=true、v3=true、v1=false（调试签名，不可用于发布） |
| `libmain.so` SHA-256 | `d7b6cdc8fc1cb44ead7cd22264ee34540223e9b00268490121c70c6d50257f70`（与打包输入一致） |
| `cse_app_android.c` SHA-256 | `491c24ad71b5e6a60d576a425b1f90094b84b8d446adfa5d61c3bc82c1c73423`（与当前源码一致） |
| 设备运行 | **未测**（`device_runtime_tested=false`；K90 未连接） |
| 构建日志 | `build/android-signing/logs/build_android.log`；`%TEMP%\cse-android\logs\*.log`（本地构建产物，不入库） |

复核命令：

```powershell
$r = Get-Content reports\android_apk_validation.json -Raw -Encoding UTF8 | ConvertFrom-Json
$r | Select-Object pass,passed_checks,total_checks,apk_size_bytes,apk_sha256,signer_certificate_sha256,device_runtime_tested
(Get-FileHash dist\cse-demo-android-arm64-v8a.apk -Algorithm SHA256).Hash.ToLower() -eq $r.apk_sha256   # 应为 True
```

---

## 11. 常见问题

| 现象 | 原因 / 处理 |
| --- | --- |
| CMake/NMake 在仓库路径下挂起、报路径错误、找不到编译器 | 不要在中文路径直接构建 Android；用 `scripts\build_android.ps1`（ASCII staging）。`-StagingRoot` 必须是 ASCII。 |
| `StagingRoot must be an ASCII path...` | 传入的 staging 含中文/非 ASCII；改回默认 `%TEMP%\cse-android` 或纯 ASCII 路径。 |
| `Android NDK r28c was not found...` 下载失败 | 检查网络与 `https://dl.google.com/android/repository/android-ndk-r28c-windows.zip` 可达性；可手动把官方 zip 放到 `.tools\downloads\android-ndk-r28c-windows.zip`（>700 MB 的合法 zip 会被复用）后重跑；或 `-NdkPath` 指向已解压的 r28c。 |
| `Existing NDK at ... is incomplete` | `.tools\android-ndk` 目录不完整；按提示修复/删除后重跑（脚本不会覆盖已有不完整目录）。 |
| `-SkipBuild was requested but ... libmain.so does not exist` | 先不带 `-SkipBuild` 完整构建一次。 |
| 打包器报 `libmain.so` 比源码旧（stale） | 你改了 `engine/src`/`android/`/`src/` 等但用了 `-SkipBuild`；去掉 `-SkipBuild` 重新编译（staging 源码镜像已刷新，需重新 build）。 |
| `MSBUILD : error MSB1009: 项目文件不存在 ... cse_demo.vcxproj` | Windows 构建（不是 Android）：`scripts\build_windows.ps1` 缺少 `-DPLATFORM=Win32 -DOPENGL_VERSION=Software` 时会这样；当前脚本已修正。Android 构建出现类似错误则检查是否误用了 VS 生成器而不是 NMake（脚本使用 NMake Makefiles）。 |
| `INSTALL_FAILED_UPDATE_INCOMPATIBLE` / 签名不一致 | 旧 APK 是别的 keystore 签的；`adb uninstall com.cloudocean.cse` 后重装（丢应用数据）；之后坚持使用/备份 `build\android-signing\debug.keystore`。 |
| `adb install` 报 `no devices` / `unauthorized` | 开启开发者选项/USB 调试，确认主机弹窗授权；安装 ADB 驱动；`adb devices` 状态为 `device`。 |
| 装上了但黑屏/闪退 | 真机问题，抓 `adb logcat -d -s raylib:V` 与 `adb logcat -d -b crash`，记录日志与设备信息；主机侧无法复现（无模拟器/真机）；不要用改报告/跳过验证的方式“修复”。 |
| 截图找不到/保存失败 | 结果页会显示失败原因；用 `adb shell ls -R /sdcard/Android/data/com.cloudocean.cse/files` 核对路径；`externalDataPath` 是否为空/被 ROM 限制；是否给了存储权限（应用未申请也不应需要；若特定 ROM 需要，记录为待解决兼容性问题）。 |
| 触摸位置偏移 | 记录屏幕分辨率、`GetRenderWidth/Height`、`GetTouchPosition` 实际值（需临时日志）；检查 letterbox 映射与命中区坐标；见第 9 节第 2 条。 |
| `aapt2` / `javac` / `d8` / `apksigner` 报错 | 检查 SDK Build-Tools 35.0.0/Platform android-35/JDK 17 路径与完整性；看 `%TEMP%\cse-android\logs\package.log` 与 `build\android-signing\logs\build_android.log`。 |
| APK 哈希与报告不一致 | 脚本拷回后做 SHA-256 校验，不一致会失败；不要手工复制/替换 APK；重跑 `build_android.ps1`。 |
| 想清理 staging | `-Clean` 只清 staging 的 build/apkwork/out/logs；要彻底重来可手动删 `%TEMP%\cse-android`（先确认路径；不要删 `.tools\android-ndk`、`build\android-signing`）。 |
| 构建很慢/占空间 | 首次镜像 NDK（1–2 GB）+ 源码 + 编译；staging 通常几 GB 级；确保 `%TEMP%` 所在盘有 5 GB 以上空闲。之后 `-SkipBuild` 打包很快；但源码一变就必须重新编译。 |
| 构建时还跑了别的重任务 | Android 编译会吃满 CPU；**不要与 Windows 基准/验收并行**（会污染性能报告）。先完成验收再打包/或反之。 |

---

## 12. 相关文件

| 文件 | 作用 |
| --- | --- |
| `scripts/build_android.ps1` | Android 构建/打包编排（ASCII staging、NMake、NDK r28c、keystore、调打包器、拷回校验） |
| `tools/cse_android_package.py` | aapt2/javac/d8/组包/zipalign/apksigner(v2+v3)/静态验证/报告 |
| `tools/cse_generate_icon.py` | 生成启动图标（CC0） |
| `android/AndroidManifest.xml`、`android/res/`、`android/src/com/cloudocean/cse/NativeLoader.java` | Android 壳、资源、JNI 加载类 |
| `engine/CMakeLists.txt`（`if (ANDROID)`） | `cse_main`/`libmain.so` 目标、链接选项与系统库 |
| `engine/src/cse_app_android.c` | `android_main`、触摸、GLES 呈现、自检页、截图 |
| `reports/android_apk_validation.json` | 主机侧静态验证报告（`device_runtime_tested=false`） |
| `docs/ACCEPTANCE.md` 第 5–6 节 | Android 验收范围、真机 check sheet、未覆盖项与诚实声明 |
| `docs/ARCHITECTURE.md` 3.7 | Android GLES 呈现实现细节 |
| `docs/RESOURCES.md`、`THIRD_PARTY_NOTICES.md` | Android 相关工具/NDK/glue 许可与分发说明 |
| `build/android-signing/debug.keystore` | 持久 debug 签名身份（勿删；勿提交公开仓库） |
