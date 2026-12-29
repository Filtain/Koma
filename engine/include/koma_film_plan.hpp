#pragma once
#include "cf_recipe.hpp"
#include "koma_engine.h"
#include <algorithm>
#include <cmath>
#include <cstring>

// Host-side stage parameters are shared. Metal and OpenCL own only the
// resources and submission of work, never independent tuning decisions.
namespace koma::film {

struct alignas(16) Float4 {
    float x,y,z,w;
    float& operator[](int i) { return i==0 ? x : i==1 ? y : i==2 ? z : w; }
};
inline Float4 pack(float x, float y, float z, float w) { return {x,y,z,w}; }

// Must match struct layouts in chromafilm_kernels.metal byte-for-byte
struct SpectralEntryParams {
    uint32_t width, height, lut_size;
    float inv_grid_power, ev_gain, jpeg_strength;
    uint32_t jpeg_flags;
    float _p2;
    Float4 srgb_to_rec2020_r0;
    Float4 srgb_to_rec2020_r1;
    Float4 srgb_to_rec2020_r2;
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
    Float4 pivots, d_min, d_max, d_span;
};

struct RDStepParams {
    uint32_t width, height;
    float dt, beta_c, beta_i, rep_decay, wash_decay, _pad;
    Float4 w_row0, w_row1, w_row2;
};

struct RDCalibParams {
    uint32_t width, height, n_wedge, is_positive;
    Float4 d_min, d_max, d_span;
};

struct GrainSublayerParams {
    uint32_t width, height, tile_x0, tile_y0;
    uint32_t sublayer_idx, seed, grain_flags;
    float pixel_area_um2, u_start, u_span, cap_weight, cal_gain;
    Float4 d_min, d_span, grain_area_um2, coverage_coeff;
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
    Float4 d_scan_mid, color_balance, veiling_flare;
    Float4 jac_inv_row0, jac_inv_row1, jac_inv_row2;
    Float4 mat_row0, mat_row1, mat_row2;
    float channel_shoulder, white_start, white_end, white_lead;
    Float4 scan_offsets[97];
};

struct PaperWC81Params {
    uint32_t width, height, paper_flags, n_curve, n_bounce_lut;
    float log_e_min, log_e_max, paper_grade;
    float enlarger_flare, r1_surface, r2_internal, scattering_ratio;
    float oblique_exp, wc_d_max, _p0, _p1;
    Float4 gain_cmy_ev, mean_e_raw;
    Float4 xyz_to_srgb_r0, xyz_to_srgb_r1, xyz_to_srgb_r2;
    Float4 paper_x_mid, grade_mask;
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
    Float4 wheel_shadows;
    Float4 wheel_midtones;
    Float4 wheel_highlights;
    Float4 hsl_hue_0;
    Float4 hsl_hue_1;
    Float4 hsl_sat_0;
    Float4 hsl_sat_1;
    Float4 hsl_lum_0;
    Float4 hsl_lum_1;
    CFGradeTools tools;
    uint32_t mask_count;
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

static_assert(sizeof(Float4)==16 && sizeof(SpectralEntryParams)==80);
static_assert(offsetof(Scanner81Params,scan_offsets)==192);
static_assert(offsetof(PostGradingParams,mask_count)==sizeof(CFGradeTools)+224);

inline SpectralEntryParams entry(const cf::RecipeData& r, const cf::SharedOpticsData& shared,
                                 int version, float jpeg, const CFDevelopOptions& opt,
                                 uint32_t width,uint32_t height) {
    SpectralEntryParams sp{};
    sp.width = width;
    sp.height = height;
    sp.lut_size = r.lut_size;
    sp.inv_grid_power = 1.0f / r.lut_grid_power;
    sp.jpeg_strength = jpeg;
    if (version >= 5 && jpeg > 0.0f) {
        // Keep colour adjustments out of monochrome spectral weighting.
        sp.jpeg_flags = r.is_bw ? 1u : 3u;
    }
    sp.ev_gain = std::exp2(opt.base_exposure_ev + r.exposure_bias_ev + opt.user_exposure_ev);
    sp.srgb_to_rec2020_r0 = pack(shared.srgb_to_rec2020[0][0], shared.srgb_to_rec2020[0][1], shared.srgb_to_rec2020[0][2], 0.0f);
    sp.srgb_to_rec2020_r1 = pack(shared.srgb_to_rec2020[1][0], shared.srgb_to_rec2020[1][1], shared.srgb_to_rec2020[1][2], 0.0f);
    sp.srgb_to_rec2020_r2 = pack(shared.srgb_to_rec2020[2][0], shared.srgb_to_rec2020[2][1], shared.srgb_to_rec2020[2][2], 0.0f);
    // Keep the HDR normalization continuous as peak input crosses 1.
    if (version >= 6) sp.jpeg_flags |= 4u;
    if (version >= 7 && r.tuning.balanceDaylight) sp.jpeg_flags |= 8u;
    return sp;
}

// Resample the dimensionless PSF on the v6 shared exposure field. Normalize
// each layer independently so even HDR flat fields retain their input dose.
inline std::vector<Float4> radialWeights(const cf::RecipeData& r, double pitch, int& radius) {
    const double step = pitch / r.base_thickness_um;
    radius = std::clamp(int(std::ceil(9.0 / step)), 1, 48);
    std::vector<Float4> weights((radius+1)*(radius+1));
    double total[3] = {};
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
    return weights;
}

inline float effective_grain_amount(const CFDevelopOptions& opt) {
    if ((opt.optics_flags & CF_OPTICS_FLAG_GRAIN_AMOUNT) == 0u) return 1.0f;
    return std::clamp(opt.grain_amount, 0.0f, 2.0f);
}

inline float effective_halation_amount(const CFDevelopOptions& opt) {
    if ((opt.optics_flags & CF_OPTICS_FLAG_HALATION_AMOUNT) == 0u) return 1.0f;
    return std::clamp(opt.halation_amount, 0.0f, 2.0f);
}

inline uint32_t field_step(double pitch) {
    uint32_t step = 1;
    while (step < 32 && pitch * step * 2 <= 64.0) step *= 2;
    return step;
}


struct Scatter {
    float scale;
    bool compact;
    std::array<float,3> base;
    float bloom;
};

inline Scatter scatterPlan(const cf::RecipeData& r,int version,float halation_amount) {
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
    const bool compact = version >= 7 && r.tuning.compactHalation;
    const auto scatter = version >= 7 ? r.tuning.baseScatter
                                                   : koma::recipes::RenderTuning{}.baseScatter;
    float base_scatter[3] = {scatter[0] * s_scale, scatter[1] * s_scale, scatter[2] * s_scale};
    if (custom_hal && halation_amount > 1.0f && s_scale > 0.0f) {
        // Amplify base scatter energy cleanly while keeping total scatter strictly energy-conserving
        float boost = 1.0f + (halation_amount - 1.0f) * 0.85f;
        base_scatter[0] = std::min(0.58f, base_scatter[0] * boost);
        base_scatter[1] = std::min(0.30f, base_scatter[1] * boost);
        base_scatter[2] = std::min(0.14f, base_scatter[2] * boost);
    }
    float bloom_raw = custom_hal ? r.bloom_fraction * (0.35f + 0.65f * halation_amount) : r.bloom_fraction;
    float f = std::clamp(bloom_raw, 0.0f, custom_hal ? 0.35f : 0.25f);
    return {s_scale,compact,{base_scatter[0],base_scatter[1],base_scatter[2]},f};
}

struct Negative {
    HDInitParams initial{};
    RDStepParams step{};
    RDCalibParams calibration{};
    std::vector<float> reference, wedge, inhibitor, developer;
    int steps = 0;
    bool diffuse = false;
    float d_min[3]{}, d_span[3]{};
};

inline Negative negativePlan(const cf::RecipeData& r, const CFDevelopOptions& opt, double pixel_size_um,
                             uint32_t width, uint32_t height) {
    Negative result;
    auto& hp=result.initial;
    auto& rdp=result.step;
    auto& rcp=result.calibration;
    auto& u_ref_tbl=result.reference;
    auto& u_wedge_tbl=result.wedge;
    auto& d_min=result.d_min;
    auto& d_span=result.d_span;
    float pivots[3], d_max[3];
    cf::precompute_rd_0d_wedge_calibration(r, opt.push_stops, u_ref_tbl, u_wedge_tbl, pivots, d_min, d_max, d_span);
    hp.width = width;
    hp.height = height;
    hp.is_positive = r.is_positive ? 1u : 0u;
    hp.n_curve = cf::N_CURVE;
    hp.log_e_min = r.log_exposure[0];
    hp.log_e_max = r.log_exposure[cf::N_CURVE - 1];
    hp.push_stops = opt.push_stops;
    hp.gamma_scale = std::clamp(1.0f + 0.14f * opt.push_stops, 0.55f, 1.75f);
    hp.pivots = pack(pivots[0], pivots[1], pivots[2], 0.0f);
    hp.d_min  = pack(d_min[0], d_min[1], d_min[2], 0.0f);
    hp.d_max  = pack(d_max[0], d_max[1], d_max[2], 0.0f);
    hp.d_span = pack(d_span[0], d_span[1], d_span[2], r.cyan_dir_strength);
    int n_steps = std::max(r.rd_steps, 1);
    double sigma_i_tot = std::max<double>(r.dir_diffusion_um, 0.0) / pixel_size_um;
    double sigma_c_tot = 1.65 * sigma_i_tot;
    double inv_sq = 1.0 / std::sqrt(static_cast<double>(n_steps));
    double sig_i_step = sigma_i_tot * inv_sq;
    double sig_c_step = sigma_c_tot * inv_sq;

    rdp.width = width;
    rdp.height = height;
    rdp.dt = 1.0f / static_cast<float>(n_steps);
    rdp.beta_c = 2.6f * r.exhaustion_strength;
    rdp.beta_i = 2.4f * r.exhaustion_strength;
    rdp.rep_decay = std::exp(-0.30f * rdp.dt);
    rdp.wash_decay = std::exp(-0.22f * rdp.dt);
    rdp.w_row0 = pack(r.dir_matrix[0][0] + 0.22f, r.dir_matrix[0][1], r.dir_matrix[0][2], 0.0f);
    rdp.w_row1 = pack(r.dir_matrix[1][0], r.dir_matrix[1][1] + 0.22f, r.dir_matrix[1][2], 0.0f);
    rdp.w_row2 = pack(r.dir_matrix[2][0], r.dir_matrix[2][1], r.dir_matrix[2][2] + 0.22f, 0.0f);
    auto k_i_vec = (sig_i_step > 1e-5) ? cf::build_discrete_bessel_kernel_1d(sig_i_step) : std::vector<float>{1.0f};
    auto k_c_vec = (sig_c_step > 1e-5) ? cf::build_discrete_bessel_kernel_1d(sig_c_step) : std::vector<float>{1.0f};
    rcp.width = width;
    rcp.height = height;
    rcp.n_wedge = static_cast<uint32_t>(u_ref_tbl.size() / 3);
    rcp.is_positive = r.is_positive ? 1u : 0u;
    rcp.d_min = pack(d_min[0], d_min[1], d_min[2], 0.0f);
    rcp.d_max = pack(d_max[0], d_max[1], d_max[2], 0.0f);
    rcp.d_span = pack(d_span[0], d_span[1], d_span[2], 1.0f);
    result.inhibitor=std::move(k_i_vec);
    result.developer=std::move(k_c_vec);
    result.steps=n_steps;
    result.diffuse=!(opt.optics_flags & CF_OPTICS_FLAG_POINTWISE) && (sig_i_step>1e-5 || sig_c_step>1e-5);
    return result;
}

struct Grain {
    GrainSublayerParams params{};
    double sigma[3]{};
};
inline std::array<Grain,3> grainPlan(const cf::RecipeData& r, const CFDevelopOptions& opt, int version,
                                      double pixel_size_um, uint32_t width, uint32_t height,
                                      const Negative& negative) {
    std::array<Grain,3> result{};
    const auto& d_min=negative.d_min;
    const auto& d_span=negative.d_span;
    const auto grain_amount=effective_grain_amount(opt);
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
    if (version >= 7) {
        const auto& gains = r.tuning.densityGain;
        density_gain = gains[hi-1] + t * (gains[hi]-gains[hi-1]);
    }
    const float chroma = version >= 7 && r.tuning.shadowChroma >= 0
        ? r.tuning.shadowChroma : r.shadow_chroma;
    float px_area = static_cast<float>(pixel_size_um * pixel_size_um);
    for (int k = 0; k < 3; ++k) {
        float areas[3], attenuation[3];
        auto& sig_ch=result[k].sigma;
        for (int c = 0; c < 3; ++c) {
            float ls = r.is_bw ? 1.0f : layer_scale[c];
            float rk = eff_r_um * sub_rmult[k] * ls;
            areas[c] = static_cast<float>(3.14159265358979323846 * rk * rk);
            float cr = cloud_base_um * sub_rmult[k] * ls;
            sig_ch[c] = std::hypot(cr / pixel_size_um, subpx);
            double l2 = 1.0;
            auto kernel = cf::build_gaussian_kernel_1d(sig_ch[c], &l2);
            if (version >= 6) {
                // Poisson Laplace transform for homogeneous coverage. Approximate
                // slowly varying regions with the existing smoothed mean.
                double q = areas[c] / px_area;
                l2 = 0;
                for (double x : kernel) for (double y : kernel)
                    l2 += -std::expm1(-q*x*y) / q;
            }
            attenuation[c] = static_cast<float>(l2);
        }

        auto& gp=result[k].params;
        gp.width = width;
        gp.height = height;
        gp.tile_x0 = opt.tile_x0;
        gp.tile_y0 = opt.tile_y0;
        gp.sublayer_idx = static_cast<uint32_t>(k);
        gp.seed = opt.seed;
        gp.grain_flags = (version >= 6 ? 4u : 0u) | (r.is_bw ? 1u : 0u) | (r.is_positive ? 2u : 0u);
        gp.pixel_area_um2 = px_area;
        gp.u_start = sub_ustart[k];
        gp.u_span = sub_uspan[k];
        gp.cap_weight = sub_capw[k];
        gp.cal_gain = cal_gain;
        gp.density_gain = density_gain;
        gp.d_min = pack(d_min[0], d_min[1], d_min[2], 0.0f);
        gp.d_span = pack(d_span[0], d_span[1], d_span[2], 1.0f);
        gp.grain_area_um2 = pack(areas[0], areas[1], areas[2], 1.0f);
        gp.coverage_coeff = pack(attenuation[0], attenuation[1], attenuation[2], chroma);
    }
    return result;
}

inline PostGradingParams gradingPlan(const CFGradingOptions& opt,int version,bool is_wide,
                                      uint32_t w,uint32_t h,float* lut_dst) {
    PostGradingParams gp{};
    gp.width = w;
    gp.height = h;
    gp.tile_x0 = opt.tile_x0;
    gp.tile_y0 = opt.tile_y0;
    gp.full_width = opt.full_width > 0 ? opt.full_width : w;
    gp.full_height = opt.full_height > 0 ? opt.full_height : h;
    gp.curve_enabled = opt.curve_enabled ? 1u : 0u;
    gp.perceptual = (version >= 6 ? 1u : 0u) | (is_wide ? 2u : 0u) | (version >= 9 ? 4u : 0u);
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
    gp.wheel_shadows = pack(opt.wheel_shadows[0], opt.wheel_shadows[1], opt.wheel_shadows[2], 0.0f);
    gp.wheel_midtones = pack(opt.wheel_midtones[0], opt.wheel_midtones[1], opt.wheel_midtones[2], 0.0f);
    gp.wheel_highlights = pack(opt.wheel_highlights[0], opt.wheel_highlights[1], opt.wheel_highlights[2], 0.0f);
    gp.hsl_hue_0 = pack(opt.hsl_hue[0], opt.hsl_hue[1], opt.hsl_hue[2], opt.hsl_hue[3]);
    gp.hsl_hue_1 = pack(opt.hsl_hue[4], opt.hsl_hue[5], opt.hsl_hue[6], opt.hsl_hue[7]);
    gp.hsl_sat_0 = pack(opt.hsl_sat[0], opt.hsl_sat[1], opt.hsl_sat[2], opt.hsl_sat[3]);
    gp.hsl_sat_1 = pack(opt.hsl_sat[4], opt.hsl_sat[5], opt.hsl_sat[6], opt.hsl_sat[7]);
    gp.hsl_lum_0 = pack(opt.hsl_lum[0], opt.hsl_lum[1], opt.hsl_lum[2], opt.hsl_lum[3]);
    gp.hsl_lum_1 = pack(opt.hsl_lum[4], opt.hsl_lum[5], opt.hsl_lum[6], opt.hsl_lum[7]);

    std::memcpy(lut_dst + 0,   opt.curve_luma, 256 * sizeof(float));
    std::memcpy(lut_dst + 256, opt.curve_r,    256 * sizeof(float));
    std::memcpy(lut_dst + 512, opt.curve_g,    256 * sizeof(float));
    std::memcpy(lut_dst + 768, opt.curve_b,    256 * sizeof(float));
    std::memcpy(lut_dst + 1024, opt.light_lut, 256 * sizeof(float));
    gp.mask_count=opt.masks ? opt.masks->count : 0;
    return gp;
}

struct Darkroom {
    Scanner81Params scan{};
    PaperWC81Params print{};
    int scanner=0, paper=-1;
    bool paired=false, usesFiltered=false;
};

inline Darkroom outputPlan(const cf::RecipeData& r,const cf::SharedOpticsData& shared,
                            CFDarkroomOptions opt,int version,uint32_t w,uint32_t h,
                            bool linear,Float4* filtered) {
    Darkroom result;
    const bool portra_scan = opt.output_mode == CF_OUTPUT_SCAN_PORTRA_1 &&
        version >= 6 && r.tuning.portraScan;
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
    const bool calibrated = pair.enabled && version >= 3;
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

    const bool is_wide = version >= 8;
    const bool cinema_projection = opt.output_mode == CF_OUTPUT_SCANNER && r.cinema_print;
    if (opt.output_mode == CF_OUTPUT_SCANNER && !cinema_projection) {
        result.scanner=index;
        auto& sp=result.scan;
        sp.width = w;
        sp.height = h;
        sp.scan_flags = (version >= 6 ? 8u : 0u) | ((!r.is_positive && !r.is_bw) ? 1u : 0u)
                      | (r.is_bw ? 2u : 0u)
                      | (r.is_positive ? 4u : 0u)
                      | (is_wide ? 64u : 0u);
        if (version >= 9) sp.scan_flags |= 128u;
        if (portra_scan) sp.scan_flags |= 32u;
        if (version >= 7) {
            sp.white_lead = r.tuning.whiteLead;
            sp.white_start = r.tuning.whiteStart[index];
            sp.white_end = r.tuning.whiteEnd[index];
        }
        sp.slide_gamma = r.slide_gamma;
        sp.eff_gamma = (paired_scan ? pair.scan_gamma : r.scanner_gamma) * r.lab_contrast;
        float scan_ev = eff_print_ev;
        float scan_cb[3] = {cb[0], cb[1], cb[2]};
        if (is_wide && !r.is_positive && !r.is_bw) {
            scan_ev += r.tuning.scanEv;
            for (int i = 0; i < 3; ++i) scan_cb[i] += r.tuning.scanBalance[i];
        }
        sp.exposure_log10 = scan_ev * 0.30102999566f;
        sp.highlight_rolloff = paired_scan ? pair.scan_rolloff : r.scanner_highlight_rolloff;
        sp.channel_shoulder = paired_scan ? pair.channel_shoulder : 0.0f;
        if (r.neutral_track) {
            sp.scan_flags |= 16u;
            for (int i = 0; i <= 96; ++i) {
                const auto& a = head.scan_offsets[i];
                sp.scan_offsets[i] = pack(a[0],a[1],a[2],0.f);
            }
        }
        sp._pad = (linear) ? 1.0f : 0.0f;
        sp.d_scan_mid = pack(head.d_scan_mid[0], head.d_scan_mid[1], head.d_scan_mid[2], 0.0f);
        sp.color_balance = pack(scan_cb[0], scan_cb[1], scan_cb[2], 0.0f);
        sp.veiling_flare = pack(r.veiling_flare[0], r.veiling_flare[1], r.veiling_flare[2], 0.0f);
        sp.jac_inv_row0 = pack(head.jac_inv[0][0], head.jac_inv[0][1], head.jac_inv[0][2], 0.0f);
        sp.jac_inv_row1 = pack(head.jac_inv[1][0], head.jac_inv[1][1], head.jac_inv[1][2], 0.0f);
        sp.jac_inv_row2 = pack(head.jac_inv[2][0], head.jac_inv[2][1], head.jac_inv[2][2], 0.0f);
        sp.mat_row0 = pack(r.scanner_color_matrix[0][0], r.scanner_color_matrix[0][1], r.scanner_color_matrix[0][2], 0.0f);
        sp.mat_row1 = pack(r.scanner_color_matrix[1][0], r.scanner_color_matrix[1][1], r.scanner_color_matrix[1][2], 0.0f);
        sp.mat_row2 = pack(r.scanner_color_matrix[2][0], r.scanner_color_matrix[2][1], r.scanner_color_matrix[2][2], 0.0f);

    } else {
        const bool v8_color_neg_paper = is_wide && !r.is_positive && !r.is_bw && !cinema_projection;
        int p_idx = cinema_projection ? 3 : std::clamp(opt.output_mode - 1, 0, 2);
        if ((paired_print || (v8_color_neg_paper && ra4)) && shared.papers.size() >= 6) {
            p_idx += 4; // Genuine Kodak Endura Glossy/Pearl optical curves for all v8 color neg prints
        }
        const auto& p = shared.papers[p_idx];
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

        result.paper=p_idx;
        result.paired=paired_print;
        auto& pp=result.print;
        pp.width = w;
        pp.height = h;
        pp.paper_flags = (version >= 6 ? 8u : 0u) | (r.is_positive ? 1u : 0u) | (r.is_bw ? 2u : 0u) | (cinema_projection ? 4u : 0u) | (is_wide ? 16u : 0u) | (version >= 9 ? 32u : 0u);
        pp.n_curve = cf::N_CURVE;
        pp.n_bounce_lut = static_cast<uint32_t>(p.wc_bounce_lut.size());
        pp.log_e_min = p.log_exposure[0];
        pp.log_e_max = p.log_exposure[cf::N_CURVE - 1];
        if (paired_print) {
            pp.grade_mask = pack(pair.print_grade[0], pair.print_grade[1],
                                             pair.print_grade[2], pair.contrast_mask);
        }
        const float grade = (ra4 && version >= 2) ? r.ra4_grade_scale : r.paper_grade_scale;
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
        pp._p0 = (linear) ? 1.0f : 0.0f;
        if (r.is_positive) {
            // Ilfochrome / Cibachrome positive-to-positive dye-bleach reversal paper polarity
            float rev_slope = 0.63f;
            float inv_ev_mul = std::exp2(-paper_ev / rev_slope);
            pp.gain_cmy_ev = pack(
                gains[0] * inv_ev_mul * std::pow(10.0f, paper_cb[0] / rev_slope),
                gains[1] * inv_ev_mul * std::pow(10.0f, paper_cb[1] / rev_slope),
                gains[2] * inv_ev_mul * std::pow(10.0f, paper_cb[2] / rev_slope),
                1.0f
            );
        } else {
            pp.gain_cmy_ev = pack(
                gains[0] * ev_mul * std::pow(10.0f, -paper_cb[0]),
                gains[1] * ev_mul * std::pow(10.0f, -paper_cb[1]),
                gains[2] * ev_mul * std::pow(10.0f, -paper_cb[2]),
                1.0f
            );
        }
        // Midgray negative sets the optical flare reference on every tile.
        if (v8_color_neg_paper && filtered) {
            result.usesFiltered=true;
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
                double wl = shared.wavelengths_nm[w];
                double bC = 0.5 * (1.0 + std::tanh((wl - 615.0) / 14.0));
                double bM = 0.5 * (std::tanh((wl - 504.0) / 12.0) - std::tanh((wl - 578.0) / 12.0));
                double bY = 0.5 * (1.0 - std::tanh((wl - 496.0) / 14.0));
                double fd = cc[0] * bC + cc[1] * bM + cc[2] * bY;
                double es_base = shared.enlarger_3200k_spd[w];
                double es_filt = es_base * std::pow(10.0, -fd);
                filtered[w] = pack(static_cast<float>(es_filt * p.spectral_sensitivity[w][0]),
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
            pp.gain_cmy_ev = pack(gains[0] * g_base, gains[1] * g_base, gains[2] * g_base, 1.0f);
            pp.mean_e_raw = pack(
                static_cast<float>(e_filt_mid[0]),
                static_cast<float>(e_filt_mid[1]),
                static_cast<float>(e_filt_mid[2]), 0.0f);
        } else {
            pp.mean_e_raw = pack(std::pow(10.0f, xmid[0]) / std::max(gains[0], 1e-12f),
                                             std::pow(10.0f, xmid[1]) / std::max(gains[1], 1e-12f),
                                             std::pow(10.0f, xmid[2]) / std::max(gains[2], 1e-12f), 0.0f);
        }
        if (is_wide) {
            // Fuse sRGB->Rec.2020 with paper_xyz_to_srgb so the discrete 5nm viewing D65 whitepoint maps to exact (1,1,1) in Rec.2020.
            float m2020[3][3]{};
            for (int ri = 0; ri < 3; ++ri) {
                for (int ci = 0; ci < 3; ++ci) {
                    m2020[ri][ci] =
                        shared.srgb_to_rec2020[ri][0] * shared.paper_xyz_to_srgb[0][ci] +
                        shared.srgb_to_rec2020[ri][1] * shared.paper_xyz_to_srgb[1][ci] +
                        shared.srgb_to_rec2020[ri][2] * shared.paper_xyz_to_srgb[2][ci];
                }
            }
            pp.xyz_to_srgb_r0 = pack(m2020[0][0], m2020[0][1], m2020[0][2], 0.0f);
            pp.xyz_to_srgb_r1 = pack(m2020[1][0], m2020[1][1], m2020[1][2], 0.0f);
            pp.xyz_to_srgb_r2 = pack(m2020[2][0], m2020[2][1], m2020[2][2], 0.0f);
        } else {
            pp.xyz_to_srgb_r0 = pack(shared.paper_xyz_to_srgb[0][0], shared.paper_xyz_to_srgb[0][1], shared.paper_xyz_to_srgb[0][2], 0.0f);
            pp.xyz_to_srgb_r1 = pack(shared.paper_xyz_to_srgb[1][0], shared.paper_xyz_to_srgb[1][1], shared.paper_xyz_to_srgb[1][2], 0.0f);
            pp.xyz_to_srgb_r2 = pack(shared.paper_xyz_to_srgb[2][0], shared.paper_xyz_to_srgb[2][1], shared.paper_xyz_to_srgb[2][2], 0.0f);
        }
        pp.paper_x_mid = pack(xmid[0], xmid[1], xmid[2], 0.0f);
    }
    return result;
}
} // namespace koma::film
