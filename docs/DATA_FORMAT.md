# 数据格式与存档格式（DATA_FORMAT）

本文档描述 CSE 技术演示当前**实际读取**的两份 JSON 数据（`demo_scene.json`、`demo_dialogue.json`）以及本地存档的二进制格式。所有字段名、范围、默认值、限制都来自 `engine/src/cse_data.c`、`engine/src/cse_json.c`、`engine/src/cse_save.c` 与 `engine/src/cse_demo.c` 的当前实现，不是“规划中”的格式。

- 数据加载入口：`cse_scene_load()` / `cse_dialogue_load()`（`engine/src/cse_data.c`）
- 演示启动时固定读取：`<resources>/data/demo_scene.json` 与 `<resources>/data/demo_dialogue.json`
- 资源根默认是仓库的 `resources/`（桌面端 `--resources DIR` 可覆盖；Android 端固定为 APK 内 assets 的 `resources/`）
- 校验规则与实测测试见 `engine/tests/test_data.c`、`engine/tests/test_json.c`（测试套件见 `docs/AI_GUIDE.md` 的“测试”一节）

> 修改数据前先读本文档“硬限制速查”和“常见错误”。数据文件改坏时，程序会在启动阶段直接报错退出，**不会**静默使用默认场景。

---

## 1. 通用规则

### 1.1 文件编码与 JSON 方言

| 项目 | 规则 |
| --- | --- |
| 编码 | UTF-8（无 BOM）；中文可直接写，也可用 `\uXXXX` 转义（含代理对） |
| 文件大小 | 单文件 ≤ 16 MiB（超过报 `CSE_ERR_IO`：`invalid or oversized JSON file`） |
| 解析器 | 自研严格解析器 `cse_json_parse()`，不是第三方库 |
| 顶层 | 必须是对象 `{...}`；顶层之后的任何非空白内容都会被拒绝（`trailing content after top-level value`） |
| 重复键 | **拒绝**（`duplicate object key`） |
| 尾随逗号 / 注释 / 单引号 | **不支持**，全部解析失败 |
| 数字 | 拒绝前导零（`01`）、小数点后无数字、指数后无数字；数字 token 过长或越界（非有限）拒绝 |
| 字符串 | 拒绝未转义的控制字符、残缺转义、孤立代理项（`\uD800` 等）；常见转义 `\" \\ \/ \b \f \n \r \t \uXXXX` 支持 |
| 嵌套深度 | 最多 64 层（`maximum nesting depth exceeded`） |
| 类型 | 规则严格：字段类型不对直接报错；**未知字段一律忽略**（不会报错，也不会生效） |
| 错误信息 | 带行号列号与字段路径，例如 `JSON line 12, column 5: duplicate object key`、`field 'actors[3].x' out of range [-20.000, 20.000]` |

### 1.2 字符串长度是**字节上限**

C 结构体用固定 `char` 数组；校验函数 `copy_string()` 的判断是 `strlen(s) >= cap` 即拒绝。因此：

- 上限 = 缓冲区大小 − 1 字节（还要算上 `\0` 之外的全部 UTF-8 字节）。
- 中文常用汉字在 UTF-8 中占 **3 字节**，全角标点同样 3 字节；ASCII 1 字节；emoji 4 字节。
- 例：`ui.title` 缓冲区 64 字节 → 最多 63 字节 → 最多 21 个汉字（21×3=63）。
- 超限报错形如：`field 'ui.title' is too long (max 63 bytes)`（报错里的 max 即“缓冲区大小 − 1”）。
- 截断不会被自动处理：必须自己缩短文字。

### 1.3 颜色与数值

- 颜色字段是字符串 `"#RRGGBB"`（`cse_parse_hex_color()` 也接受不带 `#` 的 6 位十六进制，但请统一带 `#`）；必须恰好 6 位十六进制，**不支持** alpha、不支持 3 位缩写。
- 数值字段必须是 JSON number；范围见各表；解析为 `float`；NaN/Inf 拒绝。
- 角度单位是度（`*_deg`）；`rot_deg` 允许 `[-720, 720]`，内部换算为弧度，可任意大但不要超过范围。
- 坐标是固定斜俯视 3D 场景的世界坐标：`x`、`z` 为地面平面，`y` 向上；原点在世界中心。相机参数见 2.2。

### 1.4 顶层版本

两份文件都要求 `"version": 1`（整数）。缺失按 0 处理，报 `unsupported scene version 0 (expected 1)` / `unsupported dialogue version 0 (expected 1)`，错误码 `CSE_ERR_VERSION`。

---

## 2. `resources/data/demo_scene.json`

当前文件：`version=1`、`id="rift_observatory"`、12 个角色、7 个道具、4 个预警区、96 个粒子。

### 2.1 顶层字段一览

| 字段 | 类型 | 必需 | 约束 / 默认 |
| --- | --- | --- | --- |
| `version` | number(int) | 是 | 必须为 `1` |
| `id` | string | 是 | 1..31 字节；建议非空、全局唯一；会作为存档的 `sceneId`，读档时与当前场景比对 |
| `camera` | object | 是 | 见 2.2，7 个字段全部必需 |
| `palette` | object | 否 | 可省略；省略时用内置默认调色板，见 2.3 |
| `ui` | object | 是 | 12 个字段全部必需，见 2.4 |
| `actors` | array | 是 | 1..24 个对象，见 2.5；少于 1 或多于 24 直接报错 |
| `props` | array | 否 | 省略 = 0 个；最多 32 个，见 2.6 |
| `telegraphs` | array | 否 | 省略 = 0 个；最多 8 个，见 2.7 |
| `particles` | object | 否 | 省略时用内置默认值，见 2.8 |

> 解析器会忽略未知的顶层字段，例如拼错 `"telegraph"`（少个 s）不会报错，只会静默变成 0 个预警区。改完数据请用自检或测试确认实际数量（`cse_demo_state_to_json()`/自检详情会显示数量）。

### 2.2 `camera`（全部必需）

| 字段 | 类型 | 范围 | 当前值 | 含义 |
| --- | --- | --- | --- | --- |
| `yaw_deg` | number | `[-360, 360]` | 45.0 | 绕世界 Y 轴的偏航角（度），决定斜俯视朝向 |
| `pitch_deg` | number | `[15, 80]` | 38.0 | 俯仰角（度）；越小越“贴地”，越大越接近俯视 |
| `scale` | number | `[8, 160]` | 50.0 | 每世界单位对应的逻辑像素数（屏幕像素/世界单位） |
| `origin_x` | number | `[0, 4096]` | 480.0 | 世界原点投影到 960×540 逻辑画面的屏幕 x |
| `origin_y` | number | `[0, 4096]` | 274.0 | 世界原点投影到逻辑画面的屏幕 y |
| `arena_radius` | number | `[3, 12]` | 6.4 | 场地半径（世界单位）。主角可移动半径 = `arena_radius − 1.15`；读档坐标允许半径 = `arena_radius − 0.75` |
| `depth_scale` | number | `[0.001, 0.1]` | 0.015625 | 深度映射系数：`depth = 0.5 + viewDepth * depth_scale`；光栅器把 depth 量化到 D16（0 近、0xFFFF 远） |

投影公式（`cse_camera_project()`，`engine/src/cse_math.c`）：

```
u = x*cos(yaw) - z*sin(yaw)
v = x*sin(yaw) + z*cos(yaw)
sx = origin_x + scale * u
sy = origin_y + scale * (sin(pitch)*v - cos(pitch)*y)
depth = 0.5 + (-(v*cos(pitch) + y*sin(pitch))) * depth_scale
```

调相机时注意：`origin_x/origin_y` 决定战台在画面中的位置；`arena_radius` 变大会同时扩大主角可走范围和背景平台边界（背景由 `cse_backdrop_build()` 按相机参数烘焙）。改了 `camera` 后预警区/阴影/UI 缓存都会在 `cse_demo_init()` 重新烘焙，无需手动清缓存。

### 2.3 `palette`（可选对象；13 个字段各自可选）

字段均为 `#RRGGBB`，省略时用默认值（下表默认值 = `default_palette()`，当前 `demo_scene.json` 也使用相同或接近的值）：

| 字段 | 默认值 | 用途 |
| --- | --- | --- |
| `sky_top` | `#070A1D` | 天空顶部渐变色 |
| `sky_bottom` | `#241441` | 天空底部渐变色 |
| `nebula` | `#5B2E91` | 星云叠加色 |
| `stone_dark` | `#242A54` | 平台石板暗面 |
| `stone_mid` | `#3B4378` | 平台石板中间色 |
| `stone_light` | `#586397` | 平台石板亮面 |
| `seam` | `#12162F` | 石板接缝/裂纹 |
| `rim` | `#8A95C9` | 平台边缘高光、远岛描边 |
| `rune` | `#7DE8FF` | 符文线条 |
| `rune_glow` | `#2BB9E8` | 符文/裂隙辉光 |
| `crack` | `#0C1026` | 裂隙深处颜色 |
| `rock_dark` | `#11142E` | 岩石/浮岛暗部 |
| `rock_light` | `#30345F` | 岩石/浮岛亮部 |

`palette` 若存在但不是对象 → `palette must be an object`。注意色值会进入 RGB565 光栅（5/6/5 位），与 8 位色有轻微偏差属正常。

### 2.4 `ui`（全部必需；12 个字符串）

| 字段 | 字节上限 | 当前值 | 显示位置 / 说明 |
| --- | ---: | --- | --- |
| `title` | 63 | `破裂的世界` | 左上标题面板（桌面 31px / 移动 28px 展示字体） |
| `subtitle` | 95 | `CSE 引擎 · 纯 CPU 技术演示` | 标题下方 14px / 13px 正文 |
| `badge_desktop` | 95 | `CPU 光栅 · RGB565 + D16 · SIMD` | 桌面端右上角徽标文字 |
| `badge_mobile` | 95 | `GLES 2.0 · 触屏交互` | 移动端（`mobileUi=true`）右上角徽标文字 |
| `objective_title` | 79 | `技术演示 · 裂隙观测台` | 桌面端左上目标面板标题（移动端不显示该面板） |
| `objective_line` | 159 | `12 个 CPU 蒙皮角色 · 4 个地面预警区 · 中文界面` | 桌面端目标面板正文 |
| `hint_desktop` | 255 | `WASD 移动 · 空格 挥击 · E 对话 · F5 存档 · F9 读档 · F1 自检` | 桌面端底部操作提示 |
| `hint_mobile` | 159 | `左侧摇杆移动 · 右侧按钮挥击 / 对话 / 自检` | **当前仅预栅格化，未绘制到画面**（移动端以触控控件代替提示）；保留字段 |
| `stage_badge` | 63 | `TECH DEMO / 可交互` | 桌面端右上、徽标下方的小字（交互模式） |
| `autoplay_label` | 47 | `自动演示` | 桌面端基准/自动模式时替换 `stage_badge` 的小字 |
| `interactive_label` | 47 | `交互模式` | **当前仅预栅格化，未绘制到画面**；保留字段 |
| `ready_message` | 159 | `引擎已就绪 · 数据与字体已加载` | 对话节点索引 `< 0` 时的兜底对话框正文（正常流程不会出现，除非状态被改坏） |

- 12 个字段少一个都会报错（如 `field 'ui.hint_mobile' must be a string`），即使某字段当前不显示也必须保留。
- 这些文字会在 `cse_demo_init()` 的 `prewarm_all_text()` 中按多档字号预栅格化到字形缓存。**新增的 UI 文字若用到了新字号，请同步把字号加入 `prewarm_all_text()` 的 `bodySizes[]`/`displaySizes[]` 列表**，否则首次显示时才会现场栅格化（可能造成一次慢帧）。
- 标题/按钮等位置由 `cse_demo_compute_layout()` 固定，不随文字长度自动排版；文字太长会溢出面板。请按当前面板宽度控制长度（上表“当前值”长度可作为参考）。

### 2.5 `actors`（1..24 个，必需）

每个角色对象：

| 字段 | 类型 | 必需 | 范围 / 默认 | 说明 |
| --- | --- | --- | --- | --- |
| `id` | string | 是 | 1..31 字节 | 角色唯一标识；**不允许重复**（`duplicate actor id '...'`）；不参与模型选择，仅作标识/调试 |
| `archetype` | string | 是 | 1..19 字节 | **当前仅作元数据**，模型/动作完全由 `anim` 决定。可写 `blade`/`slime`/`rogue`/`golem`/`knight`/`mage` 等方便阅读 |
| `anim` | string | 是 | 1..23 字节 | 选择模型与动画风格，见下表；未知值静默回退为 `hero` |
| `x` | number | 是 | `[-20, 20]` | 世界 x（地面） |
| `z` | number | 是 | `[-20, 20]` | 世界 z（地面） |
| `rot_deg` | number | 是 | `[-720, 720]` | 初始朝向（度）；可移动主角的初始朝向 |
| `scale` | number | 是 | `[0.3, 3.0]` | 整体缩放；同时影响阴影半径 |
| `phase` | number | 是 | `[0, 1000]` | 动画相位偏移（任意单位，常用 0..6） |
| `color` | string | 否 | `#RRGGBB`；缺省/`null` 不可（省略或合法字符串） | 主题强调色（头发/服饰/史莱姆身体等）；省略=用该 `anim` 的默认色。不是整体染色 |
| `movable` | bool | 否 | 默认 `false` | 标记为可操控主角；**数组里第一个 `movable:true` 的 actor 成为主角**，都没有则索引 0 为主角。多个 `true` 时只有第一个被当作主角移动 |

`anim` → 模型 / 动画风格（`cse_anim_style_from_name()`，`engine/src/cse_mesh.c`；`cse_model_build()`，`engine/src/cse_models.c`）：

| `anim` 值 | 枚举 | 模型 | 默认强调色（`color` 省略时） | 循环动作 |
| --- | --- | --- | --- | --- |
| `"hero"` | `CSE_ANIM_HERO` | 主角（剑/披风/大眼睛） | `#36E4D2` | 待机/行走；攻击时挥剑（0.44s） |
| `"loop_cast"` | `CSE_ANIM_CAST` | 法师（法杖/法球/尖帽） | `#8F7DFF` | 施法摇摆 |
| `"loop_guard"` | `CSE_ANIM_GUARD` | 骑士（盾/头盔） | `#FF9F68` | 警戒/盾牌呼吸 |
| `"loop_scout"` | `CSE_ANIM_SCOUT` | 盗贼/斥候（兜帽/短刃） | `#50E38A` | 轻快巡视 |
| `"loop_slime"` | `CSE_ANIM_SLIME` | 史莱姆（果冻身体/触角） | `#7DF4D1` | 软体弹跳 |
| `"loop_golem"` | `CSE_ANIM_GOLEM` | 魔像（石甲/锤/核心） | `#FFC857` | 沉重呼吸/锤摆 |
| 其他任意字符串 | 回退 `CSE_ANIM_HERO` | 主角模型 | `#36E4D2` | 同上 |

补充：

- 角色模型是程序化生成的（`engine/src/cse_models.c`：`mb_sphere` / `mb_frustum` / `mb_box` / `mb_octa` / `mb_cloth` 等），不是外部网格文件。
- 每个模型 9 根骨骼（`CSE_MAX_BONES = 9`），顶点最多 65535（`mb_reserve_vertices`）。
- 当前模型的选择只由 `anim` 决定；**没有**“archetype 映射表”，也没有加载 glTF/OBJ 的代码路径（虽然 `src/external` 里有 cgltf，但 CSE 层未使用）。
- 基准/自动模式下主角固定在数据里的 `(x,z,rot_deg)`，不移动；`moveSpeed`/`attackPhase` 按自动节奏驱动。
- 角色在竞技场里的位置由数据给出，不会自动避让；请自行摆放在 `arena_radius` 内。
- 阴影是初始化时按 actor 的 `(x,z,scale,anim)` 预烘焙的椭圆柔化 alpha 遮罩（`bake_shadow_masks()`）；**只在初始化时烘焙一次**。运行时主角移动时阴影随主角平移（`draw_shadow_mask()` 用当前世界坐标重新投影），其他角色阴影跟数据静态位置。若以后做成动态移动的 NPC，请参考该函数让阴影跟随。

### 2.6 `props`（可选，0..32 个）

| 字段 | 类型 | 必需 | 范围 / 默认 | 说明 |
| --- | --- | --- | --- | --- |
| `kind` | string | 是 | 1..19 字节 | `"crystal"` 或 `"banner"`；**其他值不会报错，但什么也不绘制**（`cse_prop_emit()` 只识别这两种） |
| `x` | number | 是 | `[-20, 20]` | 世界 x |
| `z` | number | 是 | `[-20, 20]` | 世界 z |
| `y` | number | 是 | `[-5, 10]` | 世界 y（离地高度；crystal 浮动中心、banner 旗杆基座） |
| `scale` | number | 是 | `[0.1, 5.0]` | 整体缩放 |
| `rot_deg` | number | 是 | `[-720, 720]` | 朝向（度） |
| `phase` | number | 是 | `[0, 1000]` | 动画相位（浮动/自转/飘动） |
| `color` | string | 否 | 省略=按 kind 默认 | crystal 默认 `#62E8FF`，banner 默认 `#35D8EA`；banner 还含金色装饰（写死 `#FFD36A`） |

- 道具是动态低模三角形（`cse_prop_emit()`，`engine/src/cse_mesh.c`），每帧生成并进入同一个三角形批次；会随 `time` 浮动/飘动/旋转。
- 当前 `demo_scene.json`：5 个 crystal + 2 个 banner。
- 无碰撞、无交互、不进入存档；仅装饰。

### 2.7 `telegraphs`（可选，0..8 个；地面预警区）

| 字段 | 类型 | 必需 | 范围 / 默认 | 说明 |
| --- | --- | --- | --- | --- |
| `id` | string | 是 | 1..23 字节 | 标识；**不检查重复**，重复时行为叠加，请自行保证唯一 |
| `kind` | string | 是 | 1..15 字节 | `"danger"` → 危险区（红色警示、扇形扫掠、虚线内环）；**其他任何值**都按友方/辅助区（旋转内环、脉冲）处理，如当前 `"ally"` |
| `x` | number | 是 | `[-20, 20]` | 世界中心 x |
| `z` | number | 是 | `[-20, 20]` | 世界中心 z |
| `radius` | number | 是 | `[0.2, 5.0]` | 世界单位半径 |
| `period` | number | 是 | `[0.2, 120.0]` | 一个扫掠/脉冲周期（秒） |
| `phase` | number | 是 | `[0, 1000]` | 周期相位偏移（0..1 为常见写法；大于 1 也行，内部取小数） |
| `color` | string | 否 | 省略=`#FF5A57` | 区域主色 |

- 预警区是**纯视觉**技术演示：没有伤害判定、没有命中检测、不改变任何游戏状态。
- 每个预警区在 `cse_demo_init()` 的 `bake_zone_caches()` 里预计算一个包围盒像素缓存（`CseZonePixel`：角度量化值、填充/环/扇形/虚线等 8 位覆盖率），每帧仅按 `time` 计算 alpha 与扫掠角度，再调 `blend_direct()` 叠到 decals 层。缓存大小随半径与相机缩放增大。
- 预警区画在地面并先于角色三角形合成；因此角色/道具会遮挡位于其后方的预警区像素。

### 2.8 `particles`（可选对象）

| 字段 | 类型 | 必需 | 范围 / 默认 | 说明 |
| --- | --- | --- | --- | --- |
| `count` | number | 对象存在时必需 | `[0, 256]`（小数截断） | 粒子数量；默认 64（仅当整个 `particles` 省略） |
| `speed` | number | 对象存在时必需 | `[0, 10]` | 上升/漂浮速度倍率（内部有 `fmaxf(speed, 0.2f)` 下限） |
| `color_a` | string | 否 | 默认 `#72F7FF` | 主色 |
| `color_b` | string | 否 | 默认 `#FFD27A` | 辅色（按粒子哈希 55%/45% 分配） |
| `seed` | number(int) | 否 | 默认 `1337` | 粒子分布随机种子；转 `uint32_t` |

- 粒子是程序化叠加特效（`build_fx_particles()`）：每帧按 `time` 与哈希生成屏幕坐标，用 `cse_ov_fill_glow()` / `fill_diamond()` / `fill_circle()` 画到 fx 层；不走三角形光栅、不参与深度。
- 每个粒子约 1..3 次小图元绘制，`count` 上限 256；调大会直接增加 build_layers 中 particles 项耗时（参考 profile）。

### 2.9 最小可用场景示例

下面是一份**结构上合法**的最小场景（只保留必需字段；`props`/`telegraphs`/`particles`/`palette` 全部省略走默认值/空）：

```json
{
  "version": 1,
  "id": "minimal_scene",
  "camera": {
    "yaw_deg": 45.0, "pitch_deg": 38.0, "scale": 50.0,
    "origin_x": 480.0, "origin_y": 274.0,
    "arena_radius": 6.4, "depth_scale": 0.015625
  },
  "ui": {
    "title": "最小场景", "subtitle": "CSE 最小数据示例",
    "badge_desktop": "CPU", "badge_mobile": "GLES",
    "objective_title": "目标", "objective_line": "示例",
    "hint_desktop": "WASD 移动 · 空格 挥击 · E 对话 · F5 存档 · F9 读档 · F1 自检",
    "hint_mobile": "触屏",
    "stage_badge": "DEMO", "autoplay_label": "自动演示", "interactive_label": "交互模式",
    "ready_message": "就绪"
  },
  "actors": [
    { "id": "hero", "archetype": "blade", "anim": "hero", "x": 3.0, "z": 3.0,
      "rot_deg": 0.0, "scale": 1.08, "phase": 0.0, "color": "#36E4D2", "movable": true }
  ]
}
```

把它放进一个资源目录的 `data/demo_scene.json`，并配一份合法的 `data/demo_dialogue.json`（见 3.3），再保证该目录有 `fonts/` 和 `audio/`（直接复制 `resources/` 后替换 `data/`），即可用 `--resources <该目录>` 运行。

### 2.10 硬限制速查

| 项 | 上限 / 范围 | 定义位置 |
| --- | --- | --- |
| 角色数 | 1..24（`CSE_MAX_ACTORS`） | `cse_data.h` |
| 道具数 | 0..32（`CSE_MAX_PROPS`） | `cse_data.h` |
| 预警区数 | 0..8（`CSE_MAX_TELEGRAPHS`） | `cse_data.h` |
| 粒子数 | 0..256 | `cse_data.c`（字段范围） |
| 角色 id | 31 字节 | `CseActorDef.id[32]` |
| 角色移动速度 | 2.75 世界单位/秒（写死在 `cse_demo_update()`） | `cse_demo.c` |
| 主角可移动半径 | `arena_radius − 1.15` | `cse_demo.c` |
| 挥击时长/冷却 | 0.44 s（`attackDuration = 0.44f`）；自动模式每 1.45 s 一次（首次 0.9 s） | `cse_demo.c` |
| 场景/对话文件大小 | 16 MiB | `cse_json.c` |

---

## 3. `resources/data/demo_dialogue.json`

当前文件：`version=1`、`id="observatory_intro"`、6 个节点、1 个分支点（`howto`，2 个选项）。

### 3.1 顶层字段

| 字段 | 类型 | 必需 | 约束 | 说明 |
| --- | --- | --- | --- | --- |
| `version` | number(int) | 是 | 必须 `1` | 版本 |
| `id` | string | 是 | 1..31 字节 | 对话标识；仅作标识，不参与存档校验（存档只存节点索引） |
| `start` | string | 是 | 1..31 字节 | 起始节点 id；必须能在 `nodes` 中找到，否则 `start node '...' does not exist` |
| `nodes` | array | 是 | 1..24 个对象（`CSE_MAX_DIALOGUE_NODES`） | 节点表；节点索引（0 起）即运行时 `demo->dialogueNode` 与存档 `dialogueNode` 的值 |

### 3.2 节点对象

| 字段 | 类型 | 必需 | 约束 | 说明 |
| --- | --- | --- | --- | --- |
| `id` | string | 是 | 1..31 字节，非空且唯一 | 节点标识；重复或空 → `nodes[i] has an empty or duplicate id` |
| `speaker` | string | 是 | ≤63 字节 | 说话人名字；对话框头像圆圈显示其**首个 UTF-8 字符**；名字用展示字体显示 |
| `text` | string | 是 | ≤511 字节 | 正文；支持 `\n` 显式换行；自动换行后**最多显示 2 行**（`cse_fonts_draw_wrapped(..., maxLines=2)`），超出的部分不会显示 |
| `next` | string 或 `null` | 无选项时可选 | 目标节点 id / `null` / 省略 | 仅当本节点没有选项（`choices` 缺失或为空数组）时生效。`null`/省略 = 结束（`-1`）；指向不存在的 id → 报错。**有选项时该字段被忽略** |
| `choices` | array | 否 | 0..3 个对象（`CSE_MAX_DIALOGUE_CHOICES = 3`） | 选项；超过 3 个 → `must be an array with at most 3 entries` |

选项对象：

| 字段 | 类型 | 必需 | 约束 | 说明 |
| --- | --- | --- | --- | --- |
| `text` | string | 是 | ≤127 字节 | 按钮文字；桌面端按钮宽 266px、移动端 232px，过长会溢出 |
| `next` | string 或 `null` | 否 | 目标节点 id / `null` / 省略 | 选中后跳转目标；`null`/省略 = 结束（`-1`）；未知 id → 报错 `nodes[i].choices[c].next references unknown node '...'` |

校验顺序（`cse_dialogue_parse_json()`）：先读全部节点与待解析的跳转名字 → 全部节点 id 注册完毕后再解析 `next`/`choices[].next` → 最后解析 `start`。所以**前向引用/回跳/自环都允许**，跳转目标只要在节点表里即可。校验器**不**检查不可达节点、循环或“结束节点是否存在”，这些由作者自己保证。

### 3.3 运行时语义（`engine/src/cse_demo.c`）

| 行为 | 说明 |
| --- | --- |
| 起始 | `cse_demo_init()` 把 `demo->dialogueNode` 设为 `start` 的索引 |
| 推进（无选项节点） | 桌面：`E` 或 `Enter`；或点击对话框卡片。移动端：点“对话”按钮。`advance_dialogue()`：`node->next >= 0` 则跳转；`node->next < 0`（即 `null`/省略）则**回绕到 `start`**（不是进入空白/结束状态） |
| 选项节点 | `E`/`Enter`/点击卡片不会推进，会提示“请先点选右侧的一个选项”；桌面数字键 `1`/`2`/`3` 或鼠标点击选项；移动端点击选项按钮。`select_choice()`：`choices[c].next >= 0` 则跳转，`-1` 则回绕到 `start` |
| 自环 | 允许，`next` 指向自己会原地刷新（播放点击音效） |
| 基准/自动模式 | 不读取当前对话状态；`benchmark_node_index()` 收集所有 `choiceCount==0` 的节点，按数组顺序每 3.6 s 轮换一个显示（因此基准报告里不会出现选项分支，只展示无选项节点）；`demo->dialogueNode` 本身不随基准轮换改变 |
| 存档 | 存档保存的是 `dialogueNode` **整数索引**（不是 id）；读档时若索引 `< 0` 或 `>= nodeCount` 则回退到 `start`。因此**增删节点或调整节点顺序会改变存档语义**（旧存档可能落到别的节点）；改对话结构后请同时清掉旧存档或做迁移 |
| 选项数 | 最多 3 个；布局在 `cse_demo_compute_layout()` 中固定为右侧竖排（桌面 x=650 w=266 h=29 gap=6；移动 x=566 w=232 h=31 gap=6） |
| 文本渲染 | 桌面正文 18px，行高 23px，最多 2 行；有选项时正文最大宽度 520px，无选项 790px；移动 16px，行高 20.5px，宽 338/572px。正文放不下会被截断（不会滚动/分页） |
| 说话人 | 桌面展示字体 18px，移动 17px；留空字符串也允许（会显示空名字），建议至少 1 个字符 |

### 3.4 最小对话示例（单节点、无分支）

```json
{
  "version": 1,
  "id": "minimal_talk",
  "start": "hello",
  "nodes": [
    { "id": "hello", "speaker": "观测员 · 岚", "text": "你好。按 E 或点击对话框继续。", "next": null }
  ]
}
```

### 3.5 带分支的最小示例（对应 `resources/data/demo_dialogue.json` 结构）

```json
{
  "version": 1,
  "id": "two_branch_demo",
  "start": "intro",
  "nodes": [
    { "id": "intro", "speaker": "观测员 · 岚", "text": "你想看哪一部分？",
      "choices": [
        { "text": "看看引擎做了什么", "next": "engine" },
        { "text": "回到开头", "next": "intro" }
      ] },
    { "id": "engine", "speaker": "引擎记录", "text": "这一段是引擎说明。", "next": "bye" },
    { "id": "bye", "speaker": "观测员 · 岚", "text": "演示结束。再次按 E 会从开头重新开始。", "next": null }
  ]
}
```

### 3.6 硬限制速查（对话）

| 项 | 上限 |
| --- | --- |
| 节点数 | 1..24 |
| 每个节点选项数 | 0..3 |
| `id` / `start` | 31 字节 |
| `speaker` | 63 字节 |
| `text` | 511 字节（但只显示 2 行，实际建议 ≤ 2 行可容纳字数） |
| 选项 `text` | 127 字节 |
| 显示行数 | 2 行（固定） |
| 对话文件大小 | ≤ 16 MiB |

---

## 4. 加载失败、错误码与启动行为

| `CseResult` | 值 | 数据/存储场景 |
| --- | ---: | --- |
| `CSE_OK` | 0 | 成功 |
| `CSE_ERR_INVALID_ARG` | -1 | 空指针等 |
| `CSE_ERR_IO` | -2 | 文件打不开/读失败/超过 16 MiB |
| `CSE_ERR_PARSE` | -3 | JSON 语法错误（错误信息含行列） |
| `CSE_ERR_FORMAT` | -5 | 字段类型、缺失、范围、重复、未知跳转目标等 |
| `CSE_ERR_CHECKSUM` | -6 | 存档 CRC 不匹配 |
| `CSE_ERR_VERSION` | -7 | 数据/存档版本不是 1 |
| `CSE_ERR_RANGE` | -8 | 存档写入值越界、基准无样本等 |

桌面端启动路径（`cse_app_desktop.c`）：

1. `load_scene_bundle()` 先读场景、再读对话；任一失败 → `fprintf(stderr, "scene load failed: ...")` / `dialogue load failed: ...` 并返回 **退出码 3**。
2. 资源加载成功但 `cse_demo_init()` 失败（如字体缺失、内存不足、缓存烘焙失败）→ 退出码 **2**。
3. 基准不达标 → 退出码 **1**（`--no-thresholds` 时仍写报告但退出码 0）；报告/IO 错误 → **2**。
4. 自检失败 → 退出码 **1**。

Android 端 `cse_app_android.c` 中 `cse_scene_load()` 失败会 `TraceLog(LOG_ERROR, ...)` 后 `CloseWindow()`（`android_main` 返回 2）；日志在 `logcat` 的 `raylib` tag 下。

改完数据后的最短自检路径：

```powershell
# 1) 只验证数据与解析（无需窗口；测试名以 engine/tests 实际为准）
ctest --test-dir build\tests -C Release --output-on-failure -R cse_test_data
# 2) 真实窗口 + 字体/音频 + 全链路自检（写出 reports/selftest.json 与 PNG）
.\build\engine\engine\Release\cse_demo.exe --selftest --report reports\selftest.json --screenshot reports\selftest.png
```

自检的 `data_scene` 项会报告 `N 角色 / N 道具 / N 预警区`，`data_dialogue` 会报告节点数与分支点数，可直接核对修改是否生效。

> 注意：JSON 的未知字段被忽略。拼错字段名（如 `telegraphs` 写成 `telegraph`）不会报错，只会按缺省处理。修改后请以自检/测试报告里的实际数量为准。

---

## 5. 存档二进制格式（`CSESAVE1`）

实现：`engine/src/cse_save.c`、`engine/src/cse_save.h`；默认路径：

| 平台 | 默认存档路径 | 说明 |
| --- | --- | --- |
| Windows 交互模式 | `saves/cse_demo.sav`（相对当前工作目录） | `--save PATH` 可覆盖；写盘用临时文件 + `MoveFileExA(..., MOVEFILE_REPLACE_EXISTING \| MOVEFILE_WRITE_THROUGH)` 原子替换（同目录先写 `<path>.tmp`） |
| Windows 自检 | `saves/cse_selftest_tmp.sav`（写死，测试后删除） | 不读用户存档 |
| Android | `internalDataPath/cse_demo.sav` | 由 raylib 的 `__wrap_fopen` 重定向：相对路径的写入落到应用内部目录；自检临时文件 `cse_selftest_tmp.sav` 同理 |

### 5.1 文件布局（小端、无填充歧义，共 **92 字节**）

```
偏移   大小  类型        字段
0      8     char[8]     magic = "CSESAVE1"（无结尾 NUL）
8      4     uint32 LE   version = 1（CSE_SAVE_FORMAT_VERSION）
12     4     uint32 LE   payloadSize = 72
16     4     uint32 LE   crc32（对紧随其后的 72 字节 payload 计算）
20     72    SavePayload 载荷（见 5.2）
合计：92 字节
```

> **易错点**：`cse_save.c` 里有一个未被使用的宏 `SAVE_HEADER_SIZE 16u`，它是过时的；实际 `SaveHeader` 结构体（`char[8] + 3 × uint32`）是 **20 字节**，载荷从偏移 20 开始。`engine/tests/test_save.c` 用 `SAVE_HEADER_BYTES = 20u` 校验。不要按 16 字节去解析。

### 5.2 `SavePayload` 字段（72 字节，`#pragma pack` 未使用，按自然对齐）

| 偏移 | 大小 | 类型 | 字段 | 说明 / 范围 |
| ---: | ---: | --- | --- | --- |
| 0 | 32 | `char[32]` | `sceneId` | 当前场景 `scene->id`；必须以 `\0` 结尾且非空（写入时校验；读档时 `memchr` 检查） |
| 32 | 4 | `float` (IEEE-754 binary32) | `playerX` | 主角世界 x；写入要求有限；读档要求有限 |
| 36 | 4 | `float` | `playerZ` | 主角世界 z |
| 40 | 4 | `float` | `playerRotDeg` | 主角朝向（度） |
| 44 | 4 | `int32` | `dialogueNode` | 对话节点数组索引（0 起）；`-1` 表示无；读档时越界回退到 `start` |
| 48 | 4 | `uint32` | `flags` | 位标志：bit0 `CSE_SAVE_FLAG_MUSIC`（音乐）、bit1 `CSE_SAVE_FLAG_EFFECTS`（音效）、bit2 `CSE_SAVE_FLAG_HUD`（**仅持久化，当前没有消费方**）；其他位保留 |
| 52 | 4 | `float` | `volume` | 音量 `[0.0, 1.0]`；写入/读取都校验范围；默认 0.55 |
| 56 | 4 | `uint32` | `reserved` | 当前恒为 0（写时 `memset` 清零）；**属于 CRC 覆盖范围**。为前向兼容保留，不建议在 v1 中挪用 |
| 60 | 4 | — | （隐式对齐填充） | 因为下一个字段是 8 字节对齐；写盘时被 `memset(&payload,0,...)` 清零，属于 CRC 覆盖范围 |
| 64 | 8 | `uint64` | `playTimeMs` | 演示累计时间 `(uint64_t)(demo->time * 1000.0f)`（毫秒） |
| 72 | — | — | 结束 | |

- 结构体直接 `fwrite`，依赖本机小端 + IEEE-754 float（x86-64 与 arm64 均满足；**不是**跨大端/跨 ABI 的稳定格式，若未来有 32 位或非 IEEE 平台需改成显式序列化）。
- CRC32：IEEE 802.3 反射算法，多项式 `0xEDB88320`，初值 `0xFFFFFFFF`，末尾取反；**只覆盖 72 字节 payload**（不含头部）。标准校验向量：`cse_crc32("123456789", 9) == 0xCBF43926`（测试已断言）。头部中的 `crc32` 字段自身不参与计算。
- 默认值（`cse_save_defaults()`）：`playerX=0, playerZ=0, playerRotDeg=45.0, dialogueNode=-1, flags=0x7, volume=0.55, playTimeMs=0, reserved=0`。

### 5.3 读取校验顺序（`cse_save_read()`）

1. 打开失败 → `CSE_ERR_IO`（`save: cannot open '...'`）
2. 读头 20 字节失败 → `CSE_ERR_FORMAT`（`truncated header`）
3. magic 不是 `CSESAVE1` → `CSE_ERR_FORMAT`（`bad magic`）
4. `version != 1` → `CSE_ERR_VERSION`（`unsupported version N`）——当前**不兼容**其他版本
5. `payloadSize != 72` → `CSE_ERR_FORMAT`（`unexpected payload size N`）
6. 读 72 字节 payload 失败 → `CSE_ERR_FORMAT`（`truncated payload`）
7. 头部之后还有额外字节 → `CSE_ERR_FORMAT`（`trailing data`）
8. CRC 不匹配 → `CSE_ERR_CHECKSUM`（`checksum mismatch`）
9. `sceneId` 无 `\0` 或为空 → `CSE_ERR_FORMAT`（`invalid scene id`）
10. 浮点非有限或 `volume` 超出 `[0,1]` → `CSE_ERR_FORMAT`（`payload values out of range`）
11. 通过后填 `CseSaveData` 返回 `CSE_OK`。

之后 `demo_load()`（`engine/src/cse_demo.c`）还会做**场景语义校验**：

- `save.sceneId` 与当前 `scene->id` 不一致 → 提示“读档失败：存档属于其他场景”，不改状态；
- `playerX^2 + playerZ^2 > (arena_radius − 0.75)^2 + 0.01` → “读档失败：存档坐标超出场景范围”；
- `dialogueNode` 超出 `[0, nodeCount)` 或为负 → 回退到 `dialogue->start`（**不**报错）；
- 成功则恢复位置/朝向/对话节点/flags/volume，并触发“已读档”提示与 `events.flagsChanged`（音量与音乐/音效开关随 `flags` 生效）。

`cse_save_write()` 写入前检查：`sceneId` 非空、各浮点有限、`volume ∈ [0,1]`；不检查 `dialogueNode` 是否在范围内（由调用方负责），也不检查 `flags` 未知位。路径过长（`<path>.tmp` 超过 1200 字节）→ `CSE_ERR_INVALID_ARG`。

### 5.4 手工检查 / 生成测试向量

用 Python 读取现有存档（示例，假设在仓库根）：

```python
import struct, binascii, pathlib
p = pathlib.Path("saves/cse_demo.sav")
b = p.read_bytes()
magic, ver, size, crc = struct.unpack_from("<8sIII", b, 0)
assert magic == b"CSESAVE1" and ver == 1 and size == 72 and len(b) == 92, (magic, ver, size, len(b))
payload = b[20:]
assert (binascii.crc32(payload) & 0xFFFFFFFF) == crc
# 格式: sceneId(32s) x(f) z(f) rot(f) dialogueNode(i) flags(I) volume(f) reserved(I) playTimeMs(Q)
sid, x, z, rot, node, flags, vol, reserved, play_ms = struct.unpack_from("<32sfffiIfIQ", payload, 0)
print("crc ok; scene:", sid.split(b"\0")[0].decode(), "pos:", (x, z, rot), "node:", node,
      "flags:", hex(flags), "vol:", vol, "reserved:", reserved, "play_ms:", play_ms)
```

（`<32sfffiIfIQ` 与 5.2 的偏移表一致：`32s` + `fff` + `i` + `I` + `f` + `I` + `Q` = 72 字节。）

### 5.5 存档扩展指南（给后续 AI）

当前没有版本迁移代码：`cse_save_read()` 只接受 `version == 1` 且 `payloadSize == 72`。新增持久字段时**必须**按下面步骤整体修改，不能只改结构体：

1. 修改 `CseSaveData`（`cse_save.h`）与 `SavePayload`（`cse_save.c`）；若加 64 位字段注意对齐（在 `playTimeMs` 后追加最省事，或复用 `reserved` 并保持总长 72 字节——但复用 `reserved` 属于不升版本的数据定义变更，旧档读进来会得到 0，可接受时也要在文档/测试里写清）。
2. 将 `CSE_SAVE_FORMAT_VERSION` 升为 `2`，并为 `version == 1` 写迁移分支：按旧 72 字节布局读取后填默认值（或用 `reserved` 设计时直接保持 v1）。
3. 更新 `cse_save_defaults()`、`cse_save_equal()`（逐字段比较）、`demo_save()` / `demo_load()` 的读写与范围校验。
4. 更新 `engine/tests/test_save.c`（真实往返、CRC 防篡改、截断/坏版本/尾随数据）以及 `cse_selftest.c` 的 `st_save()`（往返 + 篡改载荷被拒）。
5. 更新本文档 5.1–5.3 与 `docs/ACCEPTANCE.md` 中涉及存档的自检项说明。
6. 在 `docs/AI_GUIDE.md` 的“常见坑”里记录版本迁移与 `dialogueNode` 索引语义。

在测试里构造损坏存档可参考 `test_save.c`：篡改 payload 任一字节使 CRC 失配（或修改头中的 `crc32`）；截断到 `< 20` 或 `20..91` 字节；改 magic/version/payloadSize；在末尾追加 1 字节。自检 `st_save()` 的“篡改载荷被 CRC32 拒绝”是运行期最小回归。

---

## 6. 常见错误与排查

| 现象 / 报错 | 原因 | 处理 |
| --- | --- | --- |
| `unsupported scene version 0 (expected 1)` | 缺 `version` 或不是 1 | 加 `"version": 1` |
| `field 'ui.xxx' must be a string` | `ui` 少了某个字段（12 个都必需，包括不显示的 `hint_mobile`/`interactive_label`） | 补齐 |
| `field 'xxx' is too long (max N bytes)` | UTF-8 字节数超限（中文 3 字节） | 缩短；按字节算不是按字算 |
| `actors must be an array with 1..24 entries` | 0 个、25 个或类型错 | 调整数量 |
| `duplicate actor id 'x'` | 角色 id 重复 | 改名 |
| `nodes[i].next references unknown node 'x'` | 跳转目标不存在（前向/回跳都可以，但不能拼错） | 改 id 或补节点 |
| `nodes[i] has an empty or duplicate id` | 节点 id 空或重复 | 改名 |
| `start node 'x' does not exist` | `start` 不是任何节点 id | 修正 |
| 启动直接退出码 3 | 数据加载/解析失败；stderr 有具体字段 | 按错误信息修 JSON |
| 改了 `telegraphs` 数量但画面没变 | 字段名拼错（未知字段被忽略） | 对照本表；看自检的预警区计数 |
| 新增角色用了不认识的 `anim` | 静默回退为主角模型 | 用 2.5 表中的 6 个值之一 |
| 新增道具没显示 | `kind` 拼错或不是 `crystal`/`banner` | 用 `crystal` 或 `banner` |
| 旧存档读档后对话跳到了别的节点 | `dialogueNode` 存的是索引，节点顺序/数量变了 | 改对话结构后清掉 `saves/cse_demo.sav` 或实现迁移；读档只会对越界索引回退 `start`，未越界的旧索引仍会生效 |
| 读档提示“存档属于其他场景” | 修改了 `scene.id`，与存档里的 `sceneId` 不一致 | 改回 id，或删旧档 |

---

## 7. 相关文件

| 文件 | 作用 |
| --- | --- |
| `engine/src/cse_json.c/.h` | 严格 JSON 解析器与 DOM 查询 |
| `engine/src/cse_data.c/.h` | 场景/对话结构体、解析、校验、加载；硬限制宏 |
| `engine/src/cse_save.c/.h` | 存档结构、CRC32、原子写入、校验读取 |
| `engine/src/cse_demo.c` | 演示状态机、对话推进、存读档调用、UI 布局、缓存烘焙 |
| `engine/src/cse_app_desktop.c` | 命令行参数、资源路径、模式分发 |
| `engine/src/cse_app_android.c` | Android 资源路径与触屏入口 |
| `resources/data/demo_scene.json` | 当前演示场景数据（12 角色 / 7 道具 / 4 预警区 / 96 粒子） |
| `resources/data/demo_dialogue.json` | 当前演示对话（6 节点，1 个分支点） |
| `engine/tests/test_data.c`、`test_json.c`、`test_save.c` | 解析/数据/存档的回归测试 |
| `docs/AI_GUIDE.md` | 如何扩展内容、加字段、加模块与性能纪律 |
