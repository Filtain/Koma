# Koma 4-Platform Monorepo Architecture

Koma is structured as a layered 4-platform monorepo targeting **macOS, Windows, iOS, and Android**, with shared film physics, spectral recipes, color management, catalog persistence and editing rules. The local Agent service is currently a macOS feature.

See [Developing Koma's renderer](Rendering-and-Builds.md) for incremental builds,
the shared sources for color and film data, and CPU, Metal, OpenCL and WebGPU checks.

## High-Level Strategy

| Target | UI Layer | Display / Surface Adapter | GPU Film Engine | Core & Recipes |
| :--- | :--- | :--- | :--- | :--- |
| **macOS** (14.0+, Shipped) | Shared [`ui/studio-web/`](../ui/studio-web/) (`WKWebView`) | [`platform/macos/`](../platform/macos/) (`CAMetalLayer` P3/XDR) | [`engine/backends/metal/`](../engine/backends/metal/) | [`core/`](../core/) + [`assets/recipes/v1/`](../assets/recipes/v1/) |
| [**Windows x64**](../apps/windows/README.md) | Shared [Studio UI](../ui/studio-web/) (WebView2) | WIC image IO and SDR sRGB presentation in WebView2 | [OpenCL 1.2](../engine/backends/opencl/) | [C++ core](../core/) + [recipes](../assets/recipes/v1/) |
| **iOS / iPadOS** (17+, Planned) | Native SwiftUI (`apps/ios/`) | [`platform/ios/`](../platform/ios/) (`CAMetalLayer` XR10 + `CIRAWFilter`) | [`engine/backends/metal/`](../engine/backends/metal/) | [`core/`](../core/) + [`assets/recipes/v1/`](../assets/recipes/v1/) |
| **Android** (10+, Planned) | Native Jetpack Compose (`apps/android/`) | [`platform/android/`](../platform/android/) (Vulkan P3 + Kotlin `SurfaceView`) | [`engine/backends/wgpu/`](../engine/backends/wgpu/) (Vulkan) | [`core/`](../core/) + [`assets/recipes/v1/`](../assets/recipes/v1/) |

## Directory Layout & Strict Dependency DAG

```text
Koma/
├── CMakeLists.txt          # Root cross-platform CMake build (core + platform + CTest)
├── Makefile                # Ergonomic dev shortcuts (core-test, js-check, macos-app, macos-test)
├── core/                   # Layer 0: Pure C++17 (zero Apple/Win32/Android SDK deps)
│   ├── catalog/            #   SQLite library, recovery journal, backups, metadata and external imports
│   ├── edit/               #   Film controls, grading, masks, LUT baking and layouts
│   ├── studio/             #   Portable document adapter, analysis and compositing
│   ├── tasks/              #   Work queues and render cancellation
│   ├── color/              #   koma_color_space.{hpp,cpp} — colorimetry, OkLab gamut map, ICC 33³ LUT
│   ├── grading/            #   Reference matching and automatic grading via renderer callbacks
│   ├── optics/             #   Lens database and optical corrections
│   ├── recipes/            #   Film catalog, profile tuning, matching signatures and edge metadata
│   └── raw/                #   RAW light, image scaling and optional LibRaw RAW5 decoder
├── engine/                 # Layer 1: 81-Band Optical Darkroom GPU Engine
│   ├── include/            #   chromafilm_metal.h & backend-agnostic koma_engine.h C ABI
│   ├── recipes/            #   Recipe + 33³ spectral LUT loader
│   ├── shaders/
│   │   ├── metal/          #   chromafilm_kernels.metal (macOS / iOS)
│   │   └── wgsl/           #   koma_output_transform.wgsl (Windows / Android WebGPU)
│   ├── backends/
│   │   ├── metal/          #   Apple Silicon Metal 3 backend
│   │   ├── opencl/         #   Portable film pipeline using generated OpenCL C kernels
│   │   └── wgpu/           #   Planned WebGPU (DX12 / Vulkan) backend
│   └── cli/                #   Standalone Metal benchmark & render CLI
├── platform/               # Layer 2: Thin OS Hardware / Display CMS / Surface Adapters
│   ├── desktop/            #   File locking, publication and local file checks
│   ├── macos/              #   KomaMetalCanvas (AppKit + CAMetalLayer)
│   ├── windows/            #   KomaWinDisplayCMS (ACM/WCG + ICC Double-CMS prevention)
│   ├── ios/                #   KomaIOSCanvasView + KomaIOSPhotoIngest
│   └── android/            #   KomaAndroidColor (JNI/Vulkan) + KomaWideColorSurface.kt
├── ui/
│   └── studio-web/         # Layer 3a: Shared Desktop Studio UI (macOS WKWebView + Windows WebView2)
│       └── bridge_transport.js  # Unified window.KomaBridge transport & asset URL abstraction
├── apps/                   # Layer 3b: Per-OS Application Hosts (thin shells)
│   ├── macos/              #   Shipped Koma.app (Cocoa/WebKit/Vision/CoreML/SQLite/MCP host)
│   ├── windows/            #   Win32, WebView2, WIC, OpenCL and offline ONNX models
│   ├── ios/                #   SwiftUI + Metal host skeleton
│   └── android/            #   Jetpack Compose + NDK host skeleton
├── assets/
│   └── recipes/v1/         # 35 physical film stocks + 8 calibration variants + 43 33³ LUTs
├── sdk/
│   ├── python/             # Zero-dependency Python Agent SDK (koma_agent.py)
│   └── skills/             # AI Agent Darkroom Skill playbook (SKILL.md)
├── scripts/                # Cross-platform repo scripts (fetch_assets.sh)
├── tests/
│   ├── core/               # Cross-platform CMake CTest suite (Linux / Windows / macOS)
│   ├── windows/            # Native IO and desktop workflows with synthetic fixtures
│   └── macos/              # Full macOS E2E darkroom, Agent, MCP & UI suites
└── vendor/                 # Pinned third-party dependencies (LibRaw, SkySegmentation)
```

### Dependency boundaries

1. **`core/`** depends only on the C++17 standard library, `zlib`, `sqlite3`, `pugixml`, `nlohmann/json`, `LibRaw`, and optional `lcms2`. Never import OS frameworks (`Foundation`, `Cocoa`, `UIKit`, `windows.h`, `jni.h`).
2. **`platform/`** depends on `core/` and its single target OS SDK.
3. **`engine/`** consumes `assets/recipes/v1/` and portable C++ models. The Metal backend currently exposes `engine/include/chromafilm_metal.h`. The backend-neutral API in `engine/include/koma_engine.h` is shared by Metal and OpenCL.
4. **`ui/studio-web/`** communicates with desktop native hosts **exclusively** through `window.KomaBridge` (`bridge_transport.js`) — no direct `window.webkit.messageHandlers` or raw `chromafilm://app/` strings in feature modules.
5. **`apps/<os>/`** assembles `core + engine + platform + ui` into that OS's native package format (for macOS, `Koma.app/Contents/Resources/{web,shaders,recipes/v1}` remains unchanged for 100% runtime & MCP compatibility).

## Desktop WebView Transport Contract (`ui/studio-web/bridge_transport.js`)

| Capability | macOS (`WKWebView`) | Windows (`WebView2`) |
| :--- | :--- | :--- |
| **Web → Native** | `window.webkit.messageHandlers.chromafilm.postMessage({ action, ... })` | `window.chrome.webview.postMessage({ action, ... })` |
| **Native → Web** | `evaluateJavaScript("window.ChromaUI.<method>(...)")` | `PostWebMessageAsJson({ protocol, method, payload })` → `window.ChromaNative[method](payload)` |
| **Dynamic Image / Manifest URLs** | `chromafilm://app/__<route>?...` (`WKURLSchemeHandler`) | `https://koma.local/__<route>?...` (`WebResourceRequested`) |

## Portability and acceptance

Both desktop apps commit edits through the same [catalog store](../core/catalog/koma_catalog_store.hpp).
Keep persistence, request ordering, virtual copies and migration logic in that
layer. Hosts supply file dialogs, native decoding and GPU presentation.
The [recovery guide](Catalog-Recovery.md) covers moving a verified snapshot
between computers. The editor tracks pending saves until the host reports
their status, including across photo changes.

The [Windows build guide](../apps/windows/README.md) covers staging and
interactive tests. The Windows app presents SDR sRGB images. The DXGI and
monitor-profile code is available for a future native surface. WebGPU tests
cover the output transform. The iOS and Android hosts remain experimental.
