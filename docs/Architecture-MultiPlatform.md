# Koma 4-Platform Monorepo Architecture

Koma is structured as a layered 4-platform monorepo targeting **macOS, Windows, iOS, and Android**, with a single source of truth for film physics, spectral recipes, color management, and AI agent protocols.

## High-Level Strategy

| Target | UI Layer | Display / Surface Adapter | GPU Film Engine | Core & Recipes |
| :--- | :--- | :--- | :--- | :--- |
| **macOS** (14.0+, Shipped) | Shared [`ui/studio-web/`](../ui/studio-web/) (`WKWebView`) | [`platform/macos/`](../platform/macos/) (`CAMetalLayer` P3/XDR) | [`engine/backends/metal/`](../engine/backends/metal/) | [`core/`](../core/) + [`assets/recipes/v1/`](../assets/recipes/v1/) |
| **Windows** (10/11, Planned) | Shared [`ui/studio-web/`](../ui/studio-web/) (`WebView2`) | [`platform/windows/`](../platform/windows/) (DXGI scRGB / 33³ ICC LUT) | [`engine/backends/wgpu/`](../engine/backends/wgpu/) (DX12) | [`core/`](../core/) + [`assets/recipes/v1/`](../assets/recipes/v1/) |
| **iOS / iPadOS** (17+, Planned) | Native SwiftUI (`apps/ios/`) | [`platform/ios/`](../platform/ios/) (`CAMetalLayer` XR10 + `CIRAWFilter`) | [`engine/backends/metal/`](../engine/backends/metal/) | [`core/`](../core/) + [`assets/recipes/v1/`](../assets/recipes/v1/) |
| **Android** (10+, Planned) | Native Jetpack Compose (`apps/android/`) | [`platform/android/`](../platform/android/) (Vulkan P3 + Kotlin `SurfaceView`) | [`engine/backends/wgpu/`](../engine/backends/wgpu/) (Vulkan) | [`core/`](../core/) + [`assets/recipes/v1/`](../assets/recipes/v1/) |

## Directory Layout & Strict Dependency DAG

```text
Koma/
├── CMakeLists.txt          # Root cross-platform CMake build (core + platform + CTest)
├── Makefile                # Ergonomic dev shortcuts (core-test, js-check, macos-app, macos-test)
├── core/                   # Layer 0: Pure C++17 (zero Apple/Win32/Android SDK deps)
│   ├── color/              #   koma_color_space.{hpp,cpp} — colorimetry, OkLab gamut map, ICC 33³ LUT
│   └── raw/                #   Isolated LibRaw helper (RAW5 wide-gamut float32)
├── engine/                 # Layer 1: 81-Band Optical Darkroom GPU Engine
│   ├── include/            #   chromafilm_metal.h & backend-agnostic koma_engine.h C ABI
│   ├── recipes/            #   Recipe + 33³ spectral LUT loader
│   ├── shaders/
│   │   ├── metal/          #   chromafilm_kernels.metal (macOS / iOS)
│   │   └── wgsl/           #   koma_output_transform.wgsl (Windows / Android WebGPU)
│   ├── backends/
│   │   ├── metal/          #   Apple Silicon Metal 3 backend
│   │   └── wgpu/           #   Planned WebGPU (DX12 / Vulkan) backend
│   └── cli/                #   Standalone Metal benchmark & render CLI
├── platform/               # Layer 2: Thin OS Hardware / Display CMS / Surface Adapters
│   ├── macos/              #   KomaMetalCanvas (AppKit + CAMetalLayer)
│   ├── windows/            #   KomaWinDisplayCMS (ACM/WCG + ICC Double-CMS prevention)
│   ├── ios/                #   KomaIOSCanvasView + KomaIOSPhotoIngest
│   └── android/            #   KomaAndroidColor (JNI/Vulkan) + KomaWideColorSurface.kt
├── ui/
│   └── studio-web/         # Layer 3a: Shared Desktop Studio UI (macOS WKWebView + Windows WebView2)
│       └── bridge_transport.js  # Unified window.KomaBridge transport & asset URL abstraction
├── apps/                   # Layer 3b: Per-OS Application Hosts (thin shells)
│   ├── macos/              #   Shipped Koma.app (Cocoa/WebKit/Vision/CoreML/SQLite/MCP host)
│   ├── windows/            #   Win32 + WebView2 + DXGI host skeleton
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
│   └── macos/              # Full macOS E2E darkroom, Agent, MCP & UI suites
└── vendor/                 # Pinned third-party dependencies (LibRaw, SkySegmentation)
```

### Dependency Rules (Enforced by Build & CI)

1. **`core/`** depends only on the C++17 standard library, `zlib`, `sqlite3`, `LibRaw`, and optional `lcms2`. Never import OS frameworks (`Foundation`, `Cocoa`, `UIKit`, `windows.h`, `jni.h`).
2. **`platform/`** depends on `core/` and its single target OS SDK.
3. **`engine/`** implements `engine/include/koma_engine.h` and consumes `assets/recipes/v1/`.
4. **`ui/studio-web/`** communicates with desktop native hosts **exclusively** through `window.KomaBridge` (`bridge_transport.js`) — no direct `window.webkit.messageHandlers` or raw `chromafilm://app/` strings in feature modules.
5. **`apps/<os>/`** assembles `core + engine + platform + ui` into that OS's native package format (for macOS, `Koma.app/Contents/Resources/{web,shaders,recipes/v1}` remains unchanged for 100% runtime & MCP compatibility).

## Desktop WebView Transport Contract (`ui/studio-web/bridge_transport.js`)

| Capability | macOS (`WKWebView`) | Windows (`WebView2`) |
| :--- | :--- | :--- |
| **Web → Native** | `window.webkit.messageHandlers.chromafilm.postMessage({ action, ... })` | `window.chrome.webview.postMessage({ action, ... })` |
| **Native → Web** | `evaluateJavaScript("window.ChromaUI.<method>(...)")` | `PostWebMessageAsJson({ method, payload })` → dispatched to `window.ChromaUI[method](payload)` |
| **Dynamic Image / Manifest URLs** | `chromafilm://app/__<route>?...` (`WKURLSchemeHandler`) | `https://koma.local/__<route>?...` (`WebResourceRequested`) |

## Phased Rollout

- **Phase 1 (Completed)**: 4-platform monorepo directory restructure, unified root `CMakeLists.txt` + `Makefile`, `bridge_transport.js` abstraction, platform skeletons (`apps/{windows,ios,android}`), and 3-OS (`ubuntu-latest`, `windows-latest`, `macos-15`) CI matrix.
- **Phase 2 (Next)**: Strip Apple `Foundation` (`NSDictionary`/`NSXMLDocument`) from the pure business-logic modules currently in `apps/macos/src/` (see [`core/README.md`](../core/README.md)) and move them into `core/` with cross-platform unit tests.
- **Phase 3 (Desktop Windows & Mobile Native)**: Port Metal stages A–D to WGSL under `engine/backends/wgpu/`, wire the Win32/WebView2 host in `apps/windows/`, and build SwiftUI (`apps/ios/`) + Compose (`apps/android/`) mobile darkrooms.
