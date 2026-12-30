# 用自己的 Agent 调用 Koma

> 本页命令以 macOS 为例。更新后的 Windows x64 1.3.2 包含 Agent Preview 6，提供同样的 9 个后台工具和 19 个窗口工具，可通过 `Koma.exe`、`koma.cmd` 和 Python SDK 调用。参见 [Windows 安装步骤、测试方法和平台差异](../apps/windows/README.md#windows-x64-agent)。

使用 [Koma 1.3.2](https://github.com/Filtain/Koma/releases/tag/v1.3.2)。后台模式提供 **9 个工具**，可在不打开窗口、不访问图库的情况下进行双路画质诊断、闭环参考图仿色、主动闭环自动基线调色、本机连拍相似聚类挑片、**17³/33³/65³ Adobe `.cube` 3D LUT 烘焙导出**、批量智能选片、试调并导出文件（含 10-bit HEIC、EXIF 保留与真场景线性 HDR Gain Map）。启用窗口控制后另有 **19 个工具**（共 **28 个工具**），完整覆盖窗口实时调色、主动闭环自动调色、连拍聚类与最佳挑片、3D LUT 导出、AI 蒙版、EXIF/镜头库读取、星标/色标/相册管理、虚拟副本与 A/B 分屏、智能选片、预设库读写、原子批同步与多副本批量交付导出。参考图解读和调色决策由你选择的 Agent 负责，Koma 无需模型密钥，并随仓附带标准暗房技能文档 [SKILL.md](../sdk/skills/koma-darkroom/SKILL.md)。

已接入旧包的客户端需更新应用路径。调用 `koma_describe` 应返回 `appName = Koma`、`appVersion = 1.3.2`、`renderVersion = 9`。`build` 在 macOS 上为 `120`，在 Windows 上为 `1.3.2.0`。要控制编辑窗口，请指向正在运行的同一份 `Koma.app` 或 `Koma.exe` 并单独授权。每款胶片只有一个公开 ID。打开旧照片时，省略 `recipeId` 保留原有成像，显式指定则套用当前版本。

## 连接自己的 Agent（全面适配 Claude / Codex / Cursor / 腾讯 WorkBuddy / DeepSeek Harness / 豆包工作台）

> **接入前说明：模型分两种工作模式（视觉能力决定上限）**
>
> | 接入模式 | 适用模型 | Koma 传输开关 | 实际调色能力与效果 |
> | :--- | :--- | :--- | :--- |
> | **模式一：多模态视觉双路模式（强烈推荐）** | GPT / Gemini / Claude / DeepSeek 视觉（如 `deepseek-flash`）/ 豆包视觉等 | 开启 `--include-images`（图形界面勾选「开启实时视觉预览图与取色」） | **效果最理想**：大模型既读取 Koma 的 13 点影调曲线、RGB 直方图、广色域与 OkLab 色偏数据，又能**亲自「看见」渲染成片、前后对比图、1:1 局部细节与参考图对比**，可准确判断肤色、构图、主体光影与主观审美。 |
> | **模式二：纯文本定量降级模式（效果受限）** | 无视觉能力的纯文本模型（如纯文本 DeepSeek-V3 / R1） | 省略 `--include-images`（安装脚本加 `--no-images`） | **仅能做数据分析，可能达不到理想效果**：模型看不到真实画面内容，只能根据曲线、直方图、色偏数值及 Koma 本地 GPU 的 `koma_auto_grade` / 35 卷闭环仿色结果做定量判断；适合基础批量校正，涉及主观审美与精细局部修图时建议换用视觉模型。 |

### 方式 A：图形界面一键自动安装（普通用户最推荐，零命令行）
1. 打开 `Koma.app`，点击顶部菜单栏「**文件 → 连接 AI 助手（一键安装 / 复制配置）…**」。
2. 弹窗会自动检测本机已安装的 **WorkBuddy、DeepSeek Harness（DSH NEXT）、Claude、Cursor、Codex、豆包工作台**，并默认使用 `~/Pictures/Koma-Input` 与 `~/Pictures/Koma-Output`（也可勾选自定义目录）。
3. 确认上方视觉模式开关（视觉模型保持勾选；纯文本模型取消勾选），点击「**一键自动安装**」即可——Koma 会自动备份原有配置（`*.bak-koma`）、无损合并 MCP 配置并安装内置暗房技能 `SKILL.md`；豆包工作台还会自动启动本地 `127.0.0.1` Streamable HTTP 服务并复制 URL 与 Bearer Token。
   - **DeepSeek Harness（DSH NEXT）**：自动热加载，无需重启即可使用。
   - **WorkBuddy / Claude / Cursor / Codex**：若客户端已打开，重启一次即生效。
4. 发行包中还附带了可双击运行的 `Install-Koma-Agents.command` 引导脚本，适合在打开 Koma 前一键完成全部配置。

### 方式 B：一行命令自动安装（开发者 / 自动化脚本）
`Koma.app` 内部已自包含安装器与技能（`Koma.app/Contents/Resources/agent/`），也可直接运行仓库脚本，零第三方依赖、自动备份、无损合并：

```bash
python3 scripts/install_agent_integration.py \
  --app build/release/Koma.app \
  --input ~/Pictures/Koma-Input \
  --output ~/Pictures/Koma-Output \
  --client auto
```
支持 `--client auto|all|claude|codex|cursor|workbuddy|deepseek|dsh|doubao`（DeepSeek Harness 默认 `--dsh-profile auto` 同时无损更新 `desktop` 与 `web` 两个 profile；可加 `--dry-run` 预览或 `--uninstall` 卸载；若所接模型**不具备视觉能力**，请追加 `--no-images` 切到模式二纯数据降级模式）。

### 方式 D：直接用 `koma` 命令行工具（CLI）操控 Koma（无需打开桌面窗口，或联动已打开窗口）
Koma 内置零依赖命令行工具 `koma`（打包在 `Koma.app/Contents/Resources/cli/koma`，也可直接通过 `Koma.app/Contents/MacOS/Koma --cli ...` 调用）：

1. **一键安装到 `PATH`**：在 Koma 菜单栏点「**文件 → 安装命令行工具（koma CLI）…**」，或终端运行：
   ```bash
   ./build/release/Koma.app/Contents/MacOS/Koma --cli install-cli
   ```
2. **常用暗房与自动化命令**（全部支持 `--json` 结构化输出，方便 Shell 脚本与 CLI Agent 调用）：
   ```bash
   koma doctor                                                       # 全链路体检（签名、Metal GPU 调色实效、全部客户端状态）
   koma stocks --search portra                                       # 检索 35 卷物理胶片 ID
   koma analyze photo.arw --reference ref.jpg -o compare.jpg         # 曝光/色偏诊断与 35 卷闭环参考图仿色
   koma auto-grade photo.jpg --intent editorial_film -o graded.jpg   # GPU 3 轮闭环自动定调并直接导出满分辨率成片
   koma grade photo.arw -o out.heic --recipe portra400_documentary \
        --ev -0.3 --paper glossy --color-space displayP3 --hdr       # 指定胶片/相纸/调色参数导出 10-bit P3 HDR
   koma batch ./raws -o ./graded --auto-grade editorial_film         # 整目录批量显影导出
   koma cull ./shoot && koma cluster ./shoot                         # 批量技术挑片与 Apple Vision 连拍聚类
   koma lut -o portra_look.cube --recipe portra400_documentary --size 65  # 烘焙 65^3 Adobe 3D LUT
   koma editor state                                                 # 实时查看/操控已打开的 Koma 桌面窗口
   koma agents install --client auto                                 # 一键配置全部 8 大桌面与 CLI AI 客户端
   ```

### 方式 C：仅复制配置 / 手动启停本地 HTTP MCP 服务
在「连接 AI 助手…」弹窗中也可点击「**仅复制配置**」手动粘贴，或随时通过「**文件 → 启动本地 HTTP MCP 服务（豆包 / WorkBuddy / DeepSeek）…**」与命令行 `--mcp-http` 启停本地 HTTP 桥接：
```bash
KOMA="./build/release/Koma.app/Contents/MacOS/Koma"

# 生成 Codex TOML / WorkBuddy JSON / DeepSeek Harness YAML / 豆包 HTTP 配置
"$KOMA" --mcp-config ~/Pictures/Koma-Input ~/Pictures/Koma-Output --include-images --editor --client codex
"$KOMA" --mcp-config ~/Pictures/Koma-Input ~/Pictures/Koma-Output --include-images --editor --client workbuddy
"$KOMA" --mcp-config ~/Pictures/Koma-Input ~/Pictures/Koma-Output --editor --client deepseek   # 纯文本 DeepSeek-V3/R1 省去 --include-images；视觉模型可加 --include-images
"$KOMA" --mcp-config ~/Pictures/Koma-Input ~/Pictures/Koma-Output --include-images --editor --client doubao --port 47219

# 手动启动本地回环 Streamable HTTP MCP（严格绑定 127.0.0.1 + 随机 Bearer Token + Origin 防护）
"$KOMA" --mcp-http ~/Pictures/Koma-Input ~/Pictures/Koma-Output --include-images --editor --toolset essential --port 47219
```

> 帮我给 Koma 当前这张照片提亮主体 0.3 EV，压暗天空 0.4 EV，保留现有蒙版。打开分屏让我看效果，等我确认后再导出 16 位 TIFF。

**授权范围**　授权保存在本机当前用户的 Koma 设置中，适用于这一版本共用的所有图库和同一账户下的本地客户端。图库备份不含此设置。窗口控制通过仅限当前 macOS 账户的本地 Unix 套接字通信，不监听网络端口。开启后，同一账户下的其他程序也能调用，包括查看当前列表、切换和导出输入目录以外的图库照片。只在可信的环境中开启。渲染进程在本机获取当前照片路径和编辑快照，工具响应不传回原片路径或 AI 蒙版像素。客户端能看到文件名、编辑参数、笔触及手填的装裱信息。启用图像返回后，客户端也可将预览图传给云端模型。关闭图像返回仍允许写出文件，独立拥有文件权限的客户端可自行读取。目录限制仅约束本次连接的工具调用。

## 让 Agent 参考另一张照片调色

> 参考我发的照片，先在当前原片上试调。保留构图和已有蒙版，给我看预览。选好后再应用，按原尺寸另存 16 位 TIFF。

1. Agent 可以直接看用户提供的参考图。若参考图在授权输入目录，用 `koma_preview` 只传 `input`，不必导入图库。窗口端先读 `koma_editor_state`，核对照片和 `revision`。
2. 构建 112 起（含当前 1.0.0 构建 114）的窗口连接会报告 `previewEdit: true`。下例给出 `koma_editor_preview` 参数，调用时换入真实版本值。每次从当前编辑重新试调，试样互不叠加，不改面板、图库和撤销历史。省略 `output` 就不写预览文件。

```json
{
  "revision": "<当前 revision>",
  "edit": {"grading": {"shadows": 0.12, "highlights": -0.08}},
  "output": "试调.jpg"
}
```

3. 选定后，用相同的 `revision`、`edit` 和可选的 `resetGrading` 调用一次 `koma_editor_apply`。不要带 `output` 或 `samples`。如果照片或参数已改变，重新读状态、核对照片并试调。用返回的新版本值分屏或导出。窗口导出只读取已应用的编辑。

**局部取色**　开启图像返回时，`koma_describe.maxColorSamples` 为 8。可给两种预览工具添加顶层 `"samples": [{"x": 0.48, "y": 0.36, "radius": 0.02}]`。位置相对修整后、装裱前的预览，左上角为原点。坐标范围 0–1，圆半径为短边的 0.001–0.1，默认 0.02，至少一个像素。按传入顺序返回每个圆的像素数 `pixels`、压缩前的逐通道 sRGB 中位数 `medianSRGB`（0–255）和可供蒙版定位的原片坐标 `sourceXY`。取色区域由 Agent 选择。读数仅适用于预览，不能用作线性 RAW 灰卡。

**旧包与权限**　`maxColorSamples` 为 0 或缺失时，省略 `samples`。没有图像返回权限仍可取得全局统计，或把 JPEG 保存到授权输出目录。没有 `previewEdit` 能力时，使用文件模式试调，直接调用窗口应用工具会写入图库。

## 窗口工具

先用 `koma_editor_state` 读取当前 `revision`。除状态和列表查询外，所有窗口请求都要传它。每次修改后使用响应中的新值。切换照片、人工修改或撤销后旧值失效。遇到 `stale_revision` 先重新读状态并核对照片，避免盲目重试。`editor_busy` 表示正在加载或交互，`editor_offline` 表示当前包未开启窗口控制。`savePending: true` 表示图库写入尚未成功，先处理磁盘空间或权限问题。窗口操作只改编辑记录，导出使用新文件；接口不提供删除原片、执行任意脚本或修改系统权限的操作。

| 工具 | 除 revision 外的参数与行为 |
| --- | --- |
| `koma_editor_state` | 无参数。返回照片 ID、文件名、当前编辑、版本和可否撤销、重做。没有打开照片时 `photoId` 为 null |
| `koma_editor_photos` | 当前筛选下的在线与离线照片，可选 `offset`，每页最多 100 张 |
| `koma_editor_select` | 用 `photoId` 打开列表中的在线照片。返回 `loadingPhotoId` 时等待状态中的 ID 与目标一致 |
| `koma_editor_apply` | `edit` 中只传要修改的字段。支持 `mode: "propose"`（附带 `proposalTitle` / `proposalSummary`）在 Koma 画布中弹出原生「**AI 调色提案审阅条**」并自动开启修改前后实时分屏对比，由用户点击「**采纳应用 / 存为新副本 / 放弃**」拍板（菜单「文件 → Agent 调色先提案由我拍板」可强制所有应用操作均先走审阅条）；`mode: "commit"`（默认）直接单步可撤销保存。支持胶片、全局调色、`corrections` 修整、`mount` 装裱和 `dateBack` 日期 |
| `koma_editor_mask` | `action` 可用 `add` 加 `mask`，`update` 加 `index` 和 `changes`，`remove` 加 `index`，或 `move` 加 `index` 和 `to`。索引从 0 开始。调整已有 AI 蒙版保留原选区。传 `strokes` 会替换该层全部笔触 |
| `koma_editor_view` | 可指定 `panel` 为 film、global、local、presets、mount、crop、optics、repair。后三项打开修整面板，响应中的 `photoTool` 表示子工具。局部面板下用 `index` 和 `overlay` 选中并显示蒙版。`compare` 控制分屏，`split` 取 0.02 至 0.98。只改界面 |
| `koma_editor_history` | `action` 为 `undo` 或 `redo`，与窗口共用历史。切换照片后历史重建 |
| `koma_editor_preview` | **双路并行检验**：默认查看当前照片，可带 `edit` 试调胶片、RAW 线性解码、修整和调色（可选 `resetGrading`）。**数据路**返回 13 点 `toneCurve`、分通道 `rgbCurves`/`rgbHistogram16`、真 Display P3/Rec.2020 `gamut`（`outOfSrgbPct`/`outOfP3Pct`/`channelClipPct`/`hueSectors`）、OkLab 三分区色偏、锐度 `quality`、异常标签 `anomalies` 及可选 `deltaFromOriginal`；**实图路**支持 `visualMode`（`current` / `compare` 前后并排 / `crop` 1:1 细节 `roi` / `scopes` 实图+曲线直方图 HUD）与 `maxEdge`（最高 2400px） |
| `koma_editor_export` | 必填 `output`，可选 `exportOptions`（支持 JPG / PNG / 10-bit HEIC / 16-bit TIFF、Display P3 等色彩空间，默认保留 EXIF 并移除 GPS）。使用当前编辑快照导出，含装裱和日期 |
| `koma_editor_presets` | `action` 支持 `list`（列出内置精选风格、基础预设和用户预设）、`apply`（按 `name` 或 `id` 套用，可选 `strength` 0.2–1.0 和 `includeMount`，单步可撤销）、`save`（将当前照片存为命名用户预设，可选 `includeFilm`/`includeMasks`/`includeMount`/`overwrite`）与 `delete`（删除用户预设） |
| `koma_editor_sync` | 将当前照片的胶片/暗房、调色和/或装裱配方一次性原子同步到 `photoIds`（1–100 张在线图库照片），默认不覆盖各目标照片的局部蒙版，并严格保留每张照片自身的裁剪、拉直、污点修复与 RAW 18% 灰卡 |
| `koma_editor_meta` | 资产管理与选片标记：`action` 支持 `update`（批量写 `rating` 0–5、`colorTag` 0–7、`favorite`）、`listAlbums`、`createAlbum`、`addToAlbum`、`removeFromAlbum`（网格视图下亦可直接调用） |
| `koma_editor_exif` | 读取当前照片或指定 `photoId` 的完整 EXIF/TIFF 拍摄信息（机身/镜头/焦距/光圈/快门/ISO/拍摄日期/RAW/分辨率）与 `KomaLensDB` 自动匹配的镜头光学配置 |
| `koma_editor_variant` | 非破坏虚拟副本管理：`action` 支持 `list`、`create`（首次自动保留原编辑为主方案，可附带新 `edit`）、`select`、`rename`、`delete`、`compare`（拉起画布实时 A/B 分屏对比）与 `clearCompare` |
| `koma_editor_batch_export` | 批量全分辨率导出 1–100 张在线图库照片，支持 `format`（`jpg`/`png`/`tiff16`/`heic`）、文件名前缀/后缀 `prefix`/`suffix`、`includeAllVariants` / `variantIds`（按 `<原名>_<副本名>` 批量导出同一原片的全部或指定虚拟副本）与 `exportOptions`（含 EXIF/GPS 开关） |
| `koma_editor_cull` | 对 1–50 张在线图库照片进行 AI 技术选片打分（锐度/对焦、曝光、裁切与动态范围），支持 `applyRatings: true` 与 `minStarToFavorite` 自动写回星标与收藏 |
| `koma_editor_auto_grade` | 主动闭环基线自动调色：按目标风格意图（`natural` / `editorial_film` / `airy_jp` / `cinematic_night` / `vivid_slide` / `silver_bw`，可选限定 `recipeId`）执行最多 3 轮本地 GPU 试渲，返回前后诊断。开启图像权限时可看实图。`apply: false` 只试调，`propose: true` 请求窗口审阅，直接应用后可单步撤销 |
| `koma_editor_cluster` | 本机离线连拍相似聚类与最佳挑片（`photoIds` 1–60 张，`distanceThreshold` 默认 `0.55`）：自动按视觉特征距离将连拍归堆并选出每组最锐利、曝光最佳的 `bestPick`，支持 `applyBestPickRatings: true`、`bestPickRating` 与 `favoriteBestPicks` 一键写回图库 |
| `koma_editor_export_lut` | 将当前窗口照片的物理胶片暗房与全局调色配方烘焙为标准 Adobe 3D `.cube` LUT（`size`: `17` / `33` / `65`，`colorSpace`: `sRGB` / `displayP3`），可用于达芬奇 Resolve、Final Cut Pro 及支持实时 LUT 的相机机身 |

## 显影版本与 RAW 灰卡

`koma_describe.renderVersion` 表示应用的当前版本（以实际调用结果为准），`koma_editor_state` 响应顶层的 `renderVersion` 表示照片正在使用的版本。旧照片重开后保留 v1–v8。要在窗口内切换到新版广色域光学暗房，传入 `edit.recipeId`，即使沿用同一款胶片也要显式传入。用同一款、同一配方升级显影会保留扫描风格，切换胶片或配方会恢复该片的默认扫描。也可以用 `edit.scannerHead` 显式指定。新文件默认使用当前显影版本。

启用胶片的 v7 及以上版本 RAW 支持 `edit.rawGray`。取样应来自同一幅未调色 RAW 中标准 18% 灰卡的线性 RGB，三通道依次排列，每项在 0.012 至 0.95 之间。可在窗口内取样后从状态中读取。不能用屏幕上的 sRGB 色值代替，也不要把读数直接跨相机、光源或曝光设置复用。窗口补丁省略此字段保留已有取样，传入空数组 `[]` 清除。仍在 v1–v6 的照片需要同时指定胶片才能写入新读数。

## 修整与导出参数

文件预览、文件导出和窗口编辑共用 `edit.corrections`。窗口调用只修改提供的字段，省略的参数保留原值。文件调用每次都从原片开始。以下是一次文件导出的完整请求，输出为 4∶5 竖幅的 Display P3 TIFF。

```json
{
  "name": "koma_export",
  "arguments": {
    "input": "街景.jpg",
    "output": "街景-竖幅.tiff",
    "edit": {
      "recipeId": "portra400_documentary",
      "corrections": {
        "angle": -1.2, "vertical": -8, "distortion": 3,
        "crop": [0.05, 0.05, 0.9, 0.9], "aspect": 0.8,
        "caRed": 0.5, "caBlue": -0.2,
        "spots": [{"mode": "heal", "x": 0.42, "y": 0.35, "sx": 0.45, "sy": 0.37, "radius": 0.01}]
      }
    },
    "exportOptions": {"colorSpace": "displayP3", "longEdge": 2048}
  }
}
```

| 字段 | 含义 |
| --- | --- |
| `turns`、`angle` | 顺时针旋转 90° 的次数取 0、1、2、3，拉直角度为 −45 至 45 度 |
| `horizontal`、`vertical`、`distortion` | 分别是水平透视、垂直透视、镜头畸变，各取 −100 至 100。自动收边 |
| `crop`、`aspect` | 旋转与校正后的归一化矩形 [左, 上, 宽, 高]，左上角为原点。宽高至少 0.01，不能越界。`aspect` 为宽除以高，取 0.05 至 20，在矩形内居中套用。恢复全图时同时传 `crop: [0,0,1,1]` 和 `aspect: 0` |
| `caRed`、`caBlue` | 红、蓝通道相对绿色的径向采样偏移，−10 至 10，单位为千分之一 |
| `spots` | 传入时完整替换，最多 100 个，空数组清除。原片坐标 `x,y` 为目标，`sx,sy` 为取样，范围 0–1。`radius` 为原片短边的 0.001–0.15。`mode` 默认 `heal`，可选 `clone`。`feather` 和 `opacity` 取 0–1，默认 0.4 和 1 |

`koma_export`、`koma_editor_export` 和 `koma_editor_batch_export` 接受顶层 `exportOptions`。这些选项不写入照片或撤销记录。省略时使用原尺寸、sRGB 和 JPEG 质量 95。

成功时读取 `width`、`height`、`bitsPerChannel` 和 `colorSpace` 核对成片。导出从原片渲染。保持输入像素尺寸时，留意裁剪、旋转和装裱是否改变了画幅，省略缩放参数。预览尺寸与参考图尺寸都不决定成片尺寸。

- `colorSpace` 可选 `sRGB`、`displayP3`、`adobeRGB`、`proPhotoRGB`、`rec2020`。v8 及以上版本从 Rec.2020 广色域工作空间经单次感知色域映射输出目标色彩空间，并写入标准 ICC 配置或色彩标记（不再经过 sRGB 中转）。
- `longEdge`、`shortEdge`、`percent` 和宽高限制四组只能选一组。`width` 与 `height` 可单独使用，同时给出时按矩形范围等比缩放，含装裱。像素为 1–32768 的整数，百分比为 1–400 的整数。
- `allowUpscale` 默认为 false。`jpegQuality` 为 1–100 的整数。文件重名时实际名称见响应中的 `output`。
- 默认保留拍摄信息并去除 GPS。可设置 `keepMetadata: false` 关闭保留，或显式设置 `stripGPS: false` 保留 GPS。Windows 保留能解析的常用 EXIF 拍摄字段，不复制专有 MakerNote。

## 从源码调用

[Python 客户端](../sdk/python/koma_agent.py) 只依赖标准库。先打开同一应用包、启用窗口控制并选中照片。从 Koma 根目录运行下面的示例。`call` 可调用 MCP 同名工具，`KomaError.code` 提供机器可读的错误码。以下示例会实际新增一层蒙版，使用窗口的撤销功能可以恢复。

```python
from pathlib import Path
from tempfile import TemporaryDirectory
from sdk.python.koma_agent import Koma

app = Path("build/release/Koma.app")
with TemporaryDirectory() as work, Koma(app, work, work, editor=True) as k:
    current = k.state()
    if not current["photoId"]:
        raise RuntimeError("请在 Koma 中打开一张照片")
    updated = k.mask(current["revision"], "add",
                     mask={"kind": 2, "name": "中心提亮", "ev": 0.35,
                           "x": 0.5, "y": 0.45, "u": 0.3, "v": 0.4})
    print(k.call("koma_editor_preview", revision=updated["revision"]))
    k.call("koma_editor_view", revision=updated["revision"], compare=True, split=0.5)
```

命令行启动图形界面可用 `"$koma" --editor "/完整路径/街景.jpg"` 临时启用窗口控制，不改动已保存的授权。在 `--mcp-config`、`--mcp` 或 `--agent` 两个目录参数后添加 `--editor` 才会公开窗口工具。例子为 `echo '{"name":"koma_editor_state"}' | "$koma" --agent "$src" "$dst" --editor`。

Python SDK 使用 `k.editor_auto_grade(revision, apply=False, propose=True)` 将自动调色结果交给窗口审阅。客户端开启窗口工具后，仍需在 Koma 中确认访问权限。Windows 的菜单授权可在同一账户和安装位置记住，命令行打开窗口的临时授权随该窗口关闭而结束。

## 七类蒙版

后台 `edit.grading.masks` 和窗口工具使用相同的参数。坐标相对解码后、尚未修整和装裱的原片，左上角为 [0,0]，右下角为 [1,1]。每张图最多 12 层、合计 16000 个笔触点。局部曝光 `ev` 范围 −4 至 +4，另有 `contrast`、`highlights`、`shadows`、`temp`、`tint`、`saturation`，范围 −1 至 +1。支持 `enabled`、`inverse`、`opacity`、`feather` 和名称。微调总开关关闭时需显式设置 `grading.enabled` 为 true。

| kind | 选区 | 参数 |
| --- | --- | --- |
| 0 | 画笔 | `strokes` 的每笔包含 `points`、`radius`、`softness`、`flow`。半径为短边的 0.005 至 0.3，正流量涂抹、负流量擦除，在反选前生效 |
| 1 | 线性 | 从 `x,y` 到 `u,v`，起点侧权重高 |
| 2 | 径向 | 圆心 `x,y`，横纵半径 `u,v` |
| 3 | 亮度 | `low` 至 `high`，取 0 至 1 |
| 4 | 颜色 | `red,green,blue` 为 0 至 1 的 sRGB，`tolerance` 为 0.01 至 0.5 |
| 5 | 主体 | Mac 使用 Vision，Windows 使用本地 ONNX |
| 6 | 天空 | Mac 使用 Core ML，Windows 使用本地 ONNX |

任意选区均可叠加笔触。主体和天空根据当前照片生成，不接受外部 `raster`。识别失败返回 `mask_failed`，不提交这次修改。可以改用画笔或渐变。

## 命令行快速试用

从 Koma 仓库根目录执行。将两个目录和文件名换成本机已有的路径。第一条命令仅在终端打印可供合并的 JSON 配置。下面的调用无需 Python。

```sh
koma="$PWD/build/release/Koma.app/Contents/MacOS/Koma"
src="$HOME/Pictures/Koma Input"
dst="$HOME/Pictures/Koma Output"
"$koma" --mcp-config "$src" "$dst"

"$koma" --agent "$src" "$dst" <<'JSON'
{"name":"koma_list_photos"}
{"name":"koma_preview","arguments":{"input":"街景.jpg","output":"原片预览.jpg"}}
{"name":"koma_preview","arguments":{"input":"街景.jpg","output":"暖色预览.jpg","edit":{"recipeId":"portra400_documentary","grading":{"shadows":0.15,"highlights":-0.2,"temp":0.06}}}}
JSON
```

确认参数后单独导出。每次都从输入文件开始，需传入整套参数。重名自动追加编号，读取返回值中的 `output` 确认实际文件名。

```sh
"$koma" --agent "$src" "$dst" <<'JSON'
{"name":"koma_export","arguments":{"input":"街景.jpg","output":"街景.tiff","edit":{"recipeId":"portra400_documentary","grading":{"shadows":0.15,"highlights":-0.2,"temp":0.06}}}}
JSON
```

## 后台文件接口 v1

`--mcp` 使用 [MCP stdio](https://modelcontextprotocol.io/specification/2025-11-25/basic/transports)，通过 `tools/list` 获取 JSON Schema，再用 `tools/call` 调用。`--agent` 直接使用同样的 `name` 和 `arguments`，每行一条 UTF-8 JSON 请求和响应。两种模式都依次接收输入与输出目录，可在末尾添加 `--include-images`。一次连接可连续处理多张照片，复用本机渲染引擎。Mac 使用 Metal，Windows 使用 OpenCL。

| 工具 | 参数 | 结果 |
| --- | --- | --- |
| `koma_describe` | 空对象 | 应用名、应用版本、构建号、接口与渲染版本、图像开关、`capabilities`（`diagnostics`/`referenceMatch`/`presets`/`batchSync`）以及 35 款胶片。以 `profiles` 的键作为 `recipeId`。命令行另附完整工具定义 |
| `koma_list_photos` | 可选整数 `offset` | 按文件名排序，每页最多 100 个。若有 `nextOffset`，作为下页偏移。按扩展名筛选，不保证解码成功 |
| `koma_analyze` | `input`，可选 `reference`（参考图文件名）和 `edit` | 返回完整定量画面诊断 `diagnostics`（影调分位、16 档直方图、三分区 OkLab 色偏、彩度、肤色、暗角/亮部占比与 5 色卡）；传入 `reference` 时额外返回 `referenceDiagnostics`、定量差值 `delta` 和 3 套可直接传给 `koma_preview`/`koma_editor_apply` 的仿色候选方案 `proposals` |
| `koma_auto_grade` | `input`，可选 `intent`、`recipeId`、`visualMode`、`maxEdge`、`output` | 返回收敛后的 `edit`、逐轮 `trace`、前后诊断、评分和异常变化。将 `edit` 传给导出工具可生成成片 |
| `koma_cull` | 可选 `inputs`，最多 50 张 | 按技术质量排序，返回各项评分、异常和建议星级 |
| `koma_cluster` | 可选 `inputs`，最多 60 张，`distanceThreshold` 默认 0.55 | 返回分组、相似距离与各组最佳照片。Mac 使用 Apple Vision，Windows 使用 HOG 和 OkLab。两端距离的数值分布不同，改变阈值可能改变分组与入选照片 |
| `koma_export_lut` | `output`，可选 `edit`、`size`、`colorSpace`、`title` | 导出 17³、33³ 或 65³ 的 sRGB 或 Display P3 三维 LUT。局部蒙版会被排除并返回 `warnings` |
| `koma_preview` | `input`，可选 `edit`、`samples` 和 JPEG 文件名 `output` | 返回预览宽高、归一化平均亮度 `meanLuma`、暗部和高光截断百分比 `shadowClipPct`、`highlightClipPct` 与完整定量诊断 `diagnostics`。省略输出名不写文件。开启图像返回时，MCP 附带 JPEG 内容块，命令行附带 `jpegBase64` |
| `koma_export` | `input`、`output`，可选 `edit` 和 `exportOptions` | 复用编辑器导出设置。支持 JPEG、PNG、16 位 TIFF 和 HEIC。返回实际文件名和编码格式 |

- 仅接受目录直接下属的单个文件名。拒绝隐藏文件、子目录、绝对路径、输入符号链接和未知字段。输出只新建，不能覆盖或删除。预览长边约 1600 像素，颗粒与锐化效果应以全尺寸为准。
- 省略 `recipeId` 时可直接使用 `edit.grading` 与 `edit.corrections`。启用胶片时，可用 `userExposureEv` 调整显影曝光，`enableGrain` 默认为 true，`formatMm` 默认为 36。`outputMode` 为 0 时按胶卷扫描或透射，1 至 3 分别选择光面、绒面、哑光。只有彩色负片扫描支持额外扫描头，`portraScan1` 仅适用于 `portra400_documentary`。
- `grading.exposureEv` 单位为 EV，范围 −1.5 至 +1.5。多数双向滑杆使用 −1 至 +1，例如 `shadows: 0.15` 对应面板 +15。支持色温、色调、曲线、八色 HSL、分区色轮、质感、细节和暗角。局部蒙版见上表。
- 单行请求上限 1 MiB。工具失败返回 `ok: false` 和 `error.code`、`error.message`，可修正后重试。MCP 工具错误另标记 `isError`，协议错误按 JSON-RPC 返回。命令行读到 EOF 后退出，全部成功为 0，任一请求失败为 1，启动参数或资源错误为 2。

## 构建与验证

使用[主工程构建环境](../README.md)。已有同名应用时，给构建脚本传入未占用的新路径，后续测试使用同一路径。最后两项通过 uv 启动隔离的 MCP Python 测试客户端。测试前退出该包的其他窗口。最后一项可在应用路径后追加一张同时包含主体和天空的 JPEG，以覆盖本机 AI 识别和保存。

```sh
app="$PWD/build/release/Koma.app"
bash apps/macos/scripts/build.sh "$app"
bash tests/macos/Check-Koma.command "$app"
python3 -B tests/macos/p7.py "$app"
python3 -B tests/macos/agent.py "$app"
python3 -B tests/macos/agent_multiclient.py "$app"
uv run --no-project --with 'mcp>=1.12,<2' python -B tests/macos/agent_mcp.py "$app"
uv run --no-project --with pillow python -B tests/macos/agent_systematic.py "$app"
uv run --no-project --with 'mcp>=1.12,<2' --with pillow python -B tests/macos/agent_editor.py "$app"
```
