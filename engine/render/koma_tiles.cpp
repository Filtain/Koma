#include "koma_tiles.hpp"
#include "koma_measurement.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

namespace koma::tiles {
template<class T>
static void pack_row(T* dst,const float* src,uint32_t count) {
    constexpr int limit = sizeof(T)==2 ? 65535 : 255;
    for (uint32_t i=0;i<count;++i) {
        for (int c=0;c<3;++c) dst[4*i+c]=T(std::lround(koma::unit_sample(src[4*i+c])*limit));
        dst[4*i+3]=limit;
    }
}

int Driver::run(CFDevelopOptions base_dev) {
    auto [source,target_space,dark,grade_opt_in,rgba_linear,width,height,tile_size,output,bits]=job;
    if (tile_size < 256) tile_size = 1536;
    const bool multi_tile = (width > tile_size || height > tile_size);
    const bool use_mist_field = multi_tile && grade && grade_opt_in->tools.mist_amount > 1e-4f && grade_opt_in->tools.diagnostic == 0.0f;
    uint32_t halo = (grade && !use_mist_field && grade_opt_in->tools.mist_amount > 1e-4f) ? 160 : 96;

    if (base_dev.format_width_mm <= 0.0f) base_dev.format_width_mm = 36.0f;
    if (base_dev.crop_fraction <= 0.0f) base_dev.crop_fraction = 1.0f;
    base_dev.full_width = width;
    base_dev.full_height = height;
    if (film && version >= 6 && !(base_dev.optics_flags & CF_OPTICS_FLAG_POINTWISE)) {
        const double pitch=double(base_dev.format_width_mm)*base_dev.crop_fraction*1000./std::max(width,height);
        if (!scatter(base_dev,pitch)) return -4;
    }

    // Precompute a resolution-independent full-frame Black Pro-Mist bloom field (~1024px)
    // so 45MP/100MP tiled exports match preview glow radius with zero tile seams or 48px clamp.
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
        if (!mist(small_in.data(),mw,mh,mdev,mg)) return -4;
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

            const int rc=draw(tile_in.data(),tile_out.data(),tw,th,topt,gopt);
            if (rc) return rc;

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

    return 0;
}
} // namespace koma::tiles

using TileSource=koma::tiles::Source;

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
    if (!eng || !rgba_linear || !output || !width || !height || tile_size>4096 ||
        uint64_t(width)*height>150000000 ||
        target_space<CF_COLOR_SPACE_SRGB || target_space>CF_COLOR_SPACE_EXTENDED_LINEAR_P3) return -1;
    try {
        auto start=std::chrono::steady_clock::now();
        koma::tiles::Job job{source,target_space,dark_opt_in,grade_opt_in,rgba_linear,width,height,tile_size,output,bits};
        int result=koma::tiles::dispatch(eng,job,dev_opt_in?*dev_opt_in:CFDevelopOptions{});
        if (out_total_ms) *out_total_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        return result;
    } catch (const std::exception&) { return -5; }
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
    if ((bits!=8 && bits!=16) || uint64_t(width)*height > capacity/(bits/2)) return -1;
    return render_tiles(eng,rgba,width,height,tile_size,dev,dark,grade,output,bits,nullptr,source,target_space);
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
