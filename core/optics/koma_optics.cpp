// Koma Optical Geometry Engine — Implementation (Koma Community License 1.0, prior grants preserved)
#include "koma_optics.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace koma::optics {

namespace {

inline double clampd(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}

inline double parseDouble(const std::string& s, double fallback = 0.0) {
    if (s.empty()) return fallback;
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    return (end != s.c_str() && std::isfinite(v)) ? v : fallback;
}

inline std::string toLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

inline std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

inline std::string unescapeXml(const std::string& s) {
    if (s.find('&') == std::string::npos) return s;
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            if (s.compare(i, 5, "&amp;") == 0) { out.push_back('&'); i += 4; continue; }
            if (s.compare(i, 4, "&lt;") == 0)  { out.push_back('<'); i += 3; continue; }
            if (s.compare(i, 4, "&gt;") == 0)  { out.push_back('>'); i += 3; continue; }
            if (s.compare(i, 6, "&quot;") == 0){ out.push_back('"'); i += 5; continue; }
            if (s.compare(i, 6, "&apos;") == 0){ out.push_back('\''); i += 5; continue; }
        }
        out.push_back(s[i]);
    }
    return out;
}

// Normalize optical names for robust cross-EXIF / Lensfun matching:
// - lowercase
// - normalize "f/2.8" / "f 2.8" / "1:2.8" -> "f2.8"
// - insert spaces between letter/digit boundaries where helpful ("xf23mmf2" -> "xf 23mm f2")
// - strip punctuation like '|', ',', '(', ')'
std::vector<std::string> tokenizeOpticalName(const std::string& raw) {
    std::string s = toLowerAscii(raw);
    // Replace common separators with spaces
    std::string pre;
    pre.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        // Normalize "f/" -> "f" and "1:" -> "f"
        if (c == 'f' && i + 1 < s.size() && s[i + 1] == '/') {
            pre.push_back(' ');
            pre.push_back('f');
            ++i;
            continue;
        }
        if (c == '1' && i + 1 < s.size() && s[i + 1] == ':' &&
            (i == 0 || !std::isdigit(static_cast<unsigned char>(s[i - 1])))) {
            pre.push_back(' ');
            pre.push_back('f');
            ++i;
            continue;
        }
        if (c == '|' || c == ',' || c == '(' || c == ')' || c == '[' || c == ']' ||
            c == '_' || c == ';' || c == '*') {
            pre.push_back(' ');
            continue;
        }
        // Keep '-', '.', '/' inside focal ranges like "24-70" or "f2.8-4"
        if (c == '/') {
            pre.push_back(' ');
            continue;
        }
        pre.push_back(c);
    }

    // Separate glued prefixes like "xf23mmf2" -> "xf 23mm f2", "rf24-70mm" -> "rf 24-70mm", "f2.8l" -> "f2.8 l"
    std::string spaced;
    spaced.reserve(pre.size() + 16);
    for (size_t i = 0; i < pre.size(); ++i) {
        char c = pre[i];
        if (i > 0) {
            char p = pre[i - 1];
            bool pAlpha = std::isalpha(static_cast<unsigned char>(p)) != 0;
            bool pDigit = std::isdigit(static_cast<unsigned char>(p)) != 0;
            bool cAlpha = std::isalpha(static_cast<unsigned char>(c)) != 0;
            bool cDigit = std::isdigit(static_cast<unsigned char>(c)) != 0;
            // Split letter->digit boundaries: "xf23" -> "xf 23", "rf24-70" -> "rf 24-70", "ef50" -> "ef 50"
            // Keep standalone aperture tokens like "f2.8" / " f1.4" glued (where 'f' is NOT preceded by another letter),
            // and keep short camera model prefixes like "a7" / "r5" / "z8" / "x100" (1 letter + digit).
            if (pAlpha && cDigit) {
                bool isStandaloneF = (p == 'f' && (i == 1 || !std::isalpha(static_cast<unsigned char>(pre[i - 2]))));
                bool isSingleLetterModel = (i == 1 || !std::isalpha(static_cast<unsigned char>(pre[i - 2])));
                if (!isStandaloneF && !isSingleLetterModel) {
                    spaced.push_back(' ');
                }
            }
            // Split "23mmf2" -> "23mm f2" (only when 'f' directly follows "mm")
            if (c == 'f' && i >= 2 && pre[i - 1] == 'm' && pre[i - 2] == 'm' &&
                i + 1 < pre.size() && std::isdigit(static_cast<unsigned char>(pre[i + 1]))) {
                spaced.push_back(' ');
            }
            // Split "2.8l" -> "2.8 l", "2.8g" -> "2.8 g", but keep "24mm" / "70mm"
            if (pDigit && cAlpha && !(c == 'm' && i + 1 < pre.size() && pre[i + 1] == 'm')) {
                spaced.push_back(' ');
            }
        }
        spaced.push_back(c);
    }

    std::vector<std::string> tokens;
    std::string cur;
    auto flush = [&]() {
        if (cur.empty()) return;
        // Strip trailing "mm" from pure focal tokens ("35mm" -> "35", "24-70mm" -> "24-70")
        if (cur.size() > 2 && cur.substr(cur.size() - 2) == "mm" &&
            std::isdigit(static_cast<unsigned char>(cur[0]))) {
            cur.resize(cur.size() - 2);
        }
        // Normalize "f2.0" -> "f2", "f4.0" -> "f4"
        if (cur.size() >= 4 && cur[0] == 'f' && cur.substr(cur.size() - 2) == ".0" &&
            std::isdigit(static_cast<unsigned char>(cur[1]))) {
            cur.resize(cur.size() - 2);
        }
        // Normalize "24.0" -> "24"
        if (cur.size() >= 3 && cur.substr(cur.size() - 2) == ".0" &&
            std::isdigit(static_cast<unsigned char>(cur[0]))) {
            cur.resize(cur.size() - 2);
        }
        if (!cur.empty()) tokens.push_back(cur);
        cur.clear();
    };
    for (char c : spaced) {
        if (std::isspace(static_cast<unsigned char>(c))) flush();
        else cur.push_back(c);
    }
    flush();

    // Merge "f" followed by a number ("f", "2.8" -> "f2.8")
    std::vector<std::string> merged;
    merged.reserve(tokens.size());
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (tokens[i] == "f" && i + 1 < tokens.size() &&
            std::isdigit(static_cast<unsigned char>(tokens[i + 1][0]))) {
            std::string t = "f" + tokens[i + 1];
            if (t.size() >= 4 && t.substr(t.size() - 2) == ".0") t.resize(t.size() - 2);
            merged.push_back(t);
            ++i;
        } else {
            merged.push_back(tokens[i]);
        }
    }
    return merged;
}

std::string normalizeCompact(const std::string& raw) {
    auto toks = tokenizeOpticalName(raw);
    std::string out;
    for (size_t i = 0; i < toks.size(); ++i) {
        if (i) out.push_back(' ');
        out += toks[i];
    }
    return out;
}

// Evaluate uniform 1D LUT over r in [0, 1] with smooth linear interpolation
double evalUniformLut(const double* lut, size_t n, double r) {
    if (!lut || n == 0) return 1.0;
    if (n == 1) return lut[0];
    double x = clampd(r, 0.0, 1.0) * static_cast<double>(n - 1);
    size_t idx = static_cast<size_t>(std::floor(x));
    if (idx >= n - 1) return lut[n - 1];
    double t = x - static_cast<double>(idx);
    return lut[idx] + (lut[idx + 1] - lut[idx]) * t;
}

// Parse XML attributes inside a tag body (everything between tag name and '>' or '/>')
void parseXmlAttributes(const std::string& body,
                        std::vector<std::pair<std::string, std::string>>& out) {
    out.clear();
    size_t i = 0, n = body.size();
    while (i < n) {
        while (i < n && (std::isspace(static_cast<unsigned char>(body[i])) || body[i] == '/')) ++i;
        if (i >= n) break;
        size_t kStart = i;
        while (i < n && body[i] != '=' && !std::isspace(static_cast<unsigned char>(body[i])) && body[i] != '/') ++i;
        std::string key = body.substr(kStart, i - kStart);
        while (i < n && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
        if (i >= n || body[i] != '=') continue;
        ++i;
        while (i < n && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
        if (i >= n) break;
        char q = body[i];
        if (q == '"' || q == '\'') {
            ++i;
            size_t vStart = i;
            while (i < n && body[i] != q) ++i;
            std::string val = unescapeXml(body.substr(vStart, i - vStart));
            if (i < n) ++i;
            out.emplace_back(std::move(key), std::move(val));
        } else {
            size_t vStart = i;
            while (i < n && !std::isspace(static_cast<unsigned char>(body[i])) && body[i] != '/') ++i;
            out.emplace_back(std::move(key), unescapeXml(body.substr(vStart, i - vStart)));
        }
    }
}

std::string findAttr(const std::vector<std::pair<std::string, std::string>>& attrs, const char* key) {
    for (const auto& kv : attrs) {
        if (kv.first == key) return kv.second;
    }
    return {};
}

// Big-endian binary helpers (used by DNG OpcodeList)
uint32_t readBE32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8)  |
           static_cast<uint32_t>(p[3]);
}

double readBEDouble(const uint8_t* p) {
    uint64_t u = (static_cast<uint64_t>(readBE32(p)) << 32) |
                 static_cast<uint64_t>(readBE32(p + 4));
    double d = 0.0;
    std::memcpy(&d, &u, sizeof(double));
    return d;
}

// Endian-aware TIFF reader over an open std::ifstream (reads only headers/IFDs, never full image pixels)
class TiffStreamReader {
public:
    explicit TiffStreamReader(const std::string& path) : file_(fs::u8path(path), std::ios::binary) {
        if (!file_) return;
        file_.seekg(0, std::ios::end);
        auto endPos = file_.tellg();
        if (endPos < 8) return;
        fileSize_ = static_cast<uint64_t>(endPos);
        uint8_t hdr[8]{};
        if (!readBytes(0, hdr, 8)) return;
        if (hdr[0] == 'I' && hdr[1] == 'I') bigEndian_ = false;
        else if (hdr[0] == 'M' && hdr[1] == 'M') bigEndian_ = true;
        else return;
        uint16_t magic = u16(hdr + 2);
        if (magic != 42) return; // Classic TIFF / DNG / ARW / NEF / CR2 / ORF
        ifd0_ = u32(hdr + 4);
        valid_ = (ifd0_ >= 8 && ifd0_ + 2 <= fileSize_);
    }

    bool valid() const { return valid_; }
    uint64_t fileSize() const { return fileSize_; }
    uint32_t ifd0() const { return ifd0_; }
    bool bigEndian() const { return bigEndian_; }

    bool readBytes(uint64_t offset, uint8_t* dst, size_t count) {
        if (!file_ || offset > fileSize_ || count > fileSize_ - offset) return false;
        file_.clear();
        file_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        file_.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(count));
        return file_.gcount() == static_cast<std::streamsize>(count);
    }

    uint16_t u16(const uint8_t* p) const {
        return bigEndian_
            ? static_cast<uint16_t>((uint16_t(p[0]) << 8) | p[1])
            : static_cast<uint16_t>((uint16_t(p[1]) << 8) | p[0]);
    }

    int16_t s16(const uint8_t* p) const {
        return static_cast<int16_t>(u16(p));
    }

    uint32_t u32(const uint8_t* p) const {
        return bigEndian_
            ? ((uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3])
            : ((uint32_t(p[3]) << 24) | (uint32_t(p[2]) << 16) | (uint32_t(p[1]) << 8) | p[0]);
    }

private:
    std::ifstream file_;
    uint64_t fileSize_ = 0;
    uint32_t ifd0_ = 0;
    bool bigEndian_ = false;
    bool valid_ = false;
};

} // namespace

// ---------------------------------------------------------------------------
// Enum serialization helpers
// ---------------------------------------------------------------------------
const char* distortionModelName(DistortionModel m) {
    switch (m) {
        case DistortionModel::PTLens:    return "ptlens";
        case DistortionModel::Poly3:     return "poly3";
        case DistortionModel::Poly5:     return "poly5";
        case DistortionModel::DngWarp:   return "dng_warp";
        case DistortionModel::RadialLut: return "lut";
        case DistortionModel::None:
        default:                         return "none";
    }
}

const char* vignetteModelName(VignetteModel m) {
    switch (m) {
        case VignetteModel::LensfunPA:     return "pa";
        case VignetteModel::DngRadial:     return "dng_radial";
        case VignetteModel::RadialGainLut: return "lut";
        case VignetteModel::None:
        default:                           return "none";
    }
}

const char* tcaModelName(TcaModel m) {
    switch (m) {
        case TcaModel::Poly3:     return "poly3";
        case TcaModel::Linear:    return "linear";
        case TcaModel::RadialLut: return "lut";
        case TcaModel::DngWarp3:  return "dng_warp3";
        case TcaModel::None:
        default:                  return "none";
    }
}

DistortionModel parseDistortionModel(const std::string& s) {
    if (s == "ptlens") return DistortionModel::PTLens;
    if (s == "poly3") return DistortionModel::Poly3;
    if (s == "poly5") return DistortionModel::Poly5;
    if (s == "dng_warp") return DistortionModel::DngWarp;
    if (s == "lut") return DistortionModel::RadialLut;
    return DistortionModel::None;
}

VignetteModel parseVignetteModel(const std::string& s) {
    if (s == "pa") return VignetteModel::LensfunPA;
    if (s == "dng_radial") return VignetteModel::DngRadial;
    if (s == "lut") return VignetteModel::RadialGainLut;
    return VignetteModel::None;
}

TcaModel parseTcaModel(const std::string& s) {
    if (s == "poly3") return TcaModel::Poly3;
    if (s == "linear") return TcaModel::Linear;
    if (s == "lut") return TcaModel::RadialLut;
    if (s == "dng_warp3") return TcaModel::DngWarp3;
    return TcaModel::None;
}

// ---------------------------------------------------------------------------
// OpticalProfile math evaluation
// ---------------------------------------------------------------------------
void OpticalProfile::evalDistortion(double u, double v, int w, int h,
                                    double& outU, double& outV) const {
    outU = u;
    outV = v;
    if (!enableDistortion || !distortion.active() || w <= 0 || h <= 0) return;
    const double s = clampd(strength, 0.0, 1.5);
    if (s <= 0.0) return;

    const double wf = static_cast<double>(w);
    const double hf = static_cast<double>(h);
    const double halfW = wf * 0.5;
    const double halfH = hf * 0.5;
    const double halfShort = std::min(halfW, halfH);
    const double crop = clampd(cropScale, 0.1, 10.0);

    double du = u;
    double dv = v;

    switch (distortion.model) {
        case DistortionModel::PTLens:
        case DistortionModel::Poly3:
        case DistortionModel::Poly5: {
            // Convert normalized [-1, 1] -> Lensfun calibration radius (half-short-side * cropScale)
            const double px = u * halfW;
            const double py = v * halfH;
            const double nx = (px / halfShort) * crop;
            const double ny = (py / halfShort) * crop;
            const double r = std::hypot(nx, ny);
            if (r < 1e-12) return;
            double scale = 1.0;
            if (distortion.model == DistortionModel::PTLens && distortion.params.size() >= 3) {
                const double a = distortion.params[0];
                const double b = distortion.params[1];
                const double c = distortion.params[2];
                const double d = 1.0 - a - b - c;
                const double r2 = r * r;
                scale = a * r2 * r + b * r2 + c * r + d;
            } else if (distortion.model == DistortionModel::Poly3 && distortion.params.size() >= 1) {
                const double k1 = distortion.params[0];
                scale = k1 * r * r + (1.0 - k1);
            } else if (distortion.model == DistortionModel::Poly5 && distortion.params.size() >= 2) {
                const double k1 = distortion.params[0];
                const double k2 = distortion.params[1];
                const double r2 = r * r;
                scale = 1.0 + k1 * r2 + k2 * r2 * r2;
            }
            scale = clampd(scale, 0.5, 1.8);
            du = u * scale;
            dv = v * scale;
            break;
        }
        case DistortionModel::RadialLut: {
            // Sony ARW style: r in [0, 1] normalized by half-diagonal
            const double px = u * halfW;
            const double py = v * halfH;
            const double halfDiag = std::hypot(halfW, halfH);
            const double r = std::hypot(px, py) / std::max(1.0, halfDiag);
            double scale = evalUniformLut(distortion.params.data(), distortion.params.size(), r);
            scale = clampd(scale, 0.5, 1.8);
            du = u * scale;
            dv = v * scale;
            break;
        }
        case DistortionModel::DngWarp: {
            if (distortion.params.size() < 6) return;
            const double kr0 = distortion.params[0];
            const double kr1 = distortion.params[1];
            const double kr2 = distortion.params[2];
            const double kr3 = distortion.params[3];
            const double kt0 = distortion.params[4];
            const double kt1 = distortion.params[5];
            const double cx = distortion.params.size() >= 8 ? distortion.params[6] : 0.5;
            const double cy = distortion.params.size() >= 8 ? distortion.params[7] : 0.5;
            const double normMode = distortion.params.size() >= 9 ? distortion.params[8] : 0.0;

            // Convert u,v in [-1, 1] to pixel coordinates in [0, w] x [0, h]
            const double x = (u + 1.0) * 0.5 * wf;
            const double y = (v + 1.0) * 0.5 * hf;
            const double ocx = cx * wf;
            const double ocy = cy * hf;

            double mx = 1.0, my = 1.0;
            if (normMode > 0.5 && distortion.params.size() >= 11) {
                // Adobe LCP Brown-Conrady: normalized by focal length in pixels
                const double fx = std::max(1e-4, distortion.params[9]);
                const double fy = std::max(1e-4, distortion.params[10]);
                const double dim = std::max(wf, hf);
                mx = fx * dim;
                my = fy * dim;
            } else {
                // DNG WarpRectilinear: normalized by maximum distance from optical center to any corner
                const double dxMax = std::max(ocx, wf - ocx);
                const double dyMax = std::max(ocy, hf - ocy);
                mx = my = std::max(1.0, std::hypot(dxMax, dyMax));
            }

            const double dx = (x - ocx) / mx;
            const double dy = (y - ocy) / my;
            const double r2 = dx * dx + dy * dy;
            const double r4 = r2 * r2;
            const double r6 = r4 * r2;
            const double f = kr0 + kr1 * r2 + kr2 * r4 + kr3 * r6;
            const double dxOut = f * dx + kt0 * (2.0 * dx * dy) + kt1 * (r2 + 2.0 * dx * dx);
            const double dyOut = f * dy + kt1 * (2.0 * dx * dy) + kt0 * (r2 + 2.0 * dy * dy);
            const double xOut = ocx + dxOut * mx;
            const double yOut = ocy + dyOut * my;
            du = (xOut / wf) * 2.0 - 1.0;
            dv = (yOut / hf) * 2.0 - 1.0;
            break;
        }
        case DistortionModel::None:
        default:
            return;
    }

    outU = u + (du - u) * s;
    outV = v + (dv - v) * s;
}

float OpticalProfile::evalVignetteGain(double x, double y, int w, int h) const {
    if (!enableVignette || !vignette.active() || w <= 0 || h <= 0) return 1.0f;
    const double s = clampd(strength, 0.0, 1.5);
    if (s <= 0.0) return 1.0f;

    const double wf = static_cast<double>(w);
    const double hf = static_cast<double>(h);
    double gain = 1.0;

    switch (vignette.model) {
        case VignetteModel::LensfunPA: {
            if (vignette.params.size() < 3) return 1.0f;
            const double cx = (wf - 1.0) * 0.5;
            const double cy = (hf - 1.0) * 0.5;
            const double halfDiag = std::max(1.0, std::hypot(cx, cy));
            const double crop = clampd(cropScale, 0.1, 10.0);
            const double r = (std::hypot(x - cx, y - cy) / halfDiag) * crop;
            const double r2 = r * r;
            const double r4 = r2 * r2;
            const double r6 = r4 * r2;
            const double v = 1.0 + vignette.params[0] * r2 + vignette.params[1] * r4 + vignette.params[2] * r6;
            gain = 1.0 / clampd(v, 0.18, 2.5);
            break;
        }
        case VignetteModel::DngRadial: {
            if (vignette.params.size() < 5) return 1.0f;
            const double cx = (vignette.params.size() >= 7 ? vignette.params[5] : 0.5) * wf;
            const double cy = (vignette.params.size() >= 7 ? vignette.params[6] : 0.5) * hf;
            const double dxMax = std::max(cx, wf - cx);
            const double dyMax = std::max(cy, hf - cy);
            const double m = std::max(1.0, std::hypot(dxMax, dyMax));
            const double r = std::hypot(x - cx, y - cy) / m;
            const double r2 = r * r;
            const double r4 = r2 * r2;
            const double r6 = r4 * r2;
            const double r8 = r4 * r4;
            const double r10 = r8 * r2;
            gain = 1.0 + vignette.params[0] * r2 + vignette.params[1] * r4 +
                         vignette.params[2] * r6 + vignette.params[3] * r8 +
                         vignette.params[4] * r10;
            break;
        }
        case VignetteModel::RadialGainLut: {
            const double cx = (wf - 1.0) * 0.5;
            const double cy = (hf - 1.0) * 0.5;
            const double halfDiag = std::max(1.0, std::hypot(cx, cy));
            const double r = std::hypot(x - cx, y - cy) / halfDiag;
            gain = evalUniformLut(vignette.params.data(), vignette.params.size(), r);
            break;
        }
        case VignetteModel::None:
        default:
            return 1.0f;
    }

    gain = clampd(gain, 0.20, 4.5);
    if (std::fabs(s - 1.0) > 1e-6) {
        gain = std::pow(gain, s);
    }
    return static_cast<float>(clampd(gain, 0.20, 4.5));
}

void OpticalProfile::evalTcaCoord(double x, double y, int w, int h, int channel,
                                  double& outX, double& outY) const {
    outX = x;
    outY = y;
    if (!enableCa || !tca.active() || (channel != 0 && channel != 2) || w <= 0 || h <= 0) return;
    const double s = clampd(strength, 0.0, 1.5);
    if (s <= 0.0) return;

    const double wf = static_cast<double>(w);
    const double hf = static_cast<double>(h);
    const double cx = (wf - 1.0) * 0.5;
    const double cy = (hf - 1.0) * 0.5;
    const double dx = x - cx;
    const double dy = y - cy;
    const double crop = clampd(cropScale, 0.1, 10.0);

    double tx = x;
    double ty = y;

    switch (tca.model) {
        case TcaModel::Poly3: {
            if (tca.params.size() < 6) return;
            const double halfShort = std::max(1.0, std::min(wf, hf) * 0.5);
            const double r = (std::hypot(dx, dy) / halfShort) * crop;
            const double v = (channel == 0) ? tca.params[0] : tca.params[3];
            const double c = (channel == 0) ? tca.params[1] : tca.params[4];
            const double b = (channel == 0) ? tca.params[2] : tca.params[5];
            double factor = clampd(b * r * r + c * r + v, 0.96, 1.04);
            tx = cx + dx * factor;
            ty = cy + dy * factor;
            break;
        }
        case TcaModel::Linear: {
            if (tca.params.size() < 2) return;
            double factor = clampd((channel == 0) ? tca.params[0] : tca.params[1], 0.96, 1.04);
            tx = cx + dx * factor;
            ty = cy + dy * factor;
            break;
        }
        case TcaModel::RadialLut: {
            if (tca.params.size() < 3) return;
            const size_t n = static_cast<size_t>(std::lround(tca.params[0]));
            if (n == 0 || tca.params.size() < 1 + 2 * n) return;
            const double halfDiag = std::max(1.0, std::hypot(cx, cy));
            const double r = std::hypot(dx, dy) / halfDiag;
            const double* lut = (channel == 0) ? (tca.params.data() + 1) : (tca.params.data() + 1 + n);
            double factor = clampd(evalUniformLut(lut, n, r), 0.96, 1.04);
            tx = cx + dx * factor;
            ty = cy + dy * factor;
            break;
        }
        case TcaModel::DngWarp3: {
            // [r0..r5 (6), g0..g5 (6), b0..b5 (6), cx, cy]
            // Evaluate relative shift of plane C vs plane G
            if (tca.params.size() < 20) return;
            const double ocx = tca.params[18] * wf;
            const double ocy = tca.params[19] * hf;
            const double dxMax = std::max(ocx, wf - ocx);
            const double dyMax = std::max(ocy, hf - ocy);
            const double m = std::max(1.0, std::hypot(dxMax, dyMax));
            const double nx = (x - ocx) / m;
            const double ny = (y - ocy) / m;
            const double r2 = nx * nx + ny * ny;
            const double r4 = r2 * r2;
            const double r6 = r4 * r2;
            const double* pG = tca.params.data() + 6;
            const double* pC = (channel == 0) ? tca.params.data() : (tca.params.data() + 12);
            const double fG = pG[0] + pG[1] * r2 + pG[2] * r4 + pG[3] * r6;
            const double fC = pC[0] + pC[1] * r2 + pC[2] * r4 + pC[3] * r6;
            const double rel = (std::fabs(fG) > 1e-6) ? clampd(fC / fG, 0.96, 1.04) : 1.0;
            tx = ocx + (x - ocx) * rel;
            ty = ocy + (y - ocy) * rel;
            break;
        }
        case TcaModel::None:
        default:
            return;
    }

    outX = x + (tx - x) * s;
    outY = y + (ty - y) * s;
}

void OpticalProfile::computeSummaries(int refW, int refH) {
    auto round1 = [](double v) { return std::round(v * 10.0) / 10.0; };
    approxDistortion = 0.0;
    approxVignette = 0.0;
    approxCaRed = 0.0;
    approxCaBlue = 0.0;

    if (distortion.active()) {
        // Measure relative radial scale at corner (0.85, 0.85) vs center (0.15, 0.15)
        double u1, v1, u0, v0;
        evalDistortion(0.85, 0.85, refW, refH, u1, v1);
        evalDistortion(0.15, 0.15, refW, refH, u0, v0);
        double s1 = std::hypot(u1, v1) / std::hypot(0.85, 0.85);
        double s0 = std::hypot(u0, v0) / std::hypot(0.15, 0.15);
        double ratio = (s0 > 1e-6) ? (s1 / s0 - 1.0) : 0.0;
        // Map to KomaPhoto legacy distortion slider scale (-100..+100 where lens = 0.0025*slider, r^2/(1+0.5*r^2) ~= 0.5 at r=0.85)
        approxDistortion = round1(clampd(ratio / (0.0025 * 0.55), -100.0, 100.0));
    }

    if (vignette.active()) {
        float gCorner = evalVignetteGain(refW - 1.0, refH - 1.0, refW, refH);
        float gCenter = evalVignetteGain((refW - 1.0) * 0.5, (refH - 1.0) * 0.5, refW, refH);
        double relGain = (gCenter > 1e-4f) ? (double(gCorner) / double(gCenter)) : 1.0;
        if (relGain > 1.001) {
            // Invert legacy vignette_linear corner falloff: 1/(1 - 0.72*s) = relGain -> s = (1 - 1/relGain) / 0.72
            double s = (1.0 - 1.0 / relGain) / 0.72;
            approxVignette = round1(clampd(s * 100.0, 0.0, 100.0));
        }
    }

    if (tca.active()) {
        double rx, ry, bx, by;
        double tx = refW * 0.9, ty = refH * 0.5;
        double cx = (refW - 1.0) * 0.5;
        evalTcaCoord(tx, ty, refW, refH, 0, rx, ry);
        evalTcaCoord(tx, ty, refW, refH, 2, bx, by);
        double factorR = (rx - cx) / std::max(1.0, tx - cx);
        double factorB = (bx - cx) / std::max(1.0, tx - cx);
        approxCaRed = round1(clampd((factorR - 1.0) * 1000.0, -10.0, 10.0));
        approxCaBlue = round1(clampd((factorB - 1.0) * 1000.0, -10.0, 10.0));
    }
}

// ---------------------------------------------------------------------------
// Tier 1: DNG OpcodeList + Sony ARW Embedded RAW Optical Metadata Parser
// ---------------------------------------------------------------------------
bool parseDngOpcodeList(const uint8_t* data, size_t len, OpticalProfile& out) {
    if (!data || len < 4) return false;
    uint32_t count = readBE32(data);
    if (count == 0 || count > 64) return false;
    size_t pos = 4;
    bool foundAny = false;

    for (uint32_t i = 0; i < count; ++i) {
        if (pos + 16 > len) break;
        uint32_t opcodeId = readBE32(data + pos);
        // uint32_t dngVersion = readBE32(data + pos + 4);
        // uint32_t flags = readBE32(data + pos + 8);
        uint32_t paramBytes = readBE32(data + pos + 12);
        pos += 16;
        if (paramBytes > len - pos) break;
        const uint8_t* p = data + pos;

        if (opcodeId == 1 && paramBytes >= 4 + 48 + 16) {
            // Opcode 1: WarpRectilinear
            uint32_t planes = readBE32(p);
            if ((planes == 1 || planes == 3) && paramBytes >= 4 + size_t(planes) * 48 + 16) {
                double planeParams[3][6]{};
                bool sane = true;
                for (uint32_t pl = 0; pl < planes; ++pl) {
                    for (int k = 0; k < 6; ++k) {
                        double v = readBEDouble(p + 4 + pl * 48 + k * 8);
                        if (!std::isfinite(v) || std::fabs(v) > 20.0) sane = false;
                        planeParams[pl][k] = v;
                    }
                }
                double cx = readBEDouble(p + 4 + planes * 48);
                double cy = readBEDouble(p + 4 + planes * 48 + 8);
                if (sane && std::isfinite(cx) && std::isfinite(cy) && cx >= 0.1 && cx <= 0.9 && cy >= 0.1 && cy <= 0.9) {
                    const uint32_t refPlane = (planes == 3) ? 1 : 0; // Green plane for geometry
                    const double* g = planeParams[refPlane];
                    bool nonIdentity = (std::fabs(g[0] - 1.0) > 1e-5 || std::fabs(g[1]) > 1e-6 ||
                                        std::fabs(g[2]) > 1e-6 || std::fabs(g[3]) > 1e-6 ||
                                        std::fabs(g[4]) > 1e-6 || std::fabs(g[5]) > 1e-6);
                    if (nonIdentity) {
                        out.distortion.model = DistortionModel::DngWarp;
                        out.distortion.params = {g[0], g[1], g[2], g[3], g[4], g[5], cx, cy, 0.0};
                        foundAny = true;
                    }
                    if (planes == 3) {
                        // Check whether R or B differ from G (transverse chromatic aberration)
                        bool hasCa = false;
                        for (int k = 0; k < 6; ++k) {
                            if (std::fabs(planeParams[0][k] - g[k]) > 1e-6 ||
                                std::fabs(planeParams[2][k] - g[k]) > 1e-6) {
                                hasCa = true;
                                break;
                            }
                        }
                        if (hasCa) {
                            out.tca.model = TcaModel::DngWarp3;
                            out.tca.params.clear();
                            out.tca.params.reserve(20);
                            for (int pl = 0; pl < 3; ++pl)
                                for (int k = 0; k < 6; ++k)
                                    out.tca.params.push_back(planeParams[pl][k]);
                            out.tca.params.push_back(cx);
                            out.tca.params.push_back(cy);
                            foundAny = true;
                        }
                    }
                }
            }
        } else if (opcodeId == 3 && paramBytes >= 56) {
            // Opcode 3: FixVignetteRadial (5 doubles k0..k4 + 2 doubles cx,cy)
            double k[5]{};
            bool sane = true;
            bool nonZero = false;
            for (int j = 0; j < 5; ++j) {
                k[j] = readBEDouble(p + j * 8);
                if (!std::isfinite(k[j]) || std::fabs(k[j]) > 50.0) sane = false;
                if (std::fabs(k[j]) > 1e-6) nonZero = true;
            }
            double cx = readBEDouble(p + 40);
            double cy = readBEDouble(p + 48);
            if (sane && nonZero && std::isfinite(cx) && std::isfinite(cy) &&
                cx >= 0.1 && cx <= 0.9 && cy >= 0.1 && cy <= 0.9) {
                out.vignette.model = VignetteModel::DngRadial;
                out.vignette.params = {k[0], k[1], k[2], k[3], k[4], cx, cy};
                foundAny = true;
            }
        }
        pos += paramBytes;
    }

    if (foundAny) {
        out.matched = true;
        out.source = "embedded_dng";
    }
    return foundAny;
}

bool parseEmbeddedRawOptics(const std::string& filePath, OpticalProfile& out,
                            const std::string& lensHint) {
    if (filePath.empty()) return false;
    TiffStreamReader reader(filePath);
    if (!reader.valid()) return false;

    OpticalProfile candidate;
    std::string exifLens = lensHint;
    std::string exifMake;
    bool hasDngOpcode = false;

    // Sony ARW embedded SubIFD optical tables
    bool sonyVigPresent = false;
    bool sonyCaPresent = false;
    bool sonyDistPresent = false;
    std::vector<int16_t> sonyVigRaw;
    std::vector<int16_t> sonyCaRaw;
    std::vector<int16_t> sonyDistRaw;

    std::set<uint32_t> visited;
    auto readShortArray = [&](uint16_t typ, uint32_t cnt, uint32_t valOff, const uint8_t* entryInline,
                              std::vector<int16_t>& dst) {
        if ((typ != 3 && typ != 8) || cnt == 0 || cnt > 128) return;
        std::vector<uint8_t> buf(size_t(cnt) * 2);
        if (cnt <= 2) {
            std::memcpy(buf.data(), entryInline, size_t(cnt) * 2);
        } else {
            if (!reader.readBytes(valOff, buf.data(), buf.size())) return;
        }
        dst.resize(cnt);
        for (uint32_t k = 0; k < cnt; ++k) {
            dst[k] = reader.s16(buf.data() + k * 2);
        }
    };

    auto walkIfd = [&](auto& self, uint32_t offset, int depth) -> void {
        if (offset < 8 || depth > 4 || visited.count(offset)) return;
        visited.insert(offset);
        uint8_t cntBuf[2]{};
        if (!reader.readBytes(offset, cntBuf, 2)) return;
        uint16_t numEntries = reader.u16(cntBuf);
        if (numEntries == 0 || numEntries > 512) return;

        std::vector<uint8_t> table(size_t(numEntries) * 12);
        if (!reader.readBytes(uint64_t(offset) + 2, table.data(), table.size())) return;

        for (uint16_t i = 0; i < numEntries; ++i) {
            const uint8_t* e = table.data() + size_t(i) * 12;
            uint16_t tag = reader.u16(e);
            uint16_t typ = reader.u16(e + 2);
            uint32_t cnt = reader.u32(e + 4);
            uint32_t valOff = reader.u32(e + 8);

            if (tag == 0x014A || tag == 0x8769) { // SubIFDs or ExifIFD
                if (cnt == 1) {
                    self(self, valOff, depth + 1);
                } else if ((typ == 4 || typ == 13) && cnt <= 16) {
                    std::vector<uint8_t> subBuf(size_t(cnt) * 4);
                    if (reader.readBytes(valOff, subBuf.data(), subBuf.size())) {
                        for (uint32_t k = 0; k < cnt; ++k) {
                            self(self, reader.u32(subBuf.data() + k * 4), depth + 1);
                        }
                    }
                }
            } else if (tag == 0x010F && typ == 2 && cnt > 1 && cnt < 128 && exifMake.empty()) {
                std::string s(cnt, '\0');
                if (cnt <= 4) std::memcpy(&s[0], e + 8, cnt);
                else reader.readBytes(valOff, reinterpret_cast<uint8_t*>(&s[0]), cnt);
                while (!s.empty() && s.back() == '\0') s.pop_back();
                exifMake = trim(s);
            } else if (tag == 0xA434 && typ == 2 && cnt > 1 && cnt < 256 && exifLens.empty()) {
                std::string s(cnt, '\0');
                if (cnt <= 4) std::memcpy(&s[0], e + 8, cnt);
                else reader.readBytes(valOff, reinterpret_cast<uint8_t*>(&s[0]), cnt);
                while (!s.empty() && s.back() == '\0') s.pop_back();
                exifLens = trim(s);
            } else if ((tag == 0xC74E || tag == 0xC74D) && (typ == 7 || typ == 1) && cnt >= 20 && cnt <= 262144) {
                // DNG OpcodeList3 (0xC74E) or OpcodeList2 (0xC74D)
                std::vector<uint8_t> opBuf(cnt);
                if (reader.readBytes(valOff, opBuf.data(), cnt)) {
                    if (parseDngOpcodeList(opBuf.data(), opBuf.size(), candidate)) {
                        hasDngOpcode = true;
                    }
                }
            } else if (tag == 0x7031 && (typ == 3 || typ == 8) && cnt == 1) {
                uint16_t flag = reader.u16(e + 8);
                sonyVigPresent = (flag != 0);
            } else if (tag == 0x7032) {
                readShortArray(typ, cnt, valOff, e + 8, sonyVigRaw);
            } else if (tag == 0x7034 && (typ == 3 || typ == 8) && cnt == 1) {
                uint16_t flag = reader.u16(e + 8);
                sonyCaPresent = (flag != 0);
            } else if (tag == 0x7035) {
                readShortArray(typ, cnt, valOff, e + 8, sonyCaRaw);
            } else if (tag == 0x7036 && (typ == 3 || typ == 8) && cnt == 1) {
                uint16_t flag = reader.u16(e + 8);
                sonyDistPresent = (flag != 0);
            } else if (tag == 0x7037) {
                readShortArray(typ, cnt, valOff, e + 8, sonyDistRaw);
            }
        }
    };

    walkIfd(walkIfd, reader.ifd0(), 0);

    if (hasDngOpcode) {
        candidate.name = exifLens.empty() ? "DNG Embedded Optical Profile" : (exifLens + " (DNG)");
        candidate.maker = exifMake;
        candidate.computeSummaries();
        out = std::move(candidate);
        return true;
    }

    // Sony ARW embedded SubIFD lens correction tables
    const bool isSony = toLowerAscii(exifMake).find("sony") != std::string::npos;
    if (isSony && (sonyDistPresent || sonyVigPresent || sonyCaPresent)) {
        bool foundSony = false;

        // 0x7037: DistortionCorrParams — [N, v_0, ..., v_{N-1}], r_src / r_dst = 1 + v / 16384.0
        if (sonyDistPresent && sonyDistRaw.size() >= 5) {
            int n = sonyDistRaw[0];
            if (n >= 4 && n <= 16 && static_cast<size_t>(n + 1) <= sonyDistRaw.size()) {
                bool nonZero = false;
                std::vector<double> lut(static_cast<size_t>(n));
                for (int i = 0; i < n; ++i) {
                    double v = static_cast<double>(sonyDistRaw[i + 1]);
                    if (std::fabs(v) > 2.0) nonZero = true;
                    lut[static_cast<size_t>(i)] = clampd(1.0 + v / 16384.0, 0.75, 1.30);
                }
                if (nonZero) {
                    candidate.distortion.model = DistortionModel::RadialLut;
                    candidate.distortion.params = std::move(lut);
                    foundSony = true;
                }
            }
        }

        // 0x7032: VignettingCorrParams — [N, v_0, ..., v_{N-1}], gain = 2^(v / 8192.0)
        if (sonyVigPresent && sonyVigRaw.size() >= 5) {
            int n = sonyVigRaw[0];
            if (n >= 4 && n <= 16 && static_cast<size_t>(n + 1) <= sonyVigRaw.size()) {
                bool nonZero = false;
                std::vector<double> lut(static_cast<size_t>(n));
                for (int i = 0; i < n; ++i) {
                    double v = static_cast<double>(sonyVigRaw[i + 1]);
                    if (std::fabs(v) > 8.0) nonZero = true;
                    lut[static_cast<size_t>(i)] = clampd(std::pow(2.0, v / 8192.0), 0.5, 3.8);
                }
                if (nonZero) {
                    candidate.vignette.model = VignetteModel::RadialGainLut;
                    candidate.vignette.params = std::move(lut);
                    foundSony = true;
                }
            }
        }

        // 0x7035: ChromaticAberrationCorrParams — [2*N, r_0..r_{N-1}, b_0..b_{N-1}], scale = 1 + v / 2097152.0
        if (sonyCaPresent && sonyCaRaw.size() >= 9) {
            int total = sonyCaRaw[0];
            if (total >= 8 && total <= 32 && (total % 2) == 0 && static_cast<size_t>(total + 1) <= sonyCaRaw.size()) {
                int n = total / 2;
                bool nonZero = false;
                std::vector<double> params;
                params.reserve(1 + static_cast<size_t>(total));
                params.push_back(static_cast<double>(n));
                for (int i = 0; i < total; ++i) {
                    double v = static_cast<double>(sonyCaRaw[i + 1]);
                    if (std::fabs(v) > 32.0) nonZero = true;
                    params.push_back(clampd(1.0 + v / 2097152.0, 0.98, 1.02));
                }
                if (nonZero) {
                    candidate.tca.model = TcaModel::RadialLut;
                    candidate.tca.params = std::move(params);
                    foundSony = true;
                }
            }
        }

        if (foundSony) {
            candidate.matched = true;
            candidate.source = "embedded_sony";
            candidate.maker = "Sony";
            candidate.name = exifLens.empty() ? "Sony Embedded RAW Profile" : exifLens;
            candidate.computeSummaries();
            out = std::move(candidate);
            return true;
        }
    }

    return false;
}

// ---------------------------------------------------------------------------
// Tier 2: User-Supplied Adobe .lcp XML Loader (Public Brown-Conrady XML)
// ---------------------------------------------------------------------------
namespace {

struct LcpSlice {
    double focal = 0.0;
    double aperture = 0.0;
    double fx = 1.0, fy = 1.0;
    double cx = 0.5, cy = 0.5;
    double k1 = 0.0, k2 = 0.0, k3 = 0.0, k4 = 0.0, k5 = 0.0;
    bool hasDist = false;
    double v1 = 0.0, v2 = 0.0, v3 = 0.0;
    bool hasVig = false;
    double rg1 = 0.0, rg2 = 0.0, rg3 = 0.0, rgScale = 1.0;
    double bg1 = 0.0, bg2 = 0.0, bg3 = 0.0, bgScale = 1.0;
    bool hasCa = false;
};

std::string extractLcpField(const std::string& block, const std::string& key) {
    // Handles both attribute form `stCamera:Key="val"` and element form `<stCamera:Key>val</stCamera:Key>`
    const std::string attrNeedle = key + "=\"";
    size_t pos = block.find(attrNeedle);
    if (pos != std::string::npos) {
        size_t s = pos + attrNeedle.size();
        size_t e = block.find('"', s);
        if (e != std::string::npos) return unescapeXml(block.substr(s, e - s));
    }
    const std::string openTag = "<" + key + ">";
    const std::string closeTag = "</" + key + ">";
    pos = block.find(openTag);
    if (pos != std::string::npos) {
        size_t s = pos + openTag.size();
        size_t e = block.find(closeTag, s);
        if (e != std::string::npos) return trim(unescapeXml(block.substr(s, e - s)));
    }
    return {};
}

std::string extractSubBlock(const std::string& block, const std::string& tagName) {
    size_t pos = block.find("<" + tagName);
    if (pos == std::string::npos) return {};
    size_t endSelf = block.find("/>", pos);
    size_t endTag = block.find("</" + tagName + ">", pos);
    size_t gt = block.find('>', pos);
    if (endSelf != std::string::npos && (gt == std::string::npos || endSelf < gt)) {
        return block.substr(pos, endSelf + 2 - pos);
    }
    if (endTag != std::string::npos) {
        return block.substr(pos, endTag + tagName.size() + 3 - pos);
    }
    return {};
}

double tokenOverlapScore(const std::vector<std::string>& q, const std::vector<std::string>& cand) {
    if (q.empty() || cand.empty()) return 0.0;
    int hits = 0;
    for (const auto& t : q) {
        if (std::find(cand.begin(), cand.end(), t) != cand.end()) ++hits;
    }
    return (2.0 * hits) / static_cast<double>(q.size() + cand.size());
}

} // namespace

bool parseLcpXmlString(const std::string& xml,
                       const std::string& camera,
                       const std::string& lens,
                       double focalMm,
                       double fNumber,
                       OpticalProfile& out) {
    (void)camera;
    if (xml.find("stCamera:") == std::string::npos) return false;

    std::string lcpLens = extractLcpField(xml, "stCamera:Lens");
    if (lcpLens.empty()) lcpLens = extractLcpField(xml, "stCamera:LensPrettyName");
    if (lcpLens.empty()) return false;

    // Match lens name if caller provided one
    if (!lens.empty()) {
        auto qToks = tokenizeOpticalName(lens);
        auto cToks = tokenizeOpticalName(lcpLens);
        if (tokenOverlapScore(qToks, cToks) < 0.55) return false;
    }

    // Collect every <rdf:li> camera profile slice
    std::vector<LcpSlice> slices;
    size_t pos = 0;
    while ((pos = xml.find("<rdf:li", pos)) != std::string::npos) {
        size_t endLi = xml.find("</rdf:li>", pos);
        if (endLi == std::string::npos) break;
        std::string blk = xml.substr(pos, endLi - pos);
        pos = endLi + 9;
        if (blk.find("stCamera:FocalLength") == std::string::npos) continue;

        LcpSlice sl;
        sl.focal = parseDouble(extractLcpField(blk, "stCamera:FocalLength"), 0.0);
        sl.aperture = parseDouble(extractLcpField(blk, "stCamera:ApertureValue"), 0.0);
        // ApertureValue in LCP is APEX Av = 2 * log2(fNumber) when small? Wait: in LCP XML ApertureValue is APEX!
        // Wait: f/2.8 -> Av = 2.97; f/1.4 -> Av = 1.0; f/8 -> Av = 6.0; convert APEX Av -> f-number = 2^(Av/2)
        if (sl.aperture > 0.0 && sl.aperture < 12.0) {
            sl.aperture = std::pow(2.0, sl.aperture * 0.5);
        }

        std::string pm = extractSubBlock(blk, "stCamera:PerspectiveModel");
        if (!pm.empty()) {
            sl.fx = parseDouble(extractLcpField(pm, "stCamera:FocalLengthX"), 1.0);
            sl.fy = parseDouble(extractLcpField(pm, "stCamera:FocalLengthY"), sl.fx);
            sl.cx = parseDouble(extractLcpField(pm, "stCamera:ImageXCenter"), 0.5);
            sl.cy = parseDouble(extractLcpField(pm, "stCamera:ImageYCenter"), 0.5);
            sl.k1 = parseDouble(extractLcpField(pm, "stCamera:RadialDistortParam1"), 0.0);
            sl.k2 = parseDouble(extractLcpField(pm, "stCamera:RadialDistortParam2"), 0.0);
            sl.k3 = parseDouble(extractLcpField(pm, "stCamera:RadialDistortParam3"), 0.0);
            sl.k4 = parseDouble(extractLcpField(pm, "stCamera:TangentialDistortParam1"), 0.0);
            sl.k5 = parseDouble(extractLcpField(pm, "stCamera:TangentialDistortParam2"), 0.0);
            sl.hasDist = (std::fabs(sl.k1) > 1e-6 || std::fabs(sl.k2) > 1e-6 || std::fabs(sl.k3) > 1e-6);

            std::string vm = extractSubBlock(pm, "stCamera:VignetteModel");
            if (!vm.empty()) {
                sl.v1 = parseDouble(extractLcpField(vm, "stCamera:VignetteModelParam1"), 0.0);
                sl.v2 = parseDouble(extractLcpField(vm, "stCamera:VignetteModelParam2"), 0.0);
                sl.v3 = parseDouble(extractLcpField(vm, "stCamera:VignetteModelParam3"), 0.0);
                sl.hasVig = (std::fabs(sl.v1) > 1e-6 || std::fabs(sl.v2) > 1e-6 || std::fabs(sl.v3) > 1e-6);
            }

            std::string rg = extractSubBlock(pm, "stCamera:ChromaticRedGreenModel");
            std::string bg = extractSubBlock(pm, "stCamera:ChromaticBlueGreenModel");
            if (!rg.empty() || !bg.empty()) {
                sl.rgScale = parseDouble(extractLcpField(rg, "stCamera:ScaleFactor"), 1.0);
                sl.bgScale = parseDouble(extractLcpField(bg, "stCamera:ScaleFactor"), 1.0);
                if (std::fabs(sl.rgScale - 1.0) > 1e-6 || std::fabs(sl.bgScale - 1.0) > 1e-6) {
                    sl.hasCa = true;
                }
            }
        }
        if (sl.hasDist || sl.hasVig || sl.hasCa) slices.push_back(sl);
    }

    if (slices.empty()) return false;

    // Pick closest slice in (focal, aperture) space
    const LcpSlice* best = &slices[0];
    double bestCost = std::numeric_limits<double>::max();
    for (const auto& sl : slices) {
        double fCost = (focalMm > 0.0 && sl.focal > 0.0) ? std::fabs(sl.focal - focalMm) : 0.0;
        double aCost = (fNumber > 0.0 && sl.aperture > 0.0) ? std::fabs(std::log2(sl.aperture / fNumber)) * 5.0 : 0.0;
        double cost = fCost + aCost;
        if (cost < bestCost) { bestCost = cost; best = &sl; }
    }

    OpticalProfile prof;
    prof.matched = true;
    prof.source = "custom_lcp";
    prof.name = lcpLens + " (LCP)";
    prof.focalMm = focalMm > 0.0 ? focalMm : best->focal;
    prof.fNumber = fNumber > 0.0 ? fNumber : best->aperture;

    if (best->hasDist) {
        prof.distortion.model = DistortionModel::DngWarp;
        // normMode=1.0 -> LCP focal-length normalization
        prof.distortion.params = {1.0, best->k1, best->k2, best->k3, best->k4, best->k5,
                                  best->cx, best->cy, 1.0, best->fx, best->fy};
    }
    if (best->hasVig) {
        // LCP VignetteModel: falloff V(r) = 1 + v1*r^2 + v2*r^4 + v3*r^6 where r is focal-normalized
        // Convert to diagonal-normalized PA coefficients using r_focal = r_diag * (0.5*sqrt(1 + (2/3)^2) / fx)
        const double rRatio = 0.600925 / std::max(0.2, best->fx);
        const double r2 = rRatio * rRatio;
        prof.vignette.model = VignetteModel::LensfunPA;
        prof.vignette.params = {best->v1 * r2, best->v2 * r2 * r2, best->v3 * r2 * r2 * r2};
    }
    if (best->hasCa) {
        prof.tca.model = TcaModel::Linear;
        prof.tca.params = {best->rgScale, best->bgScale};
    }
    prof.computeSummaries();
    out = std::move(prof);
    return true;
}

bool matchUserLcpDirectory(const std::string& dirPath,
                           const std::string& camera,
                           const std::string& lens,
                           double focalMm,
                           double fNumber,
                           OpticalProfile& out) {
    if (dirPath.empty() || lens.empty()) return false;
    std::error_code ec;
    if (!fs::exists(fs::u8path(dirPath), ec) || !fs::is_directory(fs::u8path(dirPath), ec)) return false;

    for (const auto& entry : fs::directory_iterator(fs::u8path(dirPath), ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string fname = entry.path().filename().u8string();
        if (fname.size() < 4 || fname.rfind("._", 0) == 0) continue;
        std::string ext = toLowerAscii(entry.path().extension().u8string());
        if (ext != ".lcp") continue;
        std::ifstream f(entry.path(), std::ios::binary);
        if (!f) continue;
        std::ostringstream ss;
        ss << f.rdbuf();
        if (parseLcpXmlString(ss.str(), camera, lens, focalMm, fNumber, out)) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Tier 3: Clean-Room Lensfun v2 XML Database
// ---------------------------------------------------------------------------
bool LensfunDatabase::loadDirectory(const std::string& dirPath) {
    std::error_code ec;
    if (!fs::exists(fs::u8path(dirPath), ec) || !fs::is_directory(fs::u8path(dirPath), ec)) return false;
    std::vector<fs::path> xmlFiles;
    for (const auto& entry : fs::directory_iterator(fs::u8path(dirPath), ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string fname = entry.path().filename().u8string();
        if (fname.rfind("._", 0) == 0) continue;
        if (toLowerAscii(entry.path().extension().u8string()) == ".xml") {
            xmlFiles.push_back(entry.path());
        }
    }
    std::sort(xmlFiles.begin(), xmlFiles.end());
    bool any = false;
    for (const auto& p : xmlFiles) {
        std::ifstream f(p, std::ios::binary);
        if (!f) continue;
        std::ostringstream ss;
        ss << f.rdbuf();
        if (loadXmlString(ss.str())) any = true;
    }
    return any;
}

bool LensfunDatabase::loadXmlString(const std::string& xml) {
    if (xml.find("<lensdatabase") == std::string::npos) return false;

    // Lightweight state-machine XML scanner (handles comments, self-closing tags, attributes, text)
    enum class Scope { Root, Camera, Lens, Calibration };
    Scope scope = Scope::Root;
    CameraEntry curCam;
    LensEntry curLens;
    std::string activeTextTag;
    bool activeTagHasLang = false;
    std::string textAccum;
    std::vector<std::pair<std::string, std::string>> attrs;

    const size_t n = xml.size();
    size_t i = 0;
    size_t loadedLenses = 0;
    size_t loadedCams = 0;

    while (i < n) {
        size_t lt = xml.find('<', i);
        if (lt == std::string::npos) break;
        if (!activeTextTag.empty() && lt > i) {
            textAccum.append(xml, i, lt - i);
        }

        // Skip comments <!-- ... -->
        if (lt + 3 < n && xml[lt + 1] == '!' && xml[lt + 2] == '-' && xml[lt + 3] == '-') {
            size_t endC = xml.find("-->", lt + 4);
            i = (endC == std::string::npos) ? n : endC + 3;
            continue;
        }
        // Skip processing instructions <? ... ?> or <!DOCTYPE ...>
        if (lt + 1 < n && (xml[lt + 1] == '?' || xml[lt + 1] == '!')) {
            size_t gt = xml.find('>', lt + 2);
            i = (gt == std::string::npos) ? n : gt + 1;
            continue;
        }

        size_t gt = xml.find('>', lt + 1);
        if (gt == std::string::npos) break;
        i = gt + 1;

        const bool isClose = (lt + 1 < gt && xml[lt + 1] == '/');
        const bool isSelfClose = (!isClose && gt > lt + 1 && xml[gt - 1] == '/');
        size_t nameStart = lt + (isClose ? 2 : 1);
        size_t nameEnd = nameStart;
        while (nameEnd < gt && !std::isspace(static_cast<unsigned char>(xml[nameEnd])) && xml[nameEnd] != '/') {
            ++nameEnd;
        }
        std::string tag = xml.substr(nameStart, nameEnd - nameStart);

        if (isClose) {
            if (!activeTextTag.empty() && tag == activeTextTag) {
                std::string val = trim(unescapeXml(textAccum));
                if (scope == Scope::Camera) {
                    if (tag == "maker" && curCam.maker.empty()) curCam.maker = val;
                    else if (tag == "model" && !val.empty()) curCam.models.push_back(val);
                    else if (tag == "variant" && curCam.variant.empty()) curCam.variant = val;
                    else if (tag == "mount" && curCam.mount.empty()) curCam.mount = val;
                    else if (tag == "cropfactor") curCam.cropfactor = parseDouble(val, 1.0);
                } else if (scope == Scope::Lens) {
                    if (tag == "maker" && curLens.maker.empty()) curLens.maker = val;
                    else if (tag == "model" && !val.empty()) {
                        if (curLens.displayModel.empty() && !activeTagHasLang) curLens.displayModel = val;
                        curLens.models.push_back(val);
                    } else if (tag == "mount" && !val.empty()) curLens.mounts.push_back(val);
                    else if (tag == "cropfactor") curLens.cropfactor = parseDouble(val, 1.0);
                    else if (tag == "type" && !val.empty()) curLens.type = toLowerAscii(val);
                }
                activeTextTag.clear();
                textAccum.clear();
            } else if (tag == "calibration" && scope == Scope::Calibration) {
                scope = Scope::Lens;
            } else if (tag == "camera" && scope == Scope::Camera) {
                if (!curCam.models.empty()) {
                    for (const auto& m : curCam.models) {
                        curCam.normNames.push_back(normalizeCompact(m));
                        if (!curCam.maker.empty()) {
                            curCam.normNames.push_back(normalizeCompact(curCam.maker + " " + m));
                        }
                    }
                    cameras_.push_back(std::move(curCam));
                    ++loadedCams;
                }
                curCam = CameraEntry{};
                scope = Scope::Root;
            } else if (tag == "lens" && scope == Scope::Lens) {
                if (!curLens.models.empty() &&
                    (!curLens.distortions.empty() || !curLens.vignettings.empty() || !curLens.tcas.empty())) {
                    if (curLens.displayModel.empty()) curLens.displayModel = curLens.models.front();
                    std::sort(curLens.distortions.begin(), curLens.distortions.end(),
                              [](const DistCalib& a, const DistCalib& b) { return a.focal < b.focal; });
                    std::sort(curLens.tcas.begin(), curLens.tcas.end(),
                              [](const TcaCalib& a, const TcaCalib& b) { return a.focal < b.focal; });
                    for (const auto& m : curLens.models) {
                        curLens.normNames.push_back(normalizeCompact(m));
                        curLens.tokenSets.push_back(tokenizeOpticalName(m));
                        if (!curLens.maker.empty()) {
                            std::string full = curLens.maker + " " + m;
                            curLens.normNames.push_back(normalizeCompact(full));
                            curLens.tokenSets.push_back(tokenizeOpticalName(full));
                        }
                    }
                    lenses_.push_back(std::move(curLens));
                    ++loadedLenses;
                }
                curLens = LensEntry{};
                scope = Scope::Root;
            }
            continue;
        }

        // Opening or self-closing tag
        if (scope == Scope::Root) {
            if (tag == "camera" && !isSelfClose) {
                curCam = CameraEntry{};
                scope = Scope::Camera;
            } else if (tag == "lens" && !isSelfClose) {
                curLens = LensEntry{};
                scope = Scope::Lens;
            }
        } else if (scope == Scope::Camera) {
            if (!isSelfClose && (tag == "maker" || tag == "model" || tag == "variant" ||
                                 tag == "mount" || tag == "cropfactor")) {
                activeTextTag = tag;
                textAccum.clear();
            }
        } else if (scope == Scope::Lens) {
            if (tag == "calibration" && !isSelfClose) {
                scope = Scope::Calibration;
            } else if (!isSelfClose && (tag == "maker" || tag == "model" || tag == "mount" ||
                                        tag == "cropfactor" || tag == "type")) {
                activeTextTag = tag;
                activeTagHasLang = (xml.substr(nameEnd, gt - nameEnd).find("lang=") != std::string::npos);
                textAccum.clear();
            }
        } else if (scope == Scope::Calibration) {
            if (tag == "distortion" || tag == "vignetting" || tag == "tca") {
                std::string body = xml.substr(nameEnd, gt - nameEnd);
                parseXmlAttributes(body, attrs);
                if (tag == "distortion") {
                    std::string m = findAttr(attrs, "model");
                    DistCalib dc;
                    dc.focal = parseDouble(findAttr(attrs, "focal"), 0.0);
                    if (m == "ptlens") {
                        dc.model = DistortionModel::PTLens;
                        dc.a = parseDouble(findAttr(attrs, "a"), 0.0);
                        dc.b = parseDouble(findAttr(attrs, "b"), 0.0);
                        dc.c = parseDouble(findAttr(attrs, "c"), 0.0);
                    } else if (m == "poly3") {
                        dc.model = DistortionModel::Poly3;
                        dc.k1 = parseDouble(findAttr(attrs, "k1"), 0.0);
                    } else if (m == "poly5") {
                        dc.model = DistortionModel::Poly5;
                        dc.k1 = parseDouble(findAttr(attrs, "k1"), 0.0);
                        dc.k2 = parseDouble(findAttr(attrs, "k2"), 0.0);
                    }
                    if (dc.model != DistortionModel::None && dc.focal > 0.0) {
                        curLens.distortions.push_back(dc);
                    }
                } else if (tag == "vignetting") {
                    std::string m = findAttr(attrs, "model");
                    if (m == "pa") {
                        VigCalib vc;
                        vc.focal = parseDouble(findAttr(attrs, "focal"), 0.0);
                        vc.aperture = parseDouble(findAttr(attrs, "aperture"), 0.0);
                        vc.distance = parseDouble(findAttr(attrs, "distance"), 1000.0);
                        vc.k1 = parseDouble(findAttr(attrs, "k1"), 0.0);
                        vc.k2 = parseDouble(findAttr(attrs, "k2"), 0.0);
                        vc.k3 = parseDouble(findAttr(attrs, "k3"), 0.0);
                        if (vc.focal > 0.0 && vc.aperture > 0.0) {
                            curLens.vignettings.push_back(vc);
                        }
                    }
                } else if (tag == "tca") {
                    std::string m = findAttr(attrs, "model");
                    TcaCalib tc;
                    tc.focal = parseDouble(findAttr(attrs, "focal"), 0.0);
                    if (m == "poly3") {
                        tc.model = TcaModel::Poly3;
                        tc.vr = parseDouble(findAttr(attrs, "vr"), 1.0);
                        tc.cr = parseDouble(findAttr(attrs, "cr"), 0.0);
                        tc.br = parseDouble(findAttr(attrs, "br"), 0.0);
                        tc.vb = parseDouble(findAttr(attrs, "vb"), 1.0);
                        tc.cb = parseDouble(findAttr(attrs, "cb"), 0.0);
                        tc.bb = parseDouble(findAttr(attrs, "bb"), 0.0);
                    } else if (m == "linear") {
                        tc.model = TcaModel::Linear;
                        tc.vr = parseDouble(findAttr(attrs, "kr"), 1.0);
                        tc.vb = parseDouble(findAttr(attrs, "kb"), 1.0);
                    }
                    if (tc.model != TcaModel::None && tc.focal > 0.0) {
                        curLens.tcas.push_back(tc);
                    }
                }
            }
        }
    }

    return loadedLenses > 0 || loadedCams > 0;
}

bool LensfunDatabase::findCamera(const std::string& camera,
                                 std::string& outMount,
                                 double& outCrop) const {
    if (camera.empty()) return false;
    const std::string qNorm = normalizeCompact(camera);
    const auto qToks = tokenizeOpticalName(camera);
    if (qNorm.empty()) return false;

    const CameraEntry* best = nullptr;
    double bestScore = 0.0;

    for (const auto& cam : cameras_) {
        for (const auto& nm : cam.normNames) {
            if (nm == qNorm) {
                outMount = cam.mount;
                outCrop = cam.cropfactor;
                return true;
            }
            if (nm.size() >= 4 && (qNorm.find(nm) != std::string::npos || nm.find(qNorm) != std::string::npos)) {
                double sc = 0.85 + 0.1 * (std::min(nm.size(), qNorm.size()) / double(std::max(nm.size(), qNorm.size())));
                if (sc > bestScore) { bestScore = sc; best = &cam; }
            }
        }
        if (bestScore < 0.9 && !cam.models.empty()) {
            auto cToks = tokenizeOpticalName(cam.maker + " " + cam.models.front());
            double sc = tokenOverlapScore(qToks, cToks);
            if (sc > bestScore) { bestScore = sc; best = &cam; }
        }
    }

    if (best && bestScore >= 0.65) {
        outMount = best->mount;
        outCrop = best->cropfactor;
        return true;
    }
    return false;
}

bool LensfunDatabase::match(const std::string& camera,
                            const std::string& lens,
                            double focalMm,
                            double fNumber,
                            double distanceM,
                            OpticalProfile& out) const {
    if (lenses_.empty()) return false;

    std::string camMount;
    double camCrop = 0.0;
    bool hasCam = findCamera(camera, camMount, camCrop);

    // Compact cameras often leave EXIF LensModel blank; fall back to camera string for fixed-lens cameras
    std::string queryStr = !lens.empty() ? lens : camera;
    if (queryStr.empty()) return false;

    const std::string qNorm = normalizeCompact(queryStr);
    const auto qToks = tokenizeOpticalName(queryStr);
    if (qToks.empty()) return false;

    const std::string camMountL = toLowerAscii(camMount);
    const std::string camL = toLowerAscii(camera);

    const LensEntry* best = nullptr;
    double bestScore = 0.0;

    for (const auto& entry : lenses_) {
        // Ignore fisheye/equirectangular lenses for rectilinear correction unless explicitly matched
        if (entry.type != "rectilinear" && entry.type != "unknown" && !entry.type.empty()) continue;

        double score = 0.0;
        for (const auto& nm : entry.normNames) {
            if (nm == qNorm) { score = 1.0; break; }
            if (nm.size() >= 6 && (qNorm.find(nm) != std::string::npos || nm.find(qNorm) != std::string::npos)) {
                double ratio = double(std::min(nm.size(), qNorm.size())) / double(std::max(nm.size(), qNorm.size()));
                score = std::max(score, 0.78 + 0.18 * ratio);
            }
        }
        if (score < 0.95) {
            for (const auto& toks : entry.tokenSets) {
                // Separate focal tokens (e.g. "24-70", "35", "23") from aperture tokens (e.g. "f2.8", "f1.4")
                int qFocalCount = 0, qFocalHits = 0;
                int qApCount = 0, qApHits = 0;
                for (const auto& qt : qToks) {
                    if (std::isdigit(static_cast<unsigned char>(qt[0]))) {
                        // Ignore trailing year/series numbers like "021" if a focal token already exists
                        bool isFocal = (qt.find('-') != std::string::npos || qt.size() <= 3);
                        if (isFocal && qt != "021" && qt != "020" && qt != "019" && qt != "018") {
                            ++qFocalCount;
                            if (std::find(toks.begin(), toks.end(), qt) != toks.end()) ++qFocalHits;
                        }
                    } else if (qt.size() >= 2 && qt[0] == 'f' && std::isdigit(static_cast<unsigned char>(qt[1]))) {
                        ++qApCount;
                        if (std::find(toks.begin(), toks.end(), qt) != toks.end()) ++qApHits;
                    }
                }
                // Never mismatch focal range (e.g. 24-70 must not match 15-35)
                if (qFocalCount > 0 && qFocalHits == 0) continue;
                double ov = tokenOverlapScore(qToks, toks);
                if (qFocalCount > 0) {
                    ov = ov * 0.55 + (double(qFocalHits) / double(qFocalCount)) * 0.35 +
                         (qApCount > 0 ? (double(qApHits) / double(qApCount)) * 0.10 : 0.10);
                }
                score = std::max(score, ov);
            }
        }

        if (score < 0.55) continue;

        // Mount & maker compatibility bonus / penalty
        if (hasCam && !camMountL.empty() && !entry.mounts.empty()) {
            bool mountMatch = false;
            for (const auto& m : entry.mounts) {
                std::string ml = toLowerAscii(m);
                if (ml == camMountL || ml.find(camMountL) != std::string::npos || camMountL.find(ml) != std::string::npos) {
                    mountMatch = true;
                    break;
                }
            }
            score += mountMatch ? 0.12 : -0.15;
        } else if (!camL.empty() && !entry.maker.empty()) {
            std::string makerL = toLowerAscii(entry.maker);
            if (camL.find(makerL) != std::string::npos) score += 0.04;
        }

        // Prefer closer cropfactor when camera crop is known (e.g. FF lens profile on FF camera vs APS-C profile)
        if (hasCam && camCrop > 0.0 && entry.cropfactor > 0.0) {
            if (entry.cropfactor <= camCrop + 0.08) {
                score += 0.03 * (1.0 - std::min(1.0, std::fabs(entry.cropfactor - camCrop)));
            } else {
                // Lens calibrated on a smaller sensor cannot cover a larger sensor accurately
                score -= 0.08;
            }
        }

        // Slight tie-breaker bonus if calibration includes vignetting and TCA too
        if (!entry.vignettings.empty()) score += 0.01;
        if (!entry.tcas.empty()) score += 0.005;

        if (score > bestScore) {
            bestScore = score;
            best = &entry;
        }
    }

    if (!best || bestScore < 0.68) return false;

    OpticalProfile prof;
    prof.matched = true;
    prof.source = "lensfun";
    prof.maker = best->maker;
    prof.name = best->displayModel;
    if (!best->maker.empty() && toLowerAscii(prof.name).find(toLowerAscii(best->maker)) == std::string::npos) {
        prof.name = best->maker + " " + prof.name;
    }
    prof.focalMm = focalMm;
    prof.fNumber = fNumber;
    prof.distanceM = distanceM > 0.0 ? distanceM : 1000.0;
    prof.cropScale = (hasCam && camCrop > 0.0 && best->cropfactor > 0.0)
        ? clampd(best->cropfactor / camCrop, 0.3, 3.0)
        : 1.0;

    // 1. Interpolate distortion at focalMm
    if (!best->distortions.empty()) {
        const auto& ds = best->distortions;
        double f = (focalMm > 0.0) ? focalMm : ds.front().focal;
        size_t hi = 0;
        while (hi < ds.size() && ds[hi].focal < f) ++hi;
        DistCalib interp;
        if (hi == 0) {
            interp = ds.front();
        } else if (hi >= ds.size()) {
            interp = ds.back();
        } else {
            const auto& d0 = ds[hi - 1];
            const auto& d1 = ds[hi];
            double t = (d1.focal > d0.focal) ? clampd((f - d0.focal) / (d1.focal - d0.focal), 0.0, 1.0) : 0.0;
            if (d0.model == d1.model) {
                interp.model = d0.model;
                interp.focal = f;
                interp.a  = d0.a  + (d1.a  - d0.a)  * t;
                interp.b  = d0.b  + (d1.b  - d0.b)  * t;
                interp.c  = d0.c  + (d1.c  - d0.c)  * t;
                interp.k1 = d0.k1 + (d1.k1 - d0.k1) * t;
                interp.k2 = d0.k2 + (d1.k2 - d0.k2) * t;
            } else {
                interp = (t < 0.5) ? d0 : d1;
            }
        }
        prof.distortion.model = interp.model;
        if (interp.model == DistortionModel::PTLens) {
            prof.distortion.params = {interp.a, interp.b, interp.c};
        } else if (interp.model == DistortionModel::Poly3) {
            prof.distortion.params = {interp.k1};
        } else if (interp.model == DistortionModel::Poly5) {
            prof.distortion.params = {interp.k1, interp.k2};
        }
    }

    // 2. Interpolate vignetting (PA model) over (focal, log2(aperture)) at far/target distance
    if (!best->vignettings.empty()) {
        // Group by unique focal lengths, selecting distance closest to target distanceM
        std::vector<double> focals;
        for (const auto& v : best->vignettings) {
            if (std::none_of(focals.begin(), focals.end(), [&](double x) { return std::fabs(x - v.focal) < 0.05; })) {
                focals.push_back(v.focal);
            }
        }
        std::sort(focals.begin(), focals.end());
        double targetF = (focalMm > 0.0) ? focalMm : focals.front();
        double targetA = (fNumber > 0.0) ? fNumber : 4.0;
        double targetD = prof.distanceM;

        auto evalAtFocal = [&](double fVal) -> std::array<double, 3> {
            // Collect entries near fVal, deduplicated by aperture (picking distance closest to targetD)
            std::vector<VigCalib> pts;
            for (const auto& v : best->vignettings) {
                if (std::fabs(v.focal - fVal) >= 0.05) continue;
                auto it = std::find_if(pts.begin(), pts.end(), [&](const VigCalib& p) {
                    return std::fabs(p.aperture - v.aperture) < 0.05;
                });
                if (it == pts.end()) {
                    pts.push_back(v);
                } else if (std::fabs(v.distance - targetD) < std::fabs(it->distance - targetD)) {
                    *it = v;
                }
            }
            if (pts.empty()) return {0.0, 0.0, 0.0};
            std::sort(pts.begin(), pts.end(), [](const VigCalib& a, const VigCalib& b) {
                return a.aperture < b.aperture;
            });
            size_t hi = 0;
            while (hi < pts.size() && pts[hi].aperture < targetA) ++hi;
            if (hi == 0) return {pts.front().k1, pts.front().k2, pts.front().k3};
            if (hi >= pts.size()) return {pts.back().k1, pts.back().k2, pts.back().k3};
            const auto& p0 = pts[hi - 1];
            const auto& p1 = pts[hi];
            double la0 = std::log2(std::max(0.5, p0.aperture));
            double la1 = std::log2(std::max(0.5, p1.aperture));
            double la  = std::log2(std::max(0.5, targetA));
            double t = (la1 > la0) ? clampd((la - la0) / (la1 - la0), 0.0, 1.0) : 0.0;
            return {
                p0.k1 + (p1.k1 - p0.k1) * t,
                p0.k2 + (p1.k2 - p0.k2) * t,
                p0.k3 + (p1.k3 - p0.k3) * t
            };
        };

        size_t fHi = 0;
        while (fHi < focals.size() && focals[fHi] < targetF) ++fHi;
        std::array<double, 3> vk{};
        if (fHi == 0) {
            vk = evalAtFocal(focals.front());
        } else if (fHi >= focals.size()) {
            vk = evalAtFocal(focals.back());
        } else {
            double f0 = focals[fHi - 1], f1 = focals[fHi];
            double t = (f1 > f0) ? clampd((targetF - f0) / (f1 - f0), 0.0, 1.0) : 0.0;
            auto k0 = evalAtFocal(f0);
            auto k1 = evalAtFocal(f1);
            vk = {k0[0] + (k1[0] - k0[0]) * t,
                  k0[1] + (k1[1] - k0[1]) * t,
                  k0[2] + (k1[2] - k0[2]) * t};
        }
        if (std::fabs(vk[0]) > 1e-5 || std::fabs(vk[1]) > 1e-5 || std::fabs(vk[2]) > 1e-5) {
            prof.vignette.model = VignetteModel::LensfunPA;
            prof.vignette.params = {vk[0], vk[1], vk[2]};
        }
    }

    // 3. Interpolate TCA over focalMm
    if (!best->tcas.empty()) {
        const auto& ts = best->tcas;
        double f = (focalMm > 0.0) ? focalMm : ts.front().focal;
        size_t hi = 0;
        while (hi < ts.size() && ts[hi].focal < f) ++hi;
        TcaCalib tc;
        if (hi == 0) {
            tc = ts.front();
        } else if (hi >= ts.size()) {
            tc = ts.back();
        } else {
            const auto& t0 = ts[hi - 1];
            const auto& t1 = ts[hi];
            double u = (t1.focal > t0.focal) ? clampd((f - t0.focal) / (t1.focal - t0.focal), 0.0, 1.0) : 0.0;
            if (t0.model == t1.model) {
                tc.model = t0.model;
                tc.vr = t0.vr + (t1.vr - t0.vr) * u;
                tc.cr = t0.cr + (t1.cr - t0.cr) * u;
                tc.br = t0.br + (t1.br - t0.br) * u;
                tc.vb = t0.vb + (t1.vb - t0.vb) * u;
                tc.cb = t0.cb + (t1.cb - t0.cb) * u;
                tc.bb = t0.bb + (t1.bb - t0.bb) * u;
            } else {
                tc = (u < 0.5) ? t0 : t1;
            }
        }
        prof.tca.model = tc.model;
        if (tc.model == TcaModel::Poly3) {
            prof.tca.params = {tc.vr, tc.cr, tc.br, tc.vb, tc.cb, tc.bb};
        } else if (tc.model == TcaModel::Linear) {
            prof.tca.params = {tc.vr, tc.vb};
        }
    }

    prof.computeSummaries();
    out = std::move(prof);
    return true;
}

// ---------------------------------------------------------------------------
// Unified 4-Tier Waterfall Resolver
// ---------------------------------------------------------------------------
bool resolveOpticalProfile(const ResolveContext& ctx,
                           const std::string& filePath,
                           const std::string& camera,
                           const std::string& lens,
                           double focalMm,
                           double fNumber,
                           double distanceM,
                           OpticalProfile& out) {
    // Tier 1: Embedded RAW optical metadata (DNG OpcodeList3 / Sony ARW SubIFD)
    if (!filePath.empty()) {
        OpticalProfile emb;
        if (parseEmbeddedRawOptics(filePath, emb, lens)) {
            emb.focalMm = focalMm;
            emb.fNumber = fNumber;
            emb.distanceM = distanceM;
            out = std::move(emb);
            return true;
        }
    }

    // Tier 2: User-supplied .lcp directory
    if (!ctx.userLcpDir.empty() && !lens.empty()) {
        OpticalProfile lcp;
        if (matchUserLcpDirectory(ctx.userLcpDir, camera, lens, focalMm, fNumber, lcp)) {
            out = std::move(lcp);
            return true;
        }
    }

    // Tier 3: Clean-room Lensfun v2 XML calibration database
    if (ctx.lensfun && !ctx.lensfun->empty()) {
        OpticalProfile lf;
        if (ctx.lensfun->match(camera, lens, focalMm, fNumber, distanceM, lf)) {
            out = std::move(lf);
            return true;
        }
    }

    return false;
}

} // namespace koma::optics
