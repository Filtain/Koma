# Koma for Windows (Win32 + WebView2 + DXGI / WebGPU)

Desktop Windows host sharing the exact same **Studio Web UI** (`ui/studio-web/`) as macOS, paired with native Windows color management and GPU rendering.

## Architecture Integration Points

| Layer | Reused Module | Notes |
| :--- | :--- | :--- |
| **Desktop Studio UI** | [`ui/studio-web/`](../../ui/studio-web/) | Zero-fork reuse via [`bridge_transport.js`](../../ui/studio-web/bridge_transport.js): map virtual host `https://koma.local` via `ICoreWebView2_3::SetVirtualHostNameToFolderMapping` and intercept `__frame`, `__original`, `__thumb`, `__manifest`, `__variant_compare`, `__compare_photo` via `WebResourceRequested`. |
| **JS ↔ Native Bridge** | `window.KomaBridge` | WebView2 delivers `window.chrome.webview.postMessage({ action, ... })` to C++ `WebMessageReceived`, and sends host callbacks `{ method, payload }` via `PostWebMessageAsJson`. |
| **Display CMS & Double-CMS Prevention** | [`platform/windows/KomaWinDisplayCMS.hpp`](../../platform/windows/KomaWinDisplayCMS.hpp) | Already built & CI-tested on `windows-latest` via root `CMakeLists.txt` (`koma_platform_cms`). Resolves Win11 ACM/WCG (`scRGB FP16`, app LUT OFF) vs Legacy SDR + Monitor ICC (33³ tetrahedral Display LUT). |
| **GPU Darkroom Engine** | [`engine/backends/wgpu/`](../../engine/backends/wgpu/README.md) | WebGPU (DX12) backend implementing `engine/include/koma_engine.h` + `engine/shaders/wgsl/koma_output_transform.wgsl`. |
| **RAW Decode** | [`core/raw/`](../../core/raw/) | Isolated `koma-raw.exe` helper built from `vendor/LibRaw-42f89c16.zip` (`scripts/fetch_assets.sh --libraw-only`). |
