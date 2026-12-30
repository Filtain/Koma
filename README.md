<h1 align="center">Koma</h1>

<p align="center">
  <strong>免费使用、源码公开的物理胶片暗房与 AI 调色软件 · A free-to-use, source-available film darkroom with AI-assisted color grading.</strong>
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-Koma%20Community%201.0-blue.svg" alt="Koma Community License 1.0" /></a>
  <a href="SPEKTRAFILM_LICENSE.txt"><img src="https://img.shields.io/badge/spektrafilm%20derivatives-CC%20BY--SA%204.0-lightgrey.svg" alt="spektrafilm derivatives: CC BY-SA 4.0" /></a>
  <a href="https://github.com/Filtain/Koma/releases/tag/v1.3.2"><img src="https://img.shields.io/badge/macOS-Apple%20Metal-black.svg" alt="macOS: Apple Metal" /></a>
  <a href="https://github.com/Filtain/Koma/releases/tag/v1.3.2"><img src="https://img.shields.io/badge/Windows-x64%20OpenCL-blue.svg" alt="Windows x64 with OpenCL" /></a>
  <a href="docs/Agent.md"><img src="https://img.shields.io/badge/AI%20Agent-MCP%20%C2%B7%20CLI%20%C2%B7%20Python%20%C2%B7%20Skill-emerald.svg" alt="AI Ready: MCP · CLI · Python" /></a>
</p>

<p align="center">
  <a href="#简体中文">简体中文</a> · <a href="#english">English</a>
</p>

## 下载 Koma 1.3.2 · Download

| 选择电脑 / Computer | 下载应用 / Download ZIP | 解压后打开 / Open |
| --- | --- | --- |
| **Windows** · Intel / AMD 64 位 | [**下载 Windows 版 · x64**](https://github.com/Filtain/Koma/releases/download/v1.3.2/Koma-1.3.2-Windows-x64.zip) | `Koma.exe` |
| **Mac** · Apple 芯片 / Apple silicon · macOS 14+ | [**下载 Mac 版 · arm64**](https://github.com/Filtain/Koma/releases/download/v1.3.2/Koma-1.3.2-macOS-arm64.zip) | `Koma.app` |

[官网 / Website](https://filtain.github.io/Koma/) · [版本说明 / Release notes](https://github.com/Filtain/Koma/releases/tag/v1.3.2) · [文件校验 / SHA256SUMS](https://github.com/Filtain/Koma/releases/download/v1.3.2/SHA256SUMS) · [安装说明](#快速开始) · [Quick start](#quick-start)

<p align="center">
  <img src="docs/assets/koma-hero.png" alt="Koma — 物理光学胶片暗房 · AI 专业调色" width="84%" />
</p>

---

## 简体中文

> **Koma 是一款运行在 macOS 和 Windows 上的免费胶片暗房。**
> 两端共用显影算法、配方和图库格式，分别通过 Metal 和 OpenCL 运行。你可以调色、绘制蒙版、管理虚拟副本并导出成片，也可以在两端连接 AI Agent。

**官方版可免费用于商业修图。** 源码可供个人修改和非商业自用。发布修改版或把软件做成商业产品须另获授权。[查看使用范围](#使用许可与致谢)

### 为什么做 Koma？—— 物理光学暗房，也是属于 AI 的专业调色台

市面上大多数胶片软件的做法，是在已经裁切过的 sRGB 画面上「盖一层固定 LUT 或调色滤镜」——一旦曝光偏差或光比复杂，高光立刻发死、肤色偏移、暗部断层。

与此同时，越来越多人开始尝试直接让 AI 帮忙仿色修图。但生成式 AI 在直接改图时，往往会造成**像素破坏、纹理失真与图案混乱**，在色彩精准度和动态宽容度上也远难令人满意。AI 修图缺的不是再画一遍像素，而是一套**规范的调色流程**和一款**真正专业、可供操控的调色工具**。

Koma 在 Mac 上使用 Metal，在 Windows 上使用 OpenCL，模拟光线穿过胶片乳剂、底片扫描和暗房印相的过程。两端共用同一套显影公式。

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

Koma 可在本机完成 RAW 解码、胶片显影、调色和导出。以下以 macOS 为例。Windows x64 采用 OpenCL 和 SDR sRGB 画布，具体支持范围见 [Windows 版说明](apps/windows/README.md)。

- **全部 35 款实测物理胶片（桌面端 + 引擎 + AI 全面开放）**：底部胶片坞常驻 6 款招牌卷直达（Gold 200 / Portra 400 / PRO 400H / CineStill 800T / Velvia 50 / Tri-X 400），一键打开**物理胶片库（快捷键 `F`）**即刻选用全部 35 款胶片——涵盖彩色负片（16）、电影卷（7）、反转片（4）与黑白胶片（8）。
- **物理暗房与多核 RAW 管线**：多核并发 LibRaw 解码、显影前线性色温/色调（Kelvin/Tint）与 4 档高光重建、内置光学镜头库与线性暗角校正、底片曝光、推拉迫冲、18/36/56/120mm 画幅颗粒尺度、**独立颗粒强度（0–200%）与光学光晕（0–200%）滑杆**、放大机暖度与印相曝光、RAW 18% 灰卡白平衡，以及光学相纸 / 扫描仪输出切换。
- **XDR 显示、专业修图与暗房创作**：画布 100%–400% 缩放平移（`≥ 1.5×` 按需解码 **HD 3200px**，裁图后保持原生 16-bit Display P3 Metal 视口）、**Apple XDR / EDR 高动态高光预览**、**2-Up / 4-Up 多图同步缩放选片对比**、桌面端一键 **AI 闭环定调**与 **Apple Vision 连拍聚类**、非破坏**虚拟副本与实时 A/B 分屏对比**、**35 款全胶片 GPU 闭环迭代仿色**、**半格双联拼图**、**物理毫米比例灯箱看片台与接触印相表导出**，以及 **Lightroom Classic / Capture One 只读挂载与 Adobe XMP Sidecar 读写**。
- **现代非破坏调色与 7 类局部蒙版（含本机离线 AI）**：曝光/曲线/8 色 OkLCH HSL/点颜色/四分区色轮/黑柔与直闪，以及画笔、线性、径向、亮度、颜色与离线 **Vision 智能主体 / CoreML 天空分割**。
- **中英双语、EXIF 索引与全链路交付**：顶部一键切换 `EN / 中文`（同步原生菜单与导出面板）；SQLite 非破坏图库完整索引机身/镜头/焦段/光圈/ISO 并支持即时筛选；支持持久化**导出配方预设**、**33³/65³ Adobe `.cube` 3D LUT 烘焙导出**、完整 EXIF 保留、预览色域切换、**JPG / PNG / 10-bit HEIC / 16-bit TIFF** 以及**真场景线性 HDR Gain Map** 导出。

<p align="center">
  <img src="docs/assets/koma-gallery.png" alt="Koma 经典胶片画册样片（Gold 200 / PRO 400H / 800T）" width="78%" /><br />
  <sub>Koma 物理暗房实渲样片：Kodak Gold 200（RA-4）· Fujifilm PRO 400H · CineStill 800T</sub>
</p>

---

### AI Agent 与 CLI 调色接口

Windows x64 与 Mac 均提供 9 个后台工具，另有 19 个编辑窗口工具。Windows 1.3.2 下载包已更新至 Agent Preview 6。若旧目录中没有 `koma.cmd`，请重新下载并完整解压到新目录，在「文件 → 连接 AI 助手」中配置客户端。[Windows 连接步骤和平台差异](apps/windows/README.md#windows-x64-agent)

Koma 通过 MCP（`stdio` 或本机 Streamable HTTP）、CLI 和 Python SDK 提供工具。安装向导支持 Claude、Codex、Cursor、WorkBuddy / CodeBuddy、DeepSeek Harness、豆包、Gemini CLI 和 OpenCode。Koma 无需模型密钥。使用云端模型时，客户端可能会把你允许读取的预览图发送给模型提供方。

Agent 调用暗房工具调整曝光、胶片、相纸、曲线、HSL 和蒙版。原片保持只读。你可以查看试调效果、修改参数或撤销编辑。在 Windows 上，勾选「Agent 调色先提交提案」可先对比再决定是否采纳调色。星标、相册和蒙版等操作仍可直接生效。

#### Agent 工具一览

完整工具集在目录模式下提供 9 个工具和 3 条提示词，启用编辑窗口工具后共 28 个工具和 5 条提示词。下表中的 `koma` 命令在 Windows 解压目录的 PowerShell 中可写作 `.\koma.cmd`。

| AI 操控场景 | 对应 MCP 工具 / CLI 命令 | 具体能做的事 |
| :--- | :--- | :--- |
| **查看能力与选择照片** | `koma_describe` / `koma_list_photos` / `koma_editor_photos` / `koma_editor_select` | 查询工具能力、列出输入目录或当前图库中的照片，并按 ID 切换编辑对象 |
| **双路并行诊断（数据 + 实图）** | `koma_analyze` / `koma_preview` / `koma_editor_preview`<br>`koma analyze` · `koma preview` | **Track A 数据路**：13 点影调曲线、分通道 RGB 曲线与 16-bin 直方图、真 Display P3/Rec.2020 广色域与溢出、OkLab 三分区色偏、肤色亮度、锐度评分与异常标签；**Track B 视觉路**：实时成片（`current`）、前后对比（`compare`）、1:1 局部细节（`crop`）、示波器 HUD（`scopes`）及最多 8 点局部精准取色 |
| **35 卷闭环参考图仿色** | `koma_analyze(input, reference)`<br>`koma analyze photo.arw --reference ref.jpg` | 比较目标图和参考图的影调与色偏，给出 **3 套可试调方案**。开启图像预览后可查看并排对比图 |
| **GPU 闭环自动定调** | `koma_auto_grade` / `koma_editor_auto_grade`<br>`koma auto-grade photo.jpg --intent editorial_film -o out.jpg` | 面向 `natural` / `editorial_film` / `airy_jp` / `cinematic_night` / `vivid_slide` / `silver_bw` 六种意图，在 Mac 上使用 Metal，在 Windows 上使用 OpenCL 进行最多 3 轮试渲 |
| **实时窗口非破坏精修 & AI 蒙版** | `koma_editor_state` / `koma_editor_apply` / `koma_editor_mask` / `koma_editor_view` / `koma_editor_history`<br>`koma editor state\|apply\|preview\|undo\|redo` | 调整胶片、相纸、颗粒、光晕、RAW 白平衡、曲线及 **7 类蒙版**。主体和天空识别在 Mac 上使用 Vision 和 Core ML，在 Windows 上使用 ONNX。支持分屏对比、查看历史和撤销 |
| **智能挑片 & 连拍聚类** | `koma_cull` / `koma_cluster` / `koma_editor_cull` / `koma_editor_cluster`<br>`koma cull` · `koma cluster` | 按锐度、曝光和裁切等指标打分并选出每组首选片。Mac 使用 Apple Vision，Windows 使用 HOG 和 OkLab。两端的分组和首选片可能不同 |
| **预设、虚拟副本、EXIF 与批同步** | `koma_editor_presets` / `koma_editor_variant` / `koma_editor_exif` / `koma_editor_meta` / `koma_editor_sync`<br>`koma editor exif\|presets` | 读写预设库并按强度应用、管理非破坏虚拟副本与实时 A/B 分屏、读取 EXIF 与 `KomaLensDB` 光学镜头库、批量打星标/色标/建相册、将当前风格**原子批同步到整组照片（保留各自裁剪与污点修复）** |
| **全链路交付与 3D LUT 烘焙** | `koma_export` / `koma_editor_export` / `koma_editor_batch_export` / `koma_export_lut` / `koma_editor_export_lut`<br>`koma grade` · `koma batch` · `koma lut` | 导出 JPEG、PNG、10 位 Display P3 HEIC 和 16 位 TIFF。JPEG 和 HEIC 可带 HDR 增益图。默认保留常用拍摄信息并去除 GPS。支持 **17³ / 33³ / 65³ `.cube` LUT** |
| **内置暗房技能与斜杠工作流** | `prompts/list`（`darkroom_grade`、`reference_match`、`export_lut_and_hdr`、`cull_and_pick`、`batch_harmonize`）<br>[`sdk/skills/koma-darkroom/SKILL.md`](sdk/skills/koma-darkroom/SKILL.md) | 目录模式提供调色、参考图仿色和 LUT / HDR 导出提示词。编辑窗口模式还提供挑片和批量统一风格提示词 |

**像这样直接指挥你的 AI：**

> 「帮我参考 `ref_portra.jpg` 调一下当前这张人像：用 Kodak Portra 400 + RA-4 绒面相纸打底，加一个 AI 主体蒙版把人物提亮 0.25 EV，拉出分屏让我看肤色。我确认满意后再把这套风格同步到这组其余照片上，别动其他照片的裁剪。」

<p align="center">
  <img src="docs/assets/koma-studio.png" alt="Koma 原生 macOS 暗房工作台界面" width="80%" /><br />
  <sub>你与 AI Agent 共同操控的原生 macOS 暗房工作台：实时 RGB 直方图、81 波段暗房控制与胶片坞</sub>
</p>

---

### 快速开始

#### 下载桌面版

在 [GitHub Releases](https://github.com/Filtain/Koma/releases/tag/v1.3.2) 按系统选包。升级前请退出旧版，分别备份图库和原片。

- **Windows x64** · 完整解压 [`Koma-1.3.2-Windows-x64.zip`](https://github.com/Filtain/Koma/releases/download/v1.3.2/Koma-1.3.2-Windows-x64.zip) 到新文件夹，双击 `Koma.exe`。请保留同目录下的 DLL 和资源文件。需要 WebView2、x64 Visual C++ 运行库及支持 OpenCL 1.2 图像和运行时编译的显卡驱动。预览使用 SDR sRGB。[Windows 使用与构建指南](apps/windows/README.md)
- **Mac（Apple 芯片）** · 在 macOS 14 或更高版本上解压 [`Koma-1.3.2-macOS-arm64.zip`](https://github.com/Filtain/Koma/releases/download/v1.3.2/Koma-1.3.2-macOS-arm64.zip)，打开 `Koma.app`。支持 M 系列芯片、P3/XDR 画布和本机 Agent。Intel Mac 暂无预编译包。

Windows 版未做 Authenticode 签名，Mac 版采用本地签名，未经 Apple 公证。可下载 [`SHA256SUMS`](https://github.com/Filtain/Koma/releases/download/v1.3.2/SHA256SUMS) 核对文件。[使用与升级](docs/Release.md) · [图库备份、恢复与换机](docs/Catalog-Recovery.md)

#### 在 Windows 上连接 Agent

1. 双击 `Koma.exe`，在「文件 → 连接 AI 助手」选择客户端和输入输出目录。使用安装包自带的运行环境即可。只想复制配置时，选择「文件 → 复制 Agent 连接配置」。
2. 需要操作图库时，选择完整工具集并开启编辑窗口工具，再确认「文件 → 允许 Agent 控制编辑窗口」。这会授权访问当前图库，包括输入目录以外的照片。再次点击同一菜单可撤销。
3. 在解压目录打开 PowerShell，运行 `.\koma.cmd agents status` 查看连接配置，或运行 `.\koma.cmd --json doctor` 检查环境。

#### 从源码编译 macOS 版

需要 **macOS 14.0+**、**Xcode Command Line Tools** 与 **Python 3.10+**。在虚拟环境中安装 NumPy 和 Pillow。日常开发可用 `make -j4 macos-dev` 增量编译，打包时请选择尚不存在的应用路径。详见[构建与跨平台色彩验证](docs/Rendering-and-Builds.md)。

```bash
git clone https://github.com/Filtain/Koma.git
cd Koma
python3 -m venv .venv
source .venv/bin/activate
python3 -m pip install numpy pillow

# 校验（或在缺失时自动下载）LibRaw 与 CoreML 天空分割模型
bash scripts/fetch_assets.sh

# 编译并在本地签名 Koma.app
bash apps/macos/scripts/build.sh build/release/Koma.app

# 可选：运行离线自检（签名、Metal 渲染、图库备份与重开）
bash tests/macos/Check-Koma.command build/release/Koma.app
```

#### 在 macOS 上接入 AI Agent 或使用 `koma` CLI

> **模型能力分级说明**：Koma 的 Agent 接入分为两种模式——**具备视觉能力的多模态模型**（开启 `--include-images`，如 GPT / Gemini / Claude / `deepseek-flash` / 豆包视觉）既能分析直方图与曲线数据，又能亲自「看图」核验成片、对比图与局部细节，**整体效果最好**；**无视觉能力的纯文本模型**（加 `--no-images`）只能依靠曲线与色偏等数值指标做定量判断，无法直接查看画面内容，**可能达不到很理想的主观调色效果**。

**方式一（普通用户最推荐，零命令行）：在 Koma 图形界面一键自动安装**
- 打开 `Koma.app`，点击菜单栏「**文件 → 连接 AI 助手（一键安装 / 复制配置）…**」，Koma 会自动检测本机已安装的 **腾讯 WorkBuddy / CodeBuddy**、**DeepSeek Harness（DSH NEXT 桌面 + CLI）**、**豆包工作台**、**Claude（Desktop + Code CLI）**、**Cursor**、**Codex（Desktop + CLI）**、**Gemini CLI**、**OpenCode**，点一次「**一键自动安装**」即可自动备份原配置（`*.bak-koma`）、无损合并 MCP 并写入 `Koma.app` 内置的暗房技能 `SKILL.md`（也可双击发行包里的 `Install-Koma-Agents.command` 完成向导式接入）。
- 点击菜单栏「**文件 → 安装命令行工具（koma CLI）…**」即可将 `koma` 安装到 `~/.local/bin/koma`，直接在终端或脚本中操控暗房显影、参考图仿色、批量导出、3D LUT 烘焙及已打开的桌面窗口。
- 豆包工作台点击后会自动启动仅限 `127.0.0.1` 的加密 Streamable HTTP MCP 服务（默认 `--toolset essential` 精简工具集防止工具数超限）并复制 URL + Bearer Token。
- Koma 内置 MCP `prompts/list`（自动注册 `/koma:darkroom_grade` 等斜杠工作流）、只读工具 `annotations` 自动审批提示与 `null` 参数宽容解析，详见 [docs/Agent.md](docs/Agent.md)。

**方式二：直接用 `koma` 命令行工具（CLI）操控暗房与窗口**（全部命令均支持 `--json` 结构化输出）：

```bash
# 安装 koma 到 ~/.local/bin/koma（也可在菜单栏点「安装命令行工具」）
./build/release/Koma.app/Contents/MacOS/Koma --cli install-cli

koma doctor                                                       # 全链路体检（签名、Metal GPU 实效、全部客户端状态）
koma stocks --search portra                                       # 查看 35 卷物理胶片 ID
koma analyze photo.arw --reference ref.jpg -o compare.jpg         # 双路诊断 + 35 卷闭环参考图仿色
koma auto-grade photo.jpg --intent editorial_film -o graded.jpg   # GPU 3 轮闭环自动定调并导出满分辨率成片
koma grade photo.arw -o out.heic --recipe portra400_documentary \
     --ev -0.3 --paper glossy --color-space displayP3 --hdr       # 指定胶片/相纸/参数导出 10-bit P3 HDR
koma batch ./raws -o ./graded --auto-grade editorial_film         # 整目录热态 GPU 批量显影导出
koma lut -o look.cube --recipe portra400_documentary --size 65    # 烘焙 65^3 Adobe 3D LUT
koma editor state                                                 # 实时查看/操控已打开的 Koma 桌面窗口
koma agents install --client auto                                 # 一键安装全部已检测的 8 大桌面与 CLI AI 客户端
```

**方式三（开发者 / 自动化脚本）：一行命令自动接入并安装暗房 Skill**（支持 `auto` / `all` / `claude` / `codex` / `cursor` / `workbuddy` / `deepseek` / `doubao` / `gemini` / `opencode`，无损合并并自动备份 `*.bak-koma`；纯文本无视觉模型追加 `--no-images`）：

```bash
python3 scripts/install_agent_integration.py \
  --app build/release/Koma.app \
  --input ~/Pictures/Koma-Input \
  --output ~/Pictures/Koma-Output \
  --client auto
```

**方式四：直接复制给你的 AI Agent 自动配置**（Claude Code、Codex、Cursor、WorkBuddy、DeepSeek Harness、Gemini CLI 等）：

```text
请帮我把本地的 Koma 接入为 MCP 服务，并加载它的暗房调色技能：
1. 找到本机的 Koma.app（优先检查 /Applications/Koma.app 或当前仓库的 ./build/release/Koma.app）。
2. 直接运行 "<Koma.app>/Contents/Resources/agent/install_agent_integration.py" --input ~/Pictures/Koma-Input --output ~/Pictures/Koma-Output --client auto 无损写入我的 MCP 配置与 SKILL.md（纯文本无视觉模型加 --no-images）。
3. 连上后调用一次 koma_describe 验证连通性；如果我需要实时窗口协同调色，提醒我在 Koma 菜单栏开启「文件 → 允许 Agent 控制编辑窗口」。
```

如果你偏好手动配置，也可以在 Koma 菜单栏点击「**文件 → 连接 AI 助手（一键安装 / 复制配置）…**」并选择「**仅复制配置**」，或终端运行以下命令生成指定客户端配置：

```bash
./build/release/Koma.app/Contents/MacOS/Koma --mcp-config \
  ~/Pictures/Input ~/Pictures/Output --include-images --editor --client workbuddy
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
| `apps/` | [Mac 桌面端](apps/macos/) · [Windows 桌面端](apps/windows/) · iOS 与 Android 项目骨架 |
| `assets/recipes/v1/` | 全部 35 款物理胶片配方（桌面端、引擎与 AI Agent 全面开放）及预烘焙 33³ 光谱 LUT |
| `sdk/` | AI Agent 零依赖 Python SDK（`sdk/python/koma_agent.py`）与标准暗房技能（`sdk/skills/koma-darkroom/SKILL.md`） |
| `scripts/` | 零依赖 `koma` CLI（`koma_cli.py`）、8 生态一键安装器（`install_agent_integration.py` / `Install-Koma-Agents.command`）与依赖拉取脚本 |
| `tests/` | [跨平台核心测试](tests/core/) · [Mac 端到端测试](tests/macos/) · [Windows 桌面与图像读写测试](tests/windows/) |
| `docs/` | 详细文档：[四平台架构](docs/Architecture-MultiPlatform.md) · [使用与升级指南](docs/Release.md) · [Agent / MCP 接入指南](docs/Agent.md) · [色彩架构](docs/ColorGamut-4Platform.md) |

### 使用许可与致谢

自 1.3.2 起，随附 [Koma 社区许可协议 1.0](LICENSE) 的版本按下列方式授权。Koma 公开源码，方便学习和个人开发。

| 你想做什么 | 许可范围 |
| :--- | :--- |
| 用官方版修图、接单、交付照片或出售印刷品 | 个人、工作室和企业均可免费使用。Koma 不要求作品署名或分成。 |
| 修改代码、调整自研配方、编译自己的版本 | 允许个人非商业自用。用修改版接单需另获书面授权。 |
| Fork 仓库、给官方提交补丁或 PR | 允许按[贡献指南](CONTRIBUTING.md)协作。分享软件时请发官方下载链接。 |
| 公开发布修改版、转发安装包或换名上架 | 即使免费也须事先取得书面授权。 |
| 销售软件、将引擎嵌入商业插件、提供收费 API，或靠广告、订阅、内购变现 | 须事先取得书面授权。将受保护的配方或 LUT 导出后出售也一样。 |

如需商业集成或分发，请联系 [Koma 项目维护者](https://github.com/Filtain/Koma)，说明拟使用的组件、用途和分发方式。

**历史授权与第三方数据**独立适用。已按 [Apache 2.0](LICENSE-APACHE-2.0.txt) 授权的代码仍可按原协议修改、商用和再分发。新协议仅覆盖权利人有权按其授权的部分。

- **Koma Spectra 0.4** 的 Gold 200、Portra 400、Ektar 100 和 PRO 400H（M1、M2）共五份配置中，独立创作的模型、调色和 LUT 内容适用社区许可。共用数据按各自来源授权。
- 源自 Andrea Volpato 的 [spektrafilm](https://github.com/andreavolpato/spektrafilm) 的配方与 LUT 及其衍生内容继续适用 [CC BY-SA 4.0](SPEKTRAFILM_LICENSE.txt)，可依原协议商用。详见[配方变更记录](assets/recipes/v1/CHANGELOG.txt)。
- [LibRaw](vendor/LICENSE.LGPL) 采用 LGPL-2.1，[天空分割模型](vendor/skyseg/LICENSE) 采用 MIT，[Lensfun 镜头数据库](assets/lensdb/SOURCE.md) 采用 CC BY-SA 3.0。完整清单见[版权与第三方许可声明](NOTICE.md)。

---

## English

> **Koma is a free-to-use, source-available film darkroom for macOS and Windows.**
> Both desktops share the film pipeline, recipes and catalog format. Metal powers the macOS renderer and OpenCL powers the Windows renderer. Edit color, refine masks, compare virtual copies and export finished photos. Both desktops also expose their editing tools to AI agents.

**Official releases are free for paid photo work.** You may modify the source for personal, noncommercial use. Publishing a modified release or commercializing the software requires separate permission. [See licensing details](#licensing--attribution).

### Why Koma? — Real Optical Physics, and Real Tools for AI

Most "film look" apps paste a static 3D LUT or color filter over an already-clipped sRGB image. Highlights turn plastic, skin tones shift unnaturally when exposure changes, and shadows break apart.

At the same time, more and more photographers are turning to AI for reference matching and photo retouching — yet **generative AI models redraw pixels directly**, frequently causing **pixel destruction, warped textures, and hallucinations**, while falling short on color precision and dynamic latitude. AI shouldn't repaint your photograph from scratch; it needs a **disciplined grading workflow** and a **real professional color-grading tool** it can operate.

Koma models how light passes through film and how the negative is scanned or printed. The same rendering formulas run on Metal for Mac and OpenCL for Windows.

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

Koma handles RAW decoding, film processing, editing and export locally. The examples below describe macOS. Windows x64 uses OpenCL and an SDR sRGB canvas. See the [Windows guide](apps/windows/README.md) for platform details.

- **All 35 Authentic Physical Film Stocks (Desktop, Engine & AI)**: 6 flagship stocks pinned on the dock plus instant access to the full **35-Stock Film Vault (`F`)** — Color Negative (16), Cinema (7), Slide Reversal (4), and B&W (8).
- **Physical Darkroom & Multi-Core RAW Pipeline**: Concurrent LibRaw decoding, linear pre-development RAW Kelvin/Tint & 4-mode highlight reconstruction, built-in optical LensDB & linear vignette correction, exposure, push/pull, 18/36/56/120mm grain scale, **independent Grain Strength (0–200%) & Optical Halation (0–200%) sliders**, dichroic enlarger warmth, and scanner / Endura RA-4 paper printing.
- **XDR Display, Pro Editing & Analog Studio Workflows**: 100%–400% canvas zoom & pan (`≥ 1.5×` on-demand **HD 3200px** decode, preserving native 16-bit Display P3 `KomaMetalCanvas` even after cropping), **Apple XDR / EDR highlight preview**, **2-Up / 4-Up synchronized multi-photo burst compare**, desktop one-click **AI Auto-Grade** & **Apple Vision Burst Clustering**, non-destructive **Virtual Copies with live A/B split compare**, **closed-loop 35-stock GPU reference matching**, **Half-Frame Diptych studio**, **physical mm-scale Light Table & contact sheets**, and **read-only Lightroom Classic / Capture One catalog mounting + Adobe XMP Sidecar read/write**.
- **Modern Grading & 7 Local Mask Types (On-Device AI)**: Curves, 8-color OkLCH HSL, Point Color, 3-zone color wheels, Black Mist & Direct Flash, plus Brush/Linear/Radial/Luma/Color and offline **Apple Vision Subject** & **CoreML Sky Segmentation**.
- **Bilingual zh/EN UI, EXIF Facets & Full Delivery**: Live `EN / 中文` switcher; structured SQLite Camera/Lens/Focal/Aperture/ISO indexing & instant filtering; persistent **Export Presets**, **33³/65³ Adobe `.cube` 3D LUT baking** (for DaVinci Resolve & real-time camera LUTs), full EXIF preservation, preview gamut selection, and **JPG / PNG / 10-bit HEIC / 16-bit TIFF** plus **true scene-referred linear HDR Gain Map** export.

<p align="center">
  <img src="docs/assets/koma-gallery.png" alt="Koma analog film gallery plates (Gold 200 / PRO 400H / 800T)" width="78%" /><br />
  <sub>Developed through Koma's optical darkroom: Kodak Gold 200 (RA-4) · Fujifilm PRO 400H · CineStill 800T</sub>
</p>

---

### AI Agent and CLI Tools

Windows x64 and macOS provide 9 folder tools and 19 additional editor tools. The updated Windows 1.3.2 ZIP includes Agent Preview 6. If your installation lacks `koma.cmd`, download the ZIP again and extract it into a new directory. See the [Windows setup and verification guide](apps/windows/README.md#windows-x64-agent).

Koma exposes local tools over MCP (`stdio` or Streamable HTTP on localhost), the CLI and the Python SDK. The setup wizard supports Claude, Codex, Cursor, WorkBuddy / CodeBuddy, DeepSeek Harness, Doubao, Gemini CLI and OpenCode. Koma needs no model API key. If you enable image previews, a cloud client may send them to its model provider.

Agents use the darkroom controls for exposure, film stocks, paper, curves, HSL and masks. Your originals stay read-only. You can inspect a preview, adjust settings or undo an edit. On Windows, enable proposal review to compare and approve grades. Ratings, albums and masks can still change directly.

#### Agent tools

With the full toolset, folder mode offers 9 tools and 3 prompts. Editor mode brings the total to 28 tools and 5 prompts. In PowerShell, use `.\koma.cmd` in the extracted Windows folder wherever the table shows `koma`.

| AI Operation | MCP Tools / CLI Commands | What Your Agent or CLI Can Do |
| :--- | :--- | :--- |
| **Capabilities and photo selection** | `koma_describe` / `koma_list_photos` / `koma_editor_photos` / `koma_editor_select` | Inspect capabilities, list photos in the input folder or current catalog and select a photo by ID |
| **Dual-Track Inspection (Data + Vision)** | `koma_analyze` / `koma_preview` / `koma_editor_preview`<br>`koma analyze` · `koma preview` | **Track A Telemetry**: 13-point tone curve, per-channel RGB curves & 16-bin histograms, Display P3/Rec.2020 gamut & channel clipping, OkLab zone casts, skin luma, sharpness & anomaly flags; **Track B Vision**: live `current`, `compare` (Before\|After), 1:1 `crop`, `scopes` HUD, and up to 8 color sample probes |
| **35-Stock Closed-Loop Reference Match** | `koma_analyze(input, reference)`<br>`koma analyze photo.arw --reference ref.jpg` | Compare tone and color with a reference and try **three proposed edits**. Enable image previews to see the photos side by side |
| **GPU Closed-Loop Auto-Grading** | `koma_auto_grade` / `koma_editor_auto_grade`<br>`koma auto-grade photo.jpg --intent editorial_film -o out.jpg` | Runs up to 3 render passes using Metal on macOS or OpenCL on Windows for 6 intents (`natural`, `editorial_film`, `airy_jp`, `cinematic_night`, `vivid_slide`, `silver_bw`), ready to preview, apply, or export directly |
| **Live editing and seven mask types** | `koma_editor_state` / `koma_editor_apply` / `koma_editor_mask` / `koma_editor_view` / `koma_editor_history`<br>`koma editor state\|apply\|preview\|undo\|redo` | Adjust film, paper, grain, halation, white balance, curves and masks. Subject and sky masks use Vision and Core ML on Mac and ONNX on Windows. Compare edits and undo changes |
| **Culling and burst grouping** | `koma_cull` / `koma_cluster` / `koma_editor_cull` / `koma_editor_cluster`<br>`koma cull` · `koma cluster` | Rank by sharpness, exposure and clipping. Select a favorite from each group using Apple Vision on Mac or HOG and OkLab on Windows. Groups and picks can differ |
| **Presets, Virtual Copies, EXIF & Sync** | `koma_editor_presets` / `koma_editor_variant` / `koma_editor_exif` / `koma_editor_meta` / `koma_editor_sync`<br>`koma editor exif\|presets` | List/apply/save presets, manage non-destructive Virtual Copies with live A/B split compare, read EXIF + `KomaLensDB` optics, manage ratings/color tags/albums, and **atomically sync looks across shoots while preserving each photo's crop & spot heals** |
| **Full-Res Delivery & 3D LUT Baking** | `koma_export` / `koma_editor_export` / `koma_editor_batch_export` / `koma_export_lut` / `koma_editor_export_lut`<br>`koma grade` · `koma batch` · `koma lut` | Export JPEG, PNG, 10-bit Display P3 HEIC and 16-bit TIFF. JPEG and HEIC support HDR gain maps. Common EXIF fields are retained and GPS is removed by default. Bake **17³ / 33³ / 65³ `.cube` LUTs** |
| **Darkroom Playbook & Slash Prompts** | `prompts/list` (`darkroom_grade`, `reference_match`, `export_lut_and_hdr`, `cull_and_pick`, `batch_harmonize`)<br>[`sdk/skills/koma-darkroom/SKILL.md`](sdk/skills/koma-darkroom/SKILL.md) | Folder mode includes grading, matching and LUT / HDR prompts. Editor mode adds culling and batch harmonization |

**What talking to your AI looks like:**

> *"Analyze this portrait against `ref_portra.jpg`. Match the warm Kodak Portra 400 RA-4 lustre look, lift the subject +0.25 EV with an AI subject mask, open split-screen so I can inspect skin tones, and once I approve, sync the look across the rest of this shoot without touching anyone's crop."*

<p align="center">
  <img src="docs/assets/koma-studio.png" alt="Koma native macOS studio interface" width="80%" /><br />
  <sub>The native macOS darkroom studio shared by you and your AI Agent — live RGB histogram, 81-band controls &amp; film dock</sub>
</p>

---

### Quick Start

#### Download the desktop app

Choose your system on [GitHub Releases](https://github.com/Filtain/Koma/releases/tag/v1.3.2). Before upgrading, close the old app and back up your catalog and original images separately.

- **Windows x64** · Extract all of [`Koma-1.3.2-Windows-x64.zip`](https://github.com/Filtain/Koma/releases/download/v1.3.2/Koma-1.3.2-Windows-x64.zip) into a new folder and open `Koma.exe`. Keep the DLLs and resources together. The app requires WebView2, the x64 Visual C++ runtime and a GPU driver with OpenCL 1.2 image support and runtime compilation. Previews use SDR sRGB. [Windows guide and build instructions](apps/windows/README.md)
- **Mac with Apple silicon** · On macOS 14 or later, unzip [`Koma-1.3.2-macOS-arm64.zip`](https://github.com/Filtain/Koma/releases/download/v1.3.2/Koma-1.3.2-macOS-arm64.zip) and open `Koma.app`. The M-series build supports P3/XDR and the local agent service. An Intel Mac build is currently unavailable.

The Windows build is unsigned. The Mac build is ad-hoc signed and has no Apple notarization. Verify your ZIP against [`SHA256SUMS`](https://github.com/Filtain/Koma/releases/download/v1.3.2/SHA256SUMS). [Upgrade guide](docs/Release.md) · [Catalog backup and migration](docs/Catalog-Recovery.md)

#### Connect an agent on Windows

1. Open `Koma.exe`, then choose **File → Connect AI Assistant** and select a client and input and output folders. The ZIP includes the runtime. The File menu can also copy a configuration for manual setup.
2. To control the catalog, select the full toolset and enable editor tools. Approve editor access separately in the same Koma window. This grants access to the current catalog, including photos outside the input folder. Use the same menu to revoke access.
3. From PowerShell in the extracted directory, run `.\koma.cmd agents status` to inspect the configuration or `.\koma.cmd --json doctor` to check the environment.

#### Build the macOS app from source

Requires **macOS 14.0+**, **Xcode Command Line Tools**, and **Python 3.10+** with NumPy and Pillow. Use `make -j4 macos-dev` for incremental builds and choose a fresh bundle path for packaging. See [building and verifying the renderer](docs/Rendering-and-Builds.md).

```bash
git clone https://github.com/Filtain/Koma.git
cd Koma
python3 -m venv .venv
source .venv/bin/activate
python3 -m pip install numpy pillow

# Verify or download pinned LibRaw & CoreML SkySegmentation assets (SHA-256 checked)
bash scripts/fetch_assets.sh

# Build and sign Koma.app
bash apps/macos/scripts/build.sh build/release/Koma.app

# Optional: run offline smoke test (signature, Metal render, SQLite backup & reopen)
bash tests/macos/Check-Koma.command build/release/Koma.app
```

#### Connect an AI Agent or Use the `koma` CLI on macOS

> **Two Model Modes**: **Vision-capable multimodal models** (default `--include-images`, e.g. GPT / Gemini / Claude / `deepseek-flash` / Doubao Vision) inspect BOTH numerical telemetry and live rendered visuals for the **best grading quality**. **Text-only models without vision** (`--no-images`) can only analyze curves, histograms, and color metrics without seeing the image itself, so subjective visual results are more limited.

**Option A — 1-Click GUI Install inside `Koma.app` (Recommended, zero terminal)**
- Open `Koma.app` and click **File → Connect AI Agent (1-Click Install / Config)…** — Koma auto-detects installed clients (**WorkBuddy / CodeBuddy**, **DeepSeek Harness Desktop & CLI**, **Doubao Workbench**, **Claude Desktop & Code CLI**, **Cursor**, **Codex Desktop & CLI**, **Gemini CLI**, **OpenCode**), backs up existing configs as `*.bak-koma`, merges MCP non-destructively, and installs the bundled `SKILL.md` (release ZIPs also include double-clickable `Install-Koma-Agents.command`).
- Click **File → Install Command-Line Tool (koma CLI)…** to symlink `koma` into `~/.local/bin/koma`.

**Option B — Control Koma Directly from Terminal (`koma` CLI, all commands support `--json`)**

```bash
./build/release/Koma.app/Contents/MacOS/Koma --cli install-cli

koma doctor                                                       # Verify signature, Metal GPU grading & all clients
koma stocks --search portra                                       # Browse all 35 physical film stocks
koma analyze photo.arw --reference ref.jpg -o compare.jpg         # Dual-track analysis + 35-stock reference match
koma auto-grade photo.jpg --intent editorial_film -o graded.jpg   # GPU closed-loop auto-grade & full-res export
koma grade photo.arw -o out.heic --recipe portra400_documentary \
     --ev -0.3 --paper glossy --color-space displayP3 --hdr       # Develop & export 10-bit Display P3 HDR
koma batch ./raws -o ./graded --auto-grade editorial_film         # Warm-GPU folder batch export
koma lut -o look.cube --recipe portra400_documentary --size 65    # Bake 65^3 Adobe 3D .cube LUT
koma editor state                                                 # Inspect & steer an open Koma Desktop window
koma agents install --client auto                                 # Configure all detected Desktop & CLI AI clients
```

**Option C — One-command installer** (supports `auto`, `all`, `claude`, `codex`, `cursor`, `workbuddy`, `deepseek`, `doubao`, `gemini`, `opencode`; add `--no-images` only for text-only models):

```bash
python3 scripts/install_agent_integration.py \
  --app build/release/Koma.app \
  --input ~/Pictures/Koma-Input \
  --output ~/Pictures/Koma-Output \
  --client auto
```

Or paste this prompt directly to your AI Agent:

```text
Please connect Koma as an MCP server for me and load its darkroom grading skill:
1. Locate Koma.app (check /Applications/Koma.app or ./build/release/Koma.app in this repo).
2. Run "<Koma.app>/Contents/Resources/agent/install_agent_integration.py" --input ~/Pictures/Koma-Input --output ~/Pictures/Koma-Output --client auto to non-destructively merge MCP config and install SKILL.md (pass --no-images only if using a text-only model).
3. Once connected, call koma_describe to verify the connection, and remind me to enable "File → Allow Agent to Control Editor Window" in Koma if I want live window grading.
```

Or copy a client-specific config manually via **File → Connect AI Agent (1-Click Install / Config)… → Copy Config Only** (or from terminal):

```bash
./build/release/Koma.app/Contents/MacOS/Koma --mcp-config \
  ~/Pictures/Input ~/Pictures/Output --include-images --editor --client workbuddy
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
| `apps/` | [Mac desktop](apps/macos/) · [Windows desktop](apps/windows/) · iOS and Android starter projects |
| `assets/recipes/v1/` | Full 35 physical film stocks (available across Desktop UI, engine & AI Agent) and pre-baked 33³ LUTs |
| `sdk/` | Zero-dependency Python Agent SDK (`sdk/python/koma_agent.py`) & Agent Skill (`sdk/skills/koma-darkroom/SKILL.md`) |
| `scripts/` | Zero-dependency `koma` CLI (`koma_cli.py`), 8-ecosystem installer (`install_agent_integration.py` / `Install-Koma-Agents.command`) & asset fetcher |
| `tests/` | [Core tests](tests/core/) · [macOS end-to-end tests](tests/macos/) · [Windows desktop and image I/O tests](tests/windows/) |
| `docs/` | Full guides: [4-Platform Architecture](docs/Architecture-MultiPlatform.md) · [User & Upgrade Guide](docs/Release.md) · [Agent & MCP Guide](docs/Agent.md) · [Color Architecture](docs/ColorGamut-4Platform.md) |

---

### Licensing & Attribution

Starting with 1.3.2, releases carrying the [Koma Community License 1.0](LICENSE) follow these terms. The source is available for study and personal development.

| What you want to do | Permission |
| :--- | :--- |
| Use the official app for paid retouching, client delivery or print sales | Free for individuals, studios and businesses. Koma requires no credit or royalties on the images. |
| Change the code, adjust Koma profiles or build a custom version | Personal, noncommercial use is permitted. Paid work with a modified version requires prior written permission. |
| Fork the repository or submit patches and pull requests upstream | Follow the [contribution guide](CONTRIBUTING.md). Share official download links with others. |
| Publish a modified release, mirror installers or rebrand the app | Prior written permission is required, even for free distribution. |
| Sell the software, embed its engine in a commercial plugin, offer a paid API or monetize through ads, subscriptions or in-app purchases | Prior written permission is required. This also applies to selling exports of covered profiles or LUTs. |

For commercial integration or distribution, contact the [Koma maintainers](https://github.com/Filtain/Koma) with the components, intended use and distribution method.

**Earlier grants and third-party terms remain in effect.** You can still modify, use commercially and redistribute code previously licensed under [Apache 2.0](LICENSE-APACHE-2.0.txt) under those terms. The community license applies only where rights holders can and do grant it.

- **Koma Spectra 0.4** includes five profiles for Gold 200, Portra 400, Ektar 100 and PRO 400H (M1 and M2). The community license covers independently authored models, grading and LUT content. Shared data keeps its respective licenses.
- Profiles and LUTs derived from Andrea Volpato's [spektrafilm](https://github.com/andreavolpato/spektrafilm) remain under [CC BY-SA 4.0](SPEKTRAFILM_LICENSE.txt), which permits commercial use under its conditions. See the [recipe change log](assets/recipes/v1/CHANGELOG.txt).
- [LibRaw](vendor/LICENSE.LGPL) uses LGPL-2.1, [sky segmentation weights](vendor/skyseg/LICENSE) use MIT and the [Lensfun database](assets/lensdb/SOURCE.md) uses CC BY-SA 3.0. See [NOTICE.md](NOTICE.md) for full attribution.
