# Koma for Windows

Windows x64 桌面版使用 Win32 和 WebView2，和 macOS 共用 [Studio 界面](../../ui/studio-web/)、[业务核心](../../core/README.md)、胶片配方和显影公式。Windows 通过 [OpenCL](../../engine/backends/opencl/) 显影，WIC 负责常规图像的读写，独立的 `koma-raw.exe` 通过可替换的 `libraw-koma.dll` 读取 RAW。

## 运行与数据位置

1. 将整个发行目录解压到本机，保留同级 DLL、`koma.cl`、网页、配方、镜头库和模型目录。
2. 双击 `Koma.exe`。运行环境需要 WebView2 Runtime、x64 Visual C++ 运行库，以及带 OpenCL 1.2、运行时编译和图像支持的显卡驱动。默认优先独立显卡，可通过进程环境变量 `KOMA_GPU` 指定设备名中的一段文字。
3. `Ctrl+O` 导入照片，`Ctrl+Shift+O` 导入目录。`Ctrl+S` 确认保存，`Ctrl+E` 导出。可在「编辑」菜单切换中英文、撤销、重做或恢复上一版编辑。
4. 默认使用 `%LOCALAPPDATA%\Koma`。如需与主图库隔离，在新解压的可写目录运行 `.\Koma.exe --portable`，数据保存在该程序旁的 `UserData`。便携目录中仍然存放原片的路径引用。

当前 Windows 编辑预览使用 SDR sRGB。支持带 sRGB ICC 的 JPEG、PNG、16 位 TIFF 和 `.cube` LUT 导出。HEIC、WebP 等格式依赖系统可用的解码器。默认发行包用本地 ONNX Runtime 提供主体与天空蒙版。macOS 的原生 P3/XDR 画布尚未接入 Windows。

## Windows x64 Agent

更新后的 [Windows 1.3.2 下载包](https://github.com/Filtain/Koma/releases/download/v1.3.2/Koma-1.3.2-Windows-x64.zip) 已包含 Agent Preview 6。若原安装目录没有 `koma.cmd`，请重新下载。完整解压到新目录，保留 `agent`、`runtime`、`models` 等子目录。无需另外安装 Python。建议先在独立的便携图库中用样片体验。

1. 启动 `.\Koma.exe --portable`，在「文件 → 连接 AI 助手」选择自动检测或指定客户端。支持 Claude、Codex、Cursor、WorkBuddy、DeepSeek Harness、豆包、Gemini CLI 和 OpenCode。可选择工具集、图像预览与取色、编辑窗口工具及自定义输入输出目录。确认安装时会先备份客户端配置，再合并设置并安装暗房技能。「文件 → 复制 Agent 连接配置」只复制配置。
2. 后台模式提供 9 个工具，仅读取授权输入目录的直接子文件。输出重名自动编号。开启编辑窗口工具后共 28 个工具。`--toolset essential` 分别开放 6 和 10 个，`--toolset catalog` 分别开放 5 和 12 个。豆包连接默认使用精简工具集。
3. 窗口控制需客户端带 `--editor`，并在同一份 Koma 中单独授权。连接后 Agent 可操作当前图库内的照片，包括输入目录以外的照片。
   - 临时体验可以运行 `.\Koma.exe --editor --portable "D:\样片\照片.jpg"`，在新窗口确认后允许本次连接。关闭窗口不会将本次临时授权改成长期授权。
   - 要记住授权，在「文件 → 允许 Agent 控制编辑窗口」确认。下次同一 Windows 账户、同一安装位置和数据目录会自动恢复，切换图库仍有效。再次点击该菜单可断开并撤销。配置客户端和授权控制窗口是两次独立确认。
   - 勾选「Agent 调色先提交提案」后，可先分屏审阅手动调色和自动调色，再采纳、另存副本或拒绝。此选项单独保存，不拦截星标、相册、蒙版、预设和副本操作。
4. HTTP 服务仅监听本机。向导安装豆包后，连接参数保存在用户目录下的 `.koma\doubao-http-mcp.json`，可在向导内确认启动并复制连接信息，或双击同目录的 `Start-Koma-Doubao-MCP.cmd` 启动。请勿公开该文件、授权头或直接启动服务时返回的随机凭证。

```powershell
.\koma.cmd --json describe
.\koma.cmd --json stocks
.\koma.cmd --json doctor
.\koma.cmd agents status
.\koma.cmd agents install --client codex --dry-run
.\koma.cmd mcp config --client codex --editor --include-images
```

MCP 客户端的 command 使用完整的 `Koma.exe` 路径，args 依次为 `--mcp`、已存在的输入目录、已存在的输出目录及可选的 `--editor`、`--include-images`、`--toolset essential` 等。Python SDK 的 `Koma(app, source, output)` 允许 `app` 为安装目录或 exe 路径。接口说明见 [Agent.md](../../docs/Agent.md)。

**已知平台差异**

- 六种自动调色意图和参考图仿色使用 OpenCL 试渲。连拍分组使用本地 HOG 结构与 OkLab 色彩特征（`capabilities.clusterBackend = hog_oklab`），默认距离阈值为 `0.55`。主体和天空识别使用 ONNX。分组、最佳照片和选区边缘可能与 Mac 上的 Apple Vision 或 Core ML 有差异。
- 支持 17³、33³、65³ LUT。成片使用 Windows 编码器和 libheif。默认保留可读取的拍摄参数、按成片尺寸更新 EXIF、去除 GPS。`keepMetadata: false` 关闭保留，`stripGPS: false` 才允许保留 GPS。RAW 依赖解码器可读字段，不复制专有 MakerNote。JPEG 和 HEIC 可选 HDR Gain Map。增益图根据原片线性亮度和成片高光生成，支持裁切和装裱。Windows 编辑器画布仍为 SDR。
- 当前只为 Windows x64 打包 Agent。首次构建会校验并解压 [Agent.cmake](Agent.cmake) 指定的 CPython、Pillow 与 pillow-heif。离线构建可通过 `-DKOMA_AGENT_ARCHIVES=<目录>` 指向相同的三个归档，文件名见该文件。

**验证**

- `python tests/windows/agent.py build-staged` 检查打包后的协议、隔离目录、HTTP、SDK、CLI 与安装器，不要求显卡。加 `--gpu` 后还会用 Pillow 生成测试图，复用 macOS 的诊断、仿色、自动调色、选片和聚类测试，并验证跨格式 EXIF、尺寸及 GPS 策略。可使用发行包自带的 `runtime\python.exe -I -B -X utf8`。
- macOS 运行 `python3 scripts/export_agent_contract.py build/release/Koma.app --check` 核对工具定义。更改规范后去掉 `--check` 可更新随包 JSON。安装 Pillow 后可用 `python3 -B tests/windows/agent.py build/release/Koma.app --parity` 验证同一组跨端样片。
- 在完整解压的发行包目录运行 `.\runtime\python.exe -I -B -X utf8 tests\agent_editor.py .`，可用独立的临时便携副本验证 19 个窗口工具。仅在新开的测试窗口中允许控制，等待提示后关闭测试窗口。测试使用两张合成图片，不读取现有图库。
- 交付前在 Windows 上打开隔离图库，验证禁用、连接、选择照片、提案采纳与拒绝、旧 revision 被拒绝、试调不写入、蒙版、历史、副本、相册、批同步、批导出及撤销授权。协议测试不代替这些窗口与驱动测试。

## 备份与换机

在「文件 → 备份图库」选择**新文件名**。将该快照和单独保管的原片带到目标电脑，选择「从备份或旧图库恢复为独立副本」，再重新关联离线原片。主图库为 `Library.sqlite`，恢复副本在 `Catalogs`，每日快照在 `Backups`。切换或退出非空图库时会尝试当天首次备份。

遇到保存提示时先重试。保留库旁的恢复日志、SQLite 辅助文件和 `.koma-owner` 锁文件。不要把正在打开的 SQLite 文件单独复制到另一台机器。两台电脑不会自动同步编辑。详见[图库安全与迁移](../../docs/Catalog-Recovery.md)。

## 用 Visual Studio 2022 构建

在仓库根目录打开 x64 Native Tools 命令行或开发者 PowerShell。需要 C++ 桌面工作负载、Windows SDK、CMake 3.20+、Ninja 和 Python 3.10+。为每个配置选用独立的构建目录，为每次打包选用空的新目录。

```powershell
cmake -S . -B build/win-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DKOMA_BUILD_WINDOWS=ON -DKOMA_BUILD_TESTS=OFF -DKOMA_WINDOWS_SMOKE=OFF
cmake --build build/win-release --parallel 4
cmake --install build/win-release --prefix build/Koma-Windows-x64
```

也支持 `cmake -S apps/windows` 作为独立应用入口。使用 Visual Studio 多配置生成器时，把 `-G Ninja` 换成 `-G "Visual Studio 17 2022" -A x64`，在构建和安装时加 `--config Release`。

首次配置默认获取固定版本的依赖并校验下载文件。离线构建可准备 `vendor/LibRaw-42f89c16.zip`，同时为下面的缓存变量指定本地目录。

| 变量 | 目录内容 |
|---|---|
| `KOMA_SQLITE_DIR` | SQLite amalgamation 中的 `sqlite3.c` 和 `sqlite3.h` |
| `KOMA_ZLIB_SOURCE` | 解压的 zlib 源码 |
| `KOMA_CL_HEADERS` | 包含 `CL/cl.h` 和许可文件的 Khronos OpenCL-Headers 根目录 |
| `KOMA_WEBVIEW2_DIR` | 解压的 Microsoft.Web.WebView2 NuGet 包 |
| `KOMA_ORT_DIR` | 含头文件、DLL 和许可文件的 Windows x64 ONNX Runtime |
| `KOMA_MODEL_DIR` | [校验过的模型](../../vendor/selection/SOURCE.md) `skyseg.onnx` 和 `u2netp.onnx` |

可用 `-DKOMA_WINDOWS_SELECTION=OFF` 构建无本地分割模型的版本。此配置适合没有桌面会话的图像读写测试。完整桌面测试需要默认模型配置。

## 回归测试

在已登录的 Windows 桌面中运行。桌面测试入口只在显式设置 `KOMA_WINDOWS_SMOKE=ON` 的测试版中编译。`Smoke.ps1` 要求新的 `RunDir`，在里面生成合成图片、DNG 和模拟外部目录，核对测试前后的输入哈希。

```powershell
cmake -S . -B build/win-qa -G Ninja -DCMAKE_BUILD_TYPE=Release -DKOMA_BUILD_WINDOWS=ON -DKOMA_BUILD_TESTS=ON -DKOMA_WINDOWS_SMOKE=ON
cmake --build build/win-qa --parallel 4
ctest --test-dir build/win-qa --output-on-failure
cmake --install build/win-qa --prefix build/win-qa-stage
.\tests\windows\Smoke.ps1 -Stage .\build\win-qa-stage -RunDir .\build\win-run-01 -IoTest .\build\win-qa\apps\windows\test_windows_io.exe
```

加 `-IoOnly` 可在无交互桌面时只运行 WIC、RAW 和导出保护测试。完整测试依次验证编辑和备份、重启、模拟写入失败后中断进程、恢复、再次重启及工作流工具。中断用例预期退出码为 `73`。跨平台显影误差和分块测试见[渲染与构建](../../docs/Rendering-and-Builds.md)。
