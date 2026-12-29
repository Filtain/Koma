#ifndef CHROMAFILM_METAL_H
#define CHROMAFILM_METAL_H

#include "koma_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct KomaEngine CFMetalEngine;

// A gamut-fitted linear P3 base for the canvas, before any display-specific
// highlight expansion. Pass exactly one of RGBA float32 memory or a Metal
// texture. Use output_transform with EXTENDED_LINEAR_P3 for unbounded analysis.
int cf_engine_render_canvas(CFEngineRef eng, int use_graded, CFSoftProofMode soft_proof,
                            float* out_linear_p3, void* dst_mtl_texture);

void* cf_engine_metal_device(CFEngineRef eng);

int cf_engine_copy_output_texture(
    CFEngineRef eng,
    int use_graded,
    CFColorSpace target_space,
    CFSoftProofMode soft_proof,
    void* dst_mtl_texture,
    double* out_gpu_ms
);

// Native macOS Image I/O (CIRAWFilter linear RAW + ImageIO PNG/JPEG/TIFF/HEIF)
int cf_load_image_linear(
    const char* path,
    uint32_t max_long_edge,
    float** out_rgba,
    uint32_t* out_w,
    uint32_t* out_h,
    int* out_is_raw
);
void cf_free_image(float* ptr);
int cf_save_image_srgb(
    const char* path,
    const float* srgb_rgba,
    uint32_t width,
    uint32_t height,
    int bits_per_channel // 8 = PNG/JPG, 16 = 16-bit PNG/TIFF
);

#ifdef __cplusplus
}
#endif

#endif // CHROMAFILM_METAL_H
