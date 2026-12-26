# Koma for iOS & iPadOS (SwiftUI + Metal 3)

Mobile native Apple host combining **SwiftUI** touch-first darkroom controls with Koma's existing **Metal 3 physical film engine** and native iOS wide-gamut canvas/ingest modules.

## Architecture Integration Points

| Layer | Reused Module | Notes |
| :--- | :--- | :--- |
| **Native UI** | SwiftUI (iOS 17+ / iPadOS 17+) | Touch-optimized film dial, gesture zoom/split compare, and Photos library browser (does **not** embed `ui/studio-web/`). |
| **Wide-Gamut Viewport** | [`platform/ios/KomaIOSCanvasView.h`](../../platform/ios/KomaIOSCanvasView.h) | Native `UIView` backed by `CAMetalLayer` (`MTLPixelFormatBGR10_XR` on A12+ / `RGBA16Float` + `kCGColorSpaceExtendedLinearDisplayP3`). |
| **Photos / ProRAW Ingest** | [`platform/ios/KomaIOSPhotoIngest.h`](../../platform/ios/KomaIOSPhotoIngest.h) | Native `PHAsset` & Apple ProRAW DNG loader via neutral `CIRAWFilter` into `ExtendedLinearSRGB` RGBA32F (preserving negative P3/Rec.2020 primaries). |
| **GPU Darkroom Engine** | [`engine/backends/metal/`](../../engine/backends/metal/) & [`engine/shaders/metal/`](../../engine/shaders/metal/) | Directly compiles `cf_metal_engine.mm` + `chromafilm_kernels.metal` for iOS Metal with shared 35 film recipes in [`assets/recipes/v1/`](../../assets/recipes/v1/). |
| **Core Colorimetry** | [`core/color/`](../../core/color/) | Built via root `CMakeLists.txt` when cross-compiling with `-DCMAKE_SYSTEM_NAME=iOS` (`koma_ios_platform` + `koma_core_color`). |
