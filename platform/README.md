# Koma Platform — Cross-Platform 4-OS Color Management & Native GPU Viewport Layer

`Koma/platform/` provides the mathematically exact color-space conversion, ICC monitor LUT baking, WebGPU output-transform shader, and native wide-gamut GPU viewport integration across **macOS, iOS, Windows, and Android**.

## Architecture Overview

```
Working Perceptual Rec.2020 (or sRGB) RGBA32F
  │
  ├─► [Optional Soft-Proofing] (sRGB / Display P3 / Adobe RGB / Custom ICC)
  │       └─ Constant-L / Constant-Hue OkLab gamut compression + OOG warning
  │
  ├─► macOS  ──► CAMetalLayer (RGBA16Float + ExtendedLinearDisplayP3, EDR=NO -> ColorSync)
  ├─► iOS    ──► CAMetalLayer (BGR10_XR on A12+ / RGBA16Float + ExtendedLinearP3; sRGB fallback)
  ├─► Windows ─┬► Win11 ACM / WCG ON  ──► DXGI scRGB FP16 (App ICC LUT DISABLED — no Double CMS)
  │            ├► Legacy SDR + ICC    ──► 10-bit/8-bit + App-baked 33³ Display ICC 3D LUT
  │            └► Legacy SDR (no ICC) ──► Safe Constant-L/h OkLab sRGB Gamut Compression
  └─► Android ─┬► Wide-Color P3       ──► VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT (FP16 / 10-bit)
               └► Fallback            ──► VK_COLOR_SPACE_SRGB_NONLINEAR_KHR + Engine sRGB Gamut Map
```

## Directory Layout

| Path | Role |
|------|------|
| `../core/color/koma_color_space.hpp`, `.cpp` | Zero-dependency C++17 colorimetry (D65 XYZ ↔ sRGB / Display P3 / Adobe RGB / Rec.2020, Bradford D65↔D50 + ProPhoto RGB), exact OETF/EOTF, primary-independent OkLab/OkLCH, constant-L/h gamut compression, CICP descriptors, ICC v2/v4 matrix-TRC parser (`curv` & `para`), 33³ Display 3D LUT baker & tetrahedral interpolator, optional `#ifdef KOMA_USE_LCMS2` hook for LUT-based ICC profiles. |
| `../engine/shaders/wgsl/koma_output_transform.wgsl` | Portable WebGPU/WGSL compute & fullscreen fragment shader matching `core/color/koma_color_space.cpp` & Koma Metal v8, with soft-proofing, split-compare wipe, zoom/pan, and 33³ Display LUT sampling. |
| `macos/KomaMetalCanvas.h`, `.mm` | Native macOS `NSView` (`CAMetalLayer`, `MTLPixelFormatRGBA16Float`, `kCGColorSpaceExtendedLinearDisplayP3`, `wantsExtendedDynamicRangeContent = NO`), shared `MTLDevice` support, zero-copy `MTLTexture` & float32 buffer upload, split-compare wipe, zoom/pan/aspect-fit, and `NSWindowDidChangeScreenNotification` / backing scale handling. |
| `ios/KomaIOSCanvasView.h`, `.mm` | Native iOS `UIView` (`CAMetalLayer`), `MTLPixelFormatBGR10_XR` (A12+) / `RGBA16Float` with `kCGColorSpaceExtendedLinearDisplayP3` when `UIDisplayGamutP3` is active, graceful sRGB fallback otherwise. |
| `ios/KomaIOSPhotoIngest.h`, `.mm` | Native `PHAsset` & file URL ingest (Display P3 HEIC, JPEG, Apple ProRAW DNG) via `CIRAWFilter` / `CIImage` into `kCGColorSpaceExtendedLinearSRGB` RGBAf preserving negative wide-gamut coordinates; `koma_ios_display_advisory()` for P3 + True Tone / Night Shift guidance. |
| `windows/KomaWinDisplayCMS.hpp`, `.cpp` | Windows Display Color Management Controller & Double-CMS prevention strategy resolver (`QueryDisplayConfig` `ADVANCED_COLOR_INFO`, `WcsGetDefaultColorProfile` / `GetICMProfileW`, `WM_DISPLAYCHANGE` cache invalidation, DXGI `SetColorSpace1` setup). |
| `android/KomaAndroidColor.hpp`, `.cpp`, `KomaWideColorSurface.kt` | Android Vulkan swapchain color space selector, JNI bridge, and Kotlin `SurfaceView` / `Window.colorMode` (`COLOR_MODE_WIDE_COLOR_GAMUT`, `DataSpace.DATASPACE_DISPLAY_P3`, Android 14+ Ultra HDR GainMap & OEM Vivid-Mode advisory). |
| `CMakeLists.txt`, `../tests/core/test_platform_cms.cpp` | Cross-platform CMake build & unit test suite (compiles & runs via root `CMakeLists.txt` or standalone `cmake -S platform` on macOS, Linux, and Windows). |

## Building & Testing (macOS / Windows / Linux)

```bash
cmake -S . -B build/cmake-core
cmake --build build/cmake-core --parallel
ctest --test-dir build/cmake-core --output-on-failure
```

To enable LittleCMS2 for LUT-based (`A2B0`/`B2A0`) ICC profiles:
```bash
cmake -S . -B build/cmake-core -DKOMA_USE_LCMS2=ON
```
