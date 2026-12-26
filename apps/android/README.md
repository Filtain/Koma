# Koma for Android (Jetpack Compose + NDK / Vulkan WebGPU)

Mobile native Android host combining **Jetpack Compose** touch-first UI with Koma's C++17 core, Android wide-gamut Surface/JNI adapters, and Vulkan-backed WebGPU film engine.

## Architecture Integration Points

| Layer | Reused Module | Notes |
| :--- | :--- | :--- |
| **Native UI** | Kotlin + Jetpack Compose (Android 10+ / API 29+) | Touch-optimized darkroom controls and MediaStore/SAF gallery (does **not** embed `ui/studio-web/`). |
| **Wide-Gamut Surface & JNI** | [`platform/android/KomaWideColorSurface.kt`](../../platform/android/KomaWideColorSurface.kt), [`KomaAndroidColor.hpp`](../../platform/android/KomaAndroidColor.hpp) | Configures `COLOR_MODE_WIDE_COLOR_GAMUT`, `DATASPACE_DISPLAY_P3`, Ultra HDR GainMap support (Android 14+), OEM vivid-mode advisory, and Vulkan swapchain color space selection. |
| **Core Colorimetry** | [`core/color/`](../../core/color/) | Linked directly via `apps/android/CMakeLists.txt` (`koma_platform_cms` + `koma_core_color`). |
| **GPU Darkroom Engine** | [`engine/backends/wgpu/`](../../engine/backends/wgpu/README.md) | WebGPU over Vulkan 1.1+ using [`engine/shaders/wgsl/koma_output_transform.wgsl`](../../engine/shaders/wgsl/koma_output_transform.wgsl) and [`assets/recipes/v1/`](../../assets/recipes/v1/). |
| **RAW Decode** | [`core/raw/`](../../core/raw/) | Cross-compiled LibRaw (`vendor/LibRaw-42f89c16.zip` via `scripts/fetch_assets.sh --libraw-only`) for DNG / camera RAW ingest. |
