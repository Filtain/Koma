# Koma for Windows

Windows x64 桌面版使用 Win32 和 WebView2，和 macOS 共用 [Studio 界面](../../ui/studio-web/)、[业务核心](../../core/README.md)、胶片配方和显影公式。Windows 通过 [OpenCL](../../engine/backends/opencl/) 显影，WIC 负责常规图像的读写，独立的 `koma-raw.exe` 通过可替换的 `libraw-koma.dll` 读取 RAW。

## 运行与数据位置

1. 将整个发行目录解压到本机，保留同级 DLL、`koma.cl`、网页、配方、镜头库和模型目录。
2. 双击 `Koma.exe`。运行环境需要 WebView2 Runtime、x64 Visual C++ 运行库，以及带 OpenCL 1.2、运行时编译和图像支持的显卡驱动。默认优先独立显卡，可通过进程环境变量 `KOMA_GPU` 指定设备名中的一段文字。
3. `Ctrl+O` 导入照片，`Ctrl+Shift+O` 导入目录。`Ctrl+S` 确认保存，`Ctrl+E` 导出。可在「编辑」菜单切换中英文、撤销、重做或恢复上一版编辑。
4. 默认使用 `%LOCALAPPDATA%\Koma`。如需与主图库隔离，在新解压的可写目录运行 `.\Koma.exe --portable`，数据保存在该程序旁的 `UserData`。便携目录中仍然存放原片的路径引用。

当前 Windows 编辑预览使用 SDR sRGB。支持带 sRGB ICC 的 JPEG、PNG、16 位 TIFF 和 `.cube` LUT 导出。HEIC、WebP 等格式依赖系统可用的解码器。默认发行包用本地 ONNX Runtime 提供主体与天空蒙版。macOS 的原生 P3/XDR 画布和本地 Agent 服务尚未接入 Windows。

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
