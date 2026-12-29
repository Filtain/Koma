#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace koma {

// ---------------------------------------------------------------------------
// Core Enums (stable ABI values shared across C++, Metal, WGSL, JNI & Swift)
// ---------------------------------------------------------------------------

// BEGIN GENERATED COLOR ABI
// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.
enum class ColorSpace : uint32_t {
    SRGB = 0,
    DisplayP3 = 1,
    AdobeRGB = 2,
    ProPhotoRGB = 3,
    Rec2020 = 4,
    ExtendedLinearP3 = 5,
};

enum class SoftProofMode : uint32_t {
    Off = 0,
    SRGB = 1,
    DisplayP3 = 2,
    AdobeRGB = 3,
    ProPhotoRGB = 4,
    Rec2020 = 5,
    CustomIcc = 6,
};

enum class DisplayMode : uint32_t {
    StandardSDR = 0,
    WideGamutP3 = 1,
    ExtendedLinearP3 = 2,
    ScRgbFp16 = 3,
    MonitorIccLut = 4,
};
// END GENERATED COLOR ABI

// ---------------------------------------------------------------------------
// Minimal Zero-Dependency Vector & Matrix Math
// ---------------------------------------------------------------------------

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float v) : x(v), y(v), z(v) {}
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    constexpr float operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }

    constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator*(const Vec3& o) const { return {x * o.x, y * o.y, z * o.z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
};

inline constexpr Vec3 operator*(float s, const Vec3& v) {
    return {s * v.x, s * v.y, s * v.z};
}

inline constexpr float dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3 clamp_vec3(const Vec3& v, float lo, float hi) {
    auto cl = [lo, hi](float x) { return x < lo ? lo : (x > hi ? hi : x); };
    return {cl(v.x), cl(v.y), cl(v.z)};
}

// Row-major 3x3 matrix
struct Mat3 {
    float m[9] = {
        1.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 1.0f,
    };

    static constexpr Mat3 identity() { return Mat3{}; }

    constexpr Vec3 mul(const Vec3& v) const {
        return {
            m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z,
        };
    }

    constexpr Mat3 mul(const Mat3& b) const {
        Mat3 r{};
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                r.m[row * 3 + col] =
                    m[row * 3 + 0] * b.m[0 * 3 + col] +
                    m[row * 3 + 1] * b.m[1 * 3 + col] +
                    m[row * 3 + 2] * b.m[2 * 3 + col];
            }
        }
        return r;
    }

    constexpr Mat3 transpose() const {
        return Mat3{{
            m[0], m[3], m[6],
            m[1], m[4], m[7],
            m[2], m[5], m[8],
        }};
    }

    double determinant() const;
    bool invert(Mat3& out) const;
};

inline constexpr Vec3 operator*(const Mat3& M, const Vec3& v) { return M.mul(v); }
inline constexpr Mat3 operator*(const Mat3& A, const Mat3& B) { return A.mul(B); }

// ---------------------------------------------------------------------------
// ITU-T H.273 / CICP Color Metadata Descriptor
// ---------------------------------------------------------------------------

struct CicpDescriptor {
    uint8_t colorPrimaries;          // H.273 Table 2
    uint8_t transferCharacteristics; // H.273 Table 3
    uint8_t matrixCoefficients;      // H.273 Table 4 (0 = Identity RGB)
    uint8_t fullRange;               // 1 = full range, 0 = video range
    bool requiresIccProfile;         // true when H.273 has no exact CP/TC code (e.g. AdobeRGB, ProPhoto)
    const char* name;
};

CicpDescriptor get_cicp_descriptor(ColorSpace cs);
const char* color_space_name(ColorSpace cs);

// ---------------------------------------------------------------------------
// Exact CIE Colorimetry Matrices (D65 working PCS, Bradford D65 <-> D50)
// ---------------------------------------------------------------------------

// White points in CIE XYZ (Y = 1.0)
Vec3 white_point_d65_xyz();     // x=0.3127, y=0.3290 -> (0.9504559, 1.0, 1.0890578)
Vec3 white_point_d50_romm_xyz(); // x=0.3457, y=0.3585 -> (0.9642957, 1.0, 0.8251046)
Vec3 white_point_icc_d50_xyz(); // ICC PCS D50        -> (0.9642000, 1.0, 0.8249000)

Mat3 bradford_chromatic_adaptation(const Vec3& srcWhiteXYZ, const Vec3& dstWhiteXYZ);
Mat3 bradford_d65_to_d50();      // D65 -> ROMM D50
Mat3 bradford_d50_to_d65();      // ROMM D50 -> D65
Mat3 bradford_d65_to_icc_d50();  // D65 -> ICC PCS D50
Mat3 bradford_icc_d50_to_d65();  // ICC PCS D50 -> D65

Mat3 rgb_to_xyz_d50_prophoto();  // Native D50 ProPhoto (ROMM) -> XYZ D50
Mat3 xyz_d50_to_rgb_prophoto();  // XYZ D50 -> Native D50 ProPhoto (ROMM)

// All ColorSpaces converted to/from CIE XYZ (D65) (ProPhoto applies Bradford D50 <-> D65)
Mat3 rgb_to_xyz_d65(ColorSpace cs);
Mat3 xyz_d65_to_rgb(ColorSpace cs);
Mat3 rgb_to_rgb_matrix(ColorSpace src, ColorSpace dst);
Vec3 luma_weights(ColorSpace cs); // Y row in the native white point (D50 for ROMM)

// ---------------------------------------------------------------------------
// Exact Transfer Functions (OETF: linear -> encoded, EOTF: encoded -> linear)
// ---------------------------------------------------------------------------

float oetf_channel(ColorSpace cs, float linear);
float eotf_channel(ColorSpace cs, float encoded);
Vec3 oetf(ColorSpace cs, const Vec3& linear);
Vec3 eotf(ColorSpace cs, const Vec3& encoded);

// ---------------------------------------------------------------------------
// Exact Primary-Independent OkLab / OkLCH (via CIE XYZ D65) & Gamut Mapping
// ---------------------------------------------------------------------------

Vec3 xyz_d65_to_oklab(const Vec3& xyz);
Vec3 oklab_to_xyz_d65(const Vec3& lab);
Vec3 oklab_to_oklch(const Vec3& lab); // (L, C, h_radians)
Vec3 oklch_to_oklab(const Vec3& lch);

Vec3 rgb_to_oklab(ColorSpace cs, const Vec3& linearRgb);
Vec3 oklab_to_rgb(ColorSpace cs, const Vec3& lab);

// Constant-hue, constant-lightness soft gamut compression into ANY destination
// RGB primaries [0, upper]. When softKnee == 1.0f, in-gamut colors are preserved
// with zero distortion and out-of-gamut colors project smoothly along constant
// OkLab (L, h) onto the destination gamut boundary. When softKnee < 1.0f (e.g.
// 0.85f), chroma above softKnee * C_max rolls off smoothly via a hyperbolic shoulder toward C_max.
Vec3 gamut_compress_to_matrix(
    const Vec3& xyz_d65,
    const Mat3& xyz_d65_to_dst,
    float upper = 1.0f,
    float softKnee = 1.0f
);

Vec3 gamut_compress(
    const Vec3& xyz_d65,
    ColorSpace dst,
    float softKnee = 1.0f
);

// ---------------------------------------------------------------------------
// Minimal ICC Matrix-TRC Parser + 33^3 Display 3D LUT Baker & Interpolator
// ---------------------------------------------------------------------------

struct IccTrcCurve {
    enum class Type : uint8_t {
        Identity   = 0,
        Gamma      = 1,
        Table16    = 2,
        Parametric = 3,
    };

    Type type = Type::Identity;
    float gamma = 1.0f;
    uint16_t paraFuncType = 0; // ICC para functionType 0..4
    std::array<float, 7> para = {1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}; // g, a, b, c, d, e, f
    std::vector<float> table;  // normalized [0..1] for curv count >= 2

    float eval_eotf(float encoded) const; // device -> linear
    float eval_oetf(float linear) const;  // linear -> device
};

struct IccMatrixTrcProfile {
    bool valid = false;
    bool isLutBased = false; // true if profile contains A2B0/B2A0 LUT tags
    std::string description;
    Mat3 rgbToXyzD50 = Mat3::identity(); // columns = rXYZ, gXYZ, bXYZ in ICC PCS D50
    Mat3 xyzD50ToRgb = Mat3::identity();
    Vec3 mediaWhitePoint = {0.9642f, 1.0f, 0.8249f};
    IccTrcCurve rTrc;
    IccTrcCurve gTrc;
    IccTrcCurve bTrc;
    std::vector<uint8_t> rawBytes; // preserved for optional KOMA_USE_LCMS2 path
};

// Parse standard RGB matrix-TRC ICC v2/v4 profiles directly in C++ (zero deps).
bool parse_icc_matrix_trc(const uint8_t* data, size_t size, IccMatrixTrcProfile& outProfile, std::string* outError = nullptr);
bool parse_icc_matrix_trc_file(const std::string& path, IccMatrixTrcProfile& outProfile, std::string* outError = nullptr);

// Build a valid ICC v2 RGB matrix-TRC profile in memory (for testing or export embedding).
std::vector<uint8_t> build_synthetic_icc_v2_matrix_trc(
    const Mat3& rgbToXyzD50,
    float gamma,
    const std::string& description = "Koma Synthetic RGB"
);

// Build a valid ICC v4 RGB matrix-TRC profile with parametricCurveType (functionType 3) in memory.
std::vector<uint8_t> build_synthetic_icc_v4_para3(
    const Mat3& rgbToXyzD50,
    const std::array<float, 5>& para3_gabcd,
    const std::string& description = "Koma Synthetic Parametric RGB"
);

struct DisplayLut33 {
    static constexpr int kSize = 33;
    static constexpr size_t kNumNodes = 33u * 33u * 33u;
    bool valid = false;
    ColorSpace inputSpace = ColorSpace::Rec2020;
    bool inputIsLinear = false;
    // Packed RGB float32, index = ((b * 33 + g) * 33 + r) * 3
    std::array<float, kNumNodes * 3> data{};
};

// Bakes a 33x33x33 float3 RGB Display 3D LUT mapping workingSpace -> monitor ICC RGB
// with constant-L/h OkLab gamut compression for out-of-monitor colors.
// If KOMA_USE_LCMS2 is defined and monitorProfile.isLutBased is true, delegates to LittleCMS.
bool bake_display_lut_33(
    const IccMatrixTrcProfile& monitorProfile,
    ColorSpace workingSpace,
    DisplayLut33& outLut,
    bool workingInputIsLinear = false,
    float softKnee = 1.0f,
    std::string* outError = nullptr
);

// Exact 6-tetrahedron tetrahedral interpolation of a 33^3 RGB 3D LUT.
Vec3 sample_lut_33_tetrahedral(const DisplayLut33& lut, const Vec3& rgb);

// ---------------------------------------------------------------------------
// OutputTransform Pipeline (Exact Parity with Koma Metal v8 / WGSL Shader)
// ---------------------------------------------------------------------------

struct OutputTransformOptions {
    ColorSpace workingSpace = ColorSpace::Rec2020;
    bool workingIsLinear = false;
    bool workingUsesSrgbOetf = false; // true for Koma v8 perceptual Rec.2020 working textures
    ColorSpace targetSpace = ColorSpace::DisplayP3;
    SoftProofMode softProof = SoftProofMode::Off;
    DisplayMode displayMode = DisplayMode::WideGamutP3;
    bool showOutOfGamutOverlay = false;
    bool clampExtendedLinearP3 = true; // true = SDR paper-white P3 canvas (matches Metal v8); false = unclamped EDR
    float softKnee = 1.0f; // 1.0 = exact boundary; <1.0 (e.g. 0.96) = C1 hyperbolic rolloff matching Metal v8
    const IccMatrixTrcProfile* customSoftProofIcc = nullptr;
    const DisplayLut33* monitorDisplayLut = nullptr; // used when displayMode == MonitorIccLut
};

// The film texture uses sRGB transfer with Rec.2020 primaries from v8 onward.
OutputTransformOptions film_output_options(int renderVersion, ColorSpace target,
                                          SoftProofMode proof = SoftProofMode::Off);
// Check before dispatch. Unsupported transforms produce black instead of a false proof.
bool output_transform_supported(const OutputTransformOptions& opt);
Vec3 output_transform_pixel(const Vec3& workingRgb, const OutputTransformOptions& opt);

// Transform an interleaved RGBA float32 buffer in-place or out-of-place (alpha preserved).
void output_transform_buffer(
    const float* srcRgba,
    float* dstRgba,
    size_t pixelCount,
    const OutputTransformOptions& opt
);

} // namespace koma
