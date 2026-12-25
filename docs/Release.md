# Koma 1.1.0 使用与升级指南

**Koma 1.1.0（构建 115 · 显影 v8 · Agent API v1）** 是 Koma 首个重大功能与性能升级版本：全面解锁桌面端 35 款实测胶片库、画布 1:1–400% 缩放平移与裁图后 16-bit Display P3 Metal 真视口、虚拟副本与实时 A/B 分屏、EXIF 元数据保留与 10-bit 广色域 HEIC 导出、多核并发 RAW 线性色温/色调与高光重建、内置光学镜头库与 35 款胶片闭环仿色、半格双联拼图与物理毫米灯箱看片台、Lightroom/Capture One 只读挂载、中英双语界面、Metal 二进制管线缓存（冷启动提速 ~10×），以及 **6 无头 / 22 窗口工具的双路并行（数据 + 实图）AI 暗房能力**。

## 快速开始

1. 双击打开 `Koma.app`（首次从外部下载如遇系统提示，右键选择「打开」或在「系统设置 → 隐私与安全性」放行）。
2. 拖入单张照片（支持 RAW / JPEG / PNG / TIFF / HEIC）或批量导入目录；原片始终保持只读，所有编辑保存在本机 SQLite 图库中。
3. 如需快速核对本机签名、Metal 渲染和图库备份，双击或终端运行 `Check-Koma.command`。

## 从旧测试版（P7 / P8 / P9 / P10）平滑升级

- **自动无缝接续主图库**：正式版 `Koma.app` 默认使用 `~/Library/Application Support/Koma/`；如果本机尚未创建该目录，但检测到旧版主线图库 `~/Library/Application Support/Koma P7/library.sqlite`，Koma 会**自动沿用旧主图库**，原有照片记录、编辑、预设与历史备份全部保留。
- **升级建议**：打开新版前，建议先在旧版执行一次「文件 → 立即备份图库记录」并正常退出；请勿同时打开新旧两个应用写入同一图库。
- **从更早测试版导入预设**：随时可通过「文件 → 导入旧版预设…」从 `Koma P7`、`Color Lab`、`Agent` 或 `P4–P5` 导入调色与装裱预设。
- **更新 Agent 客户端路径**：在 Koma 中点击「文件 → 复制 Agent 连接配置…」更新 MCP 配置中的 `Koma.app` 路径并重连；调用 `koma_describe` 应返回 `appName = Koma`、`appVersion = 1.1.0`、`build = 115`、`renderVersion = 8`、`apiVersion = 1`（6 无头 / 22 窗口工具）。

## 核心功能速览（v1.1.0）

- **物理胶片暗房（显影 v8）**：底部 Dock 常驻 6 款招牌胶卷并一键展开**全部 35 款实测胶片库**（彩负 16 / 电影 7 / 反转 4 / 黑白 8）；支持多核并发 RAW 解码、显影前线性色温/色调与 4 档高光重建、内置光学镜头库与线性暗角校正、扫描仪与 Kodak Endura RA-4 光学相纸，以及历史 v1–v7 逐位重放。
- **专业修图与创作工作台**：画布 100%–400% 缩放平移（裁图后保持原生 16-bit Display P3 `KomaMetalCanvas`）、虚拟副本与实时 A/B 分屏对比、35 款全胶片 GPU 闭环迭代仿色、半格双联拼图暗房、物理毫米比例灯箱看片台与接触印相表导出、Lightroom Classic / Capture One 只读挂载；导出完整保留 EXIF（支持 GPS 隐私开关）并新增 **10-bit Display P3 HEIC**。
- **中英双语 & Metal 极速冷启动**：支持顶部 `EN / 中文` 与原生菜单即时切换双语界面；Metal 管线 `MTLBinaryArchive` 持久化缓存 + 多核并行编译 + 配方 LRU 缓存显著缩短冷启动与切卷延迟。
- **双路并行 AI Agent 全流程暗房（6/22 工具）**：支持 **数据路**（13 点影调曲线、分通道 RGB 曲线与直方图、真 Display P3/Rec.2020 广色域与分通道裁切、OkLab 三分区色偏、锐度评分与异常标签）+ **实时视觉路**（`current / compare / crop / scopes` 与参考图并排实图）双轨联合检验，并拓展至智能选片（`koma_cull` / `koma_editor_cull`）、星标色标相册（`koma_editor_meta`）、EXIF 与镜头库读取（`koma_editor_exif`）、虚拟副本操控（`koma_editor_variant`）和批量交付导出（`koma_editor_batch_export`），详见 [Agent.md](Agent.md) 与 [SKILL.md](../skills/koma-darkroom/SKILL.md)。

## 开源许可与致谢

- Koma 源码采用 **Apache-2.0** 协议（见 `LICENSE`）。
- 衍生胶片配方与光谱 LUT 采用 **CC BY-SA 4.0**（源自 Andrea Volpato 的 `spektrafilm`，见 `SPEKTRAFILM_LICENSE.txt`）。
- RAW 解码组件 `LibRaw` 采用 **LGPL-2.1**（隔离动态库与子进程）；天空分割模型 `SkySegmentation` 采用 **MIT**。完整声明见 `NOTICE.md`。
