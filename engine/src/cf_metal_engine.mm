#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <CoreImage/CoreImage.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <simd/simd.h>
#include <CommonCrypto/CommonDigest.h>

#include "chromafilm_metal.h"
#include "cf_recipe.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <list>
#include <mutex>
#include <strings.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// Must match struct layouts in chromafilm_kernels.metal byte-for-byte
struct SpectralEntryParams {
    uint32_t width, height, lut_size;
    float inv_grid_power, ev_gain, jpeg_strength;
    uint32_t jpeg_flags;
    float _p2;
    simd_float4 srgb_to_rec2020_r0;
    simd_float4 srgb_to_rec2020_r1;
    simd_float4 srgb_to_rec2020_r2;
};

struct Conv1DParams {
    uint32_t width, height;
    int32_t radius;
    uint32_t channel_mask;
};

struct DualConv1DParams {
    uint32_t width, height;
    int32_t radius_rgb;
    int32_t radius_a;
};

struct Blend3Params {
    uint32_t width, height;
    float w0, w1, w2, scale_a, scale_b, edge_reflection;
};

struct HDInitParams {
    uint32_t width, height, is_positive, n_curve;
    float log_e_min, log_e_max, push_stops, gamma_scale;
    simd_float4 pivots, d_min, d_max, d_span;
};

struct RDStepParams {
    uint32_t width, height;
    float dt, beta_c, beta_i, rep_decay, wash_decay, _pad;
    simd_float4 w_row0, w_row1, w_row2;
};

struct RDCalibParams {
    uint32_t width, height, n_wedge, is_positive;
    simd_float4 d_min, d_max, d_span;
};

struct GrainSublayerParams {
    uint32_t width, height, tile_x0, tile_y0;
    uint32_t sublayer_idx, seed, grain_flags;
    float pixel_area_um2, u_start, u_span, cap_weight, cal_gain;
    simd_float4 d_min, d_span, grain_area_um2, coverage_coeff;
    float density_gain;
};

struct CallierParams {
    uint32_t width, height;
    float collimation, q_factor, d_knee, _p0, _p1, _p2;
};

struct Scanner81Params {
    uint32_t width, height, scan_flags;
    float slide_gamma;
    float eff_gamma, exposure_log10, highlight_rolloff, _pad;
    simd_float4 d_scan_mid, color_balance, veiling_flare;
    simd_float4 jac_inv_row0, jac_inv_row1, jac_inv_row2;
    simd_float4 mat_row0, mat_row1, mat_row2;
    float channel_shoulder, white_start, white_end, white_lead;
    simd_float4 scan_offsets[97];
};

struct PaperWC81Params {
    uint32_t width, height, paper_flags, n_curve, n_bounce_lut;
    float log_e_min, log_e_max, paper_grade;
    float enlarger_flare, r1_surface, r2_internal, scattering_ratio;
    float oblique_exp, wc_d_max, _p0, _p1;
    simd_float4 gain_cmy_ev, mean_e_raw;
    simd_float4 xyz_to_srgb_r0, xyz_to_srgb_r1, xyz_to_srgb_r2;
    simd_float4 paper_x_mid, grade_mask;
};

struct PostGradingParams {
    uint32_t width;
    uint32_t height;
    uint32_t tile_x0;
    uint32_t tile_y0;
    uint32_t full_width;
    uint32_t full_height;
    uint32_t curve_enabled;
    uint32_t perceptual;
    float temp;
    float tint;
    float exposure_ev;
    float contrast;
    float highlights;
    float shadows;
    float whites;
    float blacks;
    float vibrance;
    float saturation;
    float vignette_amount;
    float vignette_feather;
    simd_float4 wheel_shadows;
    simd_float4 wheel_midtones;
    simd_float4 wheel_highlights;
    simd_float4 hsl_hue_0;
    simd_float4 hsl_hue_1;
    simd_float4 hsl_sat_0;
    simd_float4 hsl_sat_1;
    simd_float4 hsl_lum_0;
    simd_float4 hsl_lum_1;
    CFGradeTools tools;
    uint32_t mask_count;
};

struct HistogramParams {
    uint32_t width;
    uint32_t height;
};

struct MistParams {
    uint32_t width;
    uint32_t height;
    float amount;
    float threshold;
    float warmth;
    uint32_t is_wide;
    float _pad0;
    float _pad1;
};

struct MistFieldParams {
    uint32_t width;
    uint32_t height;
    uint32_t tile_x0;
    uint32_t tile_y0;
    uint32_t full_width;
    uint32_t full_height;
    float amount;
    float warmth;
    uint32_t is_wide;
    float _pad0;
    float _pad1;
    float _pad2;
};

struct OutputTransformParams {
    uint32_t width;
    uint32_t height;
    uint32_t src_is_wide;
    uint32_t target_space;
    uint32_t soft_proof;
    uint32_t _pad0;
    uint32_t _pad1;
    uint32_t _pad2;
};

static void set_err(char* buf, size_t cap, const std::string& msg) {
    if (buf && cap > 0) {
        std::snprintf(buf, cap, "%s", msg.c_str());
    }
}

static inline void dispatch_2d(
    id<MTLComputeCommandEncoder> enc,
    id<MTLComputePipelineState> pso,
    uint32_t w,
    uint32_t h
) {
    NSUInteger tw = std::min<NSUInteger>(16, pso.threadExecutionWidth);
    NSUInteger th = std::min<NSUInteger>(16, pso.maxTotalThreadsPerThreadgroup / std::max<NSUInteger>(tw, 1));
    [enc setComputePipelineState:pso];
    [enc dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(tw, th, 1)];
}

static id<MTLTexture> make_tex2d(
    id<MTLDevice> dev,
    uint32_t w,
    uint32_t h,
    MTLPixelFormat fmt = MTLPixelFormatRGBA32Float,
    MTLStorageMode storage = MTLStorageModePrivate
) {
    MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt
                                                                                    width:w
                                                                                   height:h
                                                                                mipmapped:NO];
    desc.storageMode = storage;
    desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    return [dev newTextureWithDescriptor:desc];
}

} // namespace

struct CFMetalEngine {
    int render_version = CF_RENDER_VERSION;
    float jpeg_strength = 0.0f;
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLLibrary> library = nil;
    std::string gpu_name;
    std::string recipes_dir;

    // Compute pipelines
    id<MTLComputePipelineState> pso_spectral_entry = nil;
    id<MTLComputePipelineState> pso_conv_h = nil;
    id<MTLComputePipelineState> pso_conv_v = nil;
    id<MTLComputePipelineState> pso_dual_conv_h = nil;
    id<MTLComputePipelineState> pso_dual_conv_v = nil;
    id<MTLComputePipelineState> pso_reduce_field = nil;
    id<MTLComputePipelineState> pso_apply_field = nil;
    id<MTLComputePipelineState> pso_down2x = nil;
    id<MTLComputePipelineState> pso_up_bilin = nil;
    id<MTLComputePipelineState> pso_accum_w = nil;
    id<MTLComputePipelineState> pso_blend_ch = nil;
    id<MTLComputePipelineState> pso_rd_init = nil;
    id<MTLComputePipelineState> pso_rd_step = nil;
    id<MTLComputePipelineState> pso_rd_calib = nil;
    id<MTLComputePipelineState> pso_radial = nil;
    id<MTLComputePipelineState> pso_grain_sample = nil;
    id<MTLComputePipelineState> pso_grain_accum = nil;
    id<MTLComputePipelineState> pso_grain_night = nil;
    id<MTLComputePipelineState> pso_grain_density = nil;
    id<MTLComputePipelineState> pso_callier = nil;
    id<MTLComputePipelineState> pso_scanner_81 = nil;
    id<MTLComputePipelineState> pso_scanner_81_wide = nil;
    id<MTLComputePipelineState> pso_paper_wc_81 = nil;
    id<MTLComputePipelineState> pso_paper_wc_81_wide = nil;
    id<MTLComputePipelineState> pso_endura = nil;
    id<MTLComputePipelineState> pso_endura_wide = nil;
    id<MTLComputePipelineState> pso_original = nil;
    id<MTLComputePipelineState> pso_original_wide = nil;
    id<MTLComputePipelineState> pso_post_grading = nil;
    id<MTLComputePipelineState> pso_post_grading_wide = nil;
    id<MTLComputePipelineState> pso_mist_extract = nil;
    id<MTLComputePipelineState> pso_mist_composite = nil;
    id<MTLComputePipelineState> pso_mist_composite_field = nil;
    id<MTLComputePipelineState> pso_histogram_256 = nil;
    id<MTLComputePipelineState> pso_output_transform = nil;

    // Layer 2 grading & histogram buffers
    id<MTLBuffer> buf_curve_luts = nil;
    id<MTLBuffer> buf_histogram = nil;
    id<MTLBuffer> buf_v8_enl_psens = nil; // 81-band dynamic dichroic enlarger * paper sensitivity (v8)
    // Reusable mask buffers (avoids per-frame multi-MB allocations & Metal 4KB setBytes limit)
    id<MTLBuffer> buf_mask_layers = nil;
    id<MTLBuffer> buf_mask_segments = nil;
    id<MTLBuffer> buf_mask_grid = nil;
    size_t mask_layers_len = 0;
    size_t mask_segments_len = 0;
    size_t mask_grid_len = 0;

    bool upload_reusable_buffer(id<MTLBuffer> __strong& buf, size_t& cachedLen, const void* data, size_t len) {
        if (!data || !len) return true;
        if (!buf || buf.length < len) {
            size_t allocLen = std::max<size_t>(len, 4096);
            buf = [device newBufferWithLength:allocLen options:MTLResourceStorageModeShared];
            if (!buf) { cachedLen = 0; return false; }
            std::memcpy(buf.contents, data, len);
            cachedLen = len;
            return true;
        }
        if (cachedLen != len || std::memcmp(buf.contents, data, len) != 0) {
            std::memcpy(buf.contents, data, len);
            cachedLen = len;
        }
        return true;
    }

    // Loaded optics & active recipe
    cf::SharedOpticsData shared;
    cf::RecipeData recipe;
    bool recipe_loaded = false;

    // GPU recipe resources
    id<MTLTexture> tex_lut3d = nil;
    id<MTLBuffer> buf_hd_curves = nil;
    id<MTLBuffer> buf_film_dye_eff = nil;
    id<MTLBuffer> buf_film_base = nil;
    id<MTLBuffer> buf_scan_resp[3]{};

    // LRU GPU recipe cache (avoids repeated JSON/LUT3D disk reads and texture uploads)
    struct CachedRecipeGPU {
        cf::RecipeData recipe;
        id<MTLTexture> tex_lut3d = nil;
        id<MTLBuffer> buf_hd_curves = nil;
        id<MTLBuffer> buf_film_dye_eff = nil;
        id<MTLBuffer> buf_film_base = nil;
        id<MTLBuffer> buf_scan_resp[3]{};
    };
    static constexpr size_t kMaxRecipeCache = 12;
    std::list<std::string> recipe_lru;
    std::unordered_map<std::string, CachedRecipeGPU> recipe_cache;

    // GPU paper resources (indexed 0=ra4_glossy, 1=ra4_pearl, 2=baryta_matte)
    struct PaperGPUBuffers {
        id<MTLBuffer> buf_enl_psens = nil;
        id<MTLBuffer> buf_dye_rg = nil;
        id<MTLBuffer> buf_curves = nil;
        id<MTLBuffer> buf_bounce = nil;
        id<MTLBuffer> buf_view_cmf = nil;
    };
    std::vector<PaperGPUBuffers> paper_gpu;

    // Cached working & negative textures for current image size (w, h)
    uint32_t cached_w = 0;
    uint32_t cached_h = 0;
    id<MTLTexture> tex_in_rgb = nil;      // Shared storage for zero-copy Apple Silicon upload
    id<MTLTexture> tex_exp_a = nil;
    id<MTLTexture> tex_exp_b = nil;
    id<MTLTexture> tex_tmp_a = nil;
    id<MTLTexture> tex_tmp_b = nil;
    id<MTLTexture> tex_tmp_c = nil;
    id<MTLTexture> tex_lam = nil;
    id<MTLTexture> tex_u_a = nil;
    id<MTLTexture> tex_u_b = nil;
    id<MTLTexture> tex_ic_a = nil;
    id<MTLTexture> tex_ic_b = nil;
    id<MTLTexture> tex_density_cache = nil; // Cached DevelopedNegative (Shared for readback if needed)
    id<MTLTexture> tex_out_srgb = nil;      // Shared storage for fast zero-copy readback (Stage B cache)
    id<MTLTexture> tex_out_lin = nil;       // Shared storage
    id<MTLTexture> tex_graded_srgb = nil;   // Shared storage (Stage C output)
    id<MTLTexture> tex_out_display = nil;   // Shared storage (Stage E output transform cache, lazy)
    bool cached_out_is_wide = false;
    bool cached_graded_is_wide = false;
    bool has_graded = false;

    bool ensure_display_texture(uint32_t w, uint32_t h) {
        if (tex_out_display != nil && tex_out_display.width == w && tex_out_display.height == h) return true;
        tex_out_display = make_tex2d(device, w, h, MTLPixelFormatRGBA32Float, MTLStorageModeShared);
        return tex_out_display != nil;
    }

    bool ensure_textures(uint32_t w, uint32_t h) {
        if (cached_w == w && cached_h == h && tex_density_cache != nil && tex_graded_srgb != nil) return true;
        cached_w = w;
        cached_h = h;
        // Repeated optics and diffusion passes must preserve neutral wedge energy.
        // Half-float texture stores accumulated a measurable one-sided density bias.
        constexpr MTLPixelFormat workFmt = MTLPixelFormatRGBA32Float;
        tex_in_rgb = make_tex2d(device, w, h, MTLPixelFormatRGBA32Float, MTLStorageModeShared);
        tex_exp_a = make_tex2d(device, w, h, workFmt);
        tex_exp_b = make_tex2d(device, w, h, workFmt);
        tex_tmp_a = make_tex2d(device, w, h, workFmt);
        tex_tmp_b = make_tex2d(device, w, h, workFmt);
        tex_tmp_c = make_tex2d(device, w, h, workFmt);
        tex_lam = make_tex2d(device, w, h, MTLPixelFormatRGBA32Float);
        tex_u_a = make_tex2d(device, w, h, MTLPixelFormatRGBA32Float);
        tex_u_b = make_tex2d(device, w, h, MTLPixelFormatRGBA32Float);
        tex_ic_a = make_tex2d(device, w, h, workFmt);
        tex_ic_b = make_tex2d(device, w, h, workFmt);
        tex_density_cache = make_tex2d(device, w, h, MTLPixelFormatRGBA32Float, MTLStorageModeShared);
        tex_out_srgb = make_tex2d(device, w, h, MTLPixelFormatRGBA32Float, MTLStorageModeShared);
        tex_out_lin = make_tex2d(device, w, h, MTLPixelFormatRGBA32Float, MTLStorageModeShared);
        tex_graded_srgb = make_tex2d(device, w, h, MTLPixelFormatRGBA32Float, MTLStorageModeShared);
        return tex_density_cache != nil && tex_out_srgb != nil && tex_graded_srgb != nil;
    }

    // Encode separable 1D blur (direct for small sigma, pyramid-assisted for large sigma > 5.0)
    void encode_separable_blur(
        id<MTLCommandBuffer> cb,
        id<MTLTexture> src,
        id<MTLTexture> dst,
        id<MTLTexture> scratch,
        double sigma_px,
        uint32_t channel_mask = 0x7u,
        bool use_bessel = false
    ) {
        uint32_t w = static_cast<uint32_t>(src.width);
        uint32_t h = static_cast<uint32_t>(src.height);

        if (sigma_px <= 1e-4) {
            id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
            [blit copyFromTexture:src
                      sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(w, h, 1)
                        toTexture:dst
                 destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
            [blit endEncoding];
            return;
        }

        // Pyramid-assisted blur for large radii (sigma > 5.5 px, e.g. wide TIR halation or bloom)
        if (!use_bessel && sigma_px > 5.5 && std::min(w, h) >= 32) {
            int levels = 0;
            double s_rem = sigma_px;
            uint32_t cw = w, ch = h;
            while (s_rem > 4.5 && std::min(cw, ch) >= 24 && levels < 5) {
                cw = std::max<uint32_t>((cw + 1) / 2, 1);
                ch = std::max<uint32_t>((ch + 1) / 2, 1);
                s_rem *= 0.5;
                levels++;
            }
            // Exact analytical variance compensation matching optics.py:459 so TIR critical-angle
            // ring structure stays crisp instead of washing out into an overly broad Gaussian!
            double scale_tot = static_cast<double>(1u << levels);
            double var_pyr = 0.25 * (scale_tot * scale_tot - 1.0);
            s_rem = std::sqrt(std::max(sigma_px * sigma_px - var_pyr, 0.0)) / scale_tot;

            // Downsample chain (RGBA16Float pyramid for minimal Apple M3 bandwidth)
            std::vector<id<MTLTexture>> pyr;
            pyr.push_back(src);
            for (int lv = 0; lv < levels; ++lv) {
                uint32_t nw = std::max<uint32_t>((static_cast<uint32_t>(pyr.back().width) + 1) / 2, 1);
                uint32_t nh = std::max<uint32_t>((static_cast<uint32_t>(pyr.back().height) + 1) / 2, 1);
                id<MTLTexture> sub = make_tex2d(device, nw, nh, MTLPixelFormatRGBA16Float);
                id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                simd_uint2 dsz = {nw, nh};
                [enc setTexture:pyr.back() atIndex:0];
                [enc setTexture:sub atIndex:1];
                [enc setBytes:&dsz length:sizeof(dsz) atIndex:0];
                dispatch_2d(enc, pso_down2x, nw, nh);
                [enc endEncoding];
                pyr.push_back(sub);
            }
            // Separable Gaussian blur at coarse pyramid level
            id<MTLTexture> coarse = pyr.back();
            uint32_t fw = static_cast<uint32_t>(coarse.width);
            uint32_t fh = static_cast<uint32_t>(coarse.height);
            id<MTLTexture> c_tmp = make_tex2d(device, fw, fh, MTLPixelFormatRGBA16Float);
            id<MTLTexture> c_out = make_tex2d(device, fw, fh, MTLPixelFormatRGBA16Float);
            auto k1d = cf::build_gaussian_kernel_1d(s_rem);
            int rad = static_cast<int>(k1d.size() - 1) / 2;
            Conv1DParams cp{fw, fh, rad, channel_mask};
            id<MTLBuffer> kbuf = [device newBufferWithBytes:k1d.data()
                                                     length:k1d.size() * sizeof(float)
                                                    options:MTLResourceStorageModeShared];
            {
                id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                [enc setTexture:coarse atIndex:0];
                [enc setTexture:c_tmp atIndex:1];
                [enc setBuffer:kbuf offset:0 atIndex:0];
                [enc setBytes:&cp length:sizeof(cp) atIndex:1];
                dispatch_2d(enc, pso_conv_h, fw, fh);
                [enc endEncoding];
            }
            {
                id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                [enc setTexture:c_tmp atIndex:0];
                [enc setTexture:c_out atIndex:1];
                [enc setBuffer:kbuf offset:0 atIndex:0];
                [enc setBytes:&cp length:sizeof(cp) atIndex:1];
                dispatch_2d(enc, pso_conv_v, fw, fh);
                [enc endEncoding];
            }
            // Progressive bilinear upsample back to (w, h)
            id<MTLTexture> cur = c_out;
            for (int lv = levels - 1; lv >= 0; --lv) {
                uint32_t tw = static_cast<uint32_t>(pyr[lv].width);
                uint32_t th = static_cast<uint32_t>(pyr[lv].height);
                id<MTLTexture> target = (lv == 0) ? dst : make_tex2d(device, tw, th);
                id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                simd_uint4 dsz = {tw, th, uint32_t(render_version >= 6), 0};
                [enc setTexture:cur atIndex:0];
                [enc setTexture:target atIndex:1];
                [enc setBytes:&dsz length:sizeof(dsz) atIndex:0];
                dispatch_2d(enc, pso_up_bilin, tw, th);
                [enc endEncoding];
                cur = target;
            }
            return;
        }

        // Direct exact separable 1D convolution (with Lindeberg Bessel kernel when use_bessel=true)
        auto k1d = use_bessel ? cf::build_discrete_bessel_kernel_1d(sigma_px)
                              : cf::build_gaussian_kernel_1d(sigma_px);
        int rad = static_cast<int>(k1d.size() - 1) / 2;
        Conv1DParams cp{w, h, rad, channel_mask};
        id<MTLBuffer> kbuf = [device newBufferWithBytes:k1d.data()
                                                 length:k1d.size() * sizeof(float)
                                                options:MTLResourceStorageModeShared];
        {
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setTexture:src atIndex:0];
            [enc setTexture:scratch atIndex:1];
            [enc setBuffer:kbuf offset:0 atIndex:0];
            [enc setBytes:&cp length:sizeof(cp) atIndex:1];
            dispatch_2d(enc, pso_conv_h, w, h);
            [enc endEncoding];
        }
        {
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setTexture:scratch atIndex:0];
            [enc setTexture:dst atIndex:1];
            [enc setBuffer:kbuf offset:0 atIndex:0];
            [enc setBytes:&cp length:sizeof(cp) atIndex:1];
            dispatch_2d(enc, pso_conv_v, w, h);
            [enc endEncoding];
        }
    }
};

// ---------------------------------------------------------------------------
// Public C ABI Implementation
// ---------------------------------------------------------------------------

template<class T>
static void pack_row(T* dst,const float* src,uint32_t count) {
    constexpr int limit = sizeof(T)==2 ? 65535 : 255;
    for (uint32_t i=0;i<count;++i) {
        for (int c=0;c<3;++c) dst[4*i+c]=T(std::lround(std::clamp(src[4*i+c],0.f,1.f)*limit));
        dst[4*i+3]=limit;
    }
}

static std::string compute_pipeline_cache_key(id<MTLDevice> dev, NSData* shaderBytes, bool fastMath) {
    CC_SHA256_CTX ctx;
    CC_SHA256_Init(&ctx);
    if (shaderBytes.length) CC_SHA256_Update(&ctx, shaderBytes.bytes, (CC_LONG)shaderBytes.length);
    NSString* osVer = NSProcessInfo.processInfo.operatingSystemVersionString ?: @"macos";
    NSString* meta = [NSString stringWithFormat:@"|%@|%@|fm=%d|v2", dev.name ?: @"gpu", osVer, fastMath ? 1 : 0];
    NSData* metaData = [meta dataUsingEncoding:NSUTF8StringEncoding];
    if (metaData.length) CC_SHA256_Update(&ctx, metaData.bytes, (CC_LONG)metaData.length);
    unsigned char digest[CC_SHA256_DIGEST_LENGTH]{};
    CC_SHA256_Final(digest, &ctx);
    char hex[17]{};
    for (int i = 0; i < 8; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    return std::string(hex);
}

extern "C" {

CFEngineRef cf_engine_create(
    const char* shader_path,
    const char* recipes_dir,
    char* err_buf,
    size_t err_cap
) {
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev) {
            set_err(err_buf, err_cap, "No Metal GPU device available.");
            return nullptr;
        }

        NSError* nsErr = nil;
        NSString* metalPath = [NSString stringWithUTF8String:shader_path];
        NSString* metallibPath = [[metalPath stringByDeletingPathExtension] stringByAppendingPathExtension:@"metallib"];
        NSData* shaderKeyData = nil;
        id<MTLLibrary> lib = nil;
        bool usedFastMath = false;

        // 1. Prefer precompiled .metallib sibling when bundled (Xcode / CI release builds)
        if ([NSFileManager.defaultManager fileExistsAtPath:metallibPath]) {
            shaderKeyData = [NSData dataWithContentsOfFile:metallibPath];
            lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:metallibPath] error:&nsErr];
            usedFastMath = true;
        }
        // 2. Fallback to runtime source compilation
        if (!lib) {
            nsErr = nil;
            shaderKeyData = [NSData dataWithContentsOfFile:metalPath];
            NSString* src = shaderKeyData ? [[NSString alloc] initWithData:shaderKeyData encoding:NSUTF8StringEncoding] : nil;
            if (!src) {
                set_err(err_buf, err_cap, std::string("Failed to read Metal shader: ") + shader_path);
                return nullptr;
            }
            MTLCompileOptions* opts = [MTLCompileOptions new];
            if (@available(macOS 15.0, *)) {
                opts.mathMode = MTLMathModeFast; // Unlocks 1-cycle Apple M3 exp2/fma while keeping dE < 0.15
                usedFastMath = true;
            }
            lib = [dev newLibraryWithSource:src options:opts error:&nsErr];
            if (!lib) {
                set_err(err_buf, err_cap, std::string("Metal shader compile error: ") +
                        (nsErr ? nsErr.localizedDescription.UTF8String : "unknown"));
                return nullptr;
            }
        }

        auto* eng = new CFMetalEngine();
        eng->device = dev;
        eng->queue = [dev newCommandQueue];
        eng->library = lib;
        eng->gpu_name = dev.name.UTF8String;
        eng->recipes_dir = recipes_dir ? recipes_dir : "";

        // 3. Open persistent MTLBinaryArchive cache (keyed by shader hash + GPU + OS version)
        NSString* cacheDir = [NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject
            stringByAppendingPathComponent:@"dev.koma.app/metal-pipelines"];
        NSString* cacheKey = @(compute_pipeline_cache_key(dev, shaderKeyData, usedFastMath).c_str());
        NSString* archivePath = [cacheDir stringByAppendingPathComponent:
            [NSString stringWithFormat:@"koma-pso-%@.binarchive", cacheKey]];
        id<MTLBinaryArchive> archive = nil;
        bool hadArchiveOnDisk = [NSFileManager.defaultManager fileExistsAtPath:archivePath];
        if (!getenv("KOMA_DISABLE_METAL_CACHE")) {
            MTLBinaryArchiveDescriptor* bdesc = [MTLBinaryArchiveDescriptor new];
            if (hadArchiveOnDisk) bdesc.url = [NSURL fileURLWithPath:archivePath];
            NSError* archErr = nil;
            archive = [dev newBinaryArchiveWithDescriptor:bdesc error:&archErr];
            if (!archive && hadArchiveOnDisk) {
                // Corrupt or stale archive; recreate cleanly
                hadArchiveOnDisk = false;
                bdesc.url = nil;
                archive = [dev newBinaryArchiveWithDescriptor:bdesc error:nil];
            }
        }

        // 4. Parallel PSO compilation across CPU cores using MTLBinaryArchive fast path
        struct PSOSpec {
            id<MTLComputePipelineState> __strong* target;
            const char* name;
            uint8_t mode; // 0=plain, 1=grain(night,density), 2=wide, 3=paper(endura,wide)
            bool flagA;
            bool flagB;
        };
        std::vector<PSOSpec> specs = {
            {&eng->pso_spectral_entry,    "k_spectral_entry_3d",    0, false, false},
            {&eng->pso_conv_h,            "k_sep_conv1d_h",         0, false, false},
            {&eng->pso_conv_v,            "k_sep_conv1d_v",         0, false, false},
            {&eng->pso_dual_conv_h,       "k_sep_dual_conv1d_h",    0, false, false},
            {&eng->pso_dual_conv_v,       "k_sep_dual_conv1d_v",    0, false, false},
            {&eng->pso_radial,            "k_radial_return",        0, false, false},
            {&eng->pso_reduce_field,      "k_reduce_field",         0, false, false},
            {&eng->pso_apply_field,       "k_apply_field",          0, false, false},
            {&eng->pso_down2x,            "k_downsample2x",         0, false, false},
            {&eng->pso_up_bilin,          "k_upsample_bilinear",    0, false, false},
            {&eng->pso_accum_w,           "k_accum_weighted",       0, false, false},
            {&eng->pso_blend_ch,          "k_blend_per_channel",    0, false, false},
            {&eng->pso_rd_init,           "k_rd_init_lambda",       0, false, false},
            {&eng->pso_rd_step,           "k_rd_react_step",        0, false, false},
            {&eng->pso_rd_calib,          "k_rd_calibrate_density", 0, false, false},
            {&eng->pso_grain_sample,      "k_grain_sublayer_sample",0, false, false},
            {&eng->pso_grain_accum,       "k_grain_sublayer_accum", 1, false, false},
            {&eng->pso_grain_night,       "k_grain_sublayer_accum", 1, true,  false},
            {&eng->pso_grain_density,     "k_grain_sublayer_accum", 1, false, true},
            {&eng->pso_callier,           "k_callier_effect",       0, false, false},
            {&eng->pso_scanner_81,        "k_output_scanner_81",    2, false, false},
            {&eng->pso_scanner_81_wide,   "k_output_scanner_81",    2, true,  false},
            {&eng->pso_paper_wc_81,       "k_output_paper_wc_81",   3, false, false},
            {&eng->pso_paper_wc_81_wide,  "k_output_paper_wc_81",   3, false, true},
            {&eng->pso_endura,            "k_output_paper_wc_81",   3, true,  false},
            {&eng->pso_endura_wide,       "k_output_paper_wc_81",   3, true,  true},
            {&eng->pso_original,          "k_original",             2, false, false},
            {&eng->pso_original_wide,     "k_original",             2, true,  false},
            {&eng->pso_post_grading,      "k_post_grading",         2, false, false},
            {&eng->pso_post_grading_wide, "k_post_grading",         2, true,  false},
            {&eng->pso_mist_extract,         "k_mist_extract",         0, false, false},
            {&eng->pso_mist_composite,       "k_mist_composite",       0, false, false},
            {&eng->pso_mist_composite_field, "k_mist_composite_field", 0, false, false},
            {&eng->pso_histogram_256,        "k_histogram_256",        0, false, false},
            {&eng->pso_output_transform,     "k_output_transform",     0, false, false},
        };

        std::vector<MTLComputePipelineDescriptor*> builtDescs(specs.size(), nil);
        std::mutex errMu;
        std::string firstErr;
        auto* specsPtr = &specs;
        auto* builtPtr = &builtDescs;
        auto* errMuPtr = &errMu;
        auto* firstErrPtr = &firstErr;

        dispatch_apply(specs.size(), dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t idx) {
            @autoreleasepool {
                const PSOSpec& s = (*specsPtr)[idx];
                NSString* kernel = [NSString stringWithUTF8String:s.name];
                NSError* localErr = nil;
                id<MTLFunction> fn = nil;
                if (s.mode == 0) {
                    fn = [lib newFunctionWithName:kernel];
                } else {
                    MTLFunctionConstantValues* cv = [MTLFunctionConstantValues new];
                    if (s.mode == 1) {
                        bool night = s.flagA, density = s.flagB;
                        [cv setConstantValue:&night type:MTLDataTypeBool atIndex:1];
                        [cv setConstantValue:&density type:MTLDataTypeBool atIndex:2];
                    } else if (s.mode == 2) {
                        bool wide = s.flagA;
                        [cv setConstantValue:&wide type:MTLDataTypeBool atIndex:3];
                    } else if (s.mode == 3) {
                        bool endura = s.flagA, wide = s.flagB;
                        [cv setConstantValue:&endura type:MTLDataTypeBool atIndex:0];
                        [cv setConstantValue:&wide type:MTLDataTypeBool atIndex:3];
                    }
                    fn = [lib newFunctionWithName:kernel constantValues:cv error:&localErr];
                }
                if (!fn) {
                    std::lock_guard<std::mutex> lk(*errMuPtr);
                    if (firstErrPtr->empty()) *firstErrPtr = std::string("Missing Metal kernel: ") + s.name;
                    return;
                }
                MTLComputePipelineDescriptor* pdesc = [MTLComputePipelineDescriptor new];
                pdesc.computeFunction = fn;
                if (archive) pdesc.binaryArchives = @[archive];
                id<MTLComputePipelineState> pso = [dev newComputePipelineStateWithDescriptor:pdesc
                                                                                     options:MTLPipelineOptionNone
                                                                                  reflection:nil
                                                                                       error:&localErr];
                if (!pso) {
                    std::lock_guard<std::mutex> lk(*errMuPtr);
                    if (firstErrPtr->empty()) {
                        *firstErrPtr = std::string("PSO error for ") + s.name + ": " +
                            (localErr ? localErr.localizedDescription.UTF8String : "unknown");
                    }
                    return;
                }
                *(s.target) = pso;
                if (!hadArchiveOnDisk && archive) (*builtPtr)[idx] = pdesc;
            }
        });

        if (!firstErr.empty()) {
            set_err(err_buf, err_cap, firstErr);
            delete eng;
            return nullptr;
        }

        // Persist newly compiled pipelines atomically so subsequent launches start near-instantly
        if (!hadArchiveOnDisk && archive) {
            bool addedAny = false;
            for (MTLComputePipelineDescriptor* pdesc : builtDescs) {
                if (pdesc && [archive addComputePipelineFunctionsWithDescriptor:pdesc error:nil]) {
                    addedAny = true;
                }
            }
            if (addedAny) {
                NSFileManager* fm = NSFileManager.defaultManager;
                [fm createDirectoryAtPath:cacheDir withIntermediateDirectories:YES attributes:nil error:nil];
                NSString* tmpPath = [archivePath stringByAppendingFormat:@".tmp.%d", getpid()];
                if ([archive serializeToURL:[NSURL fileURLWithPath:tmpPath] error:nil]) {
                    rename(tmpPath.fileSystemRepresentation, archivePath.fileSystemRepresentation);
                } else {
                    [fm removeItemAtPath:tmpPath error:nil];
                }
            }
        }

        if (!eng->pso_radial || !eng->pso_reduce_field || !eng->pso_apply_field || !eng->pso_spectral_entry ||
            !eng->pso_scanner_81 || !eng->pso_scanner_81_wide ||
            !eng->pso_paper_wc_81 || !eng->pso_paper_wc_81_wide || !eng->pso_endura || !eng->pso_endura_wide ||
            !eng->pso_rd_step || !eng->pso_grain_accum || !eng->pso_grain_night || !eng->pso_grain_density ||
            !eng->pso_original || !eng->pso_original_wide ||
            !eng->pso_post_grading || !eng->pso_post_grading_wide ||
            !eng->pso_mist_extract || !eng->pso_mist_composite || !eng->pso_mist_composite_field ||
            !eng->pso_histogram_256 || !eng->pso_output_transform) {
            delete eng;
            return nullptr;
        }

        eng->buf_curve_luts = [dev newBufferWithLength:5 * 256 * sizeof(float)
                                              options:MTLResourceStorageModeShared];
        eng->buf_histogram  = [dev newBufferWithLength:1026 * sizeof(uint32_t)
                                              options:MTLResourceStorageModeShared];
        eng->buf_v8_enl_psens = [dev newBufferWithLength:cf::N_WL * sizeof(simd_float4)
                                                options:MTLResourceStorageModeShared];

        // Load shared 81-band optics, CIE CMFs, TIR weights & Williams-Clapper paper profiles
        std::string opt_err;
        if (!cf::load_shared_optics_json(eng->recipes_dir + "/papers_and_cmfs.json", eng->shared, opt_err)) {
            set_err(err_buf, err_cap, opt_err);
            delete eng;
            return nullptr;
        }

        // Upload static Williams-Clapper paper GPU buffers once
        eng->paper_gpu.resize(eng->shared.papers.size());
        for (size_t i = 0; i < eng->shared.papers.size(); ++i) {
            const auto& p = eng->shared.papers[i];
            std::vector<simd_float4> enl_ps(cf::N_WL), dye_rg(cf::N_WL), view_cmf(cf::N_WL);
            for (int w = 0; w < cf::N_WL; ++w) {
                float es = eng->shared.enlarger_3200k_spd[w];
                enl_ps[w] = simd_make_float4(es * p.spectral_sensitivity[w][0],
                                             es * p.spectral_sensitivity[w][1],
                                             es * p.spectral_sensitivity[w][2], 0.0f);
                dye_rg[w] = simd_make_float4(p.dye_density[w][0], p.dye_density[w][1],
                                             p.dye_density[w][2], p.substrate_reflectance[w]);
                float vs = eng->shared.viewing_d65_spd[w];
                view_cmf[w] = simd_make_float4(vs * eng->shared.cie_cmf[w][0],
                                               vs * eng->shared.cie_cmf[w][1],
                                               vs * eng->shared.cie_cmf[w][2], 0.0f);
            }
            eng->paper_gpu[i].buf_enl_psens = [dev newBufferWithBytes:enl_ps.data()
                                                               length:enl_ps.size() * sizeof(simd_float4)
                                                              options:MTLResourceStorageModeShared];
            eng->paper_gpu[i].buf_dye_rg = [dev newBufferWithBytes:dye_rg.data()
                                                            length:dye_rg.size() * sizeof(simd_float4)
                                                           options:MTLResourceStorageModeShared];
            eng->paper_gpu[i].buf_curves = [dev newBufferWithBytes:&p.density_curves[0][0]
                                                            length:cf::N_CURVE * 3 * sizeof(float)
                                                           options:MTLResourceStorageModeShared];
            eng->paper_gpu[i].buf_bounce = [dev newBufferWithBytes:p.wc_bounce_lut.data()
                                                            length:p.wc_bounce_lut.size() * sizeof(float)
                                                           options:MTLResourceStorageModeShared];
            eng->paper_gpu[i].buf_view_cmf = [dev newBufferWithBytes:view_cmf.data()
                                                              length:view_cmf.size() * sizeof(simd_float4)
                                                             options:MTLResourceStorageModeShared];
        }

        return eng;
    }
}

void cf_engine_destroy(CFEngineRef eng) {
    @autoreleasepool {
        delete eng;
    }
}

const char* cf_engine_gpu_name(CFEngineRef eng) {
    return eng ? eng->gpu_name.c_str() : "none";
}

void cf_engine_set_source(CFEngineRef eng, int version, float jpeg_strength) {
    if (!eng) return;
    eng->render_version = std::clamp(version, 1, CF_RENDER_VERSION);
    eng->jpeg_strength = eng->render_version >= 4 && std::isfinite(jpeg_strength)
        ? std::clamp(jpeg_strength, 0.0f, 1.0f) : 0.0f;
}

void cf_engine_set_render_version(CFEngineRef eng, int version) {
    cf_engine_set_source(eng, version, 0.0f);
}

float cf_measure_jpeg_strength(const char* path, const float* rgba, uint32_t w, uint32_t h) {
    if (!path || !rgba || !w || !h) return 0.0f;
    const char* ext = std::strrchr(path, '.');
    if (!ext || (strcasecmp(ext, ".jpg") && strcasecmp(ext, ".jpeg"))) return 0.0f;

    // A large near-white area usually indicates a deliberately bright image.
    // Ease off smoothly to avoid turning bright backgrounds and stone grey.
    constexpr float y92 = (108.f / 116.f) * (108.f / 116.f) * (108.f / 116.f);
    const size_t count = size_t(w) * h;
    size_t bright = 0;
    for (size_t i = 0; i < count; ++i) {
        const float* rgb = rgba + 4 * i;
        bright += 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2] > y92;
    }
    const float t = std::max(0.0f, 1.0f - float(bright) / (0.165f * count));
    return 0.30f + 0.70f * t * t;
}

void cf_engine_set_legacy_paper_grade(CFEngineRef eng, int enabled) {
    cf_engine_set_render_version(eng, enabled ? 1 : 2);
}

int cf_engine_load_recipe(CFEngineRef eng, const char* recipe_id, char* err_buf, size_t err_cap) {
    @autoreleasepool {
        if (!eng || !recipe_id) return -1;
        std::string key(recipe_id);
        auto it = eng->recipe_cache.find(key);
        if (it != eng->recipe_cache.end()) {
            const auto& c = it->second;
            eng->recipe = c.recipe;
            eng->tex_lut3d = c.tex_lut3d;
            eng->buf_hd_curves = c.buf_hd_curves;
            eng->buf_film_dye_eff = c.buf_film_dye_eff;
            eng->buf_film_base = c.buf_film_base;
            for (int i = 0; i < 3; ++i) eng->buf_scan_resp[i] = c.buf_scan_resp[i];
            eng->recipe_lru.remove(key);
            eng->recipe_lru.push_front(key);
            eng->recipe_loaded = true;
            return 0;
        }

        std::string err;
        cf::RecipeData loaded;
        if (!cf::load_recipe_package(eng->recipes_dir, recipe_id, eng->shared, loaded, err)) {
            set_err(err_buf, err_cap, err);
            return -2;
        }

        CFMetalEngine::CachedRecipeGPU entry;
        entry.recipe = std::move(loaded);
        const auto& r = entry.recipe;
        // Upload 33x33x33 Spectral-Entry LUT as hardware trilinear MTLTextureType3D
        MTLTextureDescriptor* desc = [MTLTextureDescriptor new];
        desc.textureType = MTLTextureType3D;
        desc.pixelFormat = MTLPixelFormatRGBA32Float;
        desc.width = r.lut_size;
        desc.height = r.lut_size;
        desc.depth = r.lut_size;
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead;
        entry.tex_lut3d = [eng->device newTextureWithDescriptor:desc];
        [entry.tex_lut3d replaceRegion:MTLRegionMake3D(0, 0, 0, r.lut_size, r.lut_size, r.lut_size)
                           mipmapLevel:0
                                 slice:0
                             withBytes:r.lut_rgba32f.data()
                           bytesPerRow:r.lut_size * 4 * sizeof(float)
                         bytesPerImage:r.lut_size * r.lut_size * 4 * sizeof(float)];

        entry.buf_hd_curves = [eng->device newBufferWithBytes:&r.density_curves[0][0]
                                                       length:cf::N_CURVE * 3 * sizeof(float)
                                                      options:MTLResourceStorageModeShared];
        std::vector<simd_float4> dye_eff(cf::N_WL), scan_r(cf::N_WL);
        for (int w = 0; w < cf::N_WL; ++w) {
            dye_eff[w] = simd_make_float4(r.dye_density_eff[w][0], r.dye_density_eff[w][1],
                                          r.dye_density_eff[w][2], 0.0f);
        }
        for (int i=0; i<3; ++i) {
            if (i && (r.is_positive || r.is_bw || r.cinema_print)) continue;
            const auto& response = r.is_positive ? r.slide_view_srgb : r.heads[i].response;
            for (int w=0; w<cf::N_WL; ++w)
                scan_r[w] = simd_make_float4(response[w][0], response[w][1], response[w][2], 0.f);
            entry.buf_scan_resp[i] = [eng->device newBufferWithBytes:scan_r.data()
                length:scan_r.size()*sizeof(simd_float4) options:MTLResourceStorageModeShared];
            if (!entry.buf_scan_resp[i]) return -2;
        }
        entry.buf_film_dye_eff = [eng->device newBufferWithBytes:dye_eff.data()
                                                          length:dye_eff.size() * sizeof(simd_float4)
                                                         options:MTLResourceStorageModeShared];
        entry.buf_film_base = [eng->device newBufferWithBytes:r.base_density
                                                       length:cf::N_WL * sizeof(float)
                                                      options:MTLResourceStorageModeShared];

        eng->recipe = entry.recipe;
        eng->tex_lut3d = entry.tex_lut3d;
        eng->buf_hd_curves = entry.buf_hd_curves;
        eng->buf_film_dye_eff = entry.buf_film_dye_eff;
        eng->buf_film_base = entry.buf_film_base;
        for (int i = 0; i < 3; ++i) eng->buf_scan_resp[i] = entry.buf_scan_resp[i];

        if (eng->recipe_cache.size() >= CFMetalEngine::kMaxRecipeCache && !eng->recipe_lru.empty()) {
            std::string victim = eng->recipe_lru.back();
            eng->recipe_lru.pop_back();
            eng->recipe_cache.erase(victim);
        }
        eng->recipe_cache[key] = std::move(entry);
        eng->recipe_lru.push_front(key);
        eng->recipe_loaded = true;
        return 0;
    }
}

static SpectralEntryParams entry_params(CFEngineRef eng, const CFDevelopOptions& opt,
                                          uint32_t width, uint32_t height) {
    const auto& r = eng->recipe;
    SpectralEntryParams sp{};
    sp.width = width;
    sp.height = height;
    sp.lut_size = r.lut_size;
    sp.inv_grid_power = 1.0f / r.lut_grid_power;
    sp.jpeg_strength = eng->jpeg_strength;
    if (eng->render_version >= 5 && eng->jpeg_strength > 0.0f) {
        // Keep colour adjustments out of monochrome spectral weighting.
        sp.jpeg_flags = r.is_bw ? 1u : 3u;
    }
    sp.ev_gain = std::exp2(opt.base_exposure_ev + r.exposure_bias_ev + opt.user_exposure_ev);
    sp.srgb_to_rec2020_r0 = simd_make_float4(eng->shared.srgb_to_rec2020[0][0], eng->shared.srgb_to_rec2020[0][1], eng->shared.srgb_to_rec2020[0][2], 0.0f);
    sp.srgb_to_rec2020_r1 = simd_make_float4(eng->shared.srgb_to_rec2020[1][0], eng->shared.srgb_to_rec2020[1][1], eng->shared.srgb_to_rec2020[1][2], 0.0f);
    sp.srgb_to_rec2020_r2 = simd_make_float4(eng->shared.srgb_to_rec2020[2][0], eng->shared.srgb_to_rec2020[2][1], eng->shared.srgb_to_rec2020[2][2], 0.0f);
    // Keep the HDR normalization continuous as peak input crosses 1.
    if (eng->render_version >= 6) sp.jpeg_flags |= 4u;
    if (eng->render_version >= 7 &&
        (r.recipe_id == "gold200_vintage" || r.recipe_id == "pro400h_airy" ||
         r.recipe_id == "cinestill800t_cinema" || r.recipe_id == "portra400_documentary_statusm1"))
        sp.jpeg_flags |= 8u;
    return sp;
}

// Resample the dimensionless PSF on the v6 shared exposure field. Normalize
// each layer independently so even HDR flat fields retain their input dose.
static id<MTLBuffer> radial_weights(CFEngineRef eng, double pitch, int& radius) {
    const auto& r = eng->recipe;
    const double step = pitch / r.base_thickness_um;
    radius = std::clamp(int(std::ceil(9.0 / step)), 1, 48);
    std::vector<simd_float4> weights((radius+1)*(radius+1));
    simd_double3 total = {};
    for (int y = 0; y <= radius; ++y) {
        for (int x = 0; x <= radius; ++x) {
            double t = std::hypot(x, y) * step * 100.0;
            if (t >= r.radial.size()-1) continue;
            size_t i = size_t(t);
            for (int c = 0; c < 3; ++c) {
                double v = r.radial[i][c] + (t-i)*(r.radial[i+1][c]-r.radial[i][c]);
                v *= (x ? 1.0 : 0.5) * (y ? 1.0 : 0.5);
                weights[y*(radius+1)+x][c] = float(v);
                total[c] += 4.0*v;
            }
        }
    }
    for (auto& row : weights)
        for (int c = 0; c < 3; ++c) row[c] /= total[c];
    return [eng->device newBufferWithBytes:weights.data() length:weights.size()*sizeof(simd_float4)
                                    options:MTLResourceStorageModeShared];
}

static inline float effective_grain_amount(const CFDevelopOptions& opt) {
    if ((opt.optics_flags & CF_OPTICS_FLAG_GRAIN_AMOUNT) == 0u) return 1.0f;
    return std::clamp(opt.grain_amount, 0.0f, 2.0f);
}

static inline float effective_halation_amount(const CFDevelopOptions& opt) {
    if ((opt.optics_flags & CF_OPTICS_FLAG_HALATION_AMOUNT) == 0u) return 1.0f;
    return std::clamp(opt.halation_amount, 0.0f, 2.0f);
}

static simd_float3 encode_scatter(CFEngineRef eng, id<MTLCommandBuffer> cb,
                                  id<MTLTexture> __strong& tex_exp_a, id<MTLTexture> __strong& tex_exp_b,
                                  id<MTLTexture> tex_tmp_a, id<MTLTexture> tex_tmp_b,
                                  id<MTLTexture> __strong& tex_tmp_c, double pixel_size_um,
                                  float halation_amount = 1.0f) {
    const auto& r = eng->recipe;
    uint32_t width = tex_exp_a.width, height = tex_exp_a.height;
    simd_float3 direct = simd_make_float3(1.f, 1.f, 1.f);
    float eff_ahu = std::clamp(1.0f - (1.0f - r.antihalation_strength) * r.halation_boost, 0.0f, 0.99f);
    float t_ahu = std::clamp(1.0f - eff_ahu, 0.0f, 1.0f);
    float s_scale = t_ahu * t_ahu; // Double-pass Beer-Lambert AHU attenuation
    const bool custom_hal = std::fabs(halation_amount - 1.0f) > 1e-6f;
    if (custom_hal) {
        if (halation_amount <= 1e-4f) {
            s_scale = 0.0f;
        } else if (halation_amount < 1.0f) {
            s_scale *= halation_amount;
        } else {
            s_scale = std::min(1.0f, s_scale * halation_amount + (halation_amount - 1.0f) * 0.28f * (1.0f - s_scale));
        }
    }
    // The 800T scan references support a more compact red fringe. Leave the
    // spectral response, other emulsions and earlier renders untouched.
    const bool compact = eng->render_version >= 7 && r.recipe_id == "cinestill800t_cinema";
    float base_scatter[3] = {(compact ? .155f : .30f) * s_scale,
                             (compact ? .055f : .14f) * s_scale, .03f * s_scale};
    if (custom_hal && halation_amount > 1.0f && s_scale > 0.0f) {
        // Amplify base scatter energy cleanly while keeping total scatter strictly energy-conserving
        float boost = 1.0f + (halation_amount - 1.0f) * 0.85f;
        base_scatter[0] = std::min(0.58f, base_scatter[0] * boost);
        base_scatter[1] = std::min(0.30f, base_scatter[1] * boost);
        base_scatter[2] = std::min(0.14f, base_scatter[2] * boost);
    }

    if (s_scale > 1e-4f && (!r.radial.empty() || eng->shared.tir_mix.size() == 3)) {
        const bool radial = !r.radial.empty();
        bool first_accum = true;
        if (radial) {
            int radius = 0;
            auto weights = radial_weights(eng, pixel_size_um, radius);
            for (int c = 0; c < 3; ++c) base_scatter[c] = r.scatter[c] * s_scale;
            auto enc = [cb computeCommandEncoder];
            [enc setTexture:tex_exp_a atIndex:0];
            [enc setTexture:tex_tmp_c atIndex:1];
            [enc setBuffer:weights offset:0 atIndex:0];
            [enc setBytes:&radius length:sizeof(radius) atIndex:1];
            dispatch_2d(enc, eng->pso_radial, width, height);
            [enc endEncoding];
            first_accum = false;
        }
        // Existing profiles keep their fitted Gaussian mixtures.
        for (int c = 0; !radial && c < 3; ++c) {
            if (base_scatter[c] <= 1e-6f) continue;
            const auto& mix = eng->shared.tir_mix[c];
            uint32_t cmask = (1u << c);
            for (size_t m = 0; m < mix.sigmas_d.size(); ++m) {
                double sig_px = (static_cast<double>(mix.sigmas_d[m]) * (compact ? .64 : 1.) * r.base_thickness_um) / pixel_size_um;
                eng->encode_separable_blur(cb, tex_exp_a, tex_tmp_b, tex_tmp_a, sig_px, cmask, false);

                Blend3Params bp{};
                bp.width = width;
                bp.height = height;
                bp.w0 = (c == 0) ? mix.weights[m] : 0.0f;
                bp.w1 = (c == 1) ? mix.weights[m] : 0.0f;
                bp.w2 = (c == 2) ? mix.weights[m] : 0.0f;
                bp.scale_a = first_accum ? 0.0f : 1.0f;
                bp.scale_b = 1.0f;
                id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                [enc setTexture:tex_tmp_c atIndex:0];
                [enc setTexture:tex_tmp_b atIndex:1];
                [enc setTexture:tex_exp_b atIndex:2];
                [enc setBytes:&bp length:sizeof(bp) atIndex:0];
                dispatch_2d(enc, eng->pso_accum_w, width, height);
                [enc endEncoding];
                std::swap(tex_tmp_c, tex_exp_b);
                first_accum = false;
            }
        }
        if (!first_accum) {
            direct -= simd_make_float3(base_scatter[0], base_scatter[1], base_scatter[2]);
            Blend3Params bp{};
            bp.width = width;
            bp.height = height;
            bp.w0 = base_scatter[0];
            bp.w1 = base_scatter[1];
            bp.w2 = base_scatter[2];
            bp.edge_reflection = compact ? 1.f : 0.f;
            // Activate guarded HDR cross-layer base reflection only on remjet-removed stocks
            bp.scale_a = (!radial && base_scatter[0] > 0.08f) ? std::clamp(base_scatter[0] / 0.30f, 0.0f, 1.0f) : 0.0f;
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setTexture:tex_exp_a atIndex:0];
            [enc setTexture:tex_tmp_c atIndex:1];
            [enc setTexture:tex_exp_b atIndex:2];
            [enc setBytes:&bp length:sizeof(bp) atIndex:0];
            dispatch_2d(enc, eng->pso_blend_ch, width, height);
            [enc endEncoding];
            std::swap(tex_exp_a, tex_exp_b);
        }
    }

    // Front-surface emulsion Mie scatter & lens optical bloom (energy-conserving)
    if (r.bloom_fraction > 1e-5f && r.bloom_radius_um > 0.0f) {
        double s1 = std::max((0.45 * r.bloom_radius_um) / pixel_size_um, 0.5);
        double s2 = std::max((1.45 * r.bloom_radius_um) / pixel_size_um, 1.5);
        eng->encode_separable_blur(cb, tex_exp_a, tex_tmp_b, tex_tmp_a, s1, 0x7u, false);
        eng->encode_separable_blur(cb, tex_exp_a, tex_tmp_c, tex_tmp_a, s2, 0x7u, false);
        // glow = 0.62 * b1 + 0.38 * b2 -> tex_tmp_a
        {
            Blend3Params bp{width, height, 0.38f, 0.38f, 0.38f, 0.62f, 1.0f, 0.0f};
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setTexture:tex_tmp_b atIndex:0];
            [enc setTexture:tex_tmp_c atIndex:1];
            [enc setTexture:tex_tmp_a atIndex:2];
            [enc setBytes:&bp length:sizeof(bp) atIndex:0];
            dispatch_2d(enc, eng->pso_accum_w, width, height);
            [enc endEncoding];
        }
        // blend: (1 - frac) * exp + frac * glow -> tex_exp_b
        {
            float bloom_raw = custom_hal ? r.bloom_fraction * (0.35f + 0.65f * halation_amount) : r.bloom_fraction;
            float f = std::clamp(bloom_raw, 0.0f, custom_hal ? 0.35f : 0.25f);
            direct *= (1.0f - f);
            Blend3Params bp{width, height, f, f, f, 0.0f, 0.0f, 0.0f};
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setTexture:tex_exp_a atIndex:0];
            [enc setTexture:tex_tmp_a atIndex:1];
            [enc setTexture:tex_exp_b atIndex:2];
            [enc setBytes:&bp length:sizeof(bp) atIndex:0];
            dispatch_2d(enc, eng->pso_blend_ch, width, height);
            [enc endEncoding];
            std::swap(tex_exp_a, tex_exp_b);
        }
    }

    return direct;
}

// Only the broad reflected/scattered component is shared across tiles. The
// direct image, emulsion MTF, development and grain retain native resolution.
struct ScatterField {
    id<MTLTexture> light = nil;
    uint32_t step = 1;
    simd_float3 direct{};
};

static uint32_t field_step(double pitch) {
    uint32_t step = 1;
    while (step < 32 && pitch * step * 2 <= 64.0) step *= 2;
    return step;
}

static void reduce_field(CFEngineRef eng, id<MTLCommandBuffer> cb, id<MTLTexture> exposure,
                         id<MTLTexture> original, uint32_t left, uint32_t top, uint32_t x,
                         uint32_t y, uint32_t step, uint32_t ow, uint32_t oh) {
    uint32_t region[] = {left, top, x/step, y/step, step, ow, oh};
    auto enc = [cb computeCommandEncoder];
    [enc setTexture:exposure atIndex:0];
    [enc setTexture:original atIndex:1];
    [enc setBytes:region length:sizeof(region) atIndex:0];
    dispatch_2d(enc, eng->pso_reduce_field, ow, oh);
    [enc endEncoding];
}

static bool encode_field(CFEngineRef eng, id<MTLCommandBuffer> cb, id<MTLTexture> original,
                         double pitch, ScatterField& field, float halation_amount = 1.0f) {
    uint32_t fw = original.width, fh = original.height;
    auto a = make_tex2d(eng->device, fw, fh), b = make_tex2d(eng->device, fw, fh);
    auto t0 = make_tex2d(eng->device, fw, fh), t1 = make_tex2d(eng->device, fw, fh);
    auto t2 = make_tex2d(eng->device, fw, fh);
    if (!a || !b || !t0 || !t1 || !t2) return false;
    auto blit = [cb blitCommandEncoder];
    [blit copyFromTexture:original toTexture:a];
    [blit endEncoding];
    field.direct = encode_scatter(eng, cb, a, b, t0, t1, t2, pitch*field.step, halation_amount);
    // Remove the unscattered component before interpolation to preserve fine detail.
    Blend3Params p{fw, fh, field.direct.x, field.direct.y, field.direct.z, 1.f, -1.f, 0.f};
    auto enc = [cb computeCommandEncoder];
    [enc setTexture:a atIndex:0];
    [enc setTexture:original atIndex:1];
    [enc setTexture:b atIndex:2];
    [enc setBytes:&p length:sizeof(p) atIndex:0];
    dispatch_2d(enc, eng->pso_accum_w, fw, fh);
    [enc endEncoding];
    field.light = b;
    return true;
}

static bool prepare_field(CFEngineRef eng, const float* rgba, uint32_t w, uint32_t h,
                          const CFDevelopOptions& opt, double pitch, ScatterField& field) {
    const uint32_t step = field.step = field_step(pitch);
    const uint32_t fw = (w + step - 1) / step, fh = (h + step - 1) / step;
    auto original = make_tex2d(eng->device, fw, fh);
    if (!original) return false;

    // Average film exposures, not RGB. A 3-pixel border covers JPEG rim detection.
    constexpr uint32_t chunk = 1024;
    for (uint32_t y = 0; y < h; y += chunk) {
        for (uint32_t x = 0; x < w; x += chunk) {
            @autoreleasepool {
                uint32_t left = std::min(x, 3u), top = std::min(y, 3u);
                uint32_t tw = std::min(w-x, chunk+3) + left, th = std::min(h-y, chunk+3) + top;
                uint32_t ow = (std::min(w-x, chunk)+step-1)/step;
                uint32_t oh = (std::min(h-y, chunk)+step-1)/step;
                auto input = make_tex2d(eng->device, tw, th, MTLPixelFormatRGBA32Float, MTLStorageModeShared);
                auto exposure = make_tex2d(eng->device, tw, th);
                if (!input || !exposure) return false;
                [input replaceRegion:MTLRegionMake2D(0,0,tw,th) mipmapLevel:0
                           withBytes:rgba + (size_t(y-top)*w+x-left)*4 bytesPerRow:w*4*sizeof(float)];
                auto cb = [eng->queue commandBuffer];
                auto sp = entry_params(eng, opt, tw, th);
                auto enc = [cb computeCommandEncoder];
                [enc setTexture:input atIndex:0];
                [enc setTexture:eng->tex_lut3d atIndex:1];
                [enc setTexture:exposure atIndex:2];
                [enc setBytes:&sp length:sizeof(sp) atIndex:0];
                dispatch_2d(enc, eng->pso_spectral_entry, tw, th);
                [enc endEncoding];
                reduce_field(eng, cb, exposure, original, left, top, x, y, step, ow, oh);
                [cb commit];
                [cb waitUntilCompleted];
                if (cb.status != MTLCommandBufferStatusCompleted) return false;
            }
        }
    }

    auto cb = [eng->queue commandBuffer];
    if (!encode_field(eng, cb, original, pitch, field, effective_halation_amount(opt))) return false;
    [cb commit];
    [cb waitUntilCompleted];
    return cb.status == MTLCommandBufferStatusCompleted;
}

static int develop_region(
    const ScatterField* shared_field,
    CFEngineRef eng,
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    const CFDevelopOptions* opt_in,
    double* out_gpu_ms
) {
    @autoreleasepool {
        if (!eng || !eng->recipe_loaded || !rgba_linear || width == 0 || height == 0) return -1;
        if (!eng->ensure_textures(width, height)) return -2;

        CFDevelopOptions opt{};
        if (opt_in) {
            opt = *opt_in;
        } else {
            opt.format_width_mm = 36.0f;
            opt.crop_fraction = 1.0f;
            opt.enable_grain = 1;
            opt.seed = 42;
        }
        if (opt.format_width_mm <= 0.0f) opt.format_width_mm = 36.0f;
        if (opt.crop_fraction <= 0.0f) opt.crop_fraction = 1.0f;

        uint32_t ref_w = (opt.full_width > 0) ? opt.full_width : width;
        uint32_t ref_h = (opt.full_height > 0) ? opt.full_height : height;
        double pixel_size_um = (static_cast<double>(opt.format_width_mm) * opt.crop_fraction * 1000.0) /
                               static_cast<double>(std::max(ref_w, ref_h));

        // Upload linear RGBA float32 into shared Metal texture
        [eng->tex_in_rgb replaceRegion:MTLRegionMake2D(0, 0, width, height)
                           mipmapLevel:0
                             withBytes:rgba_linear
                           bytesPerRow:width * 4 * sizeof(float)];

        const auto& r = eng->recipe;
        auto t0 = std::chrono::steady_clock::now();
        id<MTLCommandBuffer> cb = [eng->queue commandBuffer];

        // ------------------------------------------------------------------
        // 1. Stage 1.2: Rec.2020 Wide-Gamut Spectral Entry -> Film Exposure
        // ------------------------------------------------------------------
        {
            auto sp = entry_params(eng, opt, width, height);
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setTexture:eng->tex_in_rgb atIndex:0];
            [enc setTexture:eng->tex_lut3d atIndex:1];
            [enc setTexture:eng->tex_exp_a atIndex:2];
            [enc setBytes:&sp length:sizeof(sp) atIndex:0];
            dispatch_2d(enc, eng->pso_spectral_entry, width, height);
            [enc endEncoding];
        }

        // ------------------------------------------------------------------
        // 2. Stage 1.3: Physical TIR Halation + Optical Bloom + Emulsion MTF
        // ------------------------------------------------------------------
        const bool pointwise = (opt.optics_flags & CF_OPTICS_FLAG_POINTWISE) != 0;
        if (!pointwise) {
            // Preview already has a full spectral exposure. Reuse it in this
            // command buffer, without a second spectral pass or CPU readback.
            const float halation_amount = effective_halation_amount(opt);
            ScatterField local;
            if (!shared_field && eng->render_version >= 6 && field_step(pixel_size_um) > 1) {
                const uint32_t step = local.step = field_step(pixel_size_um);
                uint32_t fw = (width+step-1)/step, fh = (height+step-1)/step;
                auto reduced = make_tex2d(eng->device, fw, fh);
                if (!reduced) return -4;
                reduce_field(eng, cb, eng->tex_exp_a, reduced, 0, 0, 0, 0, step, fw, fh);
                if (!encode_field(eng, cb, reduced, pixel_size_um, local, halation_amount)) return -4;
                shared_field = &local;
            }
            if (shared_field) {
                auto enc = [cb computeCommandEncoder];
                simd_uint4 p = {opt.tile_x0, opt.tile_y0, shared_field->step, 0};
                [enc setTexture:eng->tex_exp_a atIndex:0];
                [enc setTexture:shared_field->light atIndex:1];
                [enc setTexture:eng->tex_exp_b atIndex:2];
                [enc setBytes:&p length:sizeof(p) atIndex:0];
                [enc setBytes:&shared_field->direct length:sizeof(simd_float3) atIndex:1];
                dispatch_2d(enc, eng->pso_apply_field, width, height);
                [enc endEncoding];
                std::swap(eng->tex_exp_a, eng->tex_exp_b);
            } else {
                encode_scatter(eng, cb, eng->tex_exp_a, eng->tex_exp_b,
                               eng->tex_tmp_a, eng->tex_tmp_b, eng->tex_tmp_c, pixel_size_um, halation_amount);
            }
            // Per-layer direct + Gaussian scatter, prior defaults for unmeasured stocks.
            for (int c = 0; c < 3; ++c) {
                const float beta = r.mtf_fraction[c];
                double sig_px = r.mtf_sigma_um[c] / pixel_size_um;
                if (sig_px <= 0.05) continue;
                uint32_t cmask = (1u << c);
                eng->encode_separable_blur(cb, eng->tex_exp_a, eng->tex_tmp_b, eng->tex_tmp_a, sig_px, cmask, false);
                Blend3Params bp{
                    width, height,
                    (c == 0) ? beta : 0.0f,
                    (c == 1) ? beta : 0.0f,
                    (c == 2) ? beta : 0.0f,
                    0.0f, 0.0f, 0.0f
                };
                id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                [enc setTexture:eng->tex_exp_a atIndex:0];
                [enc setTexture:eng->tex_tmp_b atIndex:1];
                [enc setTexture:eng->tex_exp_b atIndex:2];
                [enc setBytes:&bp length:sizeof(bp) atIndex:0];
                dispatch_2d(enc, eng->pso_blend_ch, width, height);
                [enc endEncoding];
                std::swap(eng->tex_exp_a, eng->tex_exp_b);
            }
        }

        // ------------------------------------------------------------------
        // 3. Stage 1.4: 10-Step Coupled Reaction-Diffusion + Lindeberg Bessel Heat Kernel
        // ------------------------------------------------------------------
        std::vector<float> u_ref_tbl, u_wedge_tbl;
        float pivots[3], d_min[3], d_max[3], d_span[3];
        cf::precompute_rd_0d_wedge_calibration(r, opt.push_stops, u_ref_tbl, u_wedge_tbl, pivots, d_min, d_max, d_span);

        {
            HDInitParams hp{};
            hp.width = width;
            hp.height = height;
            hp.is_positive = r.is_positive ? 1u : 0u;
            hp.n_curve = cf::N_CURVE;
            hp.log_e_min = r.log_exposure[0];
            hp.log_e_max = r.log_exposure[cf::N_CURVE - 1];
            hp.push_stops = opt.push_stops;
            hp.gamma_scale = std::clamp(1.0f + 0.14f * opt.push_stops, 0.55f, 1.75f);
            hp.pivots = simd_make_float4(pivots[0], pivots[1], pivots[2], 0.0f);
            hp.d_min  = simd_make_float4(d_min[0], d_min[1], d_min[2], 0.0f);
            hp.d_max  = simd_make_float4(d_max[0], d_max[1], d_max[2], 0.0f);
            hp.d_span = simd_make_float4(d_span[0], d_span[1], d_span[2], r.cyan_dir_strength);

            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setTexture:eng->tex_exp_a atIndex:0];
            [enc setTexture:eng->tex_lam atIndex:1];
            [enc setTexture:eng->tex_u_a atIndex:2];
            [enc setTexture:eng->tex_ic_a atIndex:3];
            [enc setBuffer:eng->buf_hd_curves offset:0 atIndex:0];
            [enc setBytes:&hp length:sizeof(hp) atIndex:1];
            dispatch_2d(enc, eng->pso_rd_init, width, height);
            [enc endEncoding];
        }

        int n_steps = std::max(r.rd_steps, 1);
        double sigma_i_tot = std::max<double>(r.dir_diffusion_um, 0.0) / pixel_size_um;
        double sigma_c_tot = 1.65 * sigma_i_tot;
        double inv_sq = 1.0 / std::sqrt(static_cast<double>(n_steps));
        double sig_i_step = sigma_i_tot * inv_sq;
        double sig_c_step = sigma_c_tot * inv_sq;

        RDStepParams rdp{};
        rdp.width = width;
        rdp.height = height;
        rdp.dt = 1.0f / static_cast<float>(n_steps);
        rdp.beta_c = 2.6f * r.exhaustion_strength;
        rdp.beta_i = 2.4f * r.exhaustion_strength;
        rdp.rep_decay = std::exp(-0.30f * rdp.dt);
        rdp.wash_decay = std::exp(-0.22f * rdp.dt);
        rdp.w_row0 = simd_make_float4(r.dir_matrix[0][0] + 0.22f, r.dir_matrix[0][1], r.dir_matrix[0][2], 0.0f);
        rdp.w_row1 = simd_make_float4(r.dir_matrix[1][0], r.dir_matrix[1][1] + 0.22f, r.dir_matrix[1][2], 0.0f);
        rdp.w_row2 = simd_make_float4(r.dir_matrix[2][0], r.dir_matrix[2][1], r.dir_matrix[2][2] + 0.22f, 0.0f);

        // Pre-build & upload exact Lindeberg discrete Bessel heat kernels ONCE before the 10-step RD loop!
        auto k_i_vec = (sig_i_step > 1e-5) ? cf::build_discrete_bessel_kernel_1d(sig_i_step) : std::vector<float>{1.0f};
        auto k_c_vec = (sig_c_step > 1e-5) ? cf::build_discrete_bessel_kernel_1d(sig_c_step) : std::vector<float>{1.0f};
        id<MTLBuffer> buf_ki = [eng->device newBufferWithBytes:k_i_vec.data()
                                                        length:k_i_vec.size() * sizeof(float)
                                                       options:MTLResourceStorageModeShared];
        id<MTLBuffer> buf_kc = [eng->device newBufferWithBytes:k_c_vec.data()
                                                        length:k_c_vec.size() * sizeof(float)
                                                       options:MTLResourceStorageModeShared];
        DualConv1DParams dcp{
            width,
            height,
            static_cast<int32_t>(k_i_vec.size() - 1) / 2,
            static_cast<int32_t>(k_c_vec.size() - 1) / 2,
        };
        bool do_rd_diff = !pointwise && (sig_i_step > 1e-5 || sig_c_step > 1e-5);

        for (int step = 0; step < n_steps; ++step) {
            {
                id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                [enc setTexture:eng->tex_lam atIndex:0];
                [enc setTexture:eng->tex_u_a atIndex:1];
                [enc setTexture:eng->tex_ic_a atIndex:2];
                [enc setTexture:eng->tex_u_b atIndex:3];
                [enc setTexture:eng->tex_ic_b atIndex:4];
                [enc setBytes:&rdp length:sizeof(rdp) atIndex:0];
                dispatch_2d(enc, eng->pso_rd_step, width, height);
                [enc endEncoding];
                std::swap(eng->tex_u_a, eng->tex_u_b);
                std::swap(eng->tex_ic_a, eng->tex_ic_b);
            }
            // Fused dual-kernel Bessel diffusion: inhib(RGB) with k_i + c_dev(A) with k_c in ONE H+V pair!
            if (do_rd_diff) {
                {
                    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                    [enc setTexture:eng->tex_ic_a atIndex:0];
                    [enc setTexture:eng->tex_tmp_a atIndex:1];
                    [enc setBuffer:buf_ki offset:0 atIndex:0];
                    [enc setBuffer:buf_kc offset:0 atIndex:1];
                    [enc setBytes:&dcp length:sizeof(dcp) atIndex:2];
                    dispatch_2d(enc, eng->pso_dual_conv_h, width, height);
                    [enc endEncoding];
                }
                {
                    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                    [enc setTexture:eng->tex_tmp_a atIndex:0];
                    [enc setTexture:eng->tex_ic_b atIndex:1];
                    [enc setBuffer:buf_ki offset:0 atIndex:0];
                    [enc setBuffer:buf_kc offset:0 atIndex:1];
                    [enc setBytes:&dcp length:sizeof(dcp) atIndex:2];
                    dispatch_2d(enc, eng->pso_dual_conv_v, width, height);
                    [enc endEncoding];
                }
                std::swap(eng->tex_ic_a, eng->tex_ic_b);
            }
        }

        // Exact 0D neutral-wedge calibration -> tex_density_cache
        {
            id<MTLBuffer> buf_uref = [eng->device newBufferWithBytes:u_ref_tbl.data()
                                                              length:u_ref_tbl.size() * sizeof(float)
                                                             options:MTLResourceStorageModeShared];
            id<MTLBuffer> buf_uw = [eng->device newBufferWithBytes:u_wedge_tbl.data()
                                                            length:u_wedge_tbl.size() * sizeof(float)
                                                           options:MTLResourceStorageModeShared];
            RDCalibParams rcp{};
            rcp.width = width;
            rcp.height = height;
            rcp.n_wedge = static_cast<uint32_t>(u_ref_tbl.size() / 3);
            rcp.is_positive = r.is_positive ? 1u : 0u;
            rcp.d_min = simd_make_float4(d_min[0], d_min[1], d_min[2], 0.0f);
            rcp.d_max = simd_make_float4(d_max[0], d_max[1], d_max[2], 0.0f);
            rcp.d_span = simd_make_float4(d_span[0], d_span[1], d_span[2], 1.0f);

            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setTexture:eng->tex_u_a atIndex:0];
            [enc setTexture:eng->tex_density_cache atIndex:1];
            [enc setBuffer:buf_uref offset:0 atIndex:0];
            [enc setBuffer:buf_uw offset:0 atIndex:1];
            [enc setBytes:&rcp length:sizeof(rcp) atIndex:2];
            dispatch_2d(enc, eng->pso_rd_calib, width, height);
            [enc endEncoding];
        }

        // ------------------------------------------------------------------
        // 4. Stage 1.5: Coordinate-Deterministic Seamless Boolean Dye-Cloud Grain
        // ------------------------------------------------------------------
        const float grain_amount = effective_grain_amount(opt);
        if (!pointwise && opt.enable_grain && grain_amount > 1e-4f) {
            // Synchronized 1:1 with grain.py _SUBLAYERS and depth-stratified color layer radius scales!
            const float sub_rmult[3]   = {1.62f, 1.00f, 0.56f};
            const float sub_capw[3]    = {0.36f, 0.42f, 0.22f};
            const float sub_ustart[3]  = {0.02f, 0.14f, 0.42f};
            const float sub_uspan[3]   = {0.42f, 0.56f, 0.58f};
            const float layer_scale[3] = {1.08f, 1.00f, 0.92f};

            float eff_r_um = 0.34f * r.grain_rms_um;
            float cloud_base_um = (r.is_bw && !r.chromogenic_bw) ? std::max(0.42f * r.dye_cloud_sigma_um, 0.38f * eff_r_um)
                                          : std::max(0.58f * r.dye_cloud_sigma_um, 0.52f * eff_r_um);
            float subpx = r.is_bw ? 0.24f : 0.44f;
            float cal_gain = (r.is_bw && !r.chromogenic_bw) ? 0.64f : 0.46f;
            constexpr double pitch[] = {4,6,9,12};
            int hi = pixel_size_um <= 6 ? 1 : pixel_size_um <= 9 ? 2 : 3;
            float t = float(std::clamp((pixel_size_um-pitch[hi-1])/(pitch[hi]-pitch[hi-1]),0.,1.));
            cal_gain *= r.rms_gain[hi-1] + t*(r.rms_gain[hi]-r.rms_gain[hi-1]);
            if (std::fabs(grain_amount - 1.0f) > 1e-6f) {
                cal_gain *= grain_amount;
            }
            float density_gain = 1.f;
            if (eng->render_version >= 7 && r.recipe_id == "pro400h_airy") {
                // D-min + 1, 48 um aperture. Do not extrapolate to thumbnail pitches.
                constexpr float gains[] = {1.85f, 1.93f, 1.97f, 2.11f};
                density_gain = gains[hi-1] + t * (gains[hi]-gains[hi-1]);
            }
            const float chroma = eng->render_version >= 7 && r.recipe_id == "cinestill800t_cinema"
                ? .60f : r.shadow_chroma;
            float px_area = static_cast<float>(pixel_size_um * pixel_size_um);

            // Preserve grain-free base density in tex_lam (FP32) while accumulating across 3 sublayers,
            // so k_grain_sublayer_accum always evaluates exact shadow-midtone & chroma-coupling envelopes!
            {
                id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
                [blit copyFromTexture:eng->tex_density_cache
                          sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                           sourceSize:MTLSizeMake(width, height, 1)
                            toTexture:eng->tex_lam
                     destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
                [blit endEncoding];
            }

            for (int k = 0; k < 3; ++k) {
                float areas[3], attenuation[3];
                double sig_ch[3];
                for (int c = 0; c < 3; ++c) {
                    float ls = r.is_bw ? 1.0f : layer_scale[c];
                    float rk = eff_r_um * sub_rmult[k] * ls;
                    areas[c] = static_cast<float>(M_PI * rk * rk);
                    float cr = cloud_base_um * sub_rmult[k] * ls;
                    sig_ch[c] = std::hypot(cr / pixel_size_um, subpx);
                    double l2 = 1.0;
                    auto kernel = cf::build_gaussian_kernel_1d(sig_ch[c], &l2);
                    if (eng->render_version >= 6) {
                        // Poisson Laplace transform for homogeneous coverage. Approximate
                        // slowly varying regions with the existing smoothed mean.
                        double q = areas[c] / px_area;
                        l2 = 0;
                        for (double x : kernel) for (double y : kernel)
                            l2 += -std::expm1(-q*x*y) / q;
                    }
                    attenuation[c] = static_cast<float>(l2);
                }

                GrainSublayerParams gp{};
                gp.width = width;
                gp.height = height;
                gp.tile_x0 = opt.tile_x0;
                gp.tile_y0 = opt.tile_y0;
                gp.sublayer_idx = static_cast<uint32_t>(k);
                gp.seed = opt.seed;
                gp.grain_flags = (eng->render_version >= 6 ? 4u : 0u) | (r.is_bw ? 1u : 0u) | (r.is_positive ? 2u : 0u);
                gp.pixel_area_um2 = px_area;
                gp.u_start = sub_ustart[k];
                gp.u_span = sub_uspan[k];
                gp.cap_weight = sub_capw[k];
                gp.cal_gain = cal_gain;
                gp.density_gain = density_gain;
                gp.d_min = simd_make_float4(d_min[0], d_min[1], d_min[2], 0.0f);
                gp.d_span = simd_make_float4(d_span[0], d_span[1], d_span[2], 1.0f);
                gp.grain_area_um2 = simd_make_float4(areas[0], areas[1], areas[2], 1.0f);
                gp.coverage_coeff = simd_make_float4(attenuation[0], attenuation[1], attenuation[2], chroma);

                // Sample germs from grain-free base (tex_lam) -> tex_tmp_b, tex_tmp_c
                {
                    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                    [enc setTexture:eng->tex_lam atIndex:0];
                    [enc setTexture:eng->tex_tmp_b atIndex:1];
                    [enc setTexture:eng->tex_tmp_c atIndex:2];
                    [enc setBytes:&gp length:sizeof(gp) atIndex:0];
                    dispatch_2d(enc, eng->pso_grain_sample, width, height);
                    [enc endEncoding];
                }
                // True depth-stratified per-channel dye-cloud blur: R (coarsest) > G > B (finest)!
                if (r.is_bw) {
                    eng->encode_separable_blur(cb, eng->tex_tmp_b, eng->tex_u_b, eng->tex_tmp_a, sig_ch[1], 0x7u, false);
                    eng->encode_separable_blur(cb, eng->tex_tmp_c, eng->tex_ic_b, eng->tex_tmp_a, sig_ch[1], 0x7u, false);
                } else {
                    // Blur R, G, B with each layer's own exact physical radius into tex_u_b and tex_ic_b
                    id<MTLTexture> cur_r = eng->tex_tmp_b;
                    id<MTLTexture> dst_r = eng->tex_u_b;
                    for (int c = 0; c < 3; ++c) {
                        eng->encode_separable_blur(cb, cur_r, dst_r, eng->tex_tmp_a, sig_ch[c], (1u << c), false);
                        if (c < 2) std::swap(cur_r, dst_r);
                    }
                    if (dst_r != eng->tex_u_b) {
                        // Ensure final 3-channel blurred result resides in tex_u_b
                        Blend3Params bp{width, height, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
                        id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                        [enc setTexture:dst_r atIndex:0];
                        [enc setTexture:dst_r atIndex:1];
                        [enc setTexture:eng->tex_u_b atIndex:2];
                        [enc setBytes:&bp length:sizeof(bp) atIndex:0];
                        dispatch_2d(enc, eng->pso_accum_w, width, height);
                        [enc endEncoding];
                    }
                    id<MTLTexture> cur_m = eng->tex_tmp_c;
                    id<MTLTexture> dst_m = eng->tex_ic_b;
                    for (int c = 0; c < 3; ++c) {
                        eng->encode_separable_blur(cb, cur_m, dst_m, eng->tex_tmp_a, sig_ch[c], (1u << c), false);
                        if (c < 2) std::swap(cur_m, dst_m);
                    }
                    if (dst_m != eng->tex_ic_b) {
                        Blend3Params bp{width, height, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
                        id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                        [enc setTexture:dst_m atIndex:0];
                        [enc setTexture:dst_m atIndex:1];
                        [enc setTexture:eng->tex_ic_b atIndex:2];
                        [enc setBytes:&bp length:sizeof(bp) atIndex:0];
                        dispatch_2d(enc, eng->pso_accum_w, width, height);
                        [enc endEncoding];
                    }
                }

                // Accumulate Boolean coverage delta: k=0 reads tex_lam -> tex_exp_a;
                // k=1 reads tex_exp_a -> tex_exp_b; k=2 reads tex_exp_b -> tex_density_cache!
                id<MTLTexture> acc_src = (k == 0) ? eng->tex_lam : ((k == 1) ? eng->tex_exp_a : eng->tex_exp_b);
                id<MTLTexture> acc_dst = (k == 0) ? eng->tex_exp_a : ((k == 1) ? eng->tex_exp_b : eng->tex_density_cache);
                {
                    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                    [enc setTexture:eng->tex_u_b atIndex:0];
                    [enc setTexture:eng->tex_ic_b atIndex:1];
                    [enc setTexture:acc_src atIndex:2];
                    [enc setTexture:acc_dst atIndex:3];
                    [enc setTexture:eng->tex_lam atIndex:4];
                    [enc setBytes:&gp length:sizeof(gp) atIndex:0];
                    auto pso = chroma != 1.0f ? eng->pso_grain_night : eng->pso_grain_accum;
                    dispatch_2d(enc, density_gain > 1.f ? eng->pso_grain_density : pso, width, height);
                    [enc endEncoding];
                }
            }

            if (r.is_bw && !r.chromogenic_bw) {
                CallierParams cp{width, height, 0.55f, 1.35f, 0.35f, 0.0f, 0.0f, 0.0f};
                id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
                [enc setTexture:eng->tex_density_cache atIndex:0];
                [enc setTexture:eng->tex_exp_a atIndex:1];
                [enc setBytes:&cp length:sizeof(cp) atIndex:0];
                dispatch_2d(enc, eng->pso_callier, width, height);
                [enc endEncoding];
                // Copy back via 1-tap identity accum (handles RGBA16F -> RGBA32F cleanly)
                Blend3Params bp{width, height, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
                id<MTLComputeCommandEncoder> enc2 = [cb computeCommandEncoder];
                [enc2 setTexture:eng->tex_exp_a atIndex:0];
                [enc2 setTexture:eng->tex_exp_a atIndex:1];
                [enc2 setTexture:eng->tex_density_cache atIndex:2];
                [enc2 setBytes:&bp length:sizeof(bp) atIndex:0];
                dispatch_2d(enc2, eng->pso_accum_w, width, height);
                [enc2 endEncoding];
            }
        }

        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted) return -5;
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (out_gpu_ms) *out_gpu_ms = ms;
        return 0;
    }
}

int cf_engine_develop_negative(
    CFEngineRef eng,
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    const CFDevelopOptions* opt_in,
    double* out_gpu_ms
) {
    return develop_region(nullptr, eng, rgba_linear, width, height, opt_in, out_gpu_ms);
}

int cf_engine_output_darkroom(
    CFEngineRef eng,
    const CFDarkroomOptions* opt_in,
    float* out_srgb_rgba,
    float* out_lin_rgba,
    double* out_gpu_ms
) {
    @autoreleasepool {
        if (!eng || !eng->recipe_loaded || !eng->tex_density_cache) return -1;
        uint32_t w = eng->cached_w;
        uint32_t h = eng->cached_h;
        CFDarkroomOptions opt{};
        if (opt_in) opt = *opt_in;

        const auto& r = eng->recipe;
        const bool portra_scan = opt.output_mode == CF_OUTPUT_SCAN_PORTRA_1 &&
            eng->render_version >= 6 && r.recipe_id == "portra400_documentary_statusm1";
        if (opt.output_mode == CF_OUTPUT_SCAN_PORTRA_1) opt.output_mode = CF_OUTPUT_SCANNER;
        int index = 0;
        if (opt.output_mode == CF_OUTPUT_SCAN_NARROW || opt.output_mode == CF_OUTPUT_SCAN_BROAD) {
            if (!r.is_bw && !r.is_positive && !r.cinema_print)
                index = opt.output_mode == CF_OUTPUT_SCAN_NARROW ? 1 : 2;
            opt.output_mode = CF_OUTPUT_SCANNER;
        }
        const auto& head = r.heads[index];
        const bool ra4 = opt.output_mode == CF_OUTPUT_RA4_GLOSSY || opt.output_mode == CF_OUTPUT_RA4_PEARL;
        const auto& pair = r.endura;
        const bool calibrated = pair.enabled && eng->render_version >= 3;
        const bool paired_print = calibrated && ra4;
        const bool paired_scan = calibrated && opt.output_mode == CF_OUTPUT_SCANNER;
        const float* balance = paired_scan ? pair.scan_balance : paired_print ? pair.print_balance : r.color_balance;
        float w_trim = opt.user_warmth;
        float cb[3] = {
            balance[0] + r.wb_printer_comp[0] + 0.032f * w_trim,
            balance[1] + r.wb_printer_comp[1] + 0.004f * w_trim,
            balance[2] + r.wb_printer_comp[2] - 0.036f * w_trim,
        };
        float eff_print_ev = r.print_exposure_ev + opt.print_exposure_ev;

        auto t0 = std::chrono::steady_clock::now();
        id<MTLCommandBuffer> cb_cmd = [eng->queue commandBuffer];

        const bool is_wide = eng->render_version >= 8;
        const bool cinema_projection = opt.output_mode == CF_OUTPUT_SCANNER && r.cinema_print;
        if (opt.output_mode == CF_OUTPUT_SCANNER && !cinema_projection) {
            Scanner81Params sp{};
            sp.width = w;
            sp.height = h;
            sp.scan_flags = (eng->render_version >= 6 ? 8u : 0u) | ((!r.is_positive && !r.is_bw) ? 1u : 0u)
                          | (r.is_bw ? 2u : 0u)
                          | (r.is_positive ? 4u : 0u)
                          | (is_wide ? 64u : 0u);
            if (portra_scan) sp.scan_flags |= 32u;
            // Transition the three untracked scanners to the neutral characteristic at
            // high exposure. The fitted Portra scanner has its own neutral tracking.
            if (eng->render_version >= 7) {
                sp.white_lead = 1.55f;
                if (r.recipe_id == "gold200_vintage") {
                    sp.white_start = index == 1 ? -.50f : 0.f; sp.white_end = 3.0f;
                } else if (r.recipe_id == "pro400h_airy") {
                    sp.white_start = -.55f; sp.white_end = 3.15f; sp.white_lead = 1.30f;
                } else if (r.recipe_id == "cinestill800t_cinema") {
                    sp.white_start = 0.f; sp.white_end = index == 0 ? 3.70f : 3.40f;
                }
            }
            sp.slide_gamma = r.slide_gamma;
            sp.eff_gamma = (paired_scan ? pair.scan_gamma : r.scanner_gamma) * r.lab_contrast;
            float scan_ev = eff_print_ev;
            float scan_cb[3] = {cb[0], cb[1], cb[2]};
            if (is_wide && !r.is_positive && !r.is_bw) {
                // v8 Optical Scanner Refinement: crisp analog midtone richness & clean head balance
                if (r.recipe_id == "portra400_documentary" || r.recipe_id == "portra400_documentary_statusm1") {
                    scan_cb[0] -= 0.011f;
                    scan_cb[2] += 0.008f;
                } else if (r.recipe_id == "pro400h_airy") {
                    scan_ev -= 0.16f;
                    scan_cb[0] += 0.008f;
                    scan_cb[2] -= 0.010f;
                } else if (r.recipe_id == "gold200_vintage") {
                    scan_cb[0] -= 0.008f;
                }
            }
            sp.exposure_log10 = scan_ev * 0.30102999566f;
            sp.highlight_rolloff = paired_scan ? pair.scan_rolloff : r.scanner_highlight_rolloff;
            sp.channel_shoulder = paired_scan ? pair.channel_shoulder : 0.0f;
            if (r.neutral_track) {
                sp.scan_flags |= 16u;
                for (int i = 0; i <= 96; ++i) {
                    const auto& a = head.scan_offsets[i];
                    sp.scan_offsets[i] = simd_make_float4(a[0],a[1],a[2],0.f);
                }
            }
            sp._pad = (out_lin_rgba != nullptr) ? 1.0f : 0.0f;
            sp.d_scan_mid = simd_make_float4(head.d_scan_mid[0], head.d_scan_mid[1], head.d_scan_mid[2], 0.0f);
            sp.color_balance = simd_make_float4(scan_cb[0], scan_cb[1], scan_cb[2], 0.0f);
            sp.veiling_flare = simd_make_float4(r.veiling_flare[0], r.veiling_flare[1], r.veiling_flare[2], 0.0f);
            sp.jac_inv_row0 = simd_make_float4(head.jac_inv[0][0], head.jac_inv[0][1], head.jac_inv[0][2], 0.0f);
            sp.jac_inv_row1 = simd_make_float4(head.jac_inv[1][0], head.jac_inv[1][1], head.jac_inv[1][2], 0.0f);
            sp.jac_inv_row2 = simd_make_float4(head.jac_inv[2][0], head.jac_inv[2][1], head.jac_inv[2][2], 0.0f);
            sp.mat_row0 = simd_make_float4(r.scanner_color_matrix[0][0], r.scanner_color_matrix[0][1], r.scanner_color_matrix[0][2], 0.0f);
            sp.mat_row1 = simd_make_float4(r.scanner_color_matrix[1][0], r.scanner_color_matrix[1][1], r.scanner_color_matrix[1][2], 0.0f);
            sp.mat_row2 = simd_make_float4(r.scanner_color_matrix[2][0], r.scanner_color_matrix[2][1], r.scanner_color_matrix[2][2], 0.0f);

            id<MTLComputeCommandEncoder> enc = [cb_cmd computeCommandEncoder];
            [enc setTexture:eng->tex_density_cache atIndex:0];
            [enc setTexture:eng->tex_out_srgb atIndex:1];
            [enc setTexture:eng->tex_out_lin atIndex:2];
            [enc setBuffer:eng->buf_film_dye_eff offset:0 atIndex:0];
            [enc setBuffer:eng->buf_film_base offset:0 atIndex:1];
            [enc setBuffer:eng->buf_scan_resp[index] offset:0 atIndex:2];
            [enc setBytes:&sp length:sizeof(sp) atIndex:3];
            dispatch_2d(enc, is_wide ? eng->pso_scanner_81_wide : eng->pso_scanner_81, w, h);
            [enc endEncoding];
        } else {
            const bool v8_color_neg_paper = is_wide && !r.is_positive && !r.is_bw && !cinema_projection;
            int p_idx = cinema_projection ? 3 : std::clamp(opt.output_mode - 1, 0, 2);
            if ((paired_print || (v8_color_neg_paper && ra4)) && eng->shared.papers.size() >= 6) {
                p_idx += 4; // Genuine Kodak Endura Glossy/Pearl optical curves for all v8 color neg prints
            }
            const auto& p = eng->shared.papers[p_idx];
            const auto& pg = eng->paper_gpu[p_idx];
            const auto& gains = r.paper_enlarger_gains[p_idx];
            const auto& xmid = r.paper_x_mid[p_idx];

            float paper_ev = (cinema_projection ? -eff_print_ev : eff_print_ev) + r.paper_exposure_offset_ev;
            float paper_cb[3] = {cb[0], cb[1], cb[2]};
            if (v8_color_neg_paper) {
                // v8 Neutral-Anchored Dichroic Enlarger Head:
                // Use the stock's net calibrated balance (color_balance + wb_printer_comp) so tungsten
                // stocks like CineStill 800T preserve their intended cool balance instead of uncancelled WB.
                const float stock_scale = paired_print ? 0.0f : 0.35f;
                for (int c = 0; c < 3; ++c) {
                    float net_stock = r.color_balance[c] + r.wb_printer_comp[c];
                    float stock_trim = std::clamp(net_stock * stock_scale, -0.025f, 0.025f);
                    paper_cb[c] = stock_trim;
                }
                // Subtle clean neutral cyan-green balance trim (-0.006 logE on R) keeps concrete, skies & shadows pure
                paper_cb[0] -= 0.006f;
                paper_cb[0] += 0.032f * w_trim;
                paper_cb[1] += 0.004f * w_trim;
                paper_cb[2] -= 0.036f * w_trim;
                // Negative print polarity: balanced open Endura placement without washing out shadows.
                paper_ev = opt.print_exposure_ev + (paired_print ? -0.14f : (-0.06f + 0.45f * r.print_exposure_ev));
            } else if (paired_print) {
                paper_ev = opt.print_exposure_ev;
            } else {
                for (int c = 0; c < 3; ++c) paper_cb[c] += r.paper_balance_offset[c];
            }
            float ev_mul = std::exp2(paper_ev);
            float n = p.refractive_index;
            float cos45 = std::sqrt(std::max(1.0f - 0.5f / (n * n), 1e-4f));

            PaperWC81Params pp{};
            pp.width = w;
            pp.height = h;
            pp.paper_flags = (eng->render_version >= 6 ? 8u : 0u) | (r.is_positive ? 1u : 0u) | (r.is_bw ? 2u : 0u) | (cinema_projection ? 4u : 0u) | (is_wide ? 16u : 0u);
            pp.n_curve = cf::N_CURVE;
            pp.n_bounce_lut = static_cast<uint32_t>(p.wc_bounce_lut.size());
            pp.log_e_min = p.log_exposure[0];
            pp.log_e_max = p.log_exposure[cf::N_CURVE - 1];
            if (paired_print) {
                pp.grade_mask = simd_make_float4(pair.print_grade[0], pair.print_grade[1],
                                                 pair.print_grade[2], pair.contrast_mask);
            }
            const float grade = (ra4 && eng->render_version >= 2) ? r.ra4_grade_scale : r.paper_grade_scale;
            if (v8_color_neg_paper) {
                // True photographic Endura optical grade (~1.20 glossy/pearl, equal across R/G/B)
                float base_g = ra4 ? (1.20f + 0.35f * (r.lab_contrast - 1.0f)) : 0.96f;
                pp.paper_grade = std::clamp(base_g, 0.90f, 1.30f);
                pp.enlarger_flare = std::min(std::max(r.enlarger_flare, 0.0020f), 0.0032f);
                pp._p1 = 0.0085f; // 0.85% physical pre-flash holds luminous sky & sunlit highlight gradation
            } else {
                pp.paper_grade = std::clamp(r.lab_contrast * (cinema_projection ? 1.0f : grade), 0.80f, 1.35f);
                pp.enlarger_flare = r.enlarger_flare;
                pp._p1 = 0.0f;
            }
            pp.r1_surface = p.r1_surface;
            pp.r2_internal = p.r2_internal;
            pp.scattering_ratio = p.scattering_ratio;
            pp.oblique_exp = (1.0f / cos45) + 1.0f;
            pp.wc_d_max = p.wc_d_max;
            pp._p0 = (out_lin_rgba != nullptr) ? 1.0f : 0.0f;
            if (r.is_positive) {
                // Ilfochrome / Cibachrome positive-to-positive dye-bleach reversal paper polarity
                float rev_slope = 0.63f;
                float inv_ev_mul = std::exp2(-paper_ev / rev_slope);
                pp.gain_cmy_ev = simd_make_float4(
                    gains[0] * inv_ev_mul * std::pow(10.0f, paper_cb[0] / rev_slope),
                    gains[1] * inv_ev_mul * std::pow(10.0f, paper_cb[1] / rev_slope),
                    gains[2] * inv_ev_mul * std::pow(10.0f, paper_cb[2] / rev_slope),
                    1.0f
                );
            } else {
                pp.gain_cmy_ev = simd_make_float4(
                    gains[0] * ev_mul * std::pow(10.0f, -paper_cb[0]),
                    gains[1] * ev_mul * std::pow(10.0f, -paper_cb[1]),
                    gains[2] * ev_mul * std::pow(10.0f, -paper_cb[2]),
                    1.0f
                );
            }
            // Midgray negative sets the optical flare reference on every tile.
            id<MTLBuffer> enl_buf = pg.buf_enl_psens;
            if (v8_color_neg_paper && eng->buf_v8_enl_psens) {
                // True 81-band spectral dichroic enlarger head trim (380-780 nm):
                // Paper's built-in RGB sensitivity ratio (gains) neutralizes the film's orange mask
                // without distorting the red paper passband, while the dichroic C/M/Y interference
                // filter pack spectrally applies stock color balance and user warmth trim BEFORE
                // wavelength integration (shifting min density to 0 so no neutral density is wasted).
                double cc[3] = {
                    static_cast<double>(paper_cb[0]),
                    static_cast<double>(paper_cb[1]),
                    static_cast<double>(paper_cb[2])
                };
                double cmin = std::min({cc[0], cc[1], cc[2]});
                for (int c = 0; c < 3; ++c) cc[c] -= cmin;
                auto* dst = static_cast<simd_float4*>(eng->buf_v8_enl_psens.contents);
                double d_mid[3]{};
                {
                    double t_zero = (0.0 - r.log_exposure[0]) /
                                    std::max<double>(r.log_exposure[cf::N_CURVE - 1] - r.log_exposure[0], 1e-9) *
                                    (cf::N_CURVE - 1);
                    int i0 = std::clamp(static_cast<int>(std::floor(t_zero)), 0, cf::N_CURVE - 2);
                    double f = std::clamp(t_zero - i0, 0.0, 1.0);
                    for (int c = 0; c < 3; ++c)
                        d_mid[c] = (1.0 - f) * r.density_curves[i0][c] + f * r.density_curves[i0 + 1][c];
                }
                double e_filt_mid[3] = {0.0, 0.0, 0.0};
                double e_base_mid[3] = {0.0, 0.0, 0.0};
                for (int w = 0; w < cf::N_WL; ++w) {
                    double wl = eng->shared.wavelengths_nm[w];
                    double bC = 0.5 * (1.0 + std::tanh((wl - 615.0) / 14.0));
                    double bM = 0.5 * (std::tanh((wl - 504.0) / 12.0) - std::tanh((wl - 578.0) / 12.0));
                    double bY = 0.5 * (1.0 - std::tanh((wl - 496.0) / 14.0));
                    double fd = cc[0] * bC + cc[1] * bM + cc[2] * bY;
                    double es_base = eng->shared.enlarger_3200k_spd[w];
                    double es_filt = es_base * std::pow(10.0, -fd);
                    dst[w] = simd_make_float4(static_cast<float>(es_filt * p.spectral_sensitivity[w][0]),
                                              static_cast<float>(es_filt * p.spectral_sensitivity[w][1]),
                                              static_cast<float>(es_filt * p.spectral_sensitivity[w][2]), 0.0f);
                    double sd = d_mid[0] * r.dye_density_eff[w][0] +
                                d_mid[1] * r.dye_density_eff[w][1] +
                                d_mid[2] * r.dye_density_eff[w][2] +
                                r.base_density[w];
                    double tm = std::pow(10.0, -std::max(sd, 0.0));
                    for (int c = 0; c < 3; ++c) {
                        e_base_mid[c] += tm * es_base * p.spectral_sensitivity[w][c];
                        e_filt_mid[c] += tm * es_filt * p.spectral_sensitivity[w][c];
                    }
                }
                // Preserve exact midgray luminance after shifting cc by cmin (achromatic timer compensation)
                double ratio_geom = std::cbrt(
                    (std::max(e_base_mid[0], 1e-12) / std::max(e_filt_mid[0], 1e-12)) *
                    (std::max(e_base_mid[1], 1e-12) / std::max(e_filt_mid[1], 1e-12)) *
                    (std::max(e_base_mid[2], 1e-12) / std::max(e_filt_mid[2], 1e-12))
                );
                // Re-apply subtle exact residual chromatic accuracy + uniform enlarger timer
                float g_base = static_cast<float>(ratio_geom * ev_mul);
                pp.gain_cmy_ev = simd_make_float4(gains[0] * g_base, gains[1] * g_base, gains[2] * g_base, 1.0f);
                pp.mean_e_raw = simd_make_float4(
                    static_cast<float>(e_filt_mid[0]),
                    static_cast<float>(e_filt_mid[1]),
                    static_cast<float>(e_filt_mid[2]), 0.0f);
                enl_buf = eng->buf_v8_enl_psens;
            } else {
                pp.mean_e_raw = simd_make_float4(std::pow(10.0f, xmid[0]) / std::max(gains[0], 1e-12f),
                                                 std::pow(10.0f, xmid[1]) / std::max(gains[1], 1e-12f),
                                                 std::pow(10.0f, xmid[2]) / std::max(gains[2], 1e-12f), 0.0f);
            }
            if (is_wide) {
                // Fuse sRGB->Rec.2020 with paper_xyz_to_srgb so the discrete 5nm viewing D65 whitepoint maps to exact (1,1,1) in Rec.2020.
                float m2020[3][3]{};
                for (int ri = 0; ri < 3; ++ri) {
                    for (int ci = 0; ci < 3; ++ci) {
                        m2020[ri][ci] =
                            eng->shared.srgb_to_rec2020[ri][0] * eng->shared.paper_xyz_to_srgb[0][ci] +
                            eng->shared.srgb_to_rec2020[ri][1] * eng->shared.paper_xyz_to_srgb[1][ci] +
                            eng->shared.srgb_to_rec2020[ri][2] * eng->shared.paper_xyz_to_srgb[2][ci];
                    }
                }
                pp.xyz_to_srgb_r0 = simd_make_float4(m2020[0][0], m2020[0][1], m2020[0][2], 0.0f);
                pp.xyz_to_srgb_r1 = simd_make_float4(m2020[1][0], m2020[1][1], m2020[1][2], 0.0f);
                pp.xyz_to_srgb_r2 = simd_make_float4(m2020[2][0], m2020[2][1], m2020[2][2], 0.0f);
            } else {
                pp.xyz_to_srgb_r0 = simd_make_float4(eng->shared.paper_xyz_to_srgb[0][0], eng->shared.paper_xyz_to_srgb[0][1], eng->shared.paper_xyz_to_srgb[0][2], 0.0f);
                pp.xyz_to_srgb_r1 = simd_make_float4(eng->shared.paper_xyz_to_srgb[1][0], eng->shared.paper_xyz_to_srgb[1][1], eng->shared.paper_xyz_to_srgb[1][2], 0.0f);
                pp.xyz_to_srgb_r2 = simd_make_float4(eng->shared.paper_xyz_to_srgb[2][0], eng->shared.paper_xyz_to_srgb[2][1], eng->shared.paper_xyz_to_srgb[2][2], 0.0f);
            }
            pp.paper_x_mid = simd_make_float4(xmid[0], xmid[1], xmid[2], 0.0f);

            id<MTLComputeCommandEncoder> enc = [cb_cmd computeCommandEncoder];
            [enc setTexture:eng->tex_density_cache atIndex:0];
            [enc setTexture:eng->tex_out_srgb atIndex:1];
            [enc setTexture:eng->tex_out_lin atIndex:2];
            [enc setBuffer:eng->buf_film_dye_eff offset:0 atIndex:0];
            [enc setBuffer:eng->buf_film_base offset:0 atIndex:1];
            [enc setBuffer:enl_buf offset:0 atIndex:2];
            [enc setBuffer:pg.buf_dye_rg offset:0 atIndex:3];
            [enc setBuffer:pg.buf_curves offset:0 atIndex:4];
            [enc setBuffer:pg.buf_bounce offset:0 atIndex:5];
            [enc setBuffer:pg.buf_view_cmf offset:0 atIndex:6];
            [enc setBytes:&pp length:sizeof(pp) atIndex:7];
            id<MTLComputePipelineState> paper_pso = paired_print
                ? (is_wide ? eng->pso_endura_wide : eng->pso_endura)
                : (is_wide ? eng->pso_paper_wc_81_wide : eng->pso_paper_wc_81);
            dispatch_2d(enc, paper_pso, w, h);
            [enc endEncoding];
        }

        [cb_cmd commit];
        [cb_cmd waitUntilCompleted];
        eng->cached_out_is_wide = is_wide;
        eng->has_graded = false;
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (out_gpu_ms) *out_gpu_ms = ms;

        if (out_srgb_rgba) {
            [eng->tex_out_srgb getBytes:out_srgb_rgba
                            bytesPerRow:w * 4 * sizeof(float)
                             fromRegion:MTLRegionMake2D(0, 0, w, h)
                            mipmapLevel:0];
        }
        if (out_lin_rgba) {
            [eng->tex_out_lin getBytes:out_lin_rgba
                           bytesPerRow:w * 4 * sizeof(float)
                            fromRegion:MTLRegionMake2D(0, 0, w, h)
                           mipmapLevel:0];
        }
        return 0;
    }
}

int cf_engine_read_cached_density(CFEngineRef eng, float* out_density_rgba) {
    @autoreleasepool {
        if (!eng || !eng->tex_density_cache || !out_density_rgba) return -1;
        [eng->tex_density_cache getBytes:out_density_rgba
                             bytesPerRow:eng->cached_w * 4 * sizeof(float)
                              fromRegion:MTLRegionMake2D(0, 0, eng->cached_w, eng->cached_h)
                             mipmapLevel:0];
        return 0;
    }
}

void cf_grading_init_default(CFGradingOptions* opt) {
    if (!opt) return;
    std::memset(opt, 0, sizeof(CFGradingOptions));
    opt->enabled = 0;
    opt->curve_enabled = 0;
    opt->vignette_feather = 0.55f;
    for (int i = 0; i < 256; ++i) {
        float v = static_cast<float>(i) / 255.0f;
        opt->curve_luma[i] = v;
        opt->curve_r[i] = v;
        opt->curve_g[i] = v;
        opt->curve_b[i] = v;
        opt->light_lut[i] = v;
    }
}

static void encode_histogram_pass(
    CFMetalEngine* eng,
    id<MTLCommandBuffer> cb,
    id<MTLTexture> src_tex,
    uint32_t w,
    uint32_t h
) {
    std::memset(eng->buf_histogram.contents, 0, 1026 * sizeof(uint32_t));
    HistogramParams hp{w, h};
    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
    [enc setComputePipelineState:eng->pso_histogram_256];
    [enc setTexture:src_tex atIndex:0];
    [enc setBuffer:eng->buf_histogram offset:0 atIndex:0];
    [enc setBytes:&hp length:sizeof(hp) atIndex:1];
    MTLSize tg = MTLSizeMake(16, 16, 1);
    MTLSize groups = MTLSizeMake((w + 15) / 16, (h + 15) / 16, 1);
    [enc dispatchThreadgroups:groups threadsPerThreadgroup:tg];
    [enc endEncoding];
}

static void read_histogram_buffer(CFMetalEngine* eng, uint32_t w, uint32_t h, CFHistogramData* out_hist) {
    const uint32_t* raw = static_cast<const uint32_t*>(eng->buf_histogram.contents);
    std::memcpy(out_hist->r,    raw + 0,   256 * sizeof(uint32_t));
    std::memcpy(out_hist->g,    raw + 256, 256 * sizeof(uint32_t));
    std::memcpy(out_hist->b,    raw + 512, 256 * sizeof(uint32_t));
    std::memcpy(out_hist->luma, raw + 768, 256 * sizeof(uint32_t));
    uint32_t total = w * h;
    out_hist->total_pixels = total;
    out_hist->shadow_clip_pct = total > 0 ? (100.0f * static_cast<float>(raw[1024]) / static_cast<float>(total)) : 0.0f;
    out_hist->highlight_clip_pct = total > 0 ? (100.0f * static_cast<float>(raw[1025]) / static_cast<float>(total)) : 0.0f;
}

static int apply_grading_internal(
    CFEngineRef eng,
    const CFGradingOptions* opt_in,
    id<MTLTexture> mist_field,
    float* out_srgb_rgba,
    CFHistogramData* out_hist,
    double* out_gpu_ms
) {
    @autoreleasepool {
        if (!eng || !eng->tex_out_srgb || !eng->tex_graded_srgb) return -1;
        uint32_t w = eng->cached_w;
        uint32_t h = eng->cached_h;
        CFGradingOptions opt{};
        if (opt_in) {
            opt = *opt_in;
        } else {
            cf_grading_init_default(&opt);
        }

        auto t0 = std::chrono::steady_clock::now();
        id<MTLCommandBuffer> cb = [eng->queue commandBuffer];
        id<MTLTexture> final_tex = eng->tex_out_srgb;

        if (opt.enabled) {
            const bool is_wide = eng->cached_out_is_wide;
            PostGradingParams gp{};
            gp.width = w;
            gp.height = h;
            gp.tile_x0 = opt.tile_x0;
            gp.tile_y0 = opt.tile_y0;
            gp.full_width = opt.full_width > 0 ? opt.full_width : w;
            gp.full_height = opt.full_height > 0 ? opt.full_height : h;
            gp.curve_enabled = opt.curve_enabled ? 1u : 0u;
            gp.perceptual = (eng->render_version >= 6 ? 1u : 0u) | (is_wide ? 2u : 0u);
            gp.tools = opt.tools;
            gp.temp = opt.temp;
            gp.tint = opt.tint;
            gp.exposure_ev = opt.exposure_ev;
            gp.contrast = opt.contrast;
            gp.highlights = opt.highlights;
            gp.shadows = opt.shadows;
            gp.whites = opt.whites;
            gp.blacks = opt.blacks;
            gp.vibrance = opt.vibrance;
            gp.saturation = opt.saturation;
            gp.vignette_amount = opt.vignette_amount;
            gp.vignette_feather = (opt.vignette_feather > 0.01f) ? opt.vignette_feather : 0.55f;
            gp.wheel_shadows = simd_make_float4(opt.wheel_shadows[0], opt.wheel_shadows[1], opt.wheel_shadows[2], 0.0f);
            gp.wheel_midtones = simd_make_float4(opt.wheel_midtones[0], opt.wheel_midtones[1], opt.wheel_midtones[2], 0.0f);
            gp.wheel_highlights = simd_make_float4(opt.wheel_highlights[0], opt.wheel_highlights[1], opt.wheel_highlights[2], 0.0f);
            gp.hsl_hue_0 = simd_make_float4(opt.hsl_hue[0], opt.hsl_hue[1], opt.hsl_hue[2], opt.hsl_hue[3]);
            gp.hsl_hue_1 = simd_make_float4(opt.hsl_hue[4], opt.hsl_hue[5], opt.hsl_hue[6], opt.hsl_hue[7]);
            gp.hsl_sat_0 = simd_make_float4(opt.hsl_sat[0], opt.hsl_sat[1], opt.hsl_sat[2], opt.hsl_sat[3]);
            gp.hsl_sat_1 = simd_make_float4(opt.hsl_sat[4], opt.hsl_sat[5], opt.hsl_sat[6], opt.hsl_sat[7]);
            gp.hsl_lum_0 = simd_make_float4(opt.hsl_lum[0], opt.hsl_lum[1], opt.hsl_lum[2], opt.hsl_lum[3]);
            gp.hsl_lum_1 = simd_make_float4(opt.hsl_lum[4], opt.hsl_lum[5], opt.hsl_lum[6], opt.hsl_lum[7]);

            float* lut_dst = static_cast<float*>(eng->buf_curve_luts.contents);
            std::memcpy(lut_dst + 0,   opt.curve_luma, 256 * sizeof(float));
            std::memcpy(lut_dst + 256, opt.curve_r,    256 * sizeof(float));
            std::memcpy(lut_dst + 512, opt.curve_g,    256 * sizeof(float));
            std::memcpy(lut_dst + 768, opt.curve_b,    256 * sizeof(float));
            std::memcpy(lut_dst + 1024, opt.light_lut, 256 * sizeof(float));

            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setTexture:eng->tex_out_srgb atIndex:0];
            [enc setTexture:eng->tex_graded_srgb atIndex:1];
            auto masks=opt.masks;
            gp.mask_count=masks ? masks->count : 0;
            for(int i=2;i<=4;++i) [enc setBuffer:eng->buf_curve_luts offset:0 atIndex:i];
            if (gp.mask_count) {
                if (!eng->upload_reusable_buffer(eng->buf_mask_layers, eng->mask_layers_len,
                                                 masks->layers, gp.mask_count * sizeof(CFMask))) {
                    [enc endEncoding]; return -5;
                }
                [enc setBuffer:eng->buf_mask_layers offset:0 atIndex:2];
                if (masks->segment_count) {
                    if (!eng->upload_reusable_buffer(eng->buf_mask_segments, eng->mask_segments_len,
                                                     masks->segments, masks->segment_count * sizeof(CFSegment))) {
                        [enc endEncoding]; return -5;
                    }
                    [enc setBuffer:eng->buf_mask_segments offset:0 atIndex:3];
                }
                if (masks->grid_count) {
                    if (!eng->upload_reusable_buffer(eng->buf_mask_grid, eng->mask_grid_len,
                                                     masks->grid, masks->grid_count * sizeof(uint32_t))) {
                        [enc endEncoding]; return -5;
                    }
                    [enc setBuffer:eng->buf_mask_grid offset:0 atIndex:4];
                }
            }
            [enc setBytes:&gp length:sizeof(gp) atIndex:0];
            [enc setBuffer:eng->buf_curve_luts offset:0 atIndex:1];
            dispatch_2d(enc, is_wide ? eng->pso_post_grading_wide : eng->pso_post_grading, w, h);
            [enc endEncoding];

            // Optional Stage C2: Optical Black Pro-Mist / Bloom highlight diffusion
            if (opt.tools.mist_amount > 1e-4f && opt.tools.diagnostic == 0.0f) {
                if (mist_field != nil) {
                    MistFieldParams mfp{};
                    mfp.width = w;
                    mfp.height = h;
                    mfp.tile_x0 = gp.tile_x0;
                    mfp.tile_y0 = gp.tile_y0;
                    mfp.full_width = gp.full_width;
                    mfp.full_height = gp.full_height;
                    mfp.amount = std::clamp(opt.tools.mist_amount, 0.0f, 1.0f);
                    mfp.warmth = std::clamp(opt.tools.mist_warmth, -1.0f, 1.0f);
                    mfp.is_wide = is_wide ? 1u : 0u;

                    id<MTLComputeCommandEncoder> cenc = [cb computeCommandEncoder];
                    [cenc setTexture:eng->tex_graded_srgb atIndex:0];
                    [cenc setTexture:mist_field atIndex:1];
                    [cenc setTexture:eng->tex_tmp_c atIndex:2];
                    [cenc setBytes:&mfp length:sizeof(mfp) atIndex:0];
                    dispatch_2d(cenc, eng->pso_mist_composite_field, w, h);
                    [cenc endEncoding];
                } else {
                    MistParams mp{};
                    mp.width = w;
                    mp.height = h;
                    mp.amount = std::clamp(opt.tools.mist_amount, 0.0f, 1.0f);
                    mp.threshold = std::clamp(opt.tools.mist_threshold, 0.0f, 1.0f);
                    mp.warmth = std::clamp(opt.tools.mist_warmth, -1.0f, 1.0f);
                    mp.is_wide = is_wide ? 1u : 0u;

                    id<MTLComputeCommandEncoder> menc = [cb computeCommandEncoder];
                    [menc setTexture:eng->tex_graded_srgb atIndex:0];
                    [menc setTexture:eng->tex_tmp_a atIndex:1];
                    [menc setBytes:&mp length:sizeof(mp) atIndex:0];
                    dispatch_2d(menc, eng->pso_mist_extract, w, h);
                    [menc endEncoding];

                    const double long_edge = static_cast<double>(std::max(gp.full_width, gp.full_height));
                    const float r_norm = std::clamp(opt.tools.mist_radius, 0.0f, 1.0f);
                    double sigma_px = long_edge * (0.0055 + 0.0165 * r_norm);
                    if (w < gp.full_width || h < gp.full_height) {
                        sigma_px = std::min(sigma_px, 48.0);
                    }
                    eng->encode_separable_blur(cb, eng->tex_tmp_a, eng->tex_tmp_b, eng->tex_tmp_c, sigma_px);

                    id<MTLComputeCommandEncoder> cenc = [cb computeCommandEncoder];
                    [cenc setTexture:eng->tex_graded_srgb atIndex:0];
                    [cenc setTexture:eng->tex_tmp_b atIndex:1];
                    [cenc setTexture:eng->tex_tmp_c atIndex:2];
                    [cenc setBytes:&mp length:sizeof(mp) atIndex:0];
                    dispatch_2d(cenc, eng->pso_mist_composite, w, h);
                    [cenc endEncoding];
                }

                id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
                [blit copyFromTexture:eng->tex_tmp_c
                          sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                           sourceSize:MTLSizeMake(w, h, 1)
                            toTexture:eng->tex_graded_srgb
                     destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
                [blit endEncoding];
            }

            final_tex = eng->tex_graded_srgb;
            eng->cached_graded_is_wide = is_wide;
            eng->has_graded = true;
        } else {
            eng->has_graded = false;
        }

        if (out_hist) {
            encode_histogram_pass(eng, cb, final_tex, w, h);
        }

        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted) return -5;
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (out_gpu_ms) *out_gpu_ms = ms;

        if (out_hist) {
            read_histogram_buffer(eng, w, h, out_hist);
        }
        if (out_srgb_rgba) {
            [final_tex getBytes:out_srgb_rgba
                    bytesPerRow:w * 4 * sizeof(float)
                     fromRegion:MTLRegionMake2D(0, 0, w, h)
                    mipmapLevel:0];
        }
        return 0;
    }
}

int cf_engine_apply_grading(
    CFEngineRef eng,
    const CFGradingOptions* opt_in,
    float* out_srgb_rgba,
    CFHistogramData* out_hist,
    double* out_gpu_ms
) {
    return apply_grading_internal(eng, opt_in, nil, out_srgb_rgba, out_hist, out_gpu_ms);
}

int cf_engine_compute_histogram(
    CFEngineRef eng,
    int use_graded,
    CFHistogramData* out_hist,
    double* out_gpu_ms
) {
    @autoreleasepool {
        if (!eng || !out_hist || !eng->tex_out_srgb) return -1;
        id<MTLTexture> src = (use_graded && eng->tex_graded_srgb) ? eng->tex_graded_srgb : eng->tex_out_srgb;
        uint32_t w = eng->cached_w;
        uint32_t h = eng->cached_h;
        auto t0 = std::chrono::steady_clock::now();
        id<MTLCommandBuffer> cb = [eng->queue commandBuffer];
        encode_histogram_pass(eng, cb, src, w, h);
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted) return -5;
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (out_gpu_ms) *out_gpu_ms = ms;
        read_histogram_buffer(eng, w, h, out_hist);
        return 0;
    }
}

int cf_engine_prepare_original(CFEngineRef eng, const float* rgba, uint32_t width, uint32_t height,
                               int raw, float base_ev, double* out_ms) {
    @autoreleasepool {
        if (!eng || !rgba || !width || !height) return -1;
        if (!eng->ensure_textures(width,height) || !eng->tex_in_rgb || !eng->tex_out_srgb) return -2;
        const bool is_wide = eng->render_version >= 8;
        auto start=std::chrono::steady_clock::now();
        float gain=raw ? std::exp2(std::clamp(base_ev*.65f,0.f,1.6f)) : 0.f;
        [eng->tex_in_rgb replaceRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0
                            withBytes:rgba bytesPerRow:size_t(width)*4*sizeof(float)];
        id<MTLCommandBuffer> cb=[eng->queue commandBuffer];
        id<MTLComputeCommandEncoder> enc=[cb computeCommandEncoder];
        [enc setTexture:eng->tex_in_rgb atIndex:0];
        [enc setTexture:eng->tex_out_srgb atIndex:1];
        [enc setBytes:&gain length:sizeof(gain) atIndex:0];
        dispatch_2d(enc, is_wide ? eng->pso_original_wide : eng->pso_original, width, height);
        [enc endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status == MTLCommandBufferStatusCompleted) {
            eng->cached_out_is_wide = is_wide;
            eng->has_graded = false;
        }
        if (out_ms) *out_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        return cb.status==MTLCommandBufferStatusCompleted ? 0 : -5;
    }
}

static int run_output_transform(
    CFEngineRef eng,
    int use_graded,
    CFColorSpace target_space,
    CFSoftProofMode soft_proof,
    id<MTLTexture> dst_tex,
    CFHistogramData* out_hist,
    double* out_gpu_ms
) {
    if (!eng || !eng->tex_out_srgb || !dst_tex) return -1;
    uint32_t w = eng->cached_w;
    uint32_t h = eng->cached_h;
    if (w == 0 || h == 0 || dst_tex.width != w || dst_tex.height != h) return -2;
    if ((dst_tex.usage & MTLTextureUsageShaderWrite) == 0) return -3;
    if (static_cast<int>(target_space) < CF_COLOR_SPACE_SRGB ||
        static_cast<int>(target_space) > CF_COLOR_SPACE_EXTENDED_LINEAR_P3) return -4;
    if (static_cast<int>(soft_proof) < CF_SOFT_PROOF_NONE ||
        static_cast<int>(soft_proof) > CF_SOFT_PROOF_PROPHOTO_RGB) return -4;

    bool actually_graded = (use_graded != 0) && eng->has_graded && (eng->tex_graded_srgb != nil);
    id<MTLTexture> src_tex = actually_graded ? eng->tex_graded_srgb : eng->tex_out_srgb;
    bool src_is_wide = actually_graded ? eng->cached_graded_is_wide : eng->cached_out_is_wide;

    OutputTransformParams otp{};
    otp.width = w;
    otp.height = h;
    otp.src_is_wide = src_is_wide ? 1u : 0u;
    otp.target_space = static_cast<uint32_t>(target_space);
    otp.soft_proof = static_cast<uint32_t>(soft_proof);

    auto t0 = std::chrono::steady_clock::now();
    id<MTLCommandBuffer> cb = [eng->queue commandBuffer];
    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
    [enc setTexture:src_tex atIndex:0];
    [enc setTexture:dst_tex atIndex:1];
    [enc setBytes:&otp length:sizeof(otp) atIndex:0];
    dispatch_2d(enc, eng->pso_output_transform, w, h);
    [enc endEncoding];
    if (out_hist) {
        encode_histogram_pass(eng, cb, dst_tex, w, h);
    }
    [cb commit];
    [cb waitUntilCompleted];
    if (out_gpu_ms) {
        *out_gpu_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    if (cb.status != MTLCommandBufferStatusCompleted) return -5;
    if (out_hist) {
        read_histogram_buffer(eng, w, h, out_hist);
    }
    return 0;
}

int cf_engine_output_transform_hist(
    CFEngineRef eng,
    int use_graded,
    CFColorSpace target_space,
    CFSoftProofMode soft_proof,
    float* out_rgba,
    CFHistogramData* out_hist,
    double* out_gpu_ms
) {
    @autoreleasepool {
        if (!eng || !eng->tex_out_srgb) return -1;
        uint32_t w = eng->cached_w;
        uint32_t h = eng->cached_h;
        if (!eng->ensure_display_texture(w, h)) return -2;
        int rc = run_output_transform(eng, use_graded, target_space, soft_proof, eng->tex_out_display, out_hist, out_gpu_ms);
        if (rc != 0) return rc;
        if (out_rgba) {
            [eng->tex_out_display getBytes:out_rgba
                               bytesPerRow:static_cast<size_t>(w) * 4 * sizeof(float)
                                fromRegion:MTLRegionMake2D(0, 0, w, h)
                               mipmapLevel:0];
        }
        return 0;
    }
}

int cf_engine_output_transform(
    CFEngineRef eng,
    int use_graded,
    CFColorSpace target_space,
    CFSoftProofMode soft_proof,
    float* out_rgba,
    double* out_gpu_ms
) {
    return cf_engine_output_transform_hist(eng, use_graded, target_space, soft_proof, out_rgba, nullptr, out_gpu_ms);
}

void* cf_engine_metal_device(CFEngineRef eng) {
    return eng ? (__bridge void*)eng->device : nullptr;
}

int cf_engine_copy_output_texture(
    CFEngineRef eng,
    int use_graded,
    CFColorSpace target_space,
    CFSoftProofMode soft_proof,
    void* dst_mtl_texture,
    double* out_gpu_ms
) {
    @autoreleasepool {
        if (!eng || !dst_mtl_texture) return -1;
        id<MTLTexture> dst = (__bridge id<MTLTexture>)dst_mtl_texture;
        return run_output_transform(eng, use_graded, target_space, soft_proof, dst, nullptr, out_gpu_ms);
    }
}

enum class TileSource { Film, OriginalRGB, OriginalRAW };

static int render_tiles(
    CFEngineRef eng,
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    uint32_t tile_size,
    const CFDevelopOptions* dev_opt_in,
    const CFDarkroomOptions* dark_opt_in,
    const CFGradingOptions* grade_opt_in,
    void* output, int bits,
    double* out_total_ms, TileSource source=TileSource::Film,
    CFColorSpace target_space=CF_COLOR_SPACE_SRGB
) {
    @autoreleasepool {
        const bool film=source==TileSource::Film;
        if (!eng || (film && !eng->recipe_loaded) || !rgba_linear || !output || !width || !height) return -1;
        const bool grade = grade_opt_in && grade_opt_in->enabled;
        const bool need_transform = (eng->render_version >= 8) || (target_space != CF_COLOR_SPACE_SRGB);
        if (tile_size < 256) tile_size = 1536;
        const bool multi_tile = (width > tile_size || height > tile_size);
        const bool use_mist_field = multi_tile && grade && grade_opt_in->tools.mist_amount > 1e-4f && grade_opt_in->tools.diagnostic == 0.0f;
        uint32_t halo = (grade && !use_mist_field && grade_opt_in->tools.mist_amount > 1e-4f) ? 160 : 96;

        auto t0 = std::chrono::steady_clock::now();
        CFDevelopOptions base_dev = dev_opt_in ? *dev_opt_in : CFDevelopOptions{};
        if (base_dev.format_width_mm <= 0.0f) base_dev.format_width_mm = 36.0f;
        if (base_dev.crop_fraction <= 0.0f) base_dev.crop_fraction = 1.0f;
        base_dev.full_width = width;
        base_dev.full_height = height;
        ScatterField field;
        if (film && eng->render_version >= 6) {
            double pitch = double(base_dev.format_width_mm) * base_dev.crop_fraction * 1000.0 / std::max(width, height);
            if (!prepare_field(eng, rgba_linear, width, height, base_dev, pitch, field)) return -4;
        }

        // Precompute a resolution-independent full-frame Black Pro-Mist bloom field (~1024px)
        // so 45MP/100MP tiled exports match preview glow radius with zero tile seams or 48px clamp.
        id<MTLTexture> mist_field_tex = nil;
        if (use_mist_field) {
            const uint32_t max_dim = std::max(width, height);
            const double scale = std::min(1.0, 1024.0 / double(max_dim));
            const uint32_t mw = std::max<uint32_t>(16u, static_cast<uint32_t>(std::lround(width * scale)));
            const uint32_t mh = std::max<uint32_t>(16u, static_cast<uint32_t>(std::lround(height * scale)));
            std::vector<float> small_in(size_t(mw) * mh * 4, 0.0f);
            const double sx_step = double(width) / double(mw);
            const double sy_step = double(height) / double(mh);
            for (uint32_t y = 0; y < mh; ++y) {
                uint32_t y0_b = std::min<uint32_t>(uint32_t(y * sy_step), height - 1);
                uint32_t y1_b = std::max<uint32_t>(y0_b + 1, std::min<uint32_t>(uint32_t((y + 1) * sy_step), height));
                for (uint32_t x = 0; x < mw; ++x) {
                    uint32_t x0_b = std::min<uint32_t>(uint32_t(x * sx_step), width - 1);
                    uint32_t x1_b = std::max<uint32_t>(x0_b + 1, std::min<uint32_t>(uint32_t((x + 1) * sx_step), width));
                    double sr = 0.0, sg = 0.0, sb = 0.0;
                    uint32_t cnt = 0;
                    uint32_t dy_s = std::max<uint32_t>(1u, (y1_b - y0_b) / 3u);
                    uint32_t dx_s = std::max<uint32_t>(1u, (x1_b - x0_b) / 3u);
                    for (uint32_t yy = y0_b; yy < y1_b; yy += dy_s) {
                        const float* rowp = rgba_linear + size_t(yy) * width * 4;
                        for (uint32_t xx = x0_b; xx < x1_b; xx += dx_s) {
                            const float* p = rowp + size_t(xx) * 4;
                            sr += p[0]; sg += p[1]; sb += p[2]; ++cnt;
                        }
                    }
                    float inv = cnt ? float(1.0 / double(cnt)) : 1.0f;
                    float* dp = small_in.data() + (size_t(y) * mw + x) * 4;
                    dp[0] = float(sr) * inv; dp[1] = float(sg) * inv; dp[2] = float(sb) * inv; dp[3] = 1.0f;
                }
            }
            CFDevelopOptions mdev = base_dev;
            mdev.enable_grain = 0;
            mdev.tile_x0 = 0; mdev.tile_y0 = 0;
            mdev.full_width = mw; mdev.full_height = mh;
            CFGradingOptions mg = *grade_opt_in;
            mg.tile_x0 = 0; mg.tile_y0 = 0;
            mg.full_width = mw; mg.full_height = mh;
            mg.tools.mist_amount = 0.0f;
            int mrc = 0;
            if (film) {
                mrc = develop_region(nullptr, eng, small_in.data(), mw, mh, &mdev, nullptr);
                if (mrc == 0) mrc = cf_engine_output_darkroom(eng, dark_opt_in, nullptr, nullptr, nullptr);
            } else {
                mrc = cf_engine_prepare_original(eng, small_in.data(), mw, mh, source == TileSource::OriginalRAW, mdev.base_exposure_ev, nullptr);
            }
            if (mrc == 0) mrc = apply_grading_internal(eng, &mg, nil, nullptr, nullptr, nullptr);
            if (mrc == 0) {
                id<MTLTexture> fieldTex = make_tex2d(eng->device, mw, mh, MTLPixelFormatRGBA16Float);
                if (fieldTex) {
                    id<MTLCommandBuffer> mcb = [eng->queue commandBuffer];
                    MistParams mp{};
                    mp.width = mw;
                    mp.height = mh;
                    mp.amount = std::clamp(grade_opt_in->tools.mist_amount, 0.0f, 1.0f);
                    mp.threshold = std::clamp(grade_opt_in->tools.mist_threshold, 0.0f, 1.0f);
                    mp.warmth = std::clamp(grade_opt_in->tools.mist_warmth, -1.0f, 1.0f);
                    mp.is_wide = eng->cached_graded_is_wide ? 1u : 0u;
                    id<MTLComputeCommandEncoder> menc = [mcb computeCommandEncoder];
                    [menc setTexture:eng->tex_graded_srgb atIndex:0];
                    [menc setTexture:eng->tex_tmp_a atIndex:1];
                    [menc setBytes:&mp length:sizeof(mp) atIndex:0];
                    dispatch_2d(menc, eng->pso_mist_extract, mw, mh);
                    [menc endEncoding];
                    const double m_long = static_cast<double>(std::max(mw, mh));
                    const float r_norm = std::clamp(grade_opt_in->tools.mist_radius, 0.0f, 1.0f);
                    const double sigma_mist = m_long * (0.0055 + 0.0165 * r_norm);
                    eng->encode_separable_blur(mcb, eng->tex_tmp_a, fieldTex, eng->tex_tmp_c, sigma_mist);
                    [mcb commit];
                    [mcb waitUntilCompleted];
                    if (mcb.status == MTLCommandBufferStatusCompleted) {
                        mist_field_tex = fieldTex;
                    }
                }
            }
        }

        uint32_t max_tw = std::min(width, tile_size + 2 * halo);
        uint32_t max_th = std::min(height, tile_size + 2 * halo);
        std::vector<float> tile_in(static_cast<size_t>(max_tw) * max_th * 4);
        std::vector<float> tile_out(static_cast<size_t>(max_tw) * max_th * 4);

        for (uint32_t y0 = 0; y0 < height; y0 += tile_size) {
            uint32_t y1 = std::min(y0 + tile_size, height);
            uint32_t py0 = (y0 > halo) ? (y0 - halo) : 0;
            uint32_t py1 = std::min(y1 + halo, height);
            uint32_t th = py1 - py0;

            for (uint32_t x0 = 0; x0 < width; x0 += tile_size) {
                uint32_t x1 = std::min(x0 + tile_size, width);
                uint32_t px0 = (x0 > halo) ? (x0 - halo) : 0;
                uint32_t px1 = std::min(x1 + halo, width);
                uint32_t tw = px1 - px0;

                for (uint32_t r = 0; r < th; ++r) {
                    const float* src_row = rgba_linear + (static_cast<size_t>(py0 + r) * width + px0) * 4;
                    float* dst_row = tile_in.data() + static_cast<size_t>(r) * tw * 4;
                    std::memcpy(dst_row, src_row, tw * 4 * sizeof(float));
                }

                CFDevelopOptions topt = base_dev;
                topt.tile_x0 = px0;
                topt.tile_y0 = py0;
                CFGradingOptions gopt = grade ? *grade_opt_in : CFGradingOptions{};
                gopt.tile_x0 = px0;
                gopt.tile_y0 = py0;
                gopt.full_width = width;
                gopt.full_height = height;

                if (film) {
                    if (develop_region(field.light ? &field : nullptr, eng, tile_in.data(), tw, th, &topt, nullptr) != 0) return -2;
                    if (cf_engine_output_darkroom(eng, dark_opt_in, (grade || need_transform) ? nullptr : tile_out.data(), nullptr, nullptr) != 0) return -3;
                } else if (cf_engine_prepare_original(eng,tile_in.data(),tw,th,source==TileSource::OriginalRAW,
                                                       topt.base_exposure_ev,nullptr)!=0) return -2;
                if (need_transform) {
                    if (grade && apply_grading_internal(eng, &gopt, mist_field_tex, nullptr, nullptr, nullptr) != 0) return -4;
                    if (cf_engine_output_transform(eng, grade ? 1 : 0, target_space, CF_SOFT_PROOF_NONE, tile_out.data(), nullptr) != 0) return -4;
                } else if ((grade || !film) && apply_grading_internal(eng, &gopt, mist_field_tex, tile_out.data(), nullptr, nullptr) != 0) {
                    return -4;
                }

                uint32_t ix0 = x0 - px0;
                uint32_t iy0 = y0 - py0;
                uint32_t cw = x1 - x0;
                uint32_t ch = y1 - y0;
                for (uint32_t r = 0; r < ch; ++r) {
                    const float* src_row = tile_out.data() + (static_cast<size_t>(iy0 + r) * tw + ix0) * 4;
                    size_t offset = (size_t(y0 + r) * width + x0) * 4;
                    if (bits==32) std::memcpy(static_cast<float*>(output)+offset,src_row,cw*4*sizeof(float));
                    else if (bits==16) pack_row(static_cast<uint16_t*>(output)+offset,src_row,cw);
                    else pack_row(static_cast<uint8_t*>(output)+offset,src_row,cw);
                }
            }
        }

        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (out_total_ms) *out_total_ms = ms;
        return 0;
    }
}

int cf_engine_render_tiled_graded(
    CFEngineRef eng,
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    uint32_t tile_size,
    const CFDevelopOptions* dev_opt_in,
    const CFDarkroomOptions* dark_opt_in,
    const CFGradingOptions* grade_opt_in,
    float* out_srgb_rgba,
    double* out_total_ms
) {
    return render_tiles(eng,rgba_linear,width,height,tile_size,dev_opt_in,dark_opt_in,grade_opt_in,out_srgb_rgba,32,out_total_ms);
}

int cf_engine_render_tiled(
    CFEngineRef eng,
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    uint32_t tile_size,
    const CFDevelopOptions* dev_opt_in,
    const CFDarkroomOptions* dark_opt_in,
    float* out_srgb_rgba,
    double* out_total_ms
) {
    return render_tiles(eng,rgba_linear,width,height,tile_size,dev_opt_in,dark_opt_in,nullptr,out_srgb_rgba,32,out_total_ms);
}

static int render_packed(TileSource source, CFEngineRef eng, const float* rgba, uint32_t width, uint32_t height,
    uint32_t tile_size, const CFDevelopOptions* dev, const CFDarkroomOptions* dark,
    const CFGradingOptions* grade, CFColorSpace target_space, void* output, int bits, size_t capacity) {
    if ((bits!=8 && bits!=16) || size_t(width)*height > 150000000 || tile_size>4096 ||
        size_t(width)*height > capacity/(bits/2)) return -1;
    if (static_cast<int>(target_space) < CF_COLOR_SPACE_SRGB ||
        static_cast<int>(target_space) > CF_COLOR_SPACE_EXTENDED_LINEAR_P3) return -1;
    try {
        return render_tiles(eng,rgba,width,height,tile_size,dev,dark,grade,output,bits,nullptr,source,target_space);
    } catch (const std::bad_alloc&) { return -5; }
}

int cf_engine_render_packed(CFEngineRef eng, const float* rgba, uint32_t width, uint32_t height,
    uint32_t tile_size, const CFDevelopOptions* dev, const CFDarkroomOptions* dark,
    const CFGradingOptions* grade, void* output, int bits, size_t capacity) {
    return render_packed(TileSource::Film,eng,rgba,width,height,tile_size,dev,dark,grade,CF_COLOR_SPACE_SRGB,output,bits,capacity);
}

int cf_engine_render_packed_ex(CFEngineRef eng, const float* rgba, uint32_t width, uint32_t height,
    uint32_t tile_size, const CFDevelopOptions* dev, const CFDarkroomOptions* dark,
    const CFGradingOptions* grade, CFColorSpace target_space, void* output, int bits, size_t capacity) {
    return render_packed(TileSource::Film,eng,rgba,width,height,tile_size,dev,dark,grade,target_space,output,bits,capacity);
}

int cf_engine_render_original_packed(CFEngineRef eng, const float* rgba, uint32_t width, uint32_t height,
    uint32_t tile_size, int raw, float base_ev, const CFGradingOptions* grade, void* output, int bits, size_t capacity) {
    CFDevelopOptions dev{};
    dev.base_exposure_ev=base_ev;
    return render_packed(raw?TileSource::OriginalRAW:TileSource::OriginalRGB,eng,rgba,width,height,
                         tile_size,&dev,nullptr,grade,CF_COLOR_SPACE_SRGB,output,bits,capacity);
}

int cf_engine_render_original_packed_ex(CFEngineRef eng, const float* rgba, uint32_t width, uint32_t height,
    uint32_t tile_size, int raw, float base_ev, const CFGradingOptions* grade, CFColorSpace target_space,
    void* output, int bits, size_t capacity) {
    CFDevelopOptions dev{};
    dev.base_exposure_ev=base_ev;
    return render_packed(raw?TileSource::OriginalRAW:TileSource::OriginalRGB,eng,rgba,width,height,
                         tile_size,&dev,nullptr,grade,target_space,output,bits,capacity);
}

// ---------------------------------------------------------------------------
// Native macOS Image I/O & Scene Metering
// ---------------------------------------------------------------------------

int cf_load_image_linear(
    const char* path,
    uint32_t max_long_edge,
    float** out_rgba,
    uint32_t* out_w,
    uint32_t* out_h,
    int* out_is_raw
) {
    @autoreleasepool {
        if (!path || !out_rgba || !out_w || !out_h) return -1;
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        NSString* ext = url.pathExtension.lowercaseString;
        NSSet* rawExts = [NSSet setWithObjects:@"arw", @"dng", @"cr2", @"cr3", @"nef", @"raf", @"rw2", @"orf", @"pef", @"srw", @"mrw", nil];
        BOOL isRaw = [rawExts containsObject:ext];
        if (out_is_raw) *out_is_raw = isRaw ? 1 : 0;

        CIImage* img = nil;
        if (isRaw) {
            CIRAWFilter* rf = [CIRAWFilter filterWithImageURL:url];
            if (!rf) return -2;
            rf.boostAmount = 0.0f;
            rf.boostShadowAmount = 0.0f;
            rf.gamutMappingEnabled = NO;
            rf.localToneMapAmount = 0.0f;
            rf.luminanceNoiseReductionAmount = 0.0f;
            rf.colorNoiseReductionAmount = 0.0f;
            rf.sharpnessAmount = 0.0f;
            rf.contrastAmount = 0.0f;
            img = rf.outputImage;
            if (!img) return -3;
        } else {
            img = [CIImage imageWithContentsOfURL:url options:@{kCIImageApplyOrientationProperty: @YES}];
            if (!img) return -4;
        }

        CGRect ext0 = img.extent;
        double long0 = std::max<double>(ext0.size.width, ext0.size.height);
        if (max_long_edge > 0 && long0 > max_long_edge) {
            double scale = static_cast<double>(max_long_edge) / long0;
            CIFilter* lanczos = [CIFilter filterWithName:@"CILanczosScaleTransform"];
            [lanczos setValue:img forKey:kCIInputImageKey];
            [lanczos setValue:@(scale) forKey:kCIInputScaleKey];
            [lanczos setValue:@(1.0) forKey:kCIInputAspectRatioKey];
            if (lanczos.outputImage) img = lanczos.outputImage;
        }

        CGRect rect = CGRectIntegral(img.extent);
        if (!(rect.size.width>=1 && rect.size.height>=1 && rect.size.width*rect.size.height<=150000000)) return -6;
        uint32_t w = static_cast<uint32_t>(rect.size.width);
        uint32_t h = static_cast<uint32_t>(rect.size.height);

        CGColorSpaceRef linCS = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);
        CIContext* ctx = [CIContext contextWithOptions:@{
            kCIContextWorkingColorSpace: (__bridge id)linCS,
            kCIContextOutputColorSpace: (__bridge id)linCS,
            kCIContextUseSoftwareRenderer: @NO,
        }];
        float* buf = static_cast<float*>(std::calloc(static_cast<size_t>(w) * h * 4, sizeof(float)));
        if (!buf) {
            CGColorSpaceRelease(linCS);
            return -5;
        }
        [ctx render:img toBitmap:buf rowBytes:static_cast<size_t>(w) * 4 * sizeof(float)
             bounds:rect format:kCIFormatRGBAf colorSpace:linCS];
        CGColorSpaceRelease(linCS);

        *out_rgba = buf;
        *out_w = w;
        *out_h = h;
        return 0;
    }
}

void cf_free_image(float* ptr) {
    std::free(ptr);
}

int cf_save_image_srgb(
    const char* path,
    const float* srgb_rgba,
    uint32_t width,
    uint32_t height,
    int bits_per_channel
) {
    @autoreleasepool {
        if (!path || !srgb_rgba || width == 0 || height == 0) return -1;
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        NSString* ext = url.pathExtension.lowercaseString;
        CFStringRef uti = (__bridge CFStringRef)UTTypePNG.identifier;
        if ([ext isEqualToString:@"tif"] || [ext isEqualToString:@"tiff"]) {
            uti = (__bridge CFStringRef)UTTypeTIFF.identifier;
        } else if ([ext isEqualToString:@"jpg"] || [ext isEqualToString:@"jpeg"]) {
            uti = (__bridge CFStringRef)UTTypeJPEG.identifier;
        }

        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        size_t nPix = static_cast<size_t>(width) * height;
        CGImageRef cgImg = nullptr;

        if (bits_per_channel == 16) {
            std::vector<uint16_t> buf(nPix * 4);
            for (size_t i = 0; i < nPix * 4; ++i) {
                float v = std::clamp(srgb_rgba[i], 0.0f, 1.0f);
                buf[i] = static_cast<uint16_t>(std::lround(v * 65535.0f));
            }
            CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, buf.data(), buf.size() * 2, nullptr);
            cgImg = CGImageCreate(width, height, 16, 64, width * 8, cs,
                                  kCGBitmapByteOrder16Host | kCGImageAlphaNoneSkipLast,
                                  prov, nullptr, false, kCGRenderingIntentDefault);
            CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, uti, 1, nullptr);
            if (dst && cgImg) {
                CGImageDestinationAddImage(dst, cgImg, nullptr);
                bool ok = CGImageDestinationFinalize(dst);
                CFRelease(dst);
                CGImageRelease(cgImg);
                CGDataProviderRelease(prov);
                CGColorSpaceRelease(cs);
                return ok ? 0 : -2;
            }
            if (dst) CFRelease(dst);
            if (cgImg) CGImageRelease(cgImg);
            CGDataProviderRelease(prov);
            CGColorSpaceRelease(cs);
            return -3;
        } else {
            std::vector<uint8_t> buf(nPix * 4);
            for (size_t i = 0; i < nPix * 4; ++i) {
                float v = std::clamp(srgb_rgba[i], 0.0f, 1.0f);
                buf[i] = static_cast<uint8_t>(std::lround(v * 255.0f));
            }
            CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, buf.data(), buf.size(), nullptr);
            cgImg = CGImageCreate(width, height, 8, 32, width * 4, cs,
                                  kCGBitmapByteOrderDefault | kCGImageAlphaNoneSkipLast,
                                  prov, nullptr, false, kCGRenderingIntentDefault);
            CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, uti, 1, nullptr);
            if (dst && cgImg) {
                CGImageDestinationAddImage(dst, cgImg, nullptr);
                bool ok = CGImageDestinationFinalize(dst);
                CFRelease(dst);
                CGImageRelease(cgImg);
                CGDataProviderRelease(prov);
                CGColorSpaceRelease(cs);
                return ok ? 0 : -2;
            }
            if (dst) CFRelease(dst);
            if (cgImg) CGImageRelease(cgImg);
            CGDataProviderRelease(prov);
            CGColorSpaceRelease(cs);
            return -3;
        }
    }
}

static float scene_metering_ev(
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    int is_raw,
    bool legacy
) {
    if (!rgba_linear || width == 0 || height == 0) return 0.0f;
    size_t nPix = static_cast<size_t>(width) * height;
    // Match the sampling stride and lower order statistics of the original meter.
    size_t step = std::max<size_t>(nPix / 120000, 1);
    std::vector<double> ys;
    ys.reserve(nPix / step + 1);
    for (size_t i = 0; i < nPix; i += step) {
        double r = std::max<double>(rgba_linear[i * 4 + 0], 0.0);
        double g = std::max<double>(rgba_linear[i * 4 + 1], 0.0);
        double b = std::max<double>(rgba_linear[i * 4 + 2], 0.0);
        ys.push_back(0.2126 * r + 0.7152 * g + 0.0722 * b);
    }
    std::sort(ys.begin(), ys.end());
    auto pct = [&](double p) -> double {
        size_t idx = std::min<size_t>(static_cast<size_t>(p * 0.01 * (ys.size() - 1)), ys.size() - 1);
        return ys[idx];
    };
    double p10 = pct(10.0), p50 = pct(50.0), p85 = pct(85.0), p95 = pct(95.0), p98 = pct(98.0);
    double log_sum = 0.0;
    size_t cnt = 0;
    double lo = std::max(p10, 1e-4), hi = std::max(p85, 2e-4);
    for (double y : ys) {
        if (y >= lo && y <= hi) {
            log_sum += std::log(std::max(y, 1e-4));
            cnt++;
        }
    }
    double gmean = (cnt > 0) ? std::exp(log_sum / cnt) : 0.14;
    if (!is_raw) {
        double ev = std::log2(0.18 / std::max(gmean, 1e-4));
        return static_cast<float>(std::clamp(ev * 0.25, -0.22, 0.30));
    }
    bool is_night = (p50 < 0.025) && (p85 < 0.065) && (p95 < 0.16) && (p95 / std::max(p50, 1e-4) > 5.0);
    if (is_night) {
        double ev_lit = std::log2(0.095 / std::max(p85, 1e-3));
        double ceiling = 1.55;
        if (!legacy && ev_lit > ceiling) {
            // Allow up to 0.70 EV extra on dim scenes. Keep the 95th percentile
            // near middle grey and leave headroom for bright lamps (linear Y).
            double headroom = std::min(0.20 / std::max(p95, 1e-4),
                                       2.4 / std::max(pct(99.9), 1e-4));
            ceiling = std::clamp(std::log2(headroom), ceiling, 2.25);
        }
        return static_cast<float>(std::clamp(ev_lit, 0.55, ceiling));
    }
    double ev_mid = std::log2(0.105 / std::max(gmean, 1e-4));
    double ev_hi = std::log2(2.4 / std::max(p98, 1e-3)) + 0.90;
    double ev = std::min(ev_mid, std::max(ev_hi, 1.55));
    return static_cast<float>(std::clamp(ev, 0.35, 2.25));
}

float cf_compute_scene_metering_ev(const float* rgba, uint32_t w, uint32_t h, int is_raw) {
    return scene_metering_ev(rgba, w, h, is_raw, false);
}

float cf_compute_scene_metering_ev_v1(const float* rgba, uint32_t w, uint32_t h, int is_raw) {
    return scene_metering_ev(rgba, w, h, is_raw, true);
}

} // extern "C"
