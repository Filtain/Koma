#import <Foundation/Foundation.h>
#include "cf_recipe.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <zlib.h>

namespace cf {

namespace {

static bool invert3x3(const double A[3][3], double inv[3][3]) {
    double det =
        A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) -
        A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0]) +
        A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
    if (std::fabs(det) < 1e-14) return false;
    double id = 1.0 / det;
    inv[0][0] =  (A[1][1] * A[2][2] - A[1][2] * A[2][1]) * id;
    inv[0][1] = -(A[0][1] * A[2][2] - A[0][2] * A[2][1]) * id;
    inv[0][2] =  (A[0][1] * A[1][2] - A[0][2] * A[1][1]) * id;
    inv[1][0] = -(A[1][0] * A[2][2] - A[1][2] * A[2][0]) * id;
    inv[1][1] =  (A[0][0] * A[2][2] - A[0][2] * A[2][0]) * id;
    inv[1][2] = -(A[0][0] * A[1][2] - A[0][2] * A[1][0]) * id;
    inv[2][0] =  (A[1][0] * A[2][1] - A[1][1] * A[2][0]) * id;
    inv[2][1] = -(A[0][0] * A[2][1] - A[0][1] * A[2][0]) * id;
    inv[2][2] =  (A[0][0] * A[1][1] - A[0][1] * A[1][0]) * id;
    return true;
}

static double interp_1d(double x, const float* xs, const float* ys, int n, int stride = 1, int off = 0) {
    if (x <= xs[0]) return ys[off];
    if (x >= xs[n - 1]) return ys[(n - 1) * stride + off];
    double t = (x - xs[0]) / std::max<double>(xs[n - 1] - xs[0], 1e-9) * (n - 1);
    int i0 = std::clamp(static_cast<int>(std::floor(t)), 0, n - 2);
    double f = t - i0;
    return (1.0 - f) * ys[i0 * stride + off] + f * ys[(i0 + 1) * stride + off];
}

static void eval_hd_cpu(const RecipeData& rec, const double log_e[3], double push_stops, double out_d[3]) {
    if (std::fabs(push_stops) <= 1e-12) {
        for (int c = 0; c < 3; ++c) {
            out_d[c] = interp_1d(log_e[c], rec.log_exposure, &rec.density_curves[0][0], N_CURVE, 3, c);
        }
        return;
    }
    double gamma_scale = std::clamp(1.0 + 0.14 * push_stops, 0.55, 1.75);
    double delta_log_e = push_stops * std::log10(2.0);
    for (int c = 0; c < 3; ++c) {
        double dmin = rec.density_curves[0][c];
        double dmax = rec.density_curves[N_CURVE - 1][c];
        if (dmin > dmax) std::swap(dmin, dmax);
        double dmid = 0.5 * (dmin + dmax);
        // Find midpoint pivot
        double pivot = 0.0;
        for (int i = 0; i < N_CURVE - 1; ++i) {
            double y0 = rec.density_curves[i][c];
            double y1 = rec.density_curves[i + 1][c];
            if ((y0 <= dmid && y1 >= dmid) || (y0 >= dmid && y1 <= dmid)) {
                double frac = (std::fabs(y1 - y0) > 1e-12) ? ((dmid - y0) / (y1 - y0)) : 0.0;
                pivot = rec.log_exposure[i] + frac * (rec.log_exposure[i + 1] - rec.log_exposure[i]);
                break;
            }
        }
        double x_eff = pivot + gamma_scale * ((log_e[c] + delta_log_e) - pivot);
        double d_base = interp_1d(x_eff, rec.log_exposure, &rec.density_curves[0][0], N_CURVE, 3, c);
        double u_n = std::clamp((d_base - dmin) / std::max(dmax - dmin, 1e-6), 0.0, 1.0);
        if (!rec.is_positive) {
            double fog = (0.030 * std::max(push_stops, 0.0) - 0.012 * std::max(-push_stops, 0.0)) * std::pow(1.0 - u_n, 1.5);
            double dmax_s = (0.045 * push_stops) * std::pow(u_n, 1.5);
            out_d[c] = std::max(d_base + fog + dmax_s, 0.02);
        } else {
            double sf = (-0.055 * std::max(push_stops, 0.0) + 0.020 * std::max(-push_stops, 0.0)) * std::pow(u_n, 1.5);
            double hl = (-0.008 * push_stops) * std::pow(1.0 - u_n, 1.5);
            out_d[c] = std::max(d_base + sf + hl, 0.02);
        }
    }
}

static void eval_scanner_density_cpu(const RecipeData& rec, const ScannerHead& head, const double d_neg[3], double out_dscan[3]) {
    double raw[3] = {0.0, 0.0, 0.0};
    for (int w = 0; w < N_WL; ++w) {
        double sd = std::max(d_neg[0], 0.0) * rec.dye_density_eff[w][0] +
                    std::max(d_neg[1], 0.0) * rec.dye_density_eff[w][1] +
                    std::max(d_neg[2], 0.0) * rec.dye_density_eff[w][2] +
                    rec.base_density[w];
        double t = std::pow(10.0, -std::max(sd, 0.0));
        raw[0] += t * head.response[w][0];
        raw[1] += t * head.response[w][1];
        raw[2] += t * head.response[w][2];
    }
    for (int c = 0; c < 3; ++c) {
        out_dscan[c] = -std::log10(std::max(raw[c], 1e-8));
    }
}

static void eval_wc_xyz_cpu(
    const PaperData& paper,
    const SharedOpticsData& shared,
    const double d_paper[3],
    double out_xyz[3],
    bool silver = false
) {
    double n = paper.refractive_index;
    double cos45 = std::sqrt(std::max(1.0 - 0.5 / (n * n), 1e-4));
    double oblique_exp = (1.0 / cos45) + 1.0;
    double r1 = paper.r1_surface;
    double r2 = paper.r2_internal;
    double sr = paper.scattering_ratio;
    int nb = static_cast<int>(paper.wc_bounce_lut.size());
    double inv_dmax = (nb - 1) / std::max<double>(paper.wc_d_max, 1e-6);

    out_xyz[0] = out_xyz[1] = out_xyz[2] = 0.0;
    for (int w = 0; w < N_WL; ++w) {
        double rg = paper.substrate_reflectance[w];
        double ds = 0.5 * (std::max(d_paper[0], 0.0) * paper.dye_density[w][0] +
                           std::max(d_paper[1], 0.0) * paper.dye_density[w][1] +
                           std::max(d_paper[2], 0.0) * paper.dye_density[w][2]);
        if (silver) ds = 0.5 * d_paper[1];
        if (paper.projection_transmission) {
            double light = rg * std::pow(10.0, -2.0 * ds) * shared.viewing_d65_spd[w];
            for (int c = 0; c < 3; ++c) out_xyz[c] += light * shared.cie_cmf[w][c];
            continue;
        }
        double r_clear = rg * std::pow(10.0, -oblique_exp * ds);
        double r_pass = r_clear;
        if (sr > 1e-12) {
            double k = std::log(10.0) * std::max(ds, 0.0);
            double bt = std::sqrt(k * k + 2.0 * k * sr);
            double r0 = (rg + sr * (1.0 - rg)) / (1.0 + sr * (1.0 - rg));
            double rinf = sr / std::max(sr + k + bt, 1e-15);
            double et = std::exp(-2.0 * std::min(bt, 250.0));
            double om = 1.0 - rg * rinf;
            double substrate_term = (rg - rinf) * et;
            double r_km = (k <= 1e-11) ? r0 : (rinf * om + substrate_term) /
                                              std::max(om + rinf * substrate_term, 1e-15);
            double r_bl = rg * std::pow(10.0, -2.0 * ds);
            r_pass = std::min(r_clear + std::max(r_km - r_bl, 0.0) * std::exp(-0.35 * ds), 1.0);
        }
        double b_bounce = 0.0;
        if (ds < paper.wc_d_max) {
            double pos = std::max(ds, 0.0) * inv_dmax;
            int i0 = std::clamp(static_cast<int>(std::floor(pos)), 0, nb - 2);
            double f = pos - i0;
            b_bounce = (1.0 - f) * paper.wc_bounce_lut[i0] + f * paper.wc_bounce_lut[i0 + 1];
        }
        double denom = std::max(1.0 - rg * b_bounce, 1e-12);
        double r_body = ((1.0 - r2) * r_pass) / denom;
        double r_tot = std::clamp(r1 + (1.0 - r1) * r_body, 0.0, 1.0);
        double iv = shared.viewing_d65_spd[w];
        out_xyz[0] += r_tot * iv * shared.cie_cmf[w][0];
        out_xyz[1] += r_tot * iv * shared.cie_cmf[w][1];
        out_xyz[2] += r_tot * iv * shared.cie_cmf[w][2];
    }
}

static std::array<float, 3> calibrate_enlarger_gain_cpu(
    const RecipeData& rec,
    const PaperData& paper,
    const SharedOpticsData& shared,
    std::array<float, 3>* out_x_mid = nullptr
) {
    // 1. Midgray negative density -> enlarger exposure e_raw_mid
    double zero[3] = {0.0, 0.0, 0.0};
    double d_neg_mid[3];
    eval_hd_cpu(rec, zero, 0.0, d_neg_mid);

    double e_raw_mid[3] = {0.0, 0.0, 0.0};
    for (int w = 0; w < N_WL; ++w) {
        double sd = d_neg_mid[0] * rec.dye_density_eff[w][0] +
                    d_neg_mid[1] * rec.dye_density_eff[w][1] +
                    d_neg_mid[2] * rec.dye_density_eff[w][2] +
                    rec.base_density[w];
        double t = std::pow(10.0, -std::max(sd, 0.0));
        double es = shared.enlarger_3200k_spd[w];
        e_raw_mid[0] += t * es * paper.spectral_sensitivity[w][0];
        e_raw_mid[1] += t * es * paper.spectral_sensitivity[w][1];
        e_raw_mid[2] += t * es * paper.spectral_sensitivity[w][2];
    }
    for (int c = 0; c < 3; ++c) e_raw_mid[c] = std::max(e_raw_mid[c], 1e-12);

    // 2. Find paper log_E x_star where WC luminance Y == 0.184
    double target_y = 0.184;
    double x_lo = paper.log_exposure[0];
    double x_hi = paper.log_exposure[N_CURVE - 1];
    double x_star = 0.0;
    for (int it = 0; it < 40; ++it) {
        double xm = 0.5 * (x_lo + x_hi);
        double d_cur[3], xyz[3];
        for (int c = 0; c < 3; ++c) {
            d_cur[c] = interp_1d(xm, paper.log_exposure, &paper.density_curves[0][0], N_CURVE, 3, c);
        }
        eval_wc_xyz_cpu(paper, shared, d_cur, xyz, rec.is_bw);
        if (xyz[1] > target_y) x_lo = xm;
        else x_hi = xm;
        x_star = xm;
    }

    // Paper substrate white XYZ
    double white_xyz[3] = {0.0, 0.0, 0.0};
    for (int w = 0; w < N_WL; ++w) {
        double f = paper.substrate_reflectance[w] * shared.viewing_d65_spd[w];
        white_xyz[0] += f * shared.cie_cmf[w][0];
        white_xyz[1] += f * shared.cie_cmf[w][1];
        white_xyz[2] += f * shared.cie_cmf[w][2];
    }
    double target_xyz[3];
    for (int c = 0; c < 3; ++c) target_xyz[c] = white_xyz[c] * (target_y / std::max(white_xyz[1], 1e-12));

    double x_vec[3] = {x_star, x_star, x_star};
    for (int iter = 0; iter < 4 && !rec.is_bw; ++iter) {
        double d_cur[3], xyz_cur[3];
        for (int c = 0; c < 3; ++c) {
            d_cur[c] = interp_1d(x_vec[c], paper.log_exposure, &paper.density_curves[0][0], N_CURVE, 3, c);
        }
        eval_wc_xyz_cpu(paper, shared, d_cur, xyz_cur);
        double err[3] = {target_xyz[0] - xyz_cur[0], target_xyz[1] - xyz_cur[1], target_xyz[2] - xyz_cur[2]};
        if (std::max({std::fabs(err[0]), std::fabs(err[1]), std::fabs(err[2])}) < 1e-5) break;

        double jac[3][3], jac_inv[3][3];
        double eps = 0.015;
        for (int c = 0; c < 3; ++c) {
            double dp[3], dm[3], xp[3] = {x_vec[0], x_vec[1], x_vec[2]}, xm[3] = {x_vec[0], x_vec[1], x_vec[2]};
            xp[c] += eps;
            xm[c] -= eps;
            for (int k = 0; k < 3; ++k) {
                dp[k] = interp_1d(xp[k], paper.log_exposure, &paper.density_curves[0][0], N_CURVE, 3, k);
                dm[k] = interp_1d(xm[k], paper.log_exposure, &paper.density_curves[0][0], N_CURVE, 3, k);
            }
            double xyz_p[3], xyz_m[3];
            eval_wc_xyz_cpu(paper, shared, dp, xyz_p);
            eval_wc_xyz_cpu(paper, shared, dm, xyz_m);
            for (int r = 0; r < 3; ++r) jac[r][c] = (xyz_p[r] - xyz_m[r]) / (2.0 * eps);
        }
        for (int c = 0; c < 3; ++c) jac[c][c] += 1e-6;
        if (!invert3x3(jac, jac_inv)) break;
        for (int r = 0; r < 3; ++r) {
            double step = jac_inv[r][0] * err[0] + jac_inv[r][1] * err[1] + jac_inv[r][2] * err[2];
            x_vec[r] += std::clamp(step, -0.25, 0.25);
        }
    }

    if (out_x_mid) {
        *out_x_mid = {
            static_cast<float>(x_vec[0]),
            static_cast<float>(x_vec[1]),
            static_cast<float>(x_vec[2]),
        };
    }
    return {
        static_cast<float>(std::pow(10.0, x_vec[0]) / e_raw_mid[0]),
        static_cast<float>(std::pow(10.0, x_vec[1]) / e_raw_mid[1]),
        static_cast<float>(std::pow(10.0, x_vec[2]) / e_raw_mid[2]),
    };
}

static NSDictionary* load_json_dict(const std::string& path, std::string& err) {
    NSData* data = [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:path.c_str()]];
    if (!data) {
        err = "Failed to read file: " + path;
        return nil;
    }
    NSError* nsErr = nil;
    id obj = [NSJSONSerialization JSONObjectWithData:data options:0 error:&nsErr];
    if (!obj || ![obj isKindOfClass:[NSDictionary class]]) {
        err = "Invalid JSON in " + path + ": " + (nsErr ? nsErr.localizedDescription.UTF8String : "not a dict");
        return nil;
    }
    return (NSDictionary*)obj;
}

static void copy_1d(NSArray* arr, float* dst, int n) {
    for (int i = 0; i < n; ++i) dst[i] = [arr[i] floatValue];
}

static void copy_2d_3(NSArray* arr, float dst[][3], int n) {
    for (int i = 0; i < n; ++i) {
        NSArray* row = arr[i];
        dst[i][0] = [row[0] floatValue];
        dst[i][1] = [row[1] floatValue];
        dst[i][2] = [row[2] floatValue];
    }
}

} // namespace

bool load_shared_optics_json(const std::string& path, SharedOpticsData& out, std::string& err) {
    @autoreleasepool {
        NSDictionary* root = load_json_dict(path, err);
        if (!root) return false;

        copy_1d(root[@"wavelengths_nm"], out.wavelengths_nm, N_WL);
        copy_2d_3(root[@"cie_cmf"], out.cie_cmf, N_WL);
        copy_1d(root[@"enlarger_3200k_spd"], out.enlarger_3200k_spd, N_WL);
        copy_1d(root[@"viewing_d65_spd"], out.viewing_d65_spd, N_WL);
        copy_1d(root[@"scene_d55_spd"], out.scene_d55_spd, N_WL);
        NSDictionary* control = root[@"scanner_control"];
        if ([control[@"dye"] count] != N_WL || [control[@"transmission"] count] != N_WL) {
            err = "Missing 81-band scanner control strip in " + path;
            return false;
        }
        copy_2d_3(control[@"dye"], out.scanner_control_dye, N_WL);
        copy_1d(control[@"transmission"], out.scanner_control_transmission, N_WL);
        copy_2d_3(root[@"paper_xyz_to_srgb"] ?: root[@"xyz_to_srgb"], out.paper_xyz_to_srgb, 3);
        copy_2d_3(root[@"xyz_to_srgb"], out.xyz_to_srgb, 3);
        copy_2d_3(root[@"srgb_to_xyz"], out.srgb_to_xyz, 3);
        if (root[@"srgb_to_rec2020"]) {
            copy_2d_3(root[@"srgb_to_rec2020"], out.srgb_to_rec2020, 3);
        } else {
            // Exact CIE D65 sRGB -> Rec.2020 fallback matrix
            const float m[3][3] = {
                {0.6274039f, 0.3292830f, 0.0433131f},
                {0.0690973f, 0.9195404f, 0.0113623f},
                {0.0163914f, 0.0880133f, 0.8955953f},
            };
            std::memcpy(out.srgb_to_rec2020, m, sizeof(m));
        }

        out.tir_mix.clear();
        for (NSDictionary* item in (NSArray*)root[@"tir_halation_mixture"]) {
            TIRChannelMix m;
            m.tau = [item[@"tau"] floatValue];
            for (NSNumber* s in (NSArray*)item[@"sigmas_d"]) m.sigmas_d.push_back(s.floatValue);
            for (NSNumber* w in (NSArray*)item[@"weights"]) m.weights.push_back(w.floatValue);
            out.tir_mix.push_back(std::move(m));
        }

        out.papers.clear();
        NSDictionary* pdict = root[@"papers"];
        const char* order[] = {"ra4_glossy", "ra4_pearl", "baryta_matte", "vision2383",
                               "endura_glossy", "endura_pearl"};
        for (const char* key : order) {
            NSDictionary* pd = pdict[[NSString stringWithUTF8String:key]];
            if (!pd) continue;
            PaperData p;
            p.key = key;
            p.name = [pd[@"name"] UTF8String];
            p.refractive_index = [pd[@"refractive_index"] floatValue];
            p.r1_surface = [pd[@"r1_surface"] floatValue];
            p.r2_internal = [pd[@"r2_internal"] floatValue];
            p.scattering_ratio = [pd[@"scattering_ratio"] floatValue];
            p.projection_transmission = [pd[@"projection_transmission"] boolValue];
            copy_2d_3(pd[@"spectral_sensitivity"], p.spectral_sensitivity, N_WL);
            copy_2d_3(pd[@"dye_density"], p.dye_density, N_WL);
            copy_1d(pd[@"substrate_reflectance"], p.substrate_reflectance, N_WL);
            copy_1d(pd[@"log_exposure"], p.log_exposure, N_CURVE);
            copy_2d_3(pd[@"density_curves"], p.density_curves, N_CURVE);
            p.wc_d_max = [pd[@"wc_d_max"] floatValue];
            NSArray* lut = pd[@"wc_bounce_lut"];
            p.wc_bounce_lut.resize(lut.count);
            for (NSUInteger i = 0; i < lut.count; ++i) p.wc_bounce_lut[i] = [lut[i] floatValue];
            out.papers.push_back(std::move(p));
        }
        return true;
    }
}

bool load_recipe_package(
    const std::string& recipes_dir,
    const std::string& recipe_id,
    const SharedOpticsData& shared,
    RecipeData& out,
    std::string& err
) {
    @autoreleasepool {
        std::string json_path = recipes_dir + "/" + recipe_id + ".json";
        NSDictionary* root = load_json_dict(json_path, err);
        if (!root) return false;

        out = RecipeData{};
        out.recipe_id = [root[@"recipe_id"] UTF8String];
        out.display_name_en = [root[@"display_name_en"] UTF8String];
        out.film_code = [root[@"film_code"] UTF8String];

        NSDictionary* f = root[@"film"];
        out.is_positive = [f[@"is_positive"] boolValue];
        out.is_bw = [f[@"is_bw"] boolValue];
        out.reference_illuminant_k = [f[@"reference_illuminant_k"] floatValue];
        copy_2d_3(f[@"spectral_sensitivity"], out.spectral_sensitivity, N_WL);
        copy_2d_3(f[@"dye_density"], out.dye_density, N_WL);
        copy_1d(f[@"base_density"], out.base_density, N_WL);
        copy_1d(f[@"log_exposure"], out.log_exposure, N_CURVE);
        copy_2d_3(f[@"density_curves"], out.density_curves, N_CURVE);
        copy_2d_3(f[@"dir_matrix"], out.dir_matrix, 3);
        out.dir_diffusion_um = [f[@"dir_diffusion_um"] floatValue];
        out.base_thickness_um = [f[@"base_thickness_um"] floatValue];
        out.antihalation_strength = [f[@"antihalation_strength"] floatValue];
        if (NSDictionary* mtf = f[@"emulsion_mtf"]) {
            if (![mtf isKindOfClass:[NSDictionary class]] ||
                ![mtf[@"sigma_um"] isKindOfClass:[NSArray class]] || [mtf[@"sigma_um"] count] != 3 ||
                ![mtf[@"fraction"] isKindOfClass:[NSArray class]] || [mtf[@"fraction"] count] != 3) {
                err = "Invalid emulsion MTF arrays in " + recipe_id;
                return false;
            }
            for (int c = 0; c < 3; ++c) {
                id sigma = mtf[@"sigma_um"][c], fraction = mtf[@"fraction"][c];
                if (![sigma isKindOfClass:[NSNumber class]] || ![fraction isKindOfClass:[NSNumber class]] ||
                    !([sigma doubleValue] > 0 && [sigma doubleValue] <= 25 &&
                      [fraction doubleValue] >= 0 && [fraction doubleValue] <= 1)) {
                    err = "Invalid emulsion MTF parameter in " + recipe_id;
                    return false;
                }
                out.mtf_sigma_um[c] = [sigma floatValue];
                out.mtf_fraction[c] = [fraction floatValue];
            }
        }
        out.grain_rms_um = [f[@"grain_rms_um"] floatValue];
        out.dye_cloud_sigma_um = [f[@"dye_cloud_sigma_um"] floatValue];

        const double mask_eff = (out.is_positive || out.is_bw) ? 0.0 :
            (f[@"mask_efficiency"] ? [f[@"mask_efficiency"] doubleValue] : 0.85);
        // Pre-bake Hanson (1949) colored-coupler orange mask depletion into effective dye spectra!
        for (int w = 0; w < N_WL; ++w) {
            double wl = shared.wavelengths_nm[w];
            double w_c_sec = 1.0 / (1.0 + std::exp((wl - 585.0) / 14.0));
            double w_m_sec = 1.0 / (1.0 + std::exp((wl - 485.0) / 12.0));
            out.dye_density_eff[w][0] = static_cast<float>(out.dye_density[w][0] * (1.0 - mask_eff * w_c_sec));
            out.dye_density_eff[w][1] = static_cast<float>(out.dye_density[w][1] * (1.0 - mask_eff * w_m_sec));
            out.dye_density_eff[w][2] = out.dye_density[w][2];
        }

        NSDictionary* s = root[@"scanner"];
        copy_2d_3(s[@"channel_response"], out.heads[0].response, N_WL);
        copy_2d_3(s[@"color_matrix"], out.scanner_color_matrix, 3);
        out.scanner_gamma = [s[@"gamma"] floatValue];
        out.neutral_track = [s[@"neutral_track"] boolValue] && !out.is_positive && !out.is_bw;
        out.scanner_highlight_rolloff = [s[@"highlight_rolloff"] floatValue];

        NSDictionary* d = root[@"darkroom"];
        if (id gains = d[@"rms_gain"]) {
            if (![gains isKindOfClass:NSArray.class] || [gains count] != 4) {
                err = "Expected four RMS gains in " + recipe_id;
                return false;
            }
            for (int i=0; i<4; ++i) {
                id value = [gains objectAtIndex:i];
                float gain = [value isKindOfClass:NSNumber.class] ? [value floatValue] : 0;
                if (!(gain > 0 && gain <= 5)) {
                    err = "Invalid RMS gain in " + recipe_id;
                    return false;
                }
                out.rms_gain[i] = gain;
            }
        }
        auto& pair = out.endura;
        pair = {};
        if (NSDictionary* cal = d[@"endura"]) {
            if (shared.papers.size() != 6 || [cal[@"print_grade"] count] != 3 ||
                [cal[@"scan_balance"] count] != 3 || [cal[@"print_balance"] count] != 3) {
                err = "Incomplete Endura calibration or paper tables for " + recipe_id;
                return false;
            }
            pair.enabled = true;
            pair.scan_gamma = [cal[@"scan_gamma"] floatValue];
            pair.scan_rolloff = [cal[@"scan_rolloff"] floatValue];
            pair.channel_shoulder = [cal[@"channel_shoulder"] floatValue];
            pair.contrast_mask = [cal[@"contrast_mask"] floatValue];
            copy_1d(cal[@"print_grade"], pair.print_grade, 3);
            copy_1d(cal[@"scan_balance"], pair.scan_balance, 3);
            copy_1d(cal[@"print_balance"], pair.print_balance, 3);
        }
        out.exposure_bias_ev = [d[@"exposure_bias_ev"] floatValue];
        out.print_exposure_ev = [d[@"print_exposure_ev"] floatValue];
        out.lab_contrast = [d[@"lab_contrast"] floatValue];
        copy_1d(d[@"color_balance"], out.color_balance, 3);
        out.lab_wb_correction = [d[@"lab_wb_correction"] floatValue];
        copy_1d(d[@"veiling_flare"], out.veiling_flare, 3);
        for (int c = 0; c < 3; ++c) out.veiling_flare[c] = std::max(out.veiling_flare[c], 0.0f);
        out.bloom_fraction = [d[@"bloom_fraction"] floatValue];
        out.bloom_radius_um = [d[@"bloom_radius_um"] floatValue];
        out.rd_steps = [d[@"rd_steps"] intValue];
        out.exhaustion_strength = [d[@"exhaustion_strength"] floatValue];
        if (NSDictionary* night = d[@"night"]) {
            auto unit = [](id x) {
                return [x isKindOfClass:[NSNumber class]] && [x doubleValue] >= 0 && [x doubleValue] <= 1;
            };
            auto triple = [&](id row) {
                return [row isKindOfClass:[NSArray class]] && [row count] == 3 &&
                       unit(row[0]) && unit(row[1]) && unit(row[2]);
            };
            if (![night isKindOfClass:[NSDictionary class]] || !triple(night[@"scatter"]) ||
                !unit(night[@"shadow_chroma"]) || ![night[@"radial"] isKindOfClass:[NSArray class]] ||
                [night[@"radial"] count] != 1401 || !(out.base_thickness_um > 0 && out.base_thickness_um <= 200)) {
                err = "Invalid night optics for " + recipe_id;
                return false;
            }
            copy_1d(night[@"scatter"], out.scatter, 3);
            out.shadow_chroma = [night[@"shadow_chroma"] floatValue];
            for (NSArray* row in night[@"radial"]) {
                if (!triple(row) || (out.radial.empty() && [row containsObject:@0])) {
                    err = "Invalid radial response for " + recipe_id;
                    return false;
                }
                out.radial.push_back({[row[0] floatValue], [row[1] floatValue], [row[2] floatValue]});
            }
        }
        out.halation_boost = [d[@"halation_boost"] floatValue];
        out.cyan_dir_strength = [f[@"cyan_dir_strength"] floatValue];
        out.cinema_print = [d[@"cinema_print"] boolValue];
        out.chromogenic_bw = [f[@"chromogenic_bw"] boolValue];
        out.paper_exposure_offset_ev = [d[@"paper_exposure_offset_ev"] floatValue];
        if (d[@"paper_balance_offset"]) copy_1d(d[@"paper_balance_offset"], out.paper_balance_offset, 3);
        if (d[@"paper_grade_scale"]) out.paper_grade_scale = [d[@"paper_grade_scale"] floatValue];
        out.ra4_grade_scale = d[@"ra4_grade_scale"] ? [d[@"ra4_grade_scale"] floatValue] : out.paper_grade_scale;
        if (d[@"enlarger_flare"]) out.enlarger_flare = [d[@"enlarger_flare"] floatValue];
        if (out.cinema_print && shared.papers.size() < 4) {
            err = "Missing VISION 2383 transmission profile for " + recipe_id;
            return false;
        }

        // Load binary spectral-entry LUT (supports CFLZ zlib-compressed fp16 + legacy CFL3/CFL4)
        std::string lut_path = recipes_dir + "/spectral_luts/" + recipe_id + ".lut3d";
        FILE* fp = std::fopen(lut_path.c_str(), "rb");
        if (!fp) {
            err = "Missing spectral LUT binary: " + lut_path;
            return false;
        }
        char magic[4]{};
        const bool read_magic = std::fread(magic, 1, 4, fp) == 4;
        const bool is_cflz = read_magic && std::memcmp(magic, "CFLZ", 4) == 0;
        const bool is_cfl4 = read_magic && std::memcmp(magic, "CFL4", 4) == 0;
        const bool is_cfl3 = read_magic && std::memcmp(magic, "CFL3", 4) == 0;
        if (!is_cflz && !is_cfl4 && !is_cfl3) {
            std::fclose(fp);
            err = "Invalid LUT magic in " + lut_path;
            return false;
        }
        uint32_t lsz = 0;
        float gpow = 2.0f;
        float wbc[3]{};
        std::fread(&lsz, sizeof(uint32_t), 1, fp);
        std::fread(&gpow, sizeof(float), 1, fp);
        std::fread(wbc, sizeof(float), 3, fp);
        out.lut_size = lsz;
        out.lut_grid_power = gpow;
        for (int c = 0; c < 3; ++c) out.wb_printer_comp[c] = wbc[c];

        size_t n_vox = static_cast<size_t>(lsz) * lsz * lsz;
        if (is_cflz) {
            uint32_t n_ch = 0, uncomp_bytes = 0;
            if (std::fread(&n_ch, sizeof(uint32_t), 1, fp) != 1 ||
                std::fread(&uncomp_bytes, sizeof(uint32_t), 1, fp) != 1 ||
                (n_ch != 3 && n_ch != 4) ||
                (out.cyan_dir_strength > 0.0f && n_ch < 4) ||
                uncomp_bytes != static_cast<uint32_t>(n_vox * n_ch * sizeof(uint16_t))) {
                std::fclose(fp);
                err = "Invalid CFLZ header in " + lut_path;
                return false;
            }
            long cur_pos = std::ftell(fp);
            std::fseek(fp, 0, SEEK_END);
            long end_pos = std::ftell(fp);
            std::fseek(fp, cur_pos, SEEK_SET);
            if (end_pos <= cur_pos) {
                std::fclose(fp);
                err = "Empty CFLZ payload in " + lut_path;
                return false;
            }
            std::vector<uint8_t> comp(static_cast<size_t>(end_pos - cur_pos));
            if (std::fread(comp.data(), 1, comp.size(), fp) != comp.size()) {
                std::fclose(fp);
                err = "Truncated CFLZ payload in " + lut_path;
                return false;
            }
            std::fclose(fp);

            std::vector<uint8_t> shuf(uncomp_bytes);
            uLongf dst_len = uncomp_bytes;
            if (uncompress(shuf.data(), &dst_len, comp.data(), static_cast<uLong>(comp.size())) != Z_OK ||
                dst_len != uncomp_bytes) {
                err = "Failed to decompress CFLZ LUT in " + lut_path;
                return false;
            }
            // Un-shuffle [all high bytes | all low bytes] -> planar (n_ch, lsz, lsz, lsz) uint16
            // and integrate wrapping 1D delta along fastest b-axis, then decode IEEE fp16 -> float32
            const size_t total_elems = n_vox * n_ch;
            const uint8_t* hi = shuf.data();
            const uint8_t* lo = shuf.data() + total_elems;
            out.lut_rgba32f.assign(n_vox * 4, 0.0f);
            for (uint32_t c = 0; c < n_ch; ++c) {
                const size_t ch_off = static_cast<size_t>(c) * n_vox;
                for (size_t rg = 0; rg < static_cast<size_t>(lsz) * lsz; ++rg) {
                    const size_t row_off = rg * lsz;
                    uint16_t acc = 0;
                    for (uint32_t b = 0; b < lsz; ++b) {
                        const size_t src_i = ch_off + row_off + b;
                        uint16_t delta = static_cast<uint16_t>((static_cast<uint16_t>(hi[src_i]) << 8) | lo[src_i]);
                        acc = static_cast<uint16_t>(acc + delta);
                        __fp16 hval;
                        std::memcpy(&hval, &acc, sizeof(uint16_t));
                        out.lut_rgba32f[(row_off + b) * 4 + c] = static_cast<float>(hval);
                    }
                }
            }
        } else {
            const bool has_cyan = is_cfl4;
            if (out.cyan_dir_strength > 0.0f && !has_cyan) {
                std::fclose(fp);
                err = "Missing 4th cyan channel in " + lut_path;
                return false;
            }
            const size_t stride = has_cyan ? 4 : 3;
            std::vector<float> layer_exposures(n_vox * stride);
            if (std::fread(layer_exposures.data(), sizeof(float), layer_exposures.size(), fp) != layer_exposures.size()) {
                std::fclose(fp);
                err = "Truncated LUT data in " + lut_path;
                return false;
            }
            std::fclose(fp);
            if (has_cyan) {
                out.lut_rgba32f = std::move(layer_exposures);
            } else {
                out.lut_rgba32f.resize(n_vox * 4, 0.0f);
                for (size_t i = 0; i < n_vox; ++i)
                    std::copy_n(layer_exposures.data() + i * 3, 3, out.lut_rgba32f.data() + i * 4);
            }
        }

        const double zero[3]{};
        double d_mid_film[3];
        eval_hd_cpu(out, zero, 0.0, d_mid_film);
        // Match the two Gaussian models in make_reference_scanner_profiles().
        // Change only the normalized input passbands. Keep the stock's lab trims.
        int count = out.is_positive ? 0 : (out.is_bw || out.cinema_print ? 1 : 3);
        for (int index = 0; index < count; ++index) {
            auto& head = out.heads[index];
            if (index) {
                constexpr double mu[][3] = {{660,545,448}, {650,542,452}};
                constexpr double sigma[][3] = {{12,13,12}, {22,24,22}};
                for (int c=0; c<3; ++c) {
                    double weights[N_WL], sum = 0;
                    for (int w=0; w<N_WL; ++w) {
                        double x = (shared.wavelengths_nm[w]-mu[index-1][c])/sigma[index-1][c];
                        sum += weights[w] = std::exp(-0.5*x*x);
                    }
                    for (int w=0; w<N_WL; ++w) head.response[w][c] = float(weights[w]/sum);
                }
            }
            double d_scan_mid[3];
            eval_scanner_density_cpu(out, head, d_mid_film, d_scan_mid);
            for (int c = 0; c < 3; ++c) head.d_scan_mid[c] = static_cast<float>(d_scan_mid[c]);

            if (out.is_bw) {
                for (auto& row : head.jac_inv)
                    for (float& coeff : row) coeff = 1.0f / (3.0f * 0.68f);
            } else {
                // Analytical derivative of -log10(response * transmission) at the
                // fixed C-41 control strip. The loaded stock only defines auto-density.
                double jac[3][3]{}, jac_inv[3][3]{};
                for (int r = 0; r < 3; ++r) {
                    double total = 0.0;
                    for (int w = 0; w < N_WL; ++w) {
                        double weight = shared.scanner_control_transmission[w] * head.response[w][r];
                        total += weight;
                        for (int c = 0; c < 3; ++c)
                            jac[r][c] += weight * shared.scanner_control_dye[w][c];
                    }
                    for (int c = 0; c < 3; ++c) jac[r][c] *= 0.58 / std::max(total, 1e-12);
                }
                if (!invert3x3(jac, jac_inv)) {
                    err = "Singular scanner response for " + recipe_id;
                    return false;
                }
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        head.jac_inv[r][c] = static_cast<float>(jac_inv[r][c]);
                if (out.neutral_track) {
                    // A scanned neutral strip through this stock, relative to
                    // the same mid-density and scanner matrix used by Metal.
                    double v[N_CURVE][3]{}, axis[N_CURVE]{};
                    for (int i = 0; i < N_CURVE; ++i) {
                        const auto& d = out.density_curves[i];
                        double layer[3] = {d[0],d[1],d[2]}, measured[3];
                        eval_scanner_density_cpu(out, head, layer, measured);
                        for (int c = 0; c < 3; ++c) {
                            for (int k = 0; k < 3; ++k)
                                v[i][c] += jac_inv[c][k] * (measured[k] - d_scan_mid[k]);
                            axis[i] += v[i][c] / 3.;
                        }
                        if (i && axis[i] < axis[i-1] - 1e-6) {
                            err = "Non-monotone scanner neutral strip for " + recipe_id;
                            return false;
                        }
                    }
                    // Preserve the mean log exposure. Balance chroma only.
                    for (int j = 0; j <= 96; ++j) {
                        double x = std::clamp((j - 48) / 16.,axis[0],axis[N_CURVE-1]);
                        int i = 1;
                        while (i < N_CURVE-1 && axis[i] < x) ++i;
                        double t = (x-axis[i-1])/std::max(1e-12,axis[i]-axis[i-1]);
                        for (int c = 0; c < 3; ++c)
                            head.scan_offsets[j][c] = float(x - ((1-t)*v[i-1][c] + t*v[i][c]));
                    }
                }
            }
        }

        // Precompute 81-band direct optical slide lightbox projection weights (Pathway C)
        // Matches Python _project_slide_lightbox with CAT16 adaptation to the neutral slide.
        if (out.is_positive) {
            static constexpr double M_CAT16[3][3] = {
                { 0.401288,  0.650173, -0.051461},
                {-0.250268,  1.204414,  0.045854},
                {-0.002079,  0.048952,  0.953127},
            };
            double M_CAT16_INV[3][3]{};
            invert3x3(M_CAT16, M_CAT16_INV);

            double mid_xyz_raw[3]{}, clear_xyz_raw[3]{};
            double d_clear[3];
            for (int c = 0; c < 3; ++c)
                d_clear[c] = std::min(out.density_curves[0][c], out.density_curves[N_CURVE - 1][c]);
            for (int w = 0; w < N_WL; ++w) {
                double sd_md = std::max(d_mid_film[0], 0.0) * out.dye_density_eff[w][0] +
                               std::max(d_mid_film[1], 0.0) * out.dye_density_eff[w][1] +
                               std::max(d_mid_film[2], 0.0) * out.dye_density_eff[w][2] +
                               out.base_density[w];
                double t_md = std::pow(10.0, -std::max(sd_md, 0.0));
                double sd_clear = d_clear[0] * out.dye_density_eff[w][0] +
                                  d_clear[1] * out.dye_density_eff[w][1] +
                                  d_clear[2] * out.dye_density_eff[w][2] + out.base_density[w];
                double t_clear = std::pow(10.0, -std::max(sd_clear, 0.0));
                double vs = shared.scene_d55_spd[w];
                for (int k = 0; k < 3; ++k) {
                    mid_xyz_raw[k] += t_md * vs * shared.cie_cmf[w][k];
                    clear_xyz_raw[k] += t_clear * vs * shared.cie_cmf[w][k];
                }
            }
            // D65 whitepoint XYZ (Y = 1.0) matching spectral.py COLOR_SPACES["sRGB"]["white"]
            const double d65_w[3] = {0.3127 / 0.3290, 1.0, (1.0 - 0.3127 - 0.3290) / 0.3290};
            double src_lms[3]{}, dst_lms[3]{};
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    src_lms[r] += M_CAT16[r][c] * mid_xyz_raw[c];
                    dst_lms[r] += M_CAT16[r][c] * d65_w[c];
                }
            }
            double gain_lms[3] = {
                dst_lms[0] / std::max(src_lms[0], 1e-12),
                dst_lms[1] / std::max(src_lms[1], 1e-12),
                dst_lms[2] / std::max(src_lms[2], 1e-12),
            };
            double m_cat[3][3]{};
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    double acc = 0.0;
                    for (int k = 0; k < 3; ++k) acc += M_CAT16_INV[r][k] * gain_lms[k] * M_CAT16[k][c];
                    m_cat[r][c] = acc;
                }
            }
            double mid_y_d65 = m_cat[1][0] * mid_xyz_raw[0] + m_cat[1][1] * mid_xyz_raw[1] + m_cat[1][2] * mid_xyz_raw[2];
            double mid_gain = 0.184 / std::max(mid_y_d65, 1e-4);

            double clear_y = 0.0;
            for (int c = 0; c < 3; ++c) clear_y += mid_gain * m_cat[1][c] * clear_xyz_raw[c];
            const double anchor_gamma = std::clamp(std::log(1.0 / 0.184) /
                std::log(std::max(clear_y / 0.184, 1.01)), 0.65, 1.25);
            out.slide_gamma = static_cast<float>(anchor_gamma * std::clamp(out.lab_contrast, 0.84f, 1.16f));

            // Fuse M_tot = mid_gain * (xyz_to_srgb * m_cat)
            double m_tot[3][3]{};
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    double acc = 0.0;
                    for (int k = 0; k < 3; ++k) acc += shared.xyz_to_srgb[r][k] * m_cat[k][c];
                    m_tot[r][c] = mid_gain * acc;
                }
            }
            for (int w = 0; w < N_WL; ++w) {
                double vs = shared.scene_d55_spd[w];
                double cx = vs * shared.cie_cmf[w][0];
                double cy = vs * shared.cie_cmf[w][1];
                double cz = vs * shared.cie_cmf[w][2];
                for (int r = 0; r < 3; ++r) {
                    out.slide_view_srgb[w][r] = static_cast<float>(
                        m_tot[r][0] * cx + m_tot[r][1] * cy + m_tot[r][2] * cz
                    );
                }
            }
        }

        // Precompute Williams-Clapper paper neutral enlarger gains & x_mid for each paper profile
        out.paper_enlarger_gains.clear();
        out.paper_x_mid.clear();
        for (const auto& p : shared.papers) {
            std::array<float, 3> xm{0.0f, 0.0f, 0.0f};
            out.paper_enlarger_gains.push_back(calibrate_enlarger_gain_cpu(out, p, shared, &xm));
            out.paper_x_mid.push_back(xm);
        }
        return true;
    }
}

// Exact Lindeberg discrete scale-space heat kernel K_n(t) = exp(-t) * I_n(t)
std::vector<float> build_discrete_bessel_kernel_1d(double sigma_px) {
    if (sigma_px <= 1e-6) return {1.0f};
    if (sigma_px >= 1.35) return build_gaussian_kernel_1d(sigma_px);

    double t = sigma_px * sigma_px;
    int rad = std::max(static_cast<int>(std::ceil(4.5 * sigma_px + 2.0)), 2);
    std::vector<double> kd(2 * rad + 1, 0.0);
    double sum = 0.0;
    double exp_neg_t = std::exp(-t);

    for (int n = 0; n <= rad; ++n) {
        // Exact power series for modified Bessel function I_n(t) (rapidly converges for t < 2)
        double half_t = 0.5 * t;
        double term = 1.0;
        for (int j = 1; j <= n; ++j) term *= half_t / static_cast<double>(j);
        double acc = term;
        for (int k = 1; k < 64; ++k) {
            term *= (half_t * half_t) / (static_cast<double>(k) * static_cast<double>(k + n));
            acc += term;
            if (term < acc * 1e-15) break;
        }
        double val = std::max(acc * exp_neg_t, 0.0);
        kd[rad + n] = val;
        kd[rad - n] = val;
    }
    for (double v : kd) sum += v;
    std::vector<float> out(kd.size());
    for (size_t i = 0; i < kd.size(); ++i) out[i] = static_cast<float>(kd[i] / std::max(sum, 1e-15));
    return out;
}

std::vector<float> build_gaussian_kernel_1d(double sigma_px, double* out_l2_sq) {
    if (sigma_px <= 0.05) {
        if (out_l2_sq) *out_l2_sq = 1.0;
        return {1.0f};
    }
    int rad = std::max(static_cast<int>(std::ceil(3.5 * sigma_px)), 1);
    std::vector<double> kd(2 * rad + 1);
    double sum = 0.0;
    for (int i = -rad; i <= rad; ++i) {
        double v = std::exp(-0.5 * (i * i) / (sigma_px * sigma_px));
        kd[i + rad] = v;
        sum += v;
    }
    double l2_1d = 0.0;
    std::vector<float> out(kd.size());
    for (size_t i = 0; i < kd.size(); ++i) {
        double vn = kd[i] / sum;
        out[i] = static_cast<float>(vn);
        l2_1d += vn * vn;
    }
    if (out_l2_sq) *out_l2_sq = l2_1d * l2_1d;
    return out;
}

void precompute_rd_0d_wedge_calibration(
    const RecipeData& rec,
    float push_stops,
    std::vector<float>& out_u_ref,
    std::vector<float>& out_u_wedge,
    float out_pivots[3],
    float out_d_min[3],
    float out_d_max[3],
    float out_d_span[3]
) {
    // 1. Per-channel curve pivots
    for (int c = 0; c < 3; ++c) {
        double dmin = rec.density_curves[0][c];
        double dmax = rec.density_curves[N_CURVE - 1][c];
        if (dmin > dmax) std::swap(dmin, dmax);
        double dmid = 0.5 * (dmin + dmax);
        double piv = 0.0;
        for (int i = 0; i < N_CURVE - 1; ++i) {
            double y0 = rec.density_curves[i][c];
            double y1 = rec.density_curves[i + 1][c];
            if ((y0 <= dmid && y1 >= dmid) || (y0 >= dmid && y1 <= dmid)) {
                double f = (std::fabs(y1 - y0) > 1e-12) ? ((dmid - y0) / (y1 - y0)) : 0.0;
                piv = rec.log_exposure[i] + f * (rec.log_exposure[i + 1] - rec.log_exposure[i]);
                break;
            }
        }
        out_pivots[c] = static_cast<float>(piv);
    }

    // 2. Effective density bounds including push/pull
    double le_lo[3] = {rec.log_exposure[0], rec.log_exposure[0], rec.log_exposure[0]};
    double le_hi[3] = {rec.log_exposure[N_CURVE - 1], rec.log_exposure[N_CURVE - 1], rec.log_exposure[N_CURVE - 1]};
    double d_lo[3], d_hi[3];
    eval_hd_cpu(rec, le_lo, push_stops, d_lo);
    eval_hd_cpu(rec, le_hi, push_stops, d_hi);
    for (int c = 0; c < 3; ++c) {
        double dm = rec.is_positive ? d_hi[c] : d_lo[c];
        double dx = rec.is_positive ? d_lo[c] : d_hi[c];
        out_d_min[c] = static_cast<float>(dm);
        out_d_max[c] = static_cast<float>(dx);
        out_d_span[c] = static_cast<float>(std::max(dx - dm, 1e-6));
    }

    // 3. 514-point padded 0D neutral-wedge reaction kinetics matching develop.py:215-247!
    constexpr int N_WEDGE = 512;
    constexpr int N_TOT = N_WEDGE + 2;
    out_u_wedge.resize(N_TOT * 3);
    out_u_ref.resize(N_TOT * 3);

    for (int c = 0; c < 3; ++c) {
        out_u_wedge[0 * 3 + c] = 0.0f;
        out_u_wedge[(N_TOT - 1) * 3 + c] = static_cast<float>(1.0 - 1e-5);
    }
    for (int i = 0; i < N_WEDGE; ++i) {
        double x = rec.log_exposure[0] + (rec.log_exposure[N_CURVE - 1] - rec.log_exposure[0]) * i / (N_WEDGE - 1);
        double lx[3] = {x, x, x}, dw[3];
        eval_hd_cpu(rec, lx, push_stops, dw);
        for (int c = 0; c < 3; ++c) {
            double u = rec.is_positive
                ? (out_d_max[c] - dw[c]) / out_d_span[c]
                : (dw[c] - out_d_min[c]) / out_d_span[c];
            out_u_wedge[(i + 1) * 3 + c] = static_cast<float>(std::clamp(u, 0.0, 1.0 - 1e-5));
        }
    }

    double w_mat[3][3];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            w_mat[r][c] = rec.dir_matrix[r][c] + ((r == c) ? 0.22 : 0.0);

    int n_steps = std::max(rec.rd_steps, 1);
    double beta_c = 2.6 * rec.exhaustion_strength;
    double beta_i = 2.4 * rec.exhaustion_strength;
    double dt = 1.0 / n_steps;
    double rep_decay = std::exp(-0.30 * dt);
    double wash_decay = std::exp(-0.22 * dt);

    for (int i = 0; i < N_TOT; ++i) {
        double lam[3], u[3] = {0, 0, 0}, inhib[3] = {0, 0, 0};
        for (int c = 0; c < 3; ++c) {
            double uw = std::clamp<double>(out_u_wedge[i * 3 + c], 0.0, 1.0 - 1e-5);
            lam[c] = -std::log(1.0 - uw);
        }
        double c_dev = 1.0;
        for (int s = 0; s < n_steps; ++s) {
            double du[3];
            for (int c = 0; c < 3; ++c) {
                double rate = lam[c] * (c_dev / (1.0 + inhib[c]));
                du[c] = (1.0 - u[c]) * (-std::expm1(-rate * dt));
                u[c] += du[c];
            }
            double du_mean = (du[0] + du[1] + du[2]) / 3.0;
            c_dev = 1.0 - (1.0 - c_dev * std::exp(-beta_c * du_mean)) * rep_decay;
            double di[3];
            for (int r = 0; r < 3; ++r) {
                di[r] = beta_i * (w_mat[r][0] * du[0] + w_mat[r][1] * du[1] + w_mat[r][2] * du[2]);
                inhib[r] = (inhib[r] + di[r]) * wash_decay;
            }
        }
        for (int c = 0; c < 3; ++c) {
            float prev = (i > 0) ? out_u_ref[(i - 1) * 3 + c] : 0.0f;
            out_u_ref[i * 3 + c] = std::max(prev, static_cast<float>(u[c]));
        }
    }
}

} // namespace cf
