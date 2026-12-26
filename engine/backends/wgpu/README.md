# Koma Engine — WebGPU Backend (Windows & Android)

`engine/backends/wgpu/` will implement the exact C ABI declared in [`engine/include/koma_engine.h`](../../include/koma_engine.h) (`chromafilm_metal.h`) on top of **WebGPU** (`wgpu-native` or Dawn):

- **Windows 10/11**: WebGPU over Direct3D 12 (with Vulkan fallback), presenting to DXGI swapchain managed by [`platform/windows/KomaWinDisplayCMS.hpp`](../../../platform/windows/KomaWinDisplayCMS.hpp).
- **Android 10+**: WebGPU over Vulkan 1.1+, presenting to `VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT` or `SRGB_NONLINEAR_KHR` managed by [`platform/android/KomaAndroidColor.hpp`](../../../platform/android/KomaAndroidColor.hpp).

## Shared Shader Parity

- Stage E output transform & soft-proofing WGSL shader is already implemented and bit-parity verified against `core/color/koma_color_space.cpp` and Metal v8: [`engine/shaders/wgsl/koma_output_transform.wgsl`](../../shaders/wgsl/koma_output_transform.wgsl).
- Stages A–D (`chromafilm_kernels.metal`) will be ported to WGSL compute pipelines sharing the identical uniform buffer structs and 81-band spectral LUTs from `assets/recipes/v1/`.
