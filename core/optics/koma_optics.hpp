// Koma Optical Geometry Engine (Koma Community License 1.0, prior grants preserved)
// Clean-room, zero-OS-dependency C++17 implementation of:
//   1. Multi-order radial/tangential distortion, radial illumination falloff (vignetting),
//      and radial transverse chromatic aberration (TCA) math models.
//   2. Streaming TIFF/SubIFD embedded RAW optical metadata parser:
//      - DNG Specification OpcodeList3 / OpcodeList2 (WarpRectilinear, FixVignetteRadial)
//      - Sony ARW embedded SubIFD optical tables (0x7031-0x7037)
//   3. Lensfun v2 XML calibration database loader & interpolator (reads external CC BY-SA 3.0 XML files;
//      zero linkage to liblensfun).
//   4. User-supplied .lcp (Brown-Conrady XML) loader (no proprietary profiles bundled).
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace koma::optics {

enum class DistortionModel : uint8_t {
    None = 0,
    PTLens,    // r_d = r_u * (a*r_u^3 + b*r_u^2 + c*r_u + (1-a-b-c)), r_u normalized to half short side * cropScale
    Poly3,     // r_d = r_u * (k1*r_u^2 + (1-k1))
    Poly5,     // r_d = r_u * (1 + k1*r_u^2 + k2*r_u^4)
    DngWarp,   // DNG WarpRectilinear / ACM Brown-Conrady: radial (kr0 + kr1*r^2 + kr2*r^4 + kr3*r^6) + tangential (kt0, kt1)
    RadialLut  // 1D uniform radial ratio LUT over r in [0, 1] (half-diagonal): r_d = r_u * lut(r_u)
};

enum class VignetteModel : uint8_t {
    None = 0,
    LensfunPA,     // V(r) = 1 + k1*r^2 + k2*r^4 + k3*r^6 (r normalized to half diagonal * cropScale); gain = 1 / V(r)
    DngRadial,     // gain(r) = 1 + k0*r^2 + k1*r^4 + k2*r^6 + k3*r^8 + k4*r^10 (r normalized to max corner distance from cx,cy)
    RadialGainLut  // 1D uniform radial linear-gain LUT over r in [0, 1] (half-diagonal)
};

enum class TcaModel : uint8_t {
    None = 0,
    Poly3,     // r_c = r_u * (b_c*r_u^2 + c_c*r_u + v_c) for R and B (half short side * cropScale)
    Linear,    // r_c = r_u * k_c for R and B
    RadialLut, // 1D uniform radial scale LUT for R and B over r in [0, 1] (half-diagonal)
    DngWarp3   // 3-plane DNG WarpRectilinear: stores relative R and B planes (each 6 params + cx,cy)
};

struct DistortionParams {
    DistortionModel model = DistortionModel::None;
    // Parameter packing:
    //   PTLens:   [a, b, c]
    //   Poly3:    [k1]
    //   Poly5:    [k1, k2]
    //   DngWarp:  [kr0, kr1, kr2, kr3, kt0, kt1, cx, cy, normMode]
    //             normMode == 0.0 -> DNG corner-distance normalization (r=1 at farthest corner)
    //             normMode == 1.0 -> LCP focal-length normalization (fx=params[9], fy=params[10])
    //   RadialLut:[lut[0], lut[1], ..., lut[N-1]] (scale factor r_src / r_dst at r = i/(N-1))
    std::vector<double> params;
    bool active() const { return model != DistortionModel::None && !params.empty(); }
};

struct VignetteParams {
    VignetteModel model = VignetteModel::None;
    // Parameter packing:
    //   LensfunPA:     [k1, k2, k3]
    //   DngRadial:     [k0, k1, k2, k3, k4, cx, cy]
    //   RadialGainLut: [gain[0], gain[1], ..., gain[N-1]]
    std::vector<double> params;
    bool active() const { return model != VignetteModel::None && !params.empty(); }
};

struct TcaParams {
    TcaModel model = TcaModel::None;
    // Parameter packing:
    //   Poly3:     [vr, cr, br, vb, cb, bb]
    //   Linear:    [kr, kb]
    //   RadialLut: [N, r_lut[0..N-1], b_lut[0..N-1]] (radial scale factors)
    //   DngWarp3:  [r_kr0..r_kt1 (6), g_kr0..g_kt1 (6), b_kr0..b_kt1 (6), cx, cy]
    std::vector<double> params;
    bool active() const { return model != TcaModel::None && !params.empty(); }
};

struct OpticalProfile {
    bool matched = false;
    std::string source = "none"; // "embedded_dng" | "embedded_sony" | "custom_lcp" | "lensfun" | "builtin" | "focal_estimate" | "none"
    std::string name;
    std::string maker;
    double cropScale = 1.0;      // lens_crop / camera_crop (used for Lensfun models)
    double focalMm = 0.0;
    double fNumber = 0.0;
    double distanceM = 1000.0;

    DistortionParams distortion;
    VignetteParams vignette;
    TcaParams tca;

    // Runtime feature toggles & global strength (used when serialized into corrections)
    bool enableDistortion = true;
    bool enableVignette = true;
    bool enableCa = true;
    double strength = 1.0;

    // Scalar summary estimates for UI display, AI telemetry & backward-compatible callers
    double approxDistortion = 0.0; // -100..+100
    double approxVignette = 0.0;   // 0..+100
    double approxCaRed = 0.0;      // -10..+10 per-mille
    double approxCaBlue = 0.0;     // -10..+10 per-mille

    bool hasPrecisionModel() const {
        return (enableDistortion && distortion.active()) ||
               (enableVignette && vignette.active()) ||
               (enableCa && tca.active());
    }

    // Backward-map normalized centered coordinate (u, v) in [-1, 1] x [-1, 1]
    // from undistorted output plane to distorted source plane.
    void evalDistortion(double u, double v, int w, int h, double& outU, double& outV) const;

    // Evaluate linear-light multiplicative illumination gain at pixel (x, y) in [0..w-1] x [0..h-1].
    float evalVignetteGain(double x, double y, int w, int h) const;

    // Backward-map channel (0=Red, 2=Blue) pixel coordinate (x, y) relative to Green reference.
    void evalTcaCoord(double x, double y, int w, int h, int channel, double& outX, double& outY) const;

    // Populate approxDistortion/approxVignette/approxCaRed/approxCaBlue from precision models.
    void computeSummaries(int refW = 3000, int refH = 2000);
};

// Serialization string helpers for model enums
const char* distortionModelName(DistortionModel m);
const char* vignetteModelName(VignetteModel m);
const char* tcaModelName(TcaModel m);
DistortionModel parseDistortionModel(const std::string& s);
VignetteModel parseVignetteModel(const std::string& s);
TcaModel parseTcaModel(const std::string& s);

// ---------------------------------------------------------------------------
// Tier 1: Embedded RAW Optical Metadata Parser (DNG OpcodeList3 + Sony ARW)
// ---------------------------------------------------------------------------
bool parseEmbeddedRawOptics(const std::string& filePath, OpticalProfile& out,
                            const std::string& lensHint = "");

// Parse raw DNG OpcodeList binary buffer directly (useful for unit tests and in-memory buffers).
bool parseDngOpcodeList(const uint8_t* data, size_t len, OpticalProfile& out);

// ---------------------------------------------------------------------------
// Tier 2: User-Supplied Adobe .lcp XML Loader (Zero bundled proprietary files)
// ---------------------------------------------------------------------------
bool matchUserLcpDirectory(const std::string& dirPath,
                           const std::string& camera,
                           const std::string& lens,
                           double focalMm,
                           double fNumber,
                           OpticalProfile& out);

bool parseLcpXmlString(const std::string& xml,
                       const std::string& camera,
                       const std::string& lens,
                       double focalMm,
                       double fNumber,
                       OpticalProfile& out);

// ---------------------------------------------------------------------------
// Tier 3: Clean-Room Lensfun v2 XML Database (reads external CC BY-SA 3.0 XMLs)
// ---------------------------------------------------------------------------
class LensfunDatabase {
public:
    LensfunDatabase() = default;
    ~LensfunDatabase() = default;

    // Load all *.xml files in dirPath (ignoring AppleDouble ._*.xml files).
    bool loadDirectory(const std::string& dirPath);

    // Load a single Lensfun v2 XML document from memory.
    bool loadXmlString(const std::string& xml);

    size_t cameraCount() const { return cameras_.size(); }
    size_t lensCount() const { return lenses_.size(); }
    bool empty() const { return lenses_.empty(); }

    // Match camera + lens + focal + aperture + optional focus distance.
    bool match(const std::string& camera,
               const std::string& lens,
               double focalMm,
               double fNumber,
               double distanceM,
               OpticalProfile& out) const;

    struct CameraEntry {
        std::string maker;
        std::vector<std::string> models;
        std::string variant;
        std::string mount;
        double cropfactor = 1.0;
        std::vector<std::string> normNames;
    };

    struct DistCalib {
        DistortionModel model = DistortionModel::None;
        double focal = 0.0;
        double a = 0.0, b = 0.0, c = 0.0, k1 = 0.0, k2 = 0.0;
    };

    struct VigCalib {
        double focal = 0.0;
        double aperture = 0.0;
        double distance = 1000.0;
        double k1 = 0.0, k2 = 0.0, k3 = 0.0;
    };

    struct TcaCalib {
        TcaModel model = TcaModel::None;
        double focal = 0.0;
        double vr = 1.0, cr = 0.0, br = 0.0;
        double vb = 1.0, cb = 0.0, bb = 0.0;
    };

    struct LensEntry {
        std::string maker;
        std::string displayModel;
        std::vector<std::string> models;
        std::vector<std::string> mounts;
        std::string type = "rectilinear";
        double cropfactor = 1.0;
        std::vector<DistCalib> distortions;
        std::vector<VigCalib> vignettings;
        std::vector<TcaCalib> tcas;
        std::vector<std::string> normNames;
        std::vector<std::vector<std::string>> tokenSets;
    };

private:
    std::vector<CameraEntry> cameras_;
    std::vector<LensEntry> lenses_;

    bool findCamera(const std::string& camera, std::string& outMount, double& outCrop) const;
};

// ---------------------------------------------------------------------------
// Unified 4-Tier Waterfall Resolver
//   Tier 1: Embedded RAW optical metadata (DNG OpcodeList3 / Sony ARW)
//   Tier 2: User-supplied .lcp directory (if non-empty)
//   Tier 3: Lensfun XML calibration database (if loaded)
//   Tier 4: Caller fallback (e.g., focal heuristic)
// ---------------------------------------------------------------------------
struct ResolveContext {
    const LensfunDatabase* lensfun = nullptr;
    std::string userLcpDir;
};

bool resolveOpticalProfile(const ResolveContext& ctx,
                           const std::string& filePath,
                           const std::string& camera,
                           const std::string& lens,
                           double focalMm,
                           double fNumber,
                           double distanceM,
                           OpticalProfile& out);

} // namespace koma::optics
