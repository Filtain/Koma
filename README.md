<h1 align="center">Koma</h1>

<p align="center">
  <strong>一款真正属于 AI 时代的开源物理胶片暗房与专业调色软件 · An open-source optical film darkroom &amp; color-grading studio built for the AI era.</strong>
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/Code-Apache--2.0-blue.svg" alt="Code: Apache-2.0" /></a>
  <a href="SPEKTRAFILM_LICENSE.txt"><img src="https://img.shields.io/badge/Film%20Profiles-CC%20BY--SA%204.0-lightgrey.svg" alt="Film Data: CC BY-SA 4.0" /></a>
  <a href="#快速开始"><img src="https://img.shields.io/badge/macOS-Apple%20Metal-black.svg" alt="macOS: Apple Metal" /></a>
  <a href="docs/Agent.md"><img src="https://img.shields.io/badge/AI%20Agent-MCP%20%C2%B7%20CLI%20%C2%B7%20Python%20%C2%B7%20Skill-emerald.svg" alt="AI Ready: MCP · CLI · Python" /></a>
</p>

<p align="center">
  <a href="#简体中文">简体中文</a> · <a href="#english">English</a>
</p>

<p align="center">
  <img src="docs/assets/koma-hero.png" alt="Koma — 物理光学胶片暗房 · AI 专业调色" width="84%" />
</p>

---

## 简体中文

> **一款真正属于 AI 时代的开源专业调色软件。不是套滤镜，也不是一张死板的 LUT。**
> **Koma** 运行在 macOS（Apple Metal）上：它通过**严格模拟物理光学胶片暗房**来重构照片色彩；把日常胶片后期所需的修图、蒙版、装裱与图库功能完整集成在一个原生应用里；并且**原生面向主流 AI Agent 开放标准化调色工具接口**——让 AI 沿着专业调色流程操作真实暗房工具，而不是涂抹重绘像素，从根源杜绝像素破坏与画面幻觉。

### 为什么做 Koma？—— 物理光学暗房，也是属于 AI 的专业调色台

市面上大多数胶片软件的做法，是在已经裁切过的 sRGB 画面上「盖一层固定 LUT 或调色滤镜」——一旦曝光偏差或光比复杂，高光立刻发死、肤色偏移、暗部断层。

与此同时，越来越多人开始尝试直接让 AI 帮忙仿色修图。但生成式 AI 在直接改图时，往往会造成**像素破坏、纹理失真与图案混乱**，在色彩精准度和动态宽容度上也远难令人满意。AI 修图缺的不是再画一遍像素，而是一套**规范的调色流程**和一款**真正专业、可供操控的调色工具**。

Koma 在 Apple Metal GPU 上完整重走一遍**光线穿过胶片乳剂与暗房光学印相的真实物理过程**，并把这套非破坏专业工具台同时交到你和你的 AI Agent 手中：

```mermaid
flowchart LR
    A["RAW / 数码原片<br/>线性 Rec.2020 光场"]
    B["1. 负片光谱曝光与显影<br/>81 波段（380–780 nm）<br/>染料密度 · 迫冲 · 光晕 · 颗粒"]
    C1["光学放大机 + RA-4 相纸<br/>二向色放大头 · Endura 相纸<br/>光面 / 绒面 / 哑光 · 预闪"]
    C2["专业底片扫描仪<br/>原扫描 / 窄带 / 宽带光源<br/>柔顺胶片高光滚降"]
    D["2. 现代调色与后期<br/>7 类 AI 蒙版 · 修整 · 装裱<br/>Display P3 & 16-bit TIFF"]

    A --> B
    B --> C1
    B --> C2
    C1 --> D
    C2 --> D
```

| 维度 | 普通滤镜 / LUT 软件 | Koma 物理光学暗房 |
| :--- | :--- | :--- |
| **色彩生成原理** | 静态 RGB 颜色映射 | 81 波段光谱曝光、化学染料密度耦合与真实相纸特性曲线 |
| **曝光与高光表现** | 提亮/压暗容易死白、偏色 | 自然胶片肩部滚降，曝光与迫冲像真实底片一样可预测 |
| **印相与扫描质感** | 单一固定风格 | 实时切换 **RA-4 光学相纸**（光面/绒面/哑光）与 **扫描仪光源头** |
| **修图工作流** | 套完滤镜还要导进其他软件精修 | 胶片暗房 + 调色 + AI 蒙版 + 几何修整 + 装裱 + 图库一站闭环 |
| **AI 调色方式** | 黑盒「一键美化」，或生成式改图导致像素破坏、细节走样 | 原生开放 **MCP / CLI / Python** 专业工具接口，无像素破坏、无幻觉，滑杆全程可微调 |

<p align="center">
  <img src="docs/assets/koma-compare.png" alt="数码原片与 Koma 物理光学暗房对比" width="76%" /><br />
  <sub>左：数码直出原片 · 右：Koma 81 波段物理暗房（Kodak Gold 200 · RA-4 绒面）实渲对比</sub>
</p>

---

### 日常胶片修图所需的功能，全部原生集成

不用在 RAW 解码器、胶片插件、修图软件和加边框工具之间来回倒腾，Koma 在一个原生 macOS 应用内完整覆盖从导入到成片的全流程：

- **全部 35 款实测物理胶片（桌面端 + 引擎 + AI 全面开放）**：底部胶片坞常驻 6 款招牌卷直达（Gold 200 / Portra 400 / PRO 400H / CineStill 800T / Velvia 50 / Tri-X 400），一键打开**物理胶片库（快捷键 `F`）**即刻选用全部 35 款胶片——涵盖彩色负片（16）、电影卷（7）、反转片（4）与黑白胶片（8）。
- **物理暗房与多核 RAW 管线**：多核并发 LibRaw 解码、显影前线性色温/色调（Kelvin/Tint）与 4 档高光重建、内置光学镜头库与线性暗角校正、底片曝光、推拉迫冲、18/36/56/120mm 画幅颗粒尺度、**独立颗粒强度（0–200%）与光学光晕（0–200%）滑杆**、放大机暖度与印相曝光、RAW 18% 灰卡白平衡，以及光学相纸 / 扫描仪输出切换。
- **XDR 显示、专业修图与暗房创作**：画布 100%–400% 缩放平移（`≥ 1.5×` 按需解码 **HD 3200px**，裁图后保持原生 16-bit Display P3 Metal 视口）、**Apple XDR / EDR 高动态高光预览**、**2-Up / 4-Up 多图同步缩放选片对比**、桌面端一键 **AI 闭环定调**与 **Apple Vision 连拍聚类**、非破坏**虚拟副本与实时 A/B 分屏对比**、**35 款全胶片 GPU 闭环迭代仿色**、**半格双联拼图**、**物理毫米比例灯箱看片台与接触印相表导出**，以及 **Lightroom Classic / Capture One 只读挂载与 Adobe XMP Sidecar 读写**。
- **现代非破坏调色与 7 类局部蒙版（含本机离线 AI）**：曝光/曲线/8 色 OkLCH HSL/点颜色/四分区色轮/黑柔与直闪，以及画笔、线性、径向、亮度、颜色与离线 **Vision 智能主体 / CoreML 天空分割**。
- **中英双语、EXIF 索引与全链路交付**：顶部一键切换 `EN / 中文`（同步原生菜单与导出面板）；SQLite 非破坏图库完整索引机身/镜头/焦段/光圈/ISO 并支持即时筛选；支持持久化**导出配方预设**、**33³/65³ Adobe `.cube` 3D LUT 烘焙导出**、完整 EXIF 保留、Display P3 软打样、**JPG / PNG / 10-bit HEIC / 16-bit TIFF** 以及**真场景线性 HDR Gain Map** 导出。

<p align="center">
  <img src="docs/assets/koma-gallery.png" alt="Koma 经典胶片画册样片（Gold 200 / PRO 400H / 800T）" width="78%" /><br />
  <sub>Koma 物理暗房实渲样片：Kodak Gold 200（RA-4）· Fujifilm PRO 400H · CineStill 800T</sub>
</p>

---

### 原生面向 AI Agent 的专业调色接口 —— 工具驱动，零像素破坏、零幻觉

Koma 原生面向主流 AI Agent（**Claude、Codex、Cursor、腾讯 WorkBuddy、DeepSeek Harness、豆包工作台、Antigravity** 等）开放标准化工具接口（**MCP — `stdio` 与本地 `Streamable HTTP`**、命令行 JSONL 与零依赖 Python SDK），**软件本身无需任何模型密钥**，并同时兼容多模态视觉模型（GPT / Gemini / Claude / DeepSeek 视觉 / 豆包）与纯文本推理模型（DeepSeek-V3 / R1 定量双路数据模式）。

与让生成式模型直接重绘图像不同，在 Koma 中，AI 并不是凭空「改画」，而是**严格沿着专业调色软件的标准流程，通过调用真实暗房与调色工具来完成调整**——所有曝光、胶片化学、相纸曲线、HSL、色轮与蒙版都以非破坏数学管线实时运算在你的 RAW / 原片上。因此**绝不会发生像素破坏、图案错乱或 AI 幻觉**：照片的每一处光学细节都原样保留，且 AI 调出的每一步参数都透明可见、随时可手工微调或一键撤销。

- **双路并行检验（数据路 + 实时视觉路）**：AI 每次检验同时核对两套信息——**数据路**读取 13 点影调曲线、分通道 RGB 曲线与直方图、真 Display P3/Rec.2020 广色域与分通道裁切、OkLab 三分区色偏、锐度评分与异常标签；**实图路**实时查看渲染成片、前后并排对比（`compare`）、1:1 局部细节裁剪（`crop`）或内嵌曲线/直方图 HUD（`scopes`）。
- **35 款全胶片闭环参考图仿色**：把目标照片和参考图交给 `koma_analyze`，同时返回 `TARGET | REFERENCE` 并排对比实图、定量差值，并在真实 Metal 81 波段引擎上迭代收敛出 3 套可一键试渲的暗房方案。
- **主动式全流程窗口协同（9 无头 / 28 窗口工具）**：除试调、应用、AI 蒙版、预设库与原子批同步外，还全面支持**本地 GPU 闭环自动基线调色（`koma_auto_grade` / `koma_editor_auto_grade`）**、**离线 Apple Vision 连拍相似聚类与最佳挑片（`koma_cluster` / `koma_editor_cluster`）**、**33³/65³ `.cube` 3D LUT 导出（`koma_export_lut` / `koma_editor_export_lut`）**、**智能初筛选片（`koma_cull` / `koma_editor_cull`）**、**星标/色标/相册管理（`koma_editor_meta`）**、**EXIF 与镜头光学读取（`koma_editor_exif`）**、**虚拟副本与 A/B 对比（`koma_editor_variant`）**，以及**多副本全分辨率批量导出（`koma_editor_batch_export`）**。
- **随仓附带标准暗房技能**：直接加载 [`sdk/skills/koma-darkroom/SKILL.md`](sdk/skills/koma-darkroom/SKILL.md)，你的 Agent 就能按「诊断 → 选胶片与介质 → 全局平衡 → 局部光影蒙版 → 预设与同场同步」的五步法专业修图。

**像这样直接指挥你的 AI：**

> 「帮我参考 `ref_portra.jpg` 调一下当前这张人像：用 Kodak Portra 400 + RA-4 绒面相纸打底，加一个 AI 主体蒙版把人物提亮 0.25 EV，拉出分屏让我看肤色。我确认满意后再把这套风格同步到这组其余照片上，别动其他照片的裁剪。」

<p align="center">
  <img src="docs/assets/koma-studio.png" alt="Koma 原生 macOS 暗房工作台界面" width="80%" /><br />
  <sub>你与 AI Agent 共同操控的原生 macOS 暗房工作台：实时 RGB 直方图、81 波段暗房控制与胶片坞</sub>
</p>

---

### 快速开始

#### 方式一：直接下载 macOS 应用
前往 **GitHub Releases** 下载最新签名包 `Koma-*-macOS-arm64.zip`，解压后打开 `Koma.app` 即可使用（需要 macOS 14.0+ / Apple Silicon）。

#### 方式二：从源码编译
需要 **macOS 14.0+**、**Xcode Command Line Tools** 与 **Python 3.10+**。

```bash
git clone https://github.com/Filtain/Koma.git
cd Koma

# 校验（或在缺失时自动下载）LibRaw 与 CoreML 天空分割模型
bash scripts/fetch_assets.sh

# 编译并签名正式版 Koma.app
bash apps/macos/scripts/build.sh build/release/Koma.app

# 可选：运行离线自检（签名、Metal 渲染、图库备份与重开）
bash tests/macos/Check-Koma.command build/release/Koma.app
```

#### 接入你的 AI Agent（全面适配 Claude / Codex / Cursor / 腾讯 WorkBuddy / DeepSeek Harness / 豆包工作台）

> **模型能力分级说明**：Koma 的 Agent 接入分为两种模式——**具备视觉能力的多模态模型**（开启 `--include-images`，如 GPT / Gemini / Claude / `deepseek-flash` / 豆包视觉）既能分析直方图与曲线数据，又能亲自「看图」核验成片、对比图与局部细节，**整体效果最好**；**无视觉能力的纯文本模型**（加 `--no-images`）只能依靠曲线与色偏等数值指标做定量判断，无法直接查看画面内容，**可能达不到很理想的主观调色效果**。

**方式一（普通用户最推荐，零命令行）：在 Koma 图形界面一键自动安装**
- 打开 `Koma.app`，点击菜单栏「**文件 → 连接 AI 助手（一键安装 / 复制配置）…**」，Koma 会自动检测本机已安装的 **腾讯 WorkBuddy / CodeBuddy**、**DeepSeek Harness（DSH NEXT 桌面 + CLI）**、**豆包工作台**、**Claude（Desktop + Code CLI）**、**Cursor**、**Codex（Desktop + CLI）**、**Gemini CLI**、**OpenCode**，点一次「**一键自动安装**」即可自动备份原配置（`*.bak-koma`）、无损合并 MCP 并写入 `Koma.app` 内置的暗房技能 `SKILL.md`（也可双击发行包里的 `Install-Koma-Agents.command` 完成向导式接入）。
- 点击菜单栏「**文件 → 安装命令行工具（koma CLI）…**」即可将 `koma` 安装到 `~/.local/bin/koma`，直接在终端或脚本中操控暗房显影、参考图仿色、批量导出、3D LUT 烘焙及已打开的桌面窗口（`koma doctor` / `koma stocks` / `koma auto-grade` / `koma grade` / `koma batch` / `koma editor`）。
- 豆包工作台点击后会自动启动仅限 `127.0.0.1` 的加密 Streamable HTTP MCP 服务（默认 `--toolset essential` 精简工具集防止工具数超限）并复制 URL + Bearer Token。
- Koma 内置 MCP `prompts/list`（自动注册 `/koma:darkroom_grade` 等斜杠工作流）、只读工具 `annotations` 自动审批提示与 `null` 参数宽容解析，详见 [docs/Agent.md](docs/Agent.md)。

**方式二（开发者 / 自动化脚本）：一行命令自动接入并安装暗房 Skill**（支持 `auto` / `all` / `claude` / `codex` / `cursor` / `workbuddy` / `deepseek` / `doubao`，无损合并现有配置；纯文本无视觉模型追加 `--no-images`）：

```bash
python3 scripts/install_agent_integration.py \
  --app build/release/Koma.app \
  --input ~/Pictures/Koma-Input \
  --output ~/Pictures/Koma-Output \
  --client auto
```

**方式三：直接复制给你的 AI Agent 自动配置**（Claude Code、Codex、Cursor、WorkBuddy、Antigravity 等）：

```text
请帮我把本地的 Koma 接入为 MCP 服务，并加载它的暗房调色技能：
1. 找到本机的 Koma.app（优先检查 /Applications/Koma.app 或当前仓库的 ./build/release/Koma.app）。
2. 如目录不存在先创建 ~/Pictures/Koma-Input 和 ~/Pictures/Koma-Output，然后运行 "<Koma.app>/Contents/MacOS/Koma" --mcp-config ~/Pictures/Koma-Input ~/Pictures/Koma-Output --editor 生成标准 mcpServers.koma 配置。
3. 把 mcpServers.koma 合并写入我的 MCP 配置文件（保留我已有的其他服务），并加载 sdk/skills/koma-darkroom/SKILL.md（如果当前客户端支持技能文件）。
4. 连上后调用一次 koma_describe 验证连通性；如果我需要实时窗口协同调色，提醒我在 Koma 菜单栏开启「文件 → 允许 Agent 控制编辑窗口」。
```

如果你偏好手动配置，也可以在 Koma 菜单栏点击「**文件 → 复制 Agent 连接配置…**」，或终端运行以下命令生成 MCP 配置：

```bash
./build/release/Koma.app/Contents/MacOS/Koma --mcp-config \
  ~/Pictures/Input ~/Pictures/Output --editor
```

也可以直接用零依赖 Python SDK（[`sdk/python/koma_agent.py`](sdk/python/koma_agent.py)）批量驱动：

```python
from pathlib import Path
from sdk.python.koma_agent import Koma

with Koma(Path("build/release/Koma.app"), Path("in"), Path("out")) as k:
    report = k.analyze("portrait.arw", reference="ref_portra.jpg")
    best = report["proposals"][0]["edit"]
    proof = k.preview("portrait.arw", edit=best, output="proof.jpg")
    print(proof["diagnostics"]["tones"], proof["diagnostics"]["skin"])
```

---

### 仓库结构（四平台分层架构）

| 目录 | 说明 |
| :--- | :--- |
| `core/` | 平台无关纯 C++17 核心（广色域色彩科学、ICC 33³ LUT 烘焙、`koma-raw` LibRaw 隔离解码） |
| `engine/` | 81 波段物理暗房与调色 GPU 引擎（`backends/metal/`、`shaders/{metal,wgsl}/`、`recipes/`、`cli/`） |
| `platform/` | 四平台系统级显示色彩管理与原生渲染画布适配器（macOS / Windows / iOS / Android） |
| `ui/studio-web/` | 桌面端共享暗房前端（通过 `bridge_transport.js` 兼容 macOS `WKWebView` 与 Windows `WebView2`） |
| `apps/` | 四平台宿主外壳（`macos/` 已发布；`windows/`、`ios/`、`android/` 骨架就绪） |
| `assets/recipes/v1/` | 全部 35 款物理胶片配方（桌面端、引擎与 AI Agent 全面开放）及预烘焙 33³ 光谱 LUT |
| `sdk/` | AI Agent 零依赖 Python SDK（`sdk/python/koma_agent.py`）与标准暗房技能（`sdk/skills/koma-darkroom/SKILL.md`） |
| `tests/` | 跨平台 CMake CTest 核心测试（`tests/core/`）与 macOS 端到端测试套件（`tests/macos/`） |
| `docs/` | 详细文档：[四平台架构](docs/Architecture-MultiPlatform.md) · [使用与升级指南](docs/Release.md) · [Agent / MCP 接入指南](docs/Agent.md) · [色彩架构](docs/ColorGamut-4Platform.md) |

### 开源许可与致谢

Koma 采用清晰的双层开源协议，**用户使用 Koma 导出的照片 100% 归用户所有**：

| 层级 | 协议 | 说明 |
| :--- | :--- | :--- |
| **Koma 自研源码**（`core/`、`engine/`、`platform/`、`ui/`、`apps/`、`sdk/`、`scripts/`、`tests/`） | **Apache-2.0** | 详见 [`LICENSE`](LICENSE) |
| **衍生胶片配方与光谱 LUT**（`assets/recipes/v1/`） | **CC BY-SA 4.0** | 部分源自 Andrea Volpato 的 [spektrafilm](https://github.com/andreavolpato/spektrafilm)，详见 [`SPEKTRAFILM_LICENSE.txt`](SPEKTRAFILM_LICENSE.txt) 与 [`assets/recipes/v1/CHANGELOG.txt`](assets/recipes/v1/CHANGELOG.txt) |
| **LibRaw**（RAW 解码助手） | **LGPL-2.1** | 独立动态库与子进程隔离，详见 [`vendor/SOURCE.md`](vendor/SOURCE.md) 与 [`vendor/LICENSE.LGPL`](vendor/LICENSE.LGPL) |
| **SkySegmentation CoreML 模型** | **MIT** | U²-Net 天空分割权重，详见 [`vendor/skyseg/LICENSE`](vendor/skyseg/LICENSE) |

更多详细说明与完整声明见 [贡献指南](CONTRIBUTING.md) 与 [版权与第三方许可声明](NOTICE.md)。

---

## English

> **An open-source professional color-grading studio built for the AI era — not a filter, and not a baked LUT.**
> Koma reconstructs your digital photograph from the ground up inside a **physical optical film darkroom** on macOS (Apple Metal), integrates a complete modern grading workflow, and opens a **native professional tool interface for AI Agents** — so AI grades your photos through real darkroom controls with zero pixel damage and zero hallucinations.

### Why Koma? — Real Optical Physics, and Real Tools for AI

Most "film look" apps paste a static 3D LUT or color filter over an already-clipped sRGB image. Highlights turn plastic, skin tones shift unnaturally when exposure changes, and shadows break apart.

At the same time, more and more photographers are turning to AI for reference matching and photo retouching — yet **generative AI models redraw pixels directly**, frequently causing **pixel destruction, warped textures, and hallucinations**, while falling short on color precision and dynamic latitude. AI shouldn't repaint your photograph from scratch; it needs a **disciplined grading workflow** and a **real professional color-grading tool** it can operate.

Koma solves both by rebuilding the true physical journey of light through film and darkroom chemistry on Apple Metal — and letting both you and your AI Agent drive the exact same non-destructive controls:

```mermaid
flowchart LR
    A["RAW / Photo<br/>Linear Rec.2020"]
    B["1. Negative Chemistry<br/>81-band (380–780 nm)<br/>Dyes · Push · Halation · Grain"]
    C1["Optical RA-4 Enlarger<br/>Dichroic Head · Endura Paper<br/>Glossy / Lustre / Matte · Pre-flash"]
    C2["Film Scanner<br/>Original / Narrow / Broad<br/>Silky Highlight Roll-off"]
    D["2. Modern Grading & Export<br/>7 Local/AI Masks · Retouch · Mount<br/>Display P3 & 16-bit TIFF"]

    A --> B
    B --> C1
    B --> C2
    C1 --> D
    C2 --> D
```

| | Typical Filter / LUT Apps | Koma Physical Darkroom |
| :--- | :--- | :--- |
| **How color is formed** | Static RGB color remapping | 81-band spectral exposure, chemical dye coupling & optical print paper |
| **Exposure behavior** | Clips highlights & shifts hue harshly | Natural film shoulder roll-off; push/pull behaves like real negative density |
| **Print vs. Scan look** | One flat preset | Switch live between real **RA-4 optical paper** (glossy/lustre/matte) and **film scanner heads** |
| **Workflow** | Apply filter, then export to another editor | Complete all-in-one darkroom, retouching, masking, mounting & library |
| **AI grading** | Black-box auto button, or generative AI that repaints pixels & hallucinates details | Native **MCP / CLI / Python** professional tool interface — zero pixel destruction, zero hallucinations, every slider editable |

<p align="center">
  <img src="docs/assets/koma-compare.png" alt="Digital original vs Koma optical darkroom" width="76%" /><br />
  <sub>Left: digital original · Right: live Koma 81-band optical darkroom render (Kodak Gold 200 · RA-4 Lustre)</sub>
</p>

---

### Everything You Need for Film Editing, Built In

Instead of round-tripping between a RAW converter, a film plugin, a retouching app, and a border tool, Koma integrates the complete photographic workflow inside one fast native macOS app:

- **All 35 Authentic Physical Film Stocks (Desktop, Engine & AI)**: 6 flagship stocks pinned on the dock plus instant access to the full **35-Stock Film Vault (`F`)** — Color Negative (16), Cinema (7), Slide Reversal (4), and B&W (8).
- **Physical Darkroom & Multi-Core RAW Pipeline**: Concurrent LibRaw decoding, linear pre-development RAW Kelvin/Tint & 4-mode highlight reconstruction, built-in optical LensDB & linear vignette correction, exposure, push/pull, 18/36/56/120mm grain scale, **independent Grain Strength (0–200%) & Optical Halation (0–200%) sliders**, dichroic enlarger warmth, and scanner / Endura RA-4 paper printing.
- **XDR Display, Pro Editing & Analog Studio Workflows**: 100%–400% canvas zoom & pan (`≥ 1.5×` on-demand **HD 3200px** decode, preserving native 16-bit Display P3 `KomaMetalCanvas` even after cropping), **Apple XDR / EDR highlight preview**, **2-Up / 4-Up synchronized multi-photo burst compare**, desktop one-click **AI Auto-Grade** & **Apple Vision Burst Clustering**, non-destructive **Virtual Copies with live A/B split compare**, **closed-loop 35-stock GPU reference matching**, **Half-Frame Diptych studio**, **physical mm-scale Light Table & contact sheets**, and **read-only Lightroom Classic / Capture One catalog mounting + Adobe XMP Sidecar read/write**.
- **Modern Grading & 7 Local Mask Types (On-Device AI)**: Curves, 8-color OkLCH HSL, Point Color, 3-zone color wheels, Black Mist & Direct Flash, plus Brush/Linear/Radial/Luma/Color and offline **Apple Vision Subject** & **CoreML Sky Segmentation**.
- **Bilingual zh/EN UI, EXIF Facets & Full Delivery**: Live `EN / 中文` switcher; structured SQLite Camera/Lens/Focal/Aperture/ISO indexing & instant filtering; persistent **Export Presets**, **33³/65³ Adobe `.cube` 3D LUT baking** (for DaVinci Resolve & real-time camera LUTs), full EXIF preservation, Display P3 soft-proofing, and **JPG / PNG / 10-bit HEIC / 16-bit TIFF** plus **true scene-referred linear HDR Gain Map** export.

<p align="center">
  <img src="docs/assets/koma-gallery.png" alt="Koma analog film gallery plates (Gold 200 / PRO 400H / 800T)" width="78%" /><br />
  <sub>Developed through Koma's optical darkroom: Kodak Gold 200 (RA-4) · Fujifilm PRO 400H · CineStill 800T</sub>
</p>

---

### Native AI-Steered Color Grading — Real Tools, Zero Pixel Destruction

Koma is built from day one to expose a **standardized professional tool interface** (**MCP over `stdio` & local `Streamable HTTP`**, CLI, and Python SDK) directly to mainstream AI Agents (**Claude, Codex, Cursor, Tencent WorkBuddy, DeepSeek Harness, Doubao Workbench, Antigravity**, etc.) — with **zero API keys required inside Koma**, supporting both multimodal vision models and text-only reasoning models (via Track A quantitative telemetry).

Unlike generative image-editing models that overwrite and distort your image, your AI Agent operates Koma strictly through **standard color-grading tools and a disciplined darkroom workflow** — adjusting optical exposure, film stocks, RA-4 paper, curves, OkLCH HSL, and non-destructive masks on your original RAW/photo. That means **no pixel destruction, no texture warping, and no AI hallucinations**: every detail of your photograph remains optically intact, and every adjustment stays inspectable, undoable, and tweakable by hand.

- **Dual-Track Inspection (Quantitative Telemetry + Live Visual Proof)**: Every inspection cross-checks **Track A** (13-point tone curve, per-channel RGB curves & histograms, true Display P3/Rec.2020 gamut & per-channel clipping, OkLab zone casts, sharpness/focus score, anomalies) with **Track B** (real-time rendered image, side-by-side `compare`, 1:1 `crop`, or live curve/parade `scopes` HUD).
- **Closed-loop 35-stock reference matching**: Pass a target and reference to `koma_analyze` to get a side-by-side `TARGET | REFERENCE` visual proof, exact tonal/color deltas, and 3 iteratively refined darkroom proposals across all 35 stocks.
- **Proactive full-workflow live collaboration (9 headless / 28 total tools)**: Trial & commit edits, build AI subject/sky masks, manage presets & atomic batch sync — plus **local GPU closed-loop auto-grading (`koma_auto_grade` / `koma_editor_auto_grade`)**, **on-device Apple Vision burst similarity clustering & best-pick selection (`koma_cluster` / `koma_editor_cluster`)**, **33³/65³ `.cube` 3D LUT export (`koma_export_lut` / `koma_editor_export_lut`)**, **AI photo culling (`koma_cull` / `koma_editor_cull`)**, **ratings/color tags/albums (`koma_editor_meta`)**, **EXIF & LensDB readout (`koma_editor_exif`)**, **non-destructive Virtual Copies with A/B compare (`koma_editor_variant`)**, and **multi-variant full-res batch export (`koma_editor_batch_export`)**.
- **Built-in Darkroom Playbook**: Ships with a ready-to-load Agent Skill ([`sdk/skills/koma-darkroom/SKILL.md`](sdk/skills/koma-darkroom/SKILL.md)) teaching your AI a disciplined 5-stage darkroom workflow.

**What talking to your AI looks like:**

> *"Analyze this portrait against `ref_portra.jpg`. Match the warm Kodak Portra 400 RA-4 lustre look, lift the subject +0.25 EV with an AI subject mask, open split-screen so I can inspect skin tones, and once I approve, sync the look across the rest of this shoot without touching anyone's crop."*

<p align="center">
  <img src="docs/assets/koma-studio.png" alt="Koma native macOS studio interface" width="80%" /><br />
  <sub>The native macOS darkroom studio shared by you and your AI Agent — live RGB histogram, 81-band controls &amp; film dock</sub>
</p>

---

### Quick Start

#### Option 1 — Download Prebuilt macOS App
Download the latest signed `Koma-*-macOS-arm64.zip` from **GitHub Releases**, unzip, and open `Koma.app` (macOS 14.0+ on Apple Silicon).

#### Option 2 — Build from Source
Requires **macOS 14.0+**, **Xcode Command Line Tools**, and **Python 3.10+**.

```bash
git clone https://github.com/Filtain/Koma.git
cd Koma

# Verify or download pinned LibRaw & CoreML SkySegmentation assets (SHA-256 checked)
bash scripts/fetch_assets.sh

# Build and sign Koma.app
bash apps/macos/scripts/build.sh build/release/Koma.app

# Optional: run offline smoke test (signature, Metal render, SQLite backup & reopen)
bash tests/macos/Check-Koma.command build/release/Koma.app
```

#### Connect Your AI Agent (Claude, Codex, Cursor, WorkBuddy, DeepSeek Harness & Doubao Workbench)

> **Two Model Modes**: **Vision-capable multimodal models** (default `--include-images`, e.g. GPT / Gemini / Claude / `deepseek-flash` / Doubao Vision) inspect BOTH numerical telemetry and live rendered visuals for the **best grading quality**. **Text-only models without vision** (`--no-images`) can only analyze curves, histograms, and color metrics without seeing the image itself, so subjective visual results are more limited.

**Fastest way — zero-dependency one-command installer** (non-destructively merges MCP config + installs the bilingual darkroom `SKILL.md` for `claude`, `codex`, `cursor`, `workbuddy`, `deepseek`, `doubao`, or `all`; add `--no-images` only for text-only models):

```bash
python3 scripts/install_agent_integration.py \
  --app build/release/Koma.app \
  --input ~/Pictures/Koma-Input \
  --output ~/Pictures/Koma-Output \
  --client all
```

Or use **File → Copy Agent MCP Config…** inside Koma to pick your client (**Claude / Cursor JSON**, **Codex TOML**, **Tencent WorkBuddy**, **DeepSeek Harness `cordis.patch.yml`**, or **Doubao Workbench local Streamable HTTP** on `127.0.0.1` with `--toolset essential`), or paste this prompt directly to your AI Agent:

```text
Please connect Koma as an MCP server for me and load its darkroom grading skill:
1. Locate Koma.app (check /Applications/Koma.app or ./build/release/Koma.app in this repo).
2. Run "<Koma.app>/Contents/MacOS/Koma" --mcp-config ~/Pictures/Koma-Input ~/Pictures/Koma-Output --editor (create those folders if needed) to generate the exact mcpServers.koma config.
3. Add mcpServers.koma to my MCP configuration without overwriting my other servers, and load sdk/skills/koma-darkroom/SKILL.md if supported.
4. Once connected, call koma_describe to verify the connection, and remind me to enable "File → Allow Agent to Control Editor Window" in Koma if I want live window grading.
```

Or copy the MCP config manually inside Koma via **File → Copy Agent Connection Config…** (or from terminal):

```bash
./build/release/Koma.app/Contents/MacOS/Koma --mcp-config \
  ~/Pictures/Input ~/Pictures/Output --editor
```

Or script Koma directly from Python (zero external dependencies via [`sdk/python/koma_agent.py`](sdk/python/koma_agent.py)):

```python
from pathlib import Path
from sdk.python.koma_agent import Koma

with Koma(Path("build/release/Koma.app"), Path("in"), Path("out")) as k:
    report = k.analyze("portrait.arw", reference="ref_portra.jpg")
    best = report["proposals"][0]["edit"]
    proof = k.preview("portrait.arw", edit=best, output="proof.jpg")
    print(proof["diagnostics"]["tones"], proof["diagnostics"]["skin"])
```

---

### Repository Structure (4-Platform Layered Monorepo)

| Path | What's Inside |
| :--- | :--- |
| `core/` | Platform-agnostic pure C++17 core (colorimetry, 33³ ICC LUT baker, isolated `koma-raw` LibRaw helper) |
| `engine/` | 81-band optical darkroom & grading GPU engine (`backends/metal/`, `shaders/{metal,wgsl}/`, `recipes/`, `cli/`) |
| `platform/` | Thin OS-specific wide-gamut display CMS & native viewport adapters (macOS / Windows / iOS / Android) |
| `ui/studio-web/` | Shared Desktop Studio Web UI (`bridge_transport.js` abstracts macOS `WKWebView` & Windows `WebView2`) |
| `apps/` | 4-platform application shells (`macos/` shipped; `windows/`, `ios/`, `android/` starter skeletons) |
| `assets/recipes/v1/` | Full 35 physical film stocks (available across Desktop UI, engine & AI Agent) and pre-baked 33³ LUTs |
| `sdk/` | Zero-dependency Python Agent SDK (`sdk/python/koma_agent.py`) & Agent Skill (`sdk/skills/koma-darkroom/SKILL.md`) |
| `tests/` | Cross-platform CMake CTest core suite (`tests/core/`) & macOS end-to-end verification suite (`tests/macos/`) |
| `docs/` | Full guides: [4-Platform Architecture](docs/Architecture-MultiPlatform.md) · [User & Upgrade Guide](docs/Release.md) · [Agent & MCP Guide](docs/Agent.md) · [Color Architecture](docs/ColorGamut-4Platform.md) |

---

### Licensing & Attribution

Koma uses a clean dual-layer open-source license model. **Photographs exported with Koma belong 100% to you.**

| Layer | License | Notes |
| :--- | :--- | :--- |
| **Koma Source Code** (`core/`, `engine/`, `platform/`, `ui/`, `apps/`, `sdk/`, `scripts/`, `tests/`) | **Apache-2.0** | See [`LICENSE`](LICENSE). |
| **Derived Film Profiles & Spectral LUTs** (`assets/recipes/v1/`) | **CC BY-SA 4.0** | Portions derived from [spektrafilm](https://github.com/andreavolpato/spektrafilm) by Andrea Volpato. See [`SPEKTRAFILM_LICENSE.txt`](SPEKTRAFILM_LICENSE.txt) & [`assets/recipes/v1/CHANGELOG.txt`](assets/recipes/v1/CHANGELOG.txt). |
| **LibRaw** (RAW decoding helper) | **LGPL-2.1** | Isolated dynamic library & subprocess. See [`vendor/SOURCE.md`](vendor/SOURCE.md) & [`vendor/LICENSE.LGPL`](vendor/LICENSE.LGPL). |
| **SkySegmentation CoreML Model** | **MIT** | U²-Net sky segmentation weights. See [`vendor/skyseg/LICENSE`](vendor/skyseg/LICENSE). |

Full attribution details are collected in [`NOTICE.md`](NOTICE.md).
