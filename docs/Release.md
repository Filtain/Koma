# Koma 1.3.2 使用与升级指南

## 按电脑系统选包

在 [GitHub Releases](https://github.com/Filtain/Koma/releases/tag/v1.3.2) 选择一个应用压缩包。页面下方的 `Source code` 是开发用源码。

| 电脑 | 下载文件 | 解压后打开 |
| --- | --- | --- |
| **Windows · x64** | [Koma-1.3.2-Windows-x64.zip](https://github.com/Filtain/Koma/releases/download/v1.3.2/Koma-1.3.2-Windows-x64.zip) | 完整解压到新文件夹，双击 `Koma.exe`，保留同目录的文件和文件夹 |
| **Mac · Apple 芯片**（macOS 14 及以上） | [Koma-1.3.2-macOS-arm64.zip](https://github.com/Filtain/Koma/releases/download/v1.3.2/Koma-1.3.2-macOS-arm64.zip) | 解压后打开 `Koma.app`，仅适用于 M 系列芯片 |

Windows 版需要 WebView2、x64 Visual C++ 运行库及支持 OpenCL 1.2 图像和运行时编译的显卡驱动。使用 SDR sRGB 预览。Mac 版支持 Metal、P3/XDR 画布和本机 Agent。Windows 包未做 Authenticode 签名，Mac 包采用本地签名，未经 Apple 公证。可用发布页的 [SHA256SUMS](https://github.com/Filtain/Koma/releases/download/v1.3.2/SHA256SUMS) 核对下载文件。

## 1.3.2 更新

**Windows x64 下载包已加入 Agent Preview 6。** 文件名和版本号不变。如果原安装目录没有 `koma.cmd`，请重新下载并解压到新目录。在「文件 → 连接 AI 助手」配置客户端即可使用 9 个后台工具。要使用全部 28 个工具，请选择完整工具集、开启编辑窗口工具，并在同一份 Koma 中单独授权。Windows 画布为 SDR，部分连拍分组与蒙版边缘可能与 Mac 不同。[Windows 设置与验证](../apps/windows/README.md#windows-x64-agent)

Windows x64 文件版本为 1.3.2.0，macOS 构建为 120，Agent API v1。两端共用显影 v9、35 款胶片和图库格式。本版改进了快速切图时的预览缓存，修复了连续切换照片时原图对比、评分、收藏和导出可能指向上一张照片的问题。

内置 Koma Spectra 0.4。Gold 200、Portra 400、Ektar 100 与 PRO 400H 使用新配方。Gold 的红墙与远雾冷暖更分明，树叶更绿。Portra 保留逆光下的暖黄绿。建议在光面相纸模式查看本次调整。

**旧照片保留已保存的配方。** 想试新版时，先创建虚拟副本，再重新选择同款胶卷。仅升级显影版本会保留旧配方。旧软件无法识别新校准，请用本版或兼容的更新版本打开已使用新配方的图库。切换版本前请备份图库和原片。

**Koma 1.3.1 原发布版（构建 119 · 显影 v8 · Agent API v1）** 在 `1.3.0` 基础上完成了全链路稳定性加固与前端第三轮深度模块化瘦身：
1. **数据安全与专业工作流加固**：Adobe XMP Sidecar 写入升级为基于 `NSXMLDocument` 的**无损增量合并**（完整保留 Lightroom `crs:`、关键词 `dc:subject` 与第三方元数据）；旧图库升级启动后自动在后台分批**回填存量照片的镜头/焦距/光圈/ISO/快门 EXIF 索引**；修复历史 `v1–v7` 显影照片导出 Display P3 `.cube` 时的色域锁定问题并纳入 RAW 线性白平衡。
2. **界面排版与全向拖拽面板升级**：重排顶部液态玻璃状态栏为紧凑双组胶囊并单行对齐、画布缩放控件独立悬浮于画布右上角、展开目录侧栏时底部胶片栏自动避让零遮挡；右侧检查器面板支持**左边界调宽、下边界调高、左下角斜拉同步调宽高**（双击任意手柄复位并持久化记忆）；2-Up / 4-Up 同步对比台支持平移边界钳制、`Esc` / 方向键 / `1–5` 快捷键与原片/成片双视图切换；导出面板改参自动回退「自定义」并补全英文提示；桌面 AI 按钮增加防连点忙态锁，图库侧栏新增「清空全部筛选」。
3. **前端第三轮架构瘦身**：从 `app.js` 抽离 [film_catalog.js](https://github.com/Filtain/Koma/blob/v1.3.2/ui/studio-web/film_catalog.js)、[library_ui.js](https://github.com/Filtain/Koma/blob/v1.3.2/ui/studio-web/library_ui.js) 与 [viewport_zoom.js](https://github.com/Filtain/Koma/blob/v1.3.2/ui/studio-web/viewport_zoom.js)，`app.js` 主控代码从 **3,149 行精简至 1,950 行（−38%）**。
4. **完整承接 1.3.0 专业能力**：桌面端一键「AI 闭环定调」、本机 Apple Vision 连拍聚类、2-Up / 4-Up 同步缩放对比、持久化导出配方预设、真场景线性 HDR Gain Map（最高 3.2× XDR 余量）、33³ / 65³ `.cube` 3D LUT 烘焙导出、22 列结构化 EXIF 筛选与 CI `macos-15` + 零 `._*` 洁净打包。

## 图库保护与换机

- 当前 macOS 和 Windows 桌面版共用图库格式和编辑历史。升级旧图库前，应用会先在图库旁的 `MigrationBackups` 中创建快照。旧版应用不识别新的写入锁，请先正常退出旧版。
- 迁移电脑时先完成保存，再通过「文件」菜单备份图库记录。**单独备份原片**。在目标设备上恢复为独立副本，按需重新关联离线照片。此操作不会同步两端的后续编辑。
- 若看到保存失败提示，请保留窗口并重试。不要删除图库旁的恢复日志或 SQLite 辅助文件。当天首次切换或退出非空图库会尝试自动备份，完成重要编辑后请另做手动备份。

## Mac 版快速开始

1. 解压后双击打开 `Koma.app`。首次打开时如遇系统提示，请先核对下载来源和文件校验值。
2. 拖入单张照片（支持 RAW / JPEG / PNG / TIFF / HEIC）或批量导入目录；原片始终保持只读，所有编辑保存在本机 SQLite 图库中。
3. 如需快速核对本机签名、Metal 渲染和图库备份，双击或终端运行 `Check-Koma.command`。

## Mac 版从旧版本升级

- **自动无缝接续主图库**：正式版 `Koma.app` 默认使用 `~/Library/Application Support/Koma/`，旧版 17 列图库首次打开自动无损升级为 22 列（保留全部照片记录、编辑、虚拟副本、预设与历史备份）。
- **升级建议**：打开新版前，建议先在旧版执行一次「文件 → 立即备份图库记录」并正常退出；请勿同时打开新旧两个应用写入同一图库。
- **从更早测试版导入预设**：随时可通过「文件 → 导入旧版预设…」从 `Koma P7`、`Color Lab`、`Agent` 或 `P4–P5` 导入调色与装裱预设。
- **更新 Agent 客户端路径**：在 Koma 中点击「文件 → 复制 Agent 连接配置…」更新 MCP 配置中的 `Koma.app` 路径并重连；调用 `koma_describe` 应返回 `appName = Koma`、`appVersion = 1.3.2`、`build = 120`、`renderVersion = 9`（原发布版为 `8`）、`apiVersion = 1`（9 无头 / 28 窗口工具）。

## Mac 版核心功能速览（v1.3.2）

- **物理胶片暗房（显影 v9）**：底部 Dock 常驻 6 款招牌胶卷并一键展开**全部 35 款实测胶片库**（彩负 16 / 电影 7 / 反转 4 / 黑白 8）；支持多核并发 RAW 解码、显影前线性色温/色调与 4 档高光重建、内置光学镜头库与线性暗角校正、**独立颗粒强度与光学光晕滑杆**、扫描仪与 Kodak Endura RA-4 光学相纸，以及历史 v1–v8 显影重放。
- **XDR 广色域显示与专业摄影工作台**：画布 100%–400% 缩放平移（`≥ 1.5×` 按需解码 **HD 3200px**，裁图后保持原生 16-bit Display P3 `KomaMetalCanvas`）、一键开启 **Apple XDR / EDR 高动态高光预览**、**2-Up / 4-Up 多图同步缩放选片对比**、虚拟副本与实时 A/B 分屏对比、35 款全胶片 GPU 闭环迭代仿色、半格双联拼图暗房、物理毫米比例灯箱看片台与接触印相表导出、SQLite 机身/镜头/ISO 筛选、Lightroom Classic / Capture One 只读挂载与 **Adobe XMP Sidecar 读写**；支持 **33³ / 65³ `.cube` 3D LUT 烘焙导出**、持久化**导出配方预设**、完整 EXIF 保留、**10-bit Display P3 HEIC** 与**真场景线性 HDR Gain Map**。
- **中英双语 & Metal 极速冷启动**：增量式 `i18n.js` 观察器支持顶部 `EN / 中文` 与原生菜单即时切换双语界面；Metal 管线 `MTLBinaryArchive` 持久化缓存 + 多核并行编译 + 配方 LRU 缓存显著缩短冷启动与切卷延迟。
- **主动式双路并行 AI Agent 全流程暗房（9/28 工具）**：支持 **数据路 + 实时视觉路** 双轨联合检验，集成**本地闭环自动基线调色（`koma_auto_grade` / `koma_editor_auto_grade`）**、**Apple Vision 连拍相似聚类挑片（`koma_cluster` / `koma_editor_cluster`）**与 **3D LUT 烘焙导出（`koma_export_lut` / `koma_editor_export_lut`）**，并涵盖智能选片、星标色标相册、EXIF/镜头库、虚拟副本与多副本批量交付导出，详见 [Agent.md](Agent.md) 与 [SKILL.md](https://github.com/Filtain/Koma/blob/v1.3.2/sdk/skills/koma-darkroom/SKILL.md)。

## 使用许可与致谢

随附《Koma 社区许可协议 1.0》的 1.3.2 版本允许个人和机构免费使用官方版接单修图、交付和销售影像作品。Koma 不要求署名或分成。个人可为非商业自用修改和编译，也可向官方贡献代码。分发安装包或修改版、将修改版用于收费工作、销售软件、经营收费接口或出售受保护的自研配方及 LUT，均须另获书面授权。

授权申请请联系 [Koma 项目维护者](https://github.com/Filtain/Koma)。完整条款见随包的 `LICENSE` 和 `NOTICE.md`。此前按 Apache 2.0 授权的代码继续适用原许可，全文见 `LICENSE-APACHE-2.0.txt`。

Koma Spectra 0.4 的独立创作部分适用社区许可。源自 Andrea Volpato 的 spektrafilm 配方、光谱 LUT 及其衍生内容继续适用 CC BY-SA 4.0，详见 `SPEKTRAFILM_LICENSE.txt`。LibRaw、天空分割模型和 Lensfun 数据库分别适用 LGPL-2.1、MIT 和 CC BY-SA 3.0。社区协议不限制这些独立许可授予的权利。
