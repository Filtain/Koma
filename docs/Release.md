# Koma 1.3.0 使用与升级指南

**Koma 1.3.0（构建 118 · 显影 v8 · Agent API v1）** 全面补齐桌面端专业摄影师闭环、画质物理上限与工程化体验：
1. **桌面端一键释放 AI 与导出预设**：暗房面板新增「AI 闭环定调（6 种风格意图）」一键入口与「导出 LUT」按钮；网格栏新增「连拍聚类（本机离线 Apple Vision）」与「同步对比（2-Up / 4-Up 同步 400% 缩放对焦选片台）」；导出面板新增可持久化**导出配方预设**（内置社交媒体 P3 / XDR HDR / 印刷 16-bit TIFF / 网页 sRGB，支持自定义保存与删除）。
2. **真场景线性 HDR Gain Map**：导出 `hdrGainMap` 时直接从显影前线性 RAW/广色域高光通道提取真实 `> 1.0` 光照梯度（最高 3.2× XDR 余量），并严格按 `CFFrameInset` 保护画廊留白外框维持纸白不刺眼。
3. **专业工作流全面闭环**：新增 **33³ / 65³ 标准 Adobe `.cube` 3D LUT 烘焙导出**（支持桌面菜单、暗房按钮与 MCP `koma_export_lut` / `koma_editor_export_lut`，可直入达芬奇与相机机身实时 LUT）；SQLite 图库非破坏升级至 22 列，完整索引 **机身 / 镜头 / 焦距 / 光圈 / ISO / 快门** 并支持侧栏即时筛选；新增标准 **Adobe XMP Sidecar（`.xmp`）读写互通**（导入自动读取星标与色标，支持一键写出不碰原片）。
4. **工程化与磁盘残留治理**：GitHub Actions CI 升级至 `macos-15`；构建与打包脚本自动屏蔽并清除外置盘 `._*` AppleDouble 残留；前端 `app.js` 完成第二轮模块化拆分（抽离 `scopes_curve.js` 与 `compare_grid.js`）。

## 快速开始

1. 双击打开 `Koma.app`（首次从外部下载如遇系统提示，右键选择「打开」或在「系统设置 → 隐私与安全性」放行）。
2. 拖入单张照片（支持 RAW / JPEG / PNG / TIFF / HEIC）或批量导入目录；原片始终保持只读，所有编辑保存在本机 SQLite 图库中。
3. 如需快速核对本机签名、Metal 渲染和图库备份，双击或终端运行 `Check-Koma.command`。

## 从旧版本（P7–P10 / 1.0–1.2）平滑升级

- **自动无缝接续主图库**：正式版 `Koma.app` 默认使用 `~/Library/Application Support/Koma/`，旧版 17 列图库首次打开自动无损升级为 22 列（保留全部照片记录、编辑、虚拟副本、预设与历史备份）。
- **升级建议**：打开新版前，建议先在旧版执行一次「文件 → 立即备份图库记录」并正常退出；请勿同时打开新旧两个应用写入同一图库。
- **从更早测试版导入预设**：随时可通过「文件 → 导入旧版预设…」从 `Koma P7`、`Color Lab`、`Agent` 或 `P4–P5` 导入调色与装裱预设。
- **更新 Agent 客户端路径**：在 Koma 中点击「文件 → 复制 Agent 连接配置…」更新 MCP 配置中的 `Koma.app` 路径并重连；调用 `koma_describe` 应返回 `appName = Koma`、`appVersion = 1.3.0`、`build = 118`、`renderVersion = 8`、`apiVersion = 1`（9 无头 / 28 窗口工具）。

## 核心功能速览（v1.3.0）

- **物理胶片暗房（显影 v8）**：底部 Dock 常驻 6 款招牌胶卷并一键展开**全部 35 款实测胶片库**（彩负 16 / 电影 7 / 反转 4 / 黑白 8）；支持多核并发 RAW 解码、显影前线性色温/色调与 4 档高光重建、内置光学镜头库与线性暗角校正、**独立颗粒强度与光学光晕滑杆**、扫描仪与 Kodak Endura RA-4 光学相纸，以及历史 v1–v7 逐位重放。
- **XDR 广色域显示与专业摄影工作台**：画布 100%–400% 缩放平移（`≥ 1.5×` 按需解码 **HD 3200px**，裁图后保持原生 16-bit Display P3 `KomaMetalCanvas`）、一键开启 **Apple XDR / EDR 高动态高光预览**、**2-Up / 4-Up 多图同步缩放选片对比**、虚拟副本与实时 A/B 分屏对比、35 款全胶片 GPU 闭环迭代仿色、半格双联拼图暗房、物理毫米比例灯箱看片台与接触印相表导出、SQLite 机身/镜头/ISO 筛选、Lightroom Classic / Capture One 只读挂载与 **Adobe XMP Sidecar 读写**；支持 **33³ / 65³ `.cube` 3D LUT 烘焙导出**、持久化**导出配方预设**、完整 EXIF 保留、**10-bit Display P3 HEIC** 与**真场景线性 HDR Gain Map**。
- **中英双语 & Metal 极速冷启动**：增量式 `i18n.js` 观察器支持顶部 `EN / 中文` 与原生菜单即时切换双语界面；Metal 管线 `MTLBinaryArchive` 持久化缓存 + 多核并行编译 + 配方 LRU 缓存显著缩短冷启动与切卷延迟。
- **主动式双路并行 AI Agent 全流程暗房（9/28 工具）**：支持 **数据路 + 实时视觉路** 双轨联合检验，集成**本地闭环自动基线调色（`koma_auto_grade` / `koma_editor_auto_grade`）**、**Apple Vision 连拍相似聚类挑片（`koma_cluster` / `koma_editor_cluster`）**与 **3D LUT 烘焙导出（`koma_export_lut` / `koma_editor_export_lut`）**，并涵盖智能选片、星标色标相册、EXIF/镜头库、虚拟副本与多副本批量交付导出，详见 [Agent.md](Agent.md) 与 [SKILL.md](../skills/koma-darkroom/SKILL.md)。

## 开源许可与致谢

- Koma 源码采用 **Apache-2.0** 协议（见 `LICENSE`）。
- 衍生胶片配方与光谱 LUT 采用 **CC BY-SA 4.0**（源自 Andrea Volpato 的 `spektrafilm`，见 `SPEKTRAFILM_LICENSE.txt`）。
- RAW 解码组件 `LibRaw` 采用 **LGPL-2.1**（隔离动态库与子进程）；天空分割模型 `SkySegmentation` 采用 **MIT**。完整声明见 `NOTICE.md`。
