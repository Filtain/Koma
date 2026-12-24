# Koma 1.0.0 使用与升级指南

**Koma 1.0.0（构建 114 · 显影 v8 · Agent API v1）** 是 Koma 首个正式开源版本，整合了 81 波段 Rec.2020 广色域物理光学暗房、Kodak Endura RA-4 光学印相、现代调色与 7 类 AI/手工蒙版、摄影后期修整、装裱导出，以及 5 无头 / 16 窗口工具的 AI Agent 系统化调色能力。

## 快速开始

1. 双击打开 `Koma.app`（首次从外部下载如遇系统提示，右键选择「打开」或在「系统设置 → 隐私与安全性」放行）。
2. 拖入单张照片（支持 RAW / JPEG / PNG / TIFF / HEIC）或批量导入目录；原片始终保持只读，所有编辑保存在本机 SQLite 图库中。
3. 如需快速核对本机签名、Metal 渲染和图库备份，双击或终端运行 `Check-Koma.command`。

## 从旧测试版（P7 / P8 / P9 / P10）平滑升级

- **自动无缝接续主图库**：正式版 `Koma.app` 默认使用 `~/Library/Application Support/Koma/`；如果本机尚未创建该目录，但检测到旧版主线图库 `~/Library/Application Support/Koma P7/library.sqlite`，Koma 会**自动沿用旧主图库**，原有照片记录、编辑、预设与历史备份全部保留。
- **升级建议**：打开新版前，建议先在旧版执行一次「文件 → 立即备份图库记录」并正常退出；请勿同时打开新旧两个应用写入同一图库。
- **从更早测试版导入预设**：随时可通过「文件 → 导入旧版预设…」从 `Koma P7`、`Color Lab`、`Agent` 或 `P4–P5` 导入调色与装裱预设。
- **更新 Agent 客户端路径**：在 Koma 中点击「文件 → 复制 Agent 连接配置…」更新 MCP 配置中的 `Koma.app` 路径并重连；调用 `koma_describe` 应返回 `appName = Koma`、`appVersion = 1.0.0`、`build = 114`、`renderVersion = 8`、`apiVersion = 1`。

## 核心功能速览

- **物理胶片暗房（显影 v8）**：桌面端精选 6 款招牌胶卷（Gold 200 / Portra 400 / PRO 400H / CineStill 800T / Velvia 50 / Tri-X 400），底层引擎与 AI Agent 接口完整开放全部 35 款胶片配方；支持胶卷扫描仪（原扫描/窄带/宽带）与 Kodak Endura RA-4 光学相纸（光面/绒面/哑光），以及历史 v1–v7 逐位重放。
- **手工调色与局部蒙版**：曝光/反差/高光/阴影、曲线、8 色 OkLCH HSL、三分区色轮、黑柔光学柔焦、直闪光衰，以及画笔/线性/径向/亮度/颜色/AI 主体/AI 天空 7 类蒙版。
- **AI Agent 系统化调色**：支持定量示波器诊断（`diagnostics`）、参考图仿色（`koma_analyze`）、预设库读写（`koma_editor_presets`）与同场原子批同步（`koma_editor_sync`），详见 [Agent.md](Agent.md) 与 [SKILL.md](../skills/koma-darkroom/SKILL.md)。

## 开源许可与致谢

- Koma 源码采用 **Apache-2.0** 协议（见 `LICENSE`）。
- 衍生胶片配方与光谱 LUT 采用 **CC BY-SA 4.0**（源自 Andrea Volpato 的 `spektrafilm`，见 `SPEKTRAFILM_LICENSE.txt`）。
- RAW 解码组件 `LibRaw` 采用 **LGPL-2.1**（隔离动态库与子进程）；天空分割模型 `SkySegmentation` 采用 **MIT**。完整声明见 `NOTICE.md`。
