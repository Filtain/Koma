#pragma once

#include "../../core/recipes/koma_recipe.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace cf {

static constexpr int N_WL = 81;
static constexpr int N_CURVE = 256;

struct TIRChannelMix {
    float tau;
    std::vector<float> sigmas_d;
    std::vector<float> weights;
};

struct PaperData {
    std::string key;
    std::string name;
    float refractive_index = 1.52f;
    float r1_surface = 0.008f;
    float r2_internal = 0.60f;
    float scattering_ratio = 0.0f;
    bool projection_transmission = false;
    float spectral_sensitivity[N_WL][3]{};
    float dye_density[N_WL][3]{};
    float substrate_reflectance[N_WL]{};
    float log_exposure[N_CURVE]{};
    float density_curves[N_CURVE][3]{};
    float wc_d_max = 4.5f;
    std::vector<float> wc_bounce_lut;
};

struct SharedOpticsData {
    float wavelengths_nm[N_WL]{};
    float cie_cmf[N_WL][3]{};
    float enlarger_3200k_spd[N_WL]{};
    float viewing_d65_spd[N_WL]{};
    float scene_d55_spd[N_WL]{};
    float xyz_to_srgb[3][3]{};
    float paper_xyz_to_srgb[3][3]{};
    float scanner_control_dye[N_WL][3]{};
    float scanner_control_transmission[N_WL]{};
    float srgb_to_xyz[3][3]{};
    float srgb_to_rec2020[3][3]{};
    std::vector<TIRChannelMix> tir_mix; // 3 channels (R, G, B)
    std::vector<PaperData> papers;      // RA-4 pair, Baryta, 2383, optional Endura pair
};

// Each renderer owns its tables. Resolve by profile on every switch, including
// Metal cache hits, so an older edit always uses its original paper and scanner.
struct OpticsBank {
    SharedOpticsData original, spectra04;
    static bool usesSpectra(const std::string& id) { return id.rfind("ks04_", 0) == 0; }
    const SharedOpticsData& forProfile(const std::string& id) const {
        return usesSpectra(id) ? spectra04 : original;
    }
    bool prepare(const std::string& dir, const std::string& id, std::string& error);
};

struct ScannerHead {
    float response[N_WL][3]{};
    float d_scan_mid[3]{};
    float scan_offsets[97][3]{};
    float jac_inv[3][3]{};
};

struct RecipeData {
    koma::recipes::RenderTuning tuning;
    // Grain fluctuation multipliers at 4, 6, 9, 12 micrometres per pixel.
    float rms_gain[4] = {1,1,1,1};
    std::string recipe_id;
    std::string display_name_en;
    std::string film_code;

    // Film profile
    bool is_positive = false;
    bool is_bw = false;
    float reference_illuminant_k = 5500.0f;
    float spectral_sensitivity[N_WL][3]{};
    float dye_density[N_WL][3]{};
    float dye_density_eff[N_WL][3]{}; // Pre-applied Hanson (1949) colored-coupler mask depletion
    float base_density[N_WL]{};
    float log_exposure[N_CURVE]{};
    float density_curves[N_CURVE][3]{};
    float dir_matrix[3][3]{};
    float dir_diffusion_um = 65.0f;
    float base_thickness_um = 125.0f;
    float antihalation_strength = 0.82f;
    float mtf_sigma_um[3] = {7.5f, 5.f, 3.f};
    float mtf_fraction[3] = {.65f, .65f, .65f};
    float grain_rms_um = 3.5f;
    float dye_cloud_sigma_um = 3.4f;

    // Scanner profile
    ScannerHead heads[3]{};
    float scanner_color_matrix[3][3]{};
    struct EnduraCalibration {
        bool enabled = false;
        float scan_gamma{}, scan_rolloff{}, channel_shoulder{};
        float scan_balance[3]{}, print_balance[3]{}, print_grade[3]{};
        float contrast_mask{};
    } endura;
    float scanner_gamma = 1.0f;
    float scanner_highlight_rolloff = 0.45f;

    // Darkroom physical defaults
    float exposure_bias_ev = 0.0f;
    float print_exposure_ev = 0.0f;
    float lab_contrast = 1.0f;
    float color_balance[3]{};
    float lab_wb_correction = 1.0f;
    float veiling_flare[3]{};
    float bloom_fraction = 0.03f;
    float bloom_radius_um = 620.0f;
    int rd_steps = 10;
    float exhaustion_strength = 0.36f;
    float halation_boost = 1.0f;
    // Optional base-return PSF sampled at 0.01 film thickness intervals.
    std::vector<std::array<float,3>> radial;
    float scatter[3]{};
    float shadow_chroma = 1.0f;
    float cyan_dir_strength = 0.0f;
    bool cinema_print = false;
    bool chromogenic_bw = false;
    float paper_exposure_offset_ev = 0.0f;
    float paper_balance_offset[3]{};
    float paper_grade_scale = 1.0f;
    float ra4_grade_scale = 1.0f; // Glossy/pearl override, defaults to paper_grade_scale on load.
    float enlarger_flare = 0.0012f;

    // Prebaked 33^3 spectral-entry LUT
    uint32_t lut_size = 33;
    float lut_grid_power = 2.0f;
    float wb_printer_comp[3]{};
    std::vector<float> lut_rgba32f; // N^3 * 4 floats for Metal MTLTextureType3D

    // Precomputed midgray scanner calibration
    bool neutral_track = false;

    // Precomputed 81-band direct optical slide lightbox projection weights -> linear sRGB
    // (fuses D55 lightbox SPD * CIE 1931 CMF * CAT16(clear_base -> D65) * midgray_gain * XYZ->sRGB)
    float slide_view_srgb[N_WL][3]{};
    float slide_gamma = 1.0f;

    // Precomputed paper enlarger neutral gains & neutral midgray log_E (x_mid) per paper index
    std::vector<std::array<float, 3>> paper_enlarger_gains;
    std::vector<std::array<float, 3>> paper_x_mid;
};

bool load_shared_optics_json(const std::string& path, SharedOpticsData& out, std::string& err);
bool load_recipe_package(
    const std::string& recipes_dir,
    const std::string& recipe_id,
    const SharedOpticsData& shared,
    RecipeData& out,
    std::string& err
);

// Exact mathematical utilities matching Python Stage 1.4 / 1.5
std::vector<float> build_discrete_bessel_kernel_1d(double sigma_px);
std::vector<float> build_gaussian_kernel_1d(double sigma_px, double* out_l2_sq = nullptr);

void precompute_rd_0d_wedge_calibration(
    const RecipeData& rec,
    float push_stops,
    std::vector<float>& out_u_ref,
    std::vector<float>& out_u_wedge,
    float out_pivots[3],
    float out_d_min[3],
    float out_d_max[3],
    float out_d_span[3]
);

} // namespace cf
