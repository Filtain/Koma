# Koma color gamut and display management

The current source tree uses renderer v9. Saved edits retain their original
version. See [Developing Koma's renderer](Rendering-and-Builds.md) for the
generated color ABI, extended linear output and reproducible regression tests.
Section 2 records historical measurements made with v8.

## 1. Architecture Summary

The diagram covers the rendering core and available platform adapters. The
current Windows desktop uses the OpenCL film stages with WebView2 presentation
and sRGB-tagged exports. Wider export profiles and the native P3/XDR canvas
below describe the macOS app. Windows DXGI and mobile surfaces remain separate
from the shipping desktop presentation path.

```
Input Media (Display P3 / Adobe RGB / ProPhoto / RAW)
  │
  ├─ Core Image CIRAWFilter (gamutMappingEnabled=NO) ──► ExtendedLinearSRGB RGBA32F (negative wide-gamut preserved)
  ├─ LibRaw Helper (`koma-raw`, RAW5 float32)        ──► ExtendedLinearSRGB RGBA32F (negative wide-gamut preserved)
  │
  ▼
Stage A/B/C: Metal and OpenCL Film & Grading Engine (v8+ `wide_gamut = true`)
  ├─ Spectral entry (`k_spectral_entry_3d`) lifts ExtendedLinearSRGB ─► Rec.2020 linear BEFORE non-negative clamping
  ├─ Film scanner / RA-4 paper / Post-grading run in perceptual Rec.2020 D65 working space (v1–v7 preserved bit-for-bit via function constant)
  │
  ▼
Stage E: Single-Pass Perceptual OutputTransform + Soft Proofing (`k_output_transform` / `koma_color_space.cpp` / `koma_output_transform.wgsl`)
  ├─ Optional Soft Proofing (sRGB / Display P3 / Adobe RGB / ProPhoto / Rec.2020 or CPU-only matrix/TRC ICC) in OkLab
  ├─ Target Export: sRGB | Display P3 | Adobe RGB (1998) | ProPhoto RGB (ROMM, Bradford D65↔D50) | Rec.2020 (16-bit TIFF / 8-bit PNG & JPEG + ICC)
  └─ Target Viewport (4-OS Native Display Management):
       ├─ macOS   : CAMetalLayer RGBA16Float + kCGColorSpaceExtendedLinearDisplayP3 (EDR=NO -> ColorSync)
       ├─ iOS     : CAMetalLayer BGR10_XR (A12+) / RGBA16Float + ExtendedLinearDisplayP3; graceful sRGB fallback
       ├─ Windows : Win11 ACM/WCG ON -> DXGI scRGB FP16 (App ICC LUT OFF, no Double-CMS);
       │            Legacy SDR + Monitor ICC -> 33³ Display LUT (tetrahedral); no ICC -> safe sRGB gamut compression
       └─ Android : Wide-Color P3 -> VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT; fallback -> SRGB_NONLINEAR + engine map
```

### Key Code Locations

| Layer | Scope | Key Files |
|---|---|---|
| **Engine** | Metal v8+ Rec.2020 Working Space, `k_output_transform`, `RAW5` Wide Ingest | [`engine/include/chromafilm_metal.h`](../engine/include/chromafilm_metal.h), [`engine/backends/metal/cf_metal_engine.mm`](../engine/backends/metal/cf_metal_engine.mm), [`engine/shaders/metal/chromafilm_kernels.metal`](../engine/shaders/metal/chromafilm_kernels.metal) |
| **macOS App** | Wide-Gamut Export, Mount Preservation, LibRaw `RAW5` Client | [`apps/macos/src/ChromaFilmApp.mm`](../apps/macos/src/ChromaFilmApp.mm), [`apps/macos/src/KomaOutput.hpp`](../apps/macos/src/KomaOutput.hpp), [`apps/macos/src/KomaRaw.hpp`](../apps/macos/src/KomaRaw.hpp), [`apps/macos/src/CFMount.mm`](../apps/macos/src/CFMount.mm), [`apps/macos/src/CFFilmFrame.mm`](../apps/macos/src/CFFilmFrame.mm) |
| **Core & 4-Platform CMS** | Colorimetry, ICC 33³ LUT Baker, WGSL Shader & Native Viewports | [`core/color/koma_color_space.hpp`](../core/color/koma_color_space.hpp), [`core/color/koma_color_space.cpp`](../core/color/koma_color_space.cpp), [`engine/shaders/wgsl/koma_output_transform.wgsl`](../engine/shaders/wgsl/koma_output_transform.wgsl), [`platform/macos/KomaMetalCanvas.mm`](../platform/macos/KomaMetalCanvas.mm), [`platform/ios/KomaIOSCanvasView.mm`](../platform/ios/KomaIOSCanvasView.mm), [`platform/ios/KomaIOSPhotoIngest.mm`](../platform/ios/KomaIOSPhotoIngest.mm), [`platform/windows/KomaWinDisplayCMS.cpp`](../platform/windows/KomaWinDisplayCMS.cpp), [`platform/android/KomaAndroidColor.cpp`](../platform/android/KomaAndroidColor.cpp), [`platform/android/KomaWideColorSurface.kt`](../platform/android/KomaWideColorSurface.kt) |
| **Tests** | Display policy, GPU transforms and film baselines | [CMS](../tests/core/test_platform_cms.cpp), [GPU parity](../tests/core/gpu_parity.py), [film charts](../tests/core/film_chart.py) |

---

## 2. Historical v8 measurements

### 2.1 Synthetic 16-Bit Display P3 Wide-Gamut Export (`600×360`)
- **Embedded ICC Verification**: **PASS** on 100% of exported 16-bit TIFFs (`sRGB IEC61966-2.1` 3144 B, `Display P3` 536 B, `Adobe RGB (1998)` 560 B, `ROMM RGB: ISO 22028-2:2013` 568 B).
- **Neutral Gray Accuracy (Direct Original across all 4 export color spaces)**:
  - Max channel spread (`max(R,G,B) - min(R,G,B)`): **`0.000000`**
  - Max CIEDE2000 from D65 achromatic axis: **`0.00000 ΔE₀₀`** (threshold `< 0.05 ΔE₀₀`: **PASS**)

#### Legacy sRGB Ceiling (v7) vs Rec.2020 Wide Gamut (v8) on Synthetic P3 Chart (16-bit TIFF)

| Mode | v7 Display P3 Out-of-sRGB Patches | v8 Display P3 Out-of-sRGB Patches | v7 P3 Peak OkLCH Chroma | v8 P3 Peak OkLCH Chroma | v8 Min Linear sRGB Excursion |
|---|---:|---:|---:|---:|---:|
| **Direct Original** (`filmDisabled`) | `0 / 6` | **`6 / 6`** | `0.3225` | **`0.3553`** | **`-0.2000`** |
| **Portra 400 Scanner** (`portra400_documentary`, mode 0) | `0 / 6` | **`2 / 6`** | `0.2732` | `0.2420` | `+0.0854` (upper-gamut OOG) |
| **Velvia 50 Slide** (`velvia50_slide`, mode 0) | `0 / 6` | **`5 / 6`** | `0.2099` | **`0.2473`** | **`-0.0743`** |
| **Gold 200 RA-4 Print** (`gold200_vintage`, mode 1) | `0 / 6` | **`3 / 6`** | `0.2241` | `0.2241` | **`-0.0398`** |

Per-patch Display P3 OkLCH chroma gains (v8 Display P3 vs v7 Display P3):

| Patch | Direct Original v7→v8 (Gain) | Direct Original v8 CIE xy | Velvia 50 v7→v8 (Gain) |
|---|---:|---:|---:|
| `P3_Red` | `0.2577 → 0.2890` (**+12.14%**) | `(0.67150, 0.32150)` | `0.1748 → 0.2104` (**+20.38%**) |
| `P3_Green` | `0.2944 → 0.3553` (**+20.71%**) | `(0.26697, 0.67931)` | `0.1551 → 0.1895` (**+22.18%**) |
| `P3_Blue` | `0.3115 → 0.3118` (+0.10%) | `(0.15105, 0.06278)` | `0.1849 → 0.1993` (**+7.80%**) |
| `P3_Cyan` | `0.1545 → 0.1984` (**+28.40%**) | `(0.20163, 0.33186)` | `0.1052 → 0.1515` (**+44.00%**) |
| `P3_Magenta` | `0.3225 → 0.3476` (**+7.78%**) | `(0.33603, 0.15383)` | `0.2099 → 0.2473` (**+17.84%**) |
| `P3_Yellow` | `0.2078 → 0.2363` (**+13.72%**) | `(0.43492, 0.53148)` | `0.1669 → 0.1935` (**+15.98%**) |

#### Mount / Frame Wide-Gamut Preservation (`CFMount` + `CFFilmFrame`, Display P3 16-bit TIFF)
- Canvas `672×432` wrapping `600×360` photo; embedded ICC `Display P3` (`536 B`) verified.
- Photo interior preserves wide-gamut Display P3 chroma identically to the unmounted export (`diff <= 2e-6` in OkLCH chroma).
- Outer `#FFFFFF` gallery mount border: encoded RGB `[1.00000, 1.00000, 1.00000]`, channel spread **`0.000000`**, **`0.00000 ΔE₀₀`** from D65 white.

---

### 2.2 Metal GPU vs C++ CPU Parity, Soft-Proof Fidelity & 16-Bit Gradient

These v8 results cover 6 output spaces and the original 5 GPU proof settings. The current tests cover all 36 space/proof pairs plus extended-range cases. Custom ICC proofing uses the CPU.

| Check | Measured Result | Status |
|---|---|---|
| **Enum ABI Parity** (`CFSoftProofMode 0..4 == koma::SoftProofMode 0..4`) | Historical shared subset of Metal and C++ IDs | **PASS** |
| **Pure Neutrals** (`0.0`, `0.18`, `0.5`, `1.0`) across all 30 combos | Max abs error = **`2.384e-07`** (`< 1e-4`) | **PASS** |
| **In-sRGB Interior Colors** across all 30 combos | Max abs error = **`1.788e-07`** (`< 1e-4`) | **PASS** |
| **Out-of-sRGB Display P3 Interior (90% sat)** in P3/ProPhoto/Rec2020/ExtLinP3 combos | Max abs error = **`1.937e-07`** (`< 1e-4`) | **PASS** |
| **Full 30-Combo All-Pixel Parity** (incl. Display P3 & Rec.2020 primaries, `softKnee = 0.96`) | Max abs error = **`0.00011`** (**`0 / 30` combos `>= 1e-3`**) | **PASS** |
| **Soft-Proof Fidelity** (`Display P3 + soft_proof=sRGB` vs lossless `sRGB -> Display P3`) | Max encoded diff = **`0.000000`**, Max CIEDE2000 = **`0.0000`** (`< 0.002`) | **PASS** |
| **16-bit vs 8-bit 1024-Step Display P3 Red Ramp** | 16-bit: **`1024/1024`** unique, `0` non-monotonic, `0` zero-steps vs 8-bit: `229/1024` | **PASS** |
| **16-bit vs 8-bit 1024-Step Display P3 Sky Ramp (G / B)** | 16-bit: **`1024/1024`** unique (both G & B, `0` non-monotonic) vs 8-bit: `167` / `141` | **PASS** |

---

### 2.3 Platform CMS Unit Tests (`ctest` via root `CMakeLists.txt`)

All **8/8** test suites in [`tests/core/test_platform_cms.cpp`](../tests/core/test_platform_cms.cpp) pass:

- `test_matrix_roundtrips`: max error = **`1.79e-07`**
- `test_oetf_eotf_roundtrips`: max error = **`1.79e-07`**
- `test_oklab_roundtrip`: max error = **`2.53e-07`**
- `test_p3_preservation_and_srgb_compression`: Red `dHue = 2.38e-07 rad`, Green `dHue = 2.38e-07 rad`
- `test_cicp_descriptors`: PASS
- `test_icc_parsing_and_display_lut_33`: max 33³ tetrahedral LUT error = **`9.36e-05`**
- `test_windows_double_cms_prevention`: PASS (ACM ON -> scRGB FP16, LUT disabled; Legacy SDR + ICC -> 33³ LUT; Legacy SDR no ICC -> sRGB compression)
- `test_android_display_strategy`: PASS

---

## 3. Physical Device Acceptance Checklist (4 Platforms)

Unit tests exercise the portable policies and transforms. The GPU probes run
Metal or WebGPU on the selected adapter. Native presentation, display switching
and measured panel output require hardware on each OS.

### macOS (Apple Silicon / Intel)
- [Metal regression tests](Rendering-and-Builds.md#verify-on-each-backend) cover film and color transforms. [Export checks](../tests/macos/color_management.py) exercise embedded profiles and resized output.
- **Physical Hardware Acceptance**:
  - [ ] Dual-monitor drag test: drag Koma window live between built-in Display P3 screen and an external sRGB (or Adobe RGB) monitor; confirm `NSWindowDidChangeScreenNotification` re-targets ColorSync cleanly without color pop or crushed shadows.
  - [ ] Verify `wantsExtendedDynamicRangeContent = NO` keeps SDR reference white locked to macOS SDR brightness (no HDR boost bloom on XDR Liquid Retina panels).
  - [ ] Measure calibrated hardware display accuracy with spectrophotometer/colorimeter on Display P3 & sRGB soft-proof patches (target mean ΔE₀₀ `< 1.0`, max `< 2.0`).

### iOS (iPhone / iPad)
- **Verified in Repo**: Source implementation ready in [`platform/ios/KomaIOSCanvasView.mm`](../platform/ios/KomaIOSCanvasView.mm) (`BGR10_XR` / `RGBA16Float` + `kCGColorSpaceExtendedLinearDisplayP3`) and [`platform/ios/KomaIOSPhotoIngest.mm`](../platform/ios/KomaIOSPhotoIngest.mm).
- **Physical Hardware Acceptance**:
  - [ ] Build & launch Xcode iOS target on A12+ Display P3 iPhone and verify `MTLPixelFormatBGR10_XR` / `RGBA16Float` swapchain renders saturated Display P3 reds/greens beyond sRGB.
  - [ ] Ingest real iPhone **Display P3 HEIC** and **Apple ProRAW DNG** via `PHAsset` (`KomaIOSPhotoIngest.mm`); verify negative `ExtendedLinearSRGB` coordinates reach the wide-gamut working space.
  - [ ] Verify `koma_ios_display_advisory()` triggers cleanly and confirm visual neutrality with **True Tone** and **Night Shift** toggled ON vs OFF.
  - [ ] Verify graceful sRGB fallback on non-P3 / simulator displays without banding or crash.

### Windows (Win10 / Win11)

The current [Windows desktop app](../apps/windows/README.md) uses OpenCL and
WebView2 with an SDR sRGB preview. The DXGI/ACM scenarios below belong to
the separate native display adapter and remain a hardware acceptance checklist.

- `test_platform_cms` exercises double-CMS prevention, ICC parsing and display LUT sampling. Windows monitor discovery needs a native test.
- **Physical Hardware Acceptance**:
  - [ ] Compile `platform/` on Windows with MSVC (`mscms`, `dxgi`, `user32`, `gdi32`) and verify `QueryDisplayConfig(DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO)`.
  - [ ] **Win11 ACM / WCG ON Double-CMS Test**: enable Windows 11 Auto Color Management; confirm Koma selects `DXGI_FORMAT_R16G16B16A16_FLOAT` + `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709` (`scRGB FP16`) and **disables** the app 33³ ICC LUT (no washed-out or over-saturated Double-CMS).
  - [ ] **Legacy SDR + Calibrated Monitor ICC Test**: disable ACM, attach a hardware-calibrated wide-gamut ICC profile, confirm `WcsGetDefaultColorProfile` / `GetICMProfileW` bakes the 33³ LUT and renders accurate colors (measure with colorimeter, target mean ΔE₀₀ `< 1.5`).
  - [ ] **Mixed sRGB + Wide-Gamut Multi-Monitor Drag**: drag window across monitors and verify `WM_DISPLAYCHANGE` / monitor-change invalidates cached ICC LUT cleanly.
  - [ ] Optional `KOMA_USE_LCMS2=ON` test with a LUT-based (`A2B0`/`B2A0`) hardware calibration ICC profile.

### Android (Vulkan + Kotlin `SurfaceView`)
- `test_platform_cms` checks the Android display strategy. `gpu_parity.py --wgsl` exercises the output shader on an available WebGPU adapter.
- **Physical Hardware Acceptance**:
  - [ ] Build Android NDK + Kotlin integration (`KomaWideColorSurface.kt`) and verify `Window.colorMode = COLOR_MODE_WIDE_COLOR_GAMUT` + `VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT` swapchain creation across managed wide-gamut devices.
  - [ ] Verify color accuracy in **Natural / Professional (managed)** display mode vs **Vivid / Saturated** OEM mode; confirm advisory banner appears when OEM Vivid mode or unsupported color management is detected.
  - [ ] Verify graceful fallback to `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR` + engine constant-L/h OkLab sRGB gamut compression on sRGB-only Android devices (zero clipping or hue shift).
  - [ ] Verify Android 14+ **Ultra HDR GainMap** ingest/export behavior does not double-tonemap SDR reference exports.
