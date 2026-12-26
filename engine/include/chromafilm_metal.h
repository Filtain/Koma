#ifndef CHROMAFILM_METAL_H
#define CHROMAFILM_METAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CFMetalEngine* CFEngineRef;

typedef enum CFColorSpace {
    CF_COLOR_SPACE_SRGB               = 0,
    CF_COLOR_SPACE_DISPLAY_P3         = 1,
    CF_COLOR_SPACE_ADOBE_RGB          = 2,
    CF_COLOR_SPACE_PROPHOTO_RGB       = 3,
    CF_COLOR_SPACE_REC2020            = 4,
    CF_COLOR_SPACE_EXTENDED_LINEAR_P3 = 5,
} CFColorSpace;

typedef enum CFSoftProofMode {
    CF_SOFT_PROOF_NONE         = 0,
    CF_SOFT_PROOF_SRGB         = 1,
    CF_SOFT_PROOF_DISPLAY_P3   = 2,
    CF_SOFT_PROOF_ADOBE_RGB    = 3,
    CF_SOFT_PROOF_PROPHOTO_RGB = 4,
} CFSoftProofMode;

typedef enum CFOutputMode {
    CF_OUTPUT_SCANNER      = 0,
    CF_OUTPUT_RA4_GLOSSY   = 1,
    CF_OUTPUT_RA4_PEARL    = 2,
    CF_OUTPUT_BARYTA_MATTE = 3,
    // Alternative optical passbands for color negative scanning only.
    // Slides, monochrome and cinema projection keep the original mode 0 path.
    CF_OUTPUT_SCAN_NARROW = 4,
    CF_OUTPUT_SCAN_BROAD = 5,
    // Display-referred scan correction for Portra 400 Status M (v6).
    CF_OUTPUT_SCAN_PORTRA_1 = 6,
} CFOutputMode;

#define CF_OPTICS_FLAG_GRAIN_AMOUNT    (1u << 0)
#define CF_OPTICS_FLAG_HALATION_AMOUNT (1u << 1)
#define CF_OPTICS_FLAG_POINTWISE       (1u << 2) // Skip spatial scatter/MTF/RD diffusion & grain (zero-bleed 3D LUT baking)

typedef struct CFDevelopOptions {
    float base_exposure_ev;
    float user_exposure_ev;
    float push_stops;
    float format_width_mm;   // 18.0 (half), 36.0 (135), 56.0 (120), 120.0 (4x5)
    float crop_fraction;     // 1.0 for full frame
    int32_t enable_grain;    // 1 = enabled, 0 = deterministic grain-free
    uint32_t seed;
    uint32_t tile_x0;        // global tile X offset for seamless tiled grain
    uint32_t tile_y0;        // global tile Y offset for seamless tiled grain
    uint32_t full_width;     // full image width (for pixel_size_um computation on tiles; 0 = use w)
    uint32_t full_height;    // full image height (0 = use h)
    uint32_t optics_flags;   // bitmask of CF_OPTICS_FLAG_*; 0 keeps 1.0x calibrated defaults
    float grain_amount;      // 0.0..2.0 (1.0 = calibrated stock default) when CF_OPTICS_FLAG_GRAIN_AMOUNT set
    float halation_amount;   // 0.0..2.0 (1.0 = calibrated stock default) when CF_OPTICS_FLAG_HALATION_AMOUNT set
} CFDevelopOptions;

typedef struct CFDarkroomOptions {
    int32_t output_mode;     // CFOutputMode
    float print_exposure_ev; // additional darkroom print density trim
    float user_warmth;       // -1.0 cool .. +1.0 warm
} CFDarkroomOptions;

// Layer 2 Post-Develop Color Grading (runs strictly AFTER Stage B physical darkroom output)
// Color workspace extension. Zero means neutral, diagnostic is preview-only.
typedef struct CFGradeTools {
    float texture;
    float clarity;
    float dehaze;
    float sharpen;
    float luma_nr;
    float chroma_nr;
    float blending;
    float balance;
    float vignette_mid;
    float vignette_round;
    float vignette_protect;
    float point_h;
    float point_s;
    float point_l;
    float range_h;
    float range_s;
    float range_l;
    float shift_h;
    float shift_s;
    float shift_l;
    float light_curve;
    float diagnostic;
    float global_wheel[4];
    float mist_amount;      // 0..1 Black Pro-Mist / optical highlight diffusion
    float mist_radius;      // 0..1 diffusion spread
    float mist_threshold;   // 0..1 highlight onset threshold
    float mist_warmth;      // -1..1 cool airy .. warm golden glow
    float flash_amount;     // 0..1 on-camera direct flash pop & ambient falloff
    float flash_falloff;    // 0..1 tight spotlight .. wide direct flash spread
} CFGradeTools;

// Positions use oriented image fractions. Radius uses the shorter side.
typedef struct CFMask {
    float kind, inverse, opacity, feather, x, y, u, v;
    float low, high, red, green, blue, tolerance;
    float ev, contrast, highlights, shadows, temp, tint, saturation;
    uint32_t enabled;
    uint32_t raster_offset, raster_width, raster_height;
} CFMask;
typedef struct CFSegment {
    float x, y, u, v, radius, softness, flow;
    uint32_t stroke;
} CFSegment;
// Buffers borrowed only during rendering.
typedef struct CFMaskSet {
    const CFMask *layers;
    const CFSegment *segments;
    const uint32_t *grid;
    uint32_t count, segment_count, grid_count;
} CFMaskSet;

typedef struct CFGradingOptions {
    int32_t enabled;             // 0 = identity bypass, 1 = active
    float temp;                  // -1.0 cool .. +1.0 warm
    float tint;                  // -1.0 green .. +1.0 magenta
    float exposure_ev;           // -2.0 .. +2.0 EV post-print trim
    float contrast;              // -1.0 .. +1.0 filmic S-curve contrast
    float highlights;            // -1.0 .. +1.0
    float shadows;               // -1.0 .. +1.0
    float whites;                // -1.0 .. +1.0
    float blacks;                // -1.0 .. +1.0
    float vibrance;              // -1.0 .. +1.0 skin-safe vibrance
    float saturation;            // -1.0 .. +1.0 global saturation
    float wheel_shadows[4];      // {dx, dy, lum, 0}
    float wheel_midtones[4];     // {dx, dy, lum, 0}
    float wheel_highlights[4];   // {dx, dy, lum, 0}
    float hsl_hue[8];            // R, O, Y, G, C, B, P, M in [-1, +1]
    float hsl_sat[8];            // R, O, Y, G, C, B, P, M in [-1, +1]
    float hsl_lum[8];            // R, O, Y, G, C, B, P, M in [-1, +1]
    int32_t curve_enabled;       // 0 = skip curve LUTs, 1 = apply
    float curve_luma[256];       // 0..1 monotonic tone curve LUT
    float curve_r[256];
    float curve_g[256];
    float curve_b[256];
    float vignette_amount;       // -1.0 darken .. +1.0 lighten
    float vignette_feather;      // 0.10 .. 1.00 (default 0.55)
    uint32_t tile_x0;            // global tile offset for seamless tiled vignette
    uint32_t tile_y0;
    uint32_t full_width;         // 0 = use cached width
    uint32_t full_height;        // 0 = use cached height
    CFGradeTools tools;
    float light_lut[256];       // perceptual lightness, separate from the legacy RGB master
    const CFMaskSet *masks;
} CFGradingOptions;

typedef struct CFHistogramData {
    uint32_t r[256];
    uint32_t g[256];
    uint32_t b[256];
    uint32_t luma[256];
    uint32_t total_pixels;
    float shadow_clip_pct;       // % pixels with any channel <= 0
    float highlight_clip_pct;    // % pixels with any channel >= 255
} CFHistogramData;

void cf_grading_init_default(CFGradingOptions* opt);

// Lifecycle
CFEngineRef cf_engine_create(
    const char* shader_path,
    const char* recipes_dir,
    char* err_buf,
    size_t err_cap
);
void cf_engine_destroy(CFEngineRef eng);
const char* cf_engine_gpu_name(CFEngineRef eng);

// 1 = original, 2 = revised RA-4, 3 = stock-specific scan and Endura,
// 4 = JPEG exposure, 5 = JPEG colour and rim suppression.
// 6 = frame-wide scattering, grain coverage and gamut mapping. Changes to
// JPEG input require a new negative. The version-only
// setter clears any previous JPEG input, preserving existing C clients.
// 7 = bounded negative scan highlights and stock-specific density grain.
// 8 = wide-gamut Rec.2020 working space + single-pass perceptual OutputTransform + soft proofing.
#define CF_RENDER_VERSION 8
void cf_engine_set_render_version(CFEngineRef eng, int version);
// Measure once on the unmetered, decoded preview. Returns 0 for non-JPEG paths.
float cf_measure_jpeg_strength(const char* path, const float* rgba_linear, uint32_t w, uint32_t h);
// Set before developing a new photo, including after export. Pass 0 for RAW.
// All tiles share this value. Versions 1–3 always bypass JPEG adaptation.
void cf_engine_set_source(CFEngineRef eng, int version, float jpeg_strength);
// Compatibility with version 2 clients. Enabled selects 1, disabled selects 2.
void cf_engine_set_legacy_paper_grade(CFEngineRef eng, int enabled);

// Recipe loading (loads JSON v1.1 + spectral LUT into GPU Texture3D)
int cf_engine_load_recipe(CFEngineRef eng, const char* recipe_id, char* err_buf, size_t err_cap);

// Stage A (Cached Negative): Linear RGBA float32 -> Metal Physical Negative Density Cache
int cf_engine_develop_negative(
    CFEngineRef eng,
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    const CFDevelopOptions* opt,
    double* out_gpu_ms
);

// Stage B (Real-Time Darkroom): Cached Negative -> 81-Band Register Scanner / Williams-Clapper Paper
// Either `out_srgb_rgba` or `out_lin_rgba` may be NULL if not needed (fast benchmark mode).
int cf_engine_output_darkroom(
    CFEngineRef eng,
    const CFDarkroomOptions* opt,
    float* out_srgb_rgba,
    float* out_lin_rgba,
    double* out_gpu_ms
);

// Stage C + D (Sub-Millisecond Layer 2 Grading + GPU Histogram on Cached Stage B Output)
int cf_engine_apply_grading(
    CFEngineRef eng,
    const CFGradingOptions* opt,
    float* out_srgb_rgba,
    CFHistogramData* out_hist,
    double* out_gpu_ms
);

int cf_engine_compute_histogram(
    CFEngineRef eng,
    int use_graded,
    CFHistogramData* out_hist,
    double* out_gpu_ms
);

// Debug / Golden Verification: Read back cached negative optical density (RGBA float32)
int cf_engine_read_cached_density(CFEngineRef eng, float* out_density_rgba);

// Tiled float and packed output share the same overlap and scattering field.
int cf_engine_render_tiled(
    CFEngineRef eng,
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    uint32_t tile_size,
    const CFDevelopOptions* dev_opt,
    const CFDarkroomOptions* dark_opt,
    float* out_srgb_rgba,
    double* out_total_ms
);

int cf_engine_render_tiled_graded(
    CFEngineRef eng,
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    uint32_t tile_size,
    const CFDevelopOptions* dev_opt,
    const CFDarkroomOptions* dark_opt,
    const CFGradingOptions* grade_opt,
    float* out_srgb_rgba,
    double* out_total_ms
);

// Write opaque RGBA directly into a caller-owned 8/16-bit native-endian buffer.
// capacity is in bytes. Reject images over 150 MP or tile edges above 4096.
int cf_engine_render_packed(CFEngineRef eng, const float* rgba, uint32_t width, uint32_t height,
    uint32_t tile_size, const CFDevelopOptions* dev, const CFDarkroomOptions* dark,
    const CFGradingOptions* grade, void* output, int bits, size_t capacity);

// Direct grading input, independent of any loaded film recipe. The RAW base
// exposure follows the original-image viewer. Rendered RGB ignores it.
int cf_engine_prepare_original(CFEngineRef eng, const float* rgba, uint32_t width, uint32_t height,
    int raw, float base_ev, double* out_ms);
int cf_engine_render_original_packed(CFEngineRef eng, const float* rgba, uint32_t width, uint32_t height,
    uint32_t tile_size, int raw, float base_ev, const CFGradingOptions* grade, void* output, int bits, size_t capacity);

// v8 Wide-Gamut Output Transform, Soft Proofing, Color-Managed Export & Zero-Copy Metal Viewport
int cf_engine_output_transform(
    CFEngineRef eng,
    int use_graded,
    CFColorSpace target_space,
    CFSoftProofMode soft_proof,
    float* out_rgba,
    double* out_gpu_ms
);

int cf_engine_output_transform_hist(
    CFEngineRef eng,
    int use_graded,
    CFColorSpace target_space,
    CFSoftProofMode soft_proof,
    float* out_rgba,
    CFHistogramData* out_hist,
    double* out_gpu_ms
);

int cf_engine_render_packed_ex(
    CFEngineRef eng,
    const float* rgba,
    uint32_t width,
    uint32_t height,
    uint32_t tile_size,
    const CFDevelopOptions* dev,
    const CFDarkroomOptions* dark,
    const CFGradingOptions* grade,
    CFColorSpace target_space,
    void* output,
    int bits,
    size_t capacity
);

int cf_engine_render_original_packed_ex(
    CFEngineRef eng,
    const float* rgba,
    uint32_t width,
    uint32_t height,
    uint32_t tile_size,
    int raw,
    float base_ev,
    const CFGradingOptions* grade,
    CFColorSpace target_space,
    void* output,
    int bits,
    size_t capacity
);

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

// Scene-adaptive physical metering matching Python `compute_scene_metering_ev`
float cf_compute_scene_metering_ev(
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    int is_raw
);

// Reproduce the original base exposure for saved edits created before adaptive night metering.
float cf_compute_scene_metering_ev_v1(
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    int is_raw
);

#ifdef __cplusplus
}
#endif

#endif // CHROMAFILM_METAL_H
