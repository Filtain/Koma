#include "koma_color_space.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>

#ifdef KOMA_USE_LCMS2
#include <lcms2.h>
#endif

namespace koma {

namespace {

// ---------------------------------------------------------------------------
// Exact Colorimetry Matrices (verified in Python to 10 decimal places)
// White point D65: x=0.3127, y=0.3290 -> XYZ=(0.9504559271, 1.0, 1.0890577508)
// White point D50 (ROMM): x=0.3457, y=0.3585 -> XYZ=(0.9642956764, 1.0, 0.8251046025)
// White point ICC PCS D50: XYZ=(0.9642000000, 1.0, 0.8249000000)
// ---------------------------------------------------------------------------

constexpr Mat3 kSRGBToXYZ = {{
    +0.4123907993f, +0.3575843394f, +0.1804807884f,
    +0.2126390059f, +0.7151686788f, +0.0721923154f,
    +0.0193308187f, +0.1191947798f, +0.9505321522f,
}};

constexpr Mat3 kXYZToSRGB = {{
    +3.2409699419f, -1.5373831776f, -0.4986107603f,
    -0.9692436363f, +1.8759675015f, +0.0415550574f,
    +0.0556300797f, -0.2039769589f, +1.0569715142f,
}};

constexpr Mat3 kDisplayP3ToXYZ = {{
    +0.4865709486f, +0.2656676932f, +0.1982172852f,
    +0.2289745641f, +0.6917385218f, +0.0792869141f,
    +0.0000000000f, +0.0451133819f, +1.0439443689f,
}};

constexpr Mat3 kXYZToDisplayP3 = {{
    +2.4934969119f, -0.9313836179f, -0.4027107845f,
    -0.8294889696f, +1.7626640603f, +0.0236246858f,
    +0.0358458302f, -0.0761723893f, +0.9568845240f,
}};

constexpr Mat3 kAdobeRGBToXYZ = {{
    +0.5766690429f, +0.1855582379f, +0.1882286462f,
    +0.2973449753f, +0.6273635663f, +0.0752914585f,
    +0.0270313614f, +0.0706888525f, +0.9913375368f,
}};

constexpr Mat3 kXYZToAdobeRGB = {{
    +2.0415879038f, -0.5650069743f, -0.3447313508f,
    -0.9692436363f, +1.8759675015f, +0.0415550574f,
    +0.0134442806f, -0.1183623922f, +1.0151749944f,
}};

constexpr Mat3 kRec2020ToXYZ = {{
    +0.6369580483f, +0.1446169036f, +0.1688809752f,
    +0.2627002120f, +0.6779980715f, +0.0593017165f,
    +0.0000000000f, +0.0280726930f, +1.0609850577f,
}};

constexpr Mat3 kXYZToRec2020 = {{
    +1.7166511880f, -0.3556707838f, -0.2533662814f,
    -0.6666843518f, +1.6164812366f, +0.0157685458f,
    +0.0176398574f, -0.0427706133f, +0.9421031212f,
}};

constexpr Mat3 kProPhotoToXYZD50 = {{
    +0.7977604897f, +0.1351858372f, +0.0313493496f,
    +0.2880711282f, +0.7118432178f, +0.0000856540f,
    +0.0000000000f, +0.0000000000f, +0.8251046025f,
}};

constexpr Mat3 kXYZD50ToProPhoto = {{
    +1.3457989731f, -0.2555801001f, -0.0511062851f,
    -0.5446224939f, +1.5082327413f, +0.0205360324f,
    +0.0000000000f, +0.0000000000f, +1.2119675456f,
}};

constexpr Mat3 kBradfordD65ToD50 = {{
    +1.0479297925f, +0.0229468706f, -0.0501922663f,
    +0.0296278088f, +0.9904344268f, -0.0170737991f,
    -0.0092430406f, +0.0150551915f, +0.7518742814f,
}};

constexpr Mat3 kBradfordD50ToD65 = {{
    +0.9554734215f, -0.0230984549f, +0.0632592432f,
    -0.0283697093f, +1.0099953981f, +0.0210414412f,
    +0.0123140149f, -0.0205076493f, +1.3303659262f,
}};

constexpr Mat3 kProPhotoToXYZD65 = {{
    +0.7555849466f, +0.1127239959f, +0.0821469845f,
    +0.2683182806f, +0.7151231912f, +0.0165585281f,
    +0.0039159729f, -0.0129335507f, +1.0980753286f,
}};

constexpr Mat3 kXYZD65ToProPhoto = {{
    +1.4032029378f, -0.2230228699f, -0.1016104785f,
    -0.5262303212f, +1.4816174226f, +0.0170250891f,
    -0.0112022653f, +0.0182464035f, +0.9112472275f,
}};

constexpr Mat3 kBradfordD65ToIccD50 = {{
    +1.0478860032f, +0.0229187652f, -0.0502160953f,
    +0.0295817825f, +0.9904835185f, -0.0170787077f,
    -0.0092518808f, +0.0150726075f, +0.7516781336f,
}};

constexpr Mat3 kBradfordIccD50ToD65 = {{
    +0.9555125889f, -0.0230729752f, +0.0633090847f,
    -0.0283247593f, +1.0099429264f, +0.0210544388f,
    +0.0123287032f, -0.0205353077f, +1.3307136899f,
}};

constexpr Mat3 kBradfordCone = {{
    +0.8951000f, +0.2664000f, -0.1614000f,
    -0.7502000f, +1.7135000f, +0.0367000f,
    +0.0389000f, -0.0685000f, +1.0296000f,
}};

// Ottosson OkLab XYZ(D65) <-> LMS, row-normalized to exact D65 (0.3127, 0.3290)
// so any neutral gray in sRGB / Display P3 / Adobe RGB / Rec.2020 / ProPhoto
// maps to exact a = 0, b = 0 with zero neutral drift.
constexpr Mat3 kOkLabM1 = {{
    +0.8190224426f, +0.3619062605f, -0.1288737860f,
    +0.0329836559f, +0.9292868603f, +0.0361446659f,
    +0.0481771938f, +0.2642395277f, +0.6335478283f,
}};

constexpr Mat3 kOkLabM1Inv = {{
    +1.2268798682f, -0.5578149935f, +0.2813910523f,
    -0.0405757473f, +1.1122868054f, -0.0717110581f,
    -0.0763729441f, -0.4214933224f, +1.5869240172f,
}};

constexpr Mat3 kOkLabM2 = {{
    +0.2104542553f, +0.7936177850f, -0.0040720468f,
    +1.9779984951f, -2.4285922050f, +0.4505937099f,
    +0.0259040371f, +0.7827717662f, -0.8086757660f,
}};

constexpr Mat3 kOkLabM2Inv = {{
    +0.9999999985f, +0.3963377922f, +0.2158037581f,
    +1.0000000089f, -0.1055613423f, -0.0638541748f,
    +1.0000000547f, -0.0894841821f, -1.2914855379f,
}};

inline float signed_cbrt(float x) {
    return std::cbrt(x);
}

inline float clamp01(float x) {
    return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

inline bool in_range(const Vec3& v, float lo, float hi) {
    return v.x >= lo && v.y >= lo && v.z >= lo &&
           v.x <= hi && v.y <= hi && v.z <= hi;
}

// Big-endian binary helpers for ICC parsing/writing
uint16_t read_be16(const uint8_t* p) {
    return static_cast<uint16_t>((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}

uint32_t read_be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
           (uint32_t(p[2]) << 8)  | uint32_t(p[3]);
}

int32_t read_be_s32(const uint8_t* p) {
    return static_cast<int32_t>(read_be32(p));
}

float read_s15fixed16(const uint8_t* p) {
    return static_cast<float>(read_be_s32(p)) / 65536.0f;
}

void write_be16(std::vector<uint8_t>& buf, size_t off, uint16_t v) {
    buf[off + 0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    buf[off + 1] = static_cast<uint8_t>(v & 0xFFu);
}

void write_be32(std::vector<uint8_t>& buf, size_t off, uint32_t v) {
    buf[off + 0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    buf[off + 1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    buf[off + 2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    buf[off + 3] = static_cast<uint8_t>(v & 0xFFu);
}

void write_s15fixed16(std::vector<uint8_t>& buf, size_t off, float v) {
    int32_t fixed = static_cast<int32_t>(std::llround(double(v) * 65536.0));
    write_be32(buf, off, static_cast<uint32_t>(fixed));
}

constexpr uint32_t tag4(char a, char b, char c, char d) {
    return (uint32_t(uint8_t(a)) << 24) |
           (uint32_t(uint8_t(b)) << 16) |
           (uint32_t(uint8_t(c)) << 8)  |
           uint32_t(uint8_t(d));
}

bool parse_xyz_tag(const uint8_t* data, size_t size, uint32_t off, uint32_t sz, Vec3& out) {
    if (sz < 20 || off > size || sz > size - off) return false;
    if (read_be32(data + off) != tag4('X', 'Y', 'Z', ' ')) return false;
    out.x = read_s15fixed16(data + off + 8);
    out.y = read_s15fixed16(data + off + 12);
    out.z = read_s15fixed16(data + off + 16);
    return true;
}

bool parse_trc_tag(const uint8_t* data, size_t size, uint32_t off, uint32_t sz, IccTrcCurve& out) {
    if (sz < 12 || off > size || sz > size - off) return false;
    uint32_t sig = read_be32(data + off);
    if (sig == tag4('c', 'u', 'r', 'v')) {
        uint32_t count = read_be32(data + off + 8);
        if (count == 0) {
            out.type = IccTrcCurve::Type::Identity;
            out.gamma = 1.0f;
            return true;
        }
        if (count == 1) {
            if (sz < 14) return false;
            out.type = IccTrcCurve::Type::Gamma;
            out.gamma = static_cast<float>(read_be16(data + off + 12)) / 256.0f;
            return out.gamma > 0.0f;
        }
        if (count > 65536u || sz < 12u + count * 2u) return false;
        out.type = IccTrcCurve::Type::Table16;
        out.table.resize(count);
        for (uint32_t i = 0; i < count; ++i) {
            out.table[i] = static_cast<float>(read_be16(data + off + 12 + i * 2)) / 65535.0f;
        }
        return true;
    }
    if (sig == tag4('p', 'a', 'r', 'a')) {
        if (sz < 16) return false;
        uint16_t funcType = read_be16(data + off + 8);
        static constexpr uint32_t kParamCount[5] = {1, 3, 4, 5, 7};
        if (funcType > 4) return false;
        uint32_t nParams = kParamCount[funcType];
        if (sz < 12u + nParams * 4u) return false;
        out.type = IccTrcCurve::Type::Parametric;
        out.paraFuncType = funcType;
        out.para = {1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        for (uint32_t i = 0; i < nParams; ++i) {
            out.para[i] = read_s15fixed16(data + off + 12 + i * 4);
        }
        return out.para[0] > 0.0f;
    }
    return false;
}

std::string parse_desc_tag(const uint8_t* data, size_t size, uint32_t off, uint32_t sz) {
    if (sz < 12 || off > size || sz > size - off) return {};
    uint32_t sig = read_be32(data + off);
    if (sig == tag4('d', 'e', 's', 'c')) {
        uint32_t len = read_be32(data + off + 8);
        if (len == 0 || 12u + len > sz) return {};
        // Strip trailing NUL if present
        size_t strLen = len;
        while (strLen > 0 && data[off + 12 + strLen - 1] == 0) --strLen;
        return std::string(reinterpret_cast<const char*>(data + off + 12), strLen);
    }
    if (sig == tag4('m', 'l', 'u', 'c')) {
        if (sz < 28) return {};
        uint32_t recCount = read_be32(data + off + 8);
        if (recCount == 0) return {};
        uint32_t strLen = read_be32(data + off + 20);
        uint32_t strOff = read_be32(data + off + 24);
        if (strOff + strLen > sz || (strLen & 1u) != 0) return {};
        std::string ascii;
        ascii.reserve(strLen / 2);
        for (uint32_t i = 0; i + 1 < strLen; i += 2) {
            uint16_t ch = read_be16(data + off + strOff + i);
            if (ch == 0) break;
            ascii.push_back(ch < 128 ? static_cast<char>(ch) : '?');
        }
        return ascii;
    }
    return {};
}

} // namespace

// ---------------------------------------------------------------------------
// Mat3 Operations
// ---------------------------------------------------------------------------

double Mat3::determinant() const {
    const double a = m[0], b = m[1], c = m[2];
    const double d = m[3], e = m[4], f = m[5];
    const double g = m[6], h = m[7], i = m[8];
    return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
}

bool Mat3::invert(Mat3& out) const {
    const double a = m[0], b = m[1], c = m[2];
    const double d = m[3], e = m[4], f = m[5];
    const double g = m[6], h = m[7], i = m[8];
    const double det = determinant();
    if (std::fabs(det) < 1e-12) return false;
    const double invDet = 1.0 / det;
    out.m[0] = static_cast<float>((e * i - f * h) * invDet);
    out.m[1] = static_cast<float>((c * h - b * i) * invDet);
    out.m[2] = static_cast<float>((b * f - c * e) * invDet);
    out.m[3] = static_cast<float>((f * g - d * i) * invDet);
    out.m[4] = static_cast<float>((a * i - c * g) * invDet);
    out.m[5] = static_cast<float>((c * d - a * f) * invDet);
    out.m[6] = static_cast<float>((d * h - e * g) * invDet);
    out.m[7] = static_cast<float>((b * g - a * h) * invDet);
    out.m[8] = static_cast<float>((a * e - b * d) * invDet);
    return true;
}

// ---------------------------------------------------------------------------
// CICP Descriptors & Names
// ---------------------------------------------------------------------------

CicpDescriptor get_cicp_descriptor(ColorSpace cs) {
    switch (cs) {
        case ColorSpace::SRGB:
            return {1, 13, 0, 1, false, "sRGB"};
        case ColorSpace::DisplayP3:
            return {12, 13, 0, 1, false, "Display P3"};
        case ColorSpace::AdobeRGB:
            // H.273 has no dedicated code for Adobe RGB (1998); ICC profile embedding required.
            return {2, 2, 0, 1, true, "Adobe RGB (1998)"};
        case ColorSpace::ProPhotoRGB:
            // H.273 has no dedicated code for ProPhoto / ROMM RGB; ICC profile embedding required.
            return {2, 2, 0, 1, true, "ProPhoto RGB"};
        case ColorSpace::Rec2020:
            return {9, 14, 0, 1, false, "Rec. 2020"};
        case ColorSpace::ExtendedLinearP3:
            return {12, 8, 0, 1, false, "Extended Linear Display P3"};
    }
    return {1, 13, 0, 1, false, "sRGB"};
}

const char* color_space_name(ColorSpace cs) {
    return get_cicp_descriptor(cs).name;
}

// ---------------------------------------------------------------------------
// White Points & Matrices
// ---------------------------------------------------------------------------

Vec3 white_point_d65_xyz() {
    return {0.9504559271f, 1.0f, 1.0890577508f};
}

Vec3 white_point_d50_romm_xyz() {
    return {0.9642956764f, 1.0f, 0.8251046025f};
}

Vec3 white_point_icc_d50_xyz() {
    return {0.9642000000f, 1.0f, 0.8249000000f};
}

Mat3 bradford_chromatic_adaptation(const Vec3& srcWhiteXYZ, const Vec3& dstWhiteXYZ) {
    Vec3 srcCone = kBradfordCone * srcWhiteXYZ;
    Vec3 dstCone = kBradfordCone * dstWhiteXYZ;
    Mat3 scale = {{
        dstCone.x / srcCone.x, 0.0f, 0.0f,
        0.0f, dstCone.y / srcCone.y, 0.0f,
        0.0f, 0.0f, dstCone.z / srcCone.z,
    }};
    Mat3 bfdInv{};
    kBradfordCone.invert(bfdInv);
    return bfdInv * scale * kBradfordCone;
}

Mat3 bradford_d65_to_d50()     { return kBradfordD65ToD50; }
Mat3 bradford_d50_to_d65()     { return kBradfordD50ToD65; }
Mat3 bradford_d65_to_icc_d50() { return kBradfordD65ToIccD50; }
Mat3 bradford_icc_d50_to_d65() { return kBradfordIccD50ToD65; }
Mat3 rgb_to_xyz_d50_prophoto() { return kProPhotoToXYZD50; }
Mat3 xyz_d50_to_rgb_prophoto() { return kXYZD50ToProPhoto; }

Mat3 rgb_to_xyz_d65(ColorSpace cs) {
    switch (cs) {
        case ColorSpace::SRGB:             return kSRGBToXYZ;
        case ColorSpace::DisplayP3:
        case ColorSpace::ExtendedLinearP3: return kDisplayP3ToXYZ;
        case ColorSpace::AdobeRGB:         return kAdobeRGBToXYZ;
        case ColorSpace::ProPhotoRGB:      return kProPhotoToXYZD65;
        case ColorSpace::Rec2020:          return kRec2020ToXYZ;
    }
    return kSRGBToXYZ;
}

Mat3 xyz_d65_to_rgb(ColorSpace cs) {
    switch (cs) {
        case ColorSpace::SRGB:             return kXYZToSRGB;
        case ColorSpace::DisplayP3:
        case ColorSpace::ExtendedLinearP3: return kXYZToDisplayP3;
        case ColorSpace::AdobeRGB:         return kXYZToAdobeRGB;
        case ColorSpace::ProPhotoRGB:      return kXYZD65ToProPhoto;
        case ColorSpace::Rec2020:          return kXYZToRec2020;
    }
    return kXYZToSRGB;
}

Mat3 rgb_to_rgb_matrix(ColorSpace src, ColorSpace dst) {
    if (src == dst ||
        ((src == ColorSpace::DisplayP3 || src == ColorSpace::ExtendedLinearP3) &&
         (dst == ColorSpace::DisplayP3 || dst == ColorSpace::ExtendedLinearP3))) {
        return Mat3::identity();
    }
    return xyz_d65_to_rgb(dst) * rgb_to_xyz_d65(src);
}

// ---------------------------------------------------------------------------
// Exact OETF & EOTF Transfer Functions
// ---------------------------------------------------------------------------

float oetf_channel(ColorSpace cs, float linear) {
    switch (cs) {
        case ColorSpace::ExtendedLinearP3:
            return linear;
        case ColorSpace::SRGB:
        case ColorSpace::DisplayP3: {
            const float x = clamp01(linear);
            return (x <= 0.0031308f)
                       ? (12.92f * x)
                       : (1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f);
        }
        case ColorSpace::AdobeRGB: {
            const float x = clamp01(linear);
            return std::pow(x, 256.0f / 563.0f);
        }
        case ColorSpace::ProPhotoRGB: {
            const float x = clamp01(linear);
            constexpr float kEt = 1.0f / 512.0f;
            return (x < kEt) ? (16.0f * x) : std::pow(x, 1.0f / 1.8f);
        }
        case ColorSpace::Rec2020: {
            const float x = clamp01(linear);
            constexpr float kAlpha = 1.09929682680944f;
            constexpr float kBeta  = 0.018053968510807f;
            return (x < kBeta)
                       ? (4.5f * x)
                       : (kAlpha * std::pow(x, 0.45f) - (kAlpha - 1.0f));
        }
    }
    return clamp01(linear);
}

float eotf_channel(ColorSpace cs, float encoded) {
    switch (cs) {
        case ColorSpace::ExtendedLinearP3:
            return encoded;
        case ColorSpace::SRGB:
        case ColorSpace::DisplayP3: {
            const float y = clamp01(encoded);
            return (y <= 0.04045f)
                       ? (y / 12.92f)
                       : std::pow((y + 0.055f) / 1.055f, 2.4f);
        }
        case ColorSpace::AdobeRGB: {
            const float y = clamp01(encoded);
            return std::pow(y, 563.0f / 256.0f);
        }
        case ColorSpace::ProPhotoRGB: {
            const float y = clamp01(encoded);
            constexpr float kYt = 1.0f / 32.0f;
            return (y < kYt) ? (y / 16.0f) : std::pow(y, 1.8f);
        }
        case ColorSpace::Rec2020: {
            const float y = clamp01(encoded);
            constexpr float kAlpha = 1.09929682680944f;
            constexpr float kBeta  = 0.018053968510807f;
            constexpr float kBetaEncoded = 4.5f * kBeta;
            return (y < kBetaEncoded)
                       ? (y / 4.5f)
                       : std::pow((y + (kAlpha - 1.0f)) / kAlpha, 1.0f / 0.45f);
        }
    }
    return clamp01(encoded);
}

Vec3 oetf(ColorSpace cs, const Vec3& linear) {
    return {
        oetf_channel(cs, linear.x),
        oetf_channel(cs, linear.y),
        oetf_channel(cs, linear.z),
    };
}

Vec3 eotf(ColorSpace cs, const Vec3& encoded) {
    return {
        eotf_channel(cs, encoded.x),
        eotf_channel(cs, encoded.y),
        eotf_channel(cs, encoded.z),
    };
}

// ---------------------------------------------------------------------------
// Primary-Independent OkLab / OkLCH (XYZ D65 -> LMS -> OkLab)
// ---------------------------------------------------------------------------

Vec3 xyz_d65_to_oklab(const Vec3& xyz) {
    const Vec3 lms = kOkLabM1 * xyz;
    const Vec3 lms_c = {signed_cbrt(lms.x), signed_cbrt(lms.y), signed_cbrt(lms.z)};
    return kOkLabM2 * lms_c;
}

Vec3 oklab_to_xyz_d65(const Vec3& lab) {
    const Vec3 lms_c = kOkLabM2Inv * lab;
    const Vec3 lms = {
        lms_c.x * lms_c.x * lms_c.x,
        lms_c.y * lms_c.y * lms_c.y,
        lms_c.z * lms_c.z * lms_c.z,
    };
    return kOkLabM1Inv * lms;
}

Vec3 oklab_to_oklch(const Vec3& lab) {
    const float C = std::sqrt(lab.y * lab.y + lab.z * lab.z);
    const float h = std::atan2(lab.z, lab.y);
    return {lab.x, C, h};
}

Vec3 oklch_to_oklab(const Vec3& lch) {
    return {lch.x, lch.y * std::cos(lch.z), lch.y * std::sin(lch.z)};
}

Vec3 rgb_to_oklab(ColorSpace cs, const Vec3& linearRgb) {
    return xyz_d65_to_oklab(rgb_to_xyz_d65(cs) * linearRgb);
}

Vec3 oklab_to_rgb(ColorSpace cs, const Vec3& lab) {
    return xyz_d65_to_rgb(cs) * oklab_to_xyz_d65(lab);
}

// ---------------------------------------------------------------------------
// Constant-Hue / Constant-Lightness Gamut Compression into Arbitrary Primaries
// ---------------------------------------------------------------------------

Vec3 gamut_compress_to_matrix(
    const Vec3& xyz_d65,
    const Mat3& xyz_d65_to_dst,
    float upper,
    float softKnee
) {
    constexpr float kEps = 1e-6f;
    const Vec3 direct = xyz_d65_to_dst * xyz_d65;
    if (softKnee >= 0.9999f && in_range(direct, -kEps, upper + kEps)) {
        return clamp_vec3(direct, 0.0f, upper);
    }

    const Vec3 lab = xyz_d65_to_oklab(xyz_d65);
    if (lab.x <= 0.0f) return {0.0f, 0.0f, 0.0f};
    if (upper <= 1.0001f && lab.x >= 1.0f) return {upper, upper, upper};

    const float C = std::sqrt(lab.y * lab.y + lab.z * lab.z);
    if (C < 1e-7f) {
        return clamp_vec3(direct, 0.0f, upper);
    }

    // If softKnee < 1.0, apply the exact C1 hyperbolic shoulder matching Metal v8
    // soft_fit_gamut_rgb: r_new = knee + (1 - knee) * (r - knee) / ((r - knee) + (1 - knee)).
    if (softKnee < 0.9999f) {
        const float knee = std::max(0.05f, std::min(softKnee, 0.999f));
        const float invKnee = 1.0f / knee;
        const bool inside = in_range(direct, -kEps, upper + kEps);
        float lo = 0.0f, hi = 1.0f;
        if (inside) {
            const Vec3 probe = xyz_d65_to_dst * oklab_to_xyz_d65({lab.x, lab.y * invKnee, lab.z * invKnee});
            if (in_range(probe, -kEps, upper + kEps)) {
                return clamp_vec3(direct, 0.0f, upper);
            }
            lo = 1.0f;
            hi = invKnee;
            for (int i = 0; i < 18; ++i) {
                const float mid = 0.5f * (lo + hi);
                const Vec3 v = xyz_d65_to_dst * oklab_to_xyz_d65({lab.x, lab.y * mid, lab.z * mid});
                if (in_range(v, -kEps, upper + kEps)) lo = mid;
                else hi = mid;
            }
        } else {
            lo = 0.0f;
            hi = 1.0f;
            for (int i = 0; i < 18; ++i) {
                const float mid = 0.5f * (lo + hi);
                const Vec3 v = xyz_d65_to_dst * oklab_to_xyz_d65({lab.x, lab.y * mid, lab.z * mid});
                if (in_range(v, -kEps, upper + kEps)) lo = mid;
                else hi = mid;
            }
        }
        const float tBound = std::max(lo, 1e-6f);
        const float r = 1.0f / tBound;
        if (r <= knee) return clamp_vec3(direct, 0.0f, upper);
        const float span = 1.0f - knee;
        const float rNew = knee + span * (r - knee) / ((r - knee) + span);
        const float tNew = std::min(rNew * tBound, tBound);
        const Vec3 mapped = xyz_d65_to_dst * oklab_to_xyz_d65({lab.x, lab.y * tNew, lab.z * tNew});
        return clamp_vec3(mapped, 0.0f, upper);
    }

    // Exact in-gamut preservation + binary search to destination gamut boundary
    // at constant OkLab lightness L and constant hue atan2(b, a).
    float lo = 0.0f;
    float hi = 1.0f;
    for (int i = 0; i < 16; ++i) {
        const float t = 0.5f * (lo + hi);
        const Vec3 v = xyz_d65_to_dst * oklab_to_xyz_d65({lab.x, lab.y * t, lab.z * t});
        if (in_range(v, 0.0f, upper)) {
            lo = t;
        } else {
            hi = t;
        }
    }
    const Vec3 fitted = xyz_d65_to_dst * oklab_to_xyz_d65({lab.x, lab.y * lo, lab.z * lo});
    return clamp_vec3(fitted, 0.0f, upper);
}

Vec3 gamut_compress(const Vec3& xyz_d65, ColorSpace dst, float softKnee) {
    if (dst == ColorSpace::ExtendedLinearP3) {
        // Extended Linear Display P3 preserves full linear headroom & negative P3 coordinates.
        return xyz_d65_to_rgb(ColorSpace::ExtendedLinearP3) * xyz_d65;
    }
    return gamut_compress_to_matrix(xyz_d65, xyz_d65_to_rgb(dst), 1.0f, softKnee);
}

// ---------------------------------------------------------------------------
// ICC TRC Evaluation (Forward EOTF & Inverse OETF)
// ---------------------------------------------------------------------------

float IccTrcCurve::eval_eotf(float encoded) const {
    const float x = clamp01(encoded);
    switch (type) {
        case Type::Identity:
            return x;
        case Type::Gamma:
            return std::pow(x, gamma);
        case Type::Table16: {
            if (table.empty()) return x;
            if (table.size() == 1) return table[0];
            const float pos = x * static_cast<float>(table.size() - 1);
            const size_t i0 = std::min(static_cast<size_t>(pos), table.size() - 1);
            const size_t i1 = std::min(i0 + 1, table.size() - 1);
            const float frac = pos - static_cast<float>(i0);
            return table[i0] + (table[i1] - table[i0]) * frac;
        }
        case Type::Parametric: {
            const float g = para[0];
            const float a = para[1];
            const float b = para[2];
            const float c = para[3];
            const float d = para[4];
            const float e = para[5];
            const float f = para[6];
            switch (paraFuncType) {
                case 0:
                    return std::pow(x, g);
                case 1: {
                    const float base = a * x + b;
                    return (base > 0.0f) ? std::pow(base, g) : 0.0f;
                }
                case 2: {
                    const float base = a * x + b;
                    return (base > 0.0f) ? (std::pow(base, g) + c) : c;
                }
                case 3:
                    return (x >= d) ? std::pow(std::max(a * x + b, 0.0f), g) : (c * x);
                case 4:
                    return (x >= d) ? (std::pow(std::max(a * x + b, 0.0f), g) + e) : (c * x + f);
                default:
                    return std::pow(x, g);
            }
        }
    }
    return x;
}

float IccTrcCurve::eval_oetf(float linear) const {
    const float y = clamp01(linear);
    switch (type) {
        case Type::Identity:
            return y;
        case Type::Gamma:
            return std::pow(y, 1.0f / std::max(gamma, 1e-6f));
        case Type::Parametric: {
            // Exact closed-form inverse for common parametric curves (types 0 and 3),
            // monotonic binary search fallback for general types 1/2/4.
            const float g = para[0];
            const float a = para[1];
            const float b = para[2];
            const float c = para[3];
            const float d = para[4];
            if (paraFuncType == 0) {
                return std::pow(y, 1.0f / std::max(g, 1e-6f));
            }
            if (paraFuncType == 3 && a > 1e-6f && c > 1e-6f) {
                const float yThresh = c * d;
                if (y < yThresh) {
                    return clamp01(y / c);
                }
                return clamp01((std::pow(y, 1.0f / g) - b) / a);
            }
            // Fall through to monotonic binary search for general parametric types
            float lo = 0.0f, hi = 1.0f;
            for (int i = 0; i < 24; ++i) {
                const float mid = 0.5f * (lo + hi);
                if (eval_eotf(mid) < y) lo = mid;
                else hi = mid;
            }
            return 0.5f * (lo + hi);
        }
        case Type::Table16: {
            if (table.size() < 2) return y;
            float lo = 0.0f, hi = 1.0f;
            for (int i = 0; i < 24; ++i) {
                const float mid = 0.5f * (lo + hi);
                if (eval_eotf(mid) < y) lo = mid;
                else hi = mid;
            }
            return 0.5f * (lo + hi);
        }
    }
    return y;
}

// ---------------------------------------------------------------------------
// Minimal ICC Matrix-TRC Parser
// ---------------------------------------------------------------------------

bool parse_icc_matrix_trc(
    const uint8_t* data,
    size_t size,
    IccMatrixTrcProfile& outProfile,
    std::string* outError
) {
    outProfile = IccMatrixTrcProfile{};
    auto fail = [&](const std::string& msg) {
        if (outError) *outError = msg;
        return false;
    };

    if (!data || size < 132) {
        return fail("ICC profile too small (< 132 bytes)");
    }

    const uint32_t declaredSize = read_be32(data + 0);
    if (declaredSize > size) {
        return fail("ICC profile truncated relative to header size");
    }
    if (read_be32(data + 36) != tag4('a', 'c', 's', 'p')) {
        return fail("Invalid ICC magic signature (expected 'acsp')");
    }
    if (read_be32(data + 16) != tag4('R', 'G', 'B', ' ')) {
        return fail("ICC profile color space is not 'RGB '");
    }
    const uint32_t pcs = read_be32(data + 20);
    if (pcs != tag4('X', 'Y', 'Z', ' ') && pcs != tag4('L', 'a', 'b', ' ')) {
        return fail("Unsupported ICC PCS");
    }

    const uint32_t tagCount = read_be32(data + 128);
    if (tagCount > 1024u || 132u + size_t(tagCount) * 12u > size) {
        return fail("ICC tag table out of bounds");
    }

    bool hasR = false, hasG = false, hasB = false;
    bool hasRTrc = false, hasGTrc = false, hasBTrc = false;
    Vec3 rXYZ{}, gXYZ{}, bXYZ{};

    for (uint32_t i = 0; i < tagCount; ++i) {
        const size_t entryOff = 132u + size_t(i) * 12u;
        const uint32_t sig = read_be32(data + entryOff + 0);
        const uint32_t off = read_be32(data + entryOff + 4);
        const uint32_t sz  = read_be32(data + entryOff + 8);

        if (sig == tag4('r', 'X', 'Y', 'Z')) {
            hasR = parse_xyz_tag(data, size, off, sz, rXYZ);
        } else if (sig == tag4('g', 'X', 'Y', 'Z')) {
            hasG = parse_xyz_tag(data, size, off, sz, gXYZ);
        } else if (sig == tag4('b', 'X', 'Y', 'Z')) {
            hasB = parse_xyz_tag(data, size, off, sz, bXYZ);
        } else if (sig == tag4('w', 't', 'p', 't')) {
            parse_xyz_tag(data, size, off, sz, outProfile.mediaWhitePoint);
        } else if (sig == tag4('r', 'T', 'R', 'C')) {
            hasRTrc = parse_trc_tag(data, size, off, sz, outProfile.rTrc);
        } else if (sig == tag4('g', 'T', 'R', 'C')) {
            hasGTrc = parse_trc_tag(data, size, off, sz, outProfile.gTrc);
        } else if (sig == tag4('b', 'T', 'R', 'C')) {
            hasBTrc = parse_trc_tag(data, size, off, sz, outProfile.bTrc);
        } else if (sig == tag4('d', 'e', 's', 'c')) {
            outProfile.description = parse_desc_tag(data, size, off, sz);
        } else if (sig == tag4('A', '2', 'B', '0') || sig == tag4('B', '2', 'A', '0')) {
            outProfile.isLutBased = true;
        }
    }

    outProfile.rawBytes.assign(data, data + size);

    if (hasR && hasG && hasB && hasRTrc && hasGTrc && hasBTrc) {
        // Matrix columns are rXYZ, gXYZ, bXYZ (in ICC PCS D50)
        outProfile.rgbToXyzD50 = Mat3{{
            rXYZ.x, gXYZ.x, bXYZ.x,
            rXYZ.y, gXYZ.y, bXYZ.y,
            rXYZ.z, gXYZ.z, bXYZ.z,
        }};
        if (!outProfile.rgbToXyzD50.invert(outProfile.xyzD50ToRgb)) {
            return fail("ICC RGB->XYZ matrix is singular");
        }
        outProfile.valid = true;
        return true;
    }

#ifdef KOMA_USE_LCMS2
    if (outProfile.isLutBased) {
        outProfile.valid = true;
        return true;
    }
#endif

    if (outProfile.isLutBased) {
        return fail("ICC profile is LUT-based (A2B0/B2A0); rebuild with KOMA_USE_LCMS2 for LUT ICC support");
    }
    return fail("ICC profile missing required matrix-TRC tags (rXYZ/gXYZ/bXYZ/rTRC/gTRC/bTRC)");
}

bool parse_icc_matrix_trc_file(
    const std::string& path,
    IccMatrixTrcProfile& outProfile,
    std::string* outError
) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        if (outError) *outError = "Failed to open ICC profile: " + path;
        return false;
    }
    const std::streamsize sz = ifs.tellg();
    if (sz < 132 || sz > 64 * 1024 * 1024) {
        if (outError) *outError = "ICC profile file size invalid";
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(bytes.data()), sz)) {
        if (outError) *outError = "Failed to read ICC profile file";
        return false;
    }
    return parse_icc_matrix_trc(bytes.data(), bytes.size(), outProfile, outError);
}

// ---------------------------------------------------------------------------
// Synthetic ICC Profile Builders (v2 Gamma Matrix-TRC & v4 Parametric Type 3)
// ---------------------------------------------------------------------------

namespace {

std::vector<uint8_t> build_icc_common(
    uint32_t versionWord,
    const Mat3& rgbToXyzD50,
    const std::vector<uint8_t>& trcPayload,
    const std::string& description
) {
    struct TagEntry {
        uint32_t sig;
        std::vector<uint8_t> payload;
    };

    auto make_xyz = [](float x, float y, float z) {
        std::vector<uint8_t> b(20, 0);
        write_be32(b, 0, tag4('X', 'Y', 'Z', ' '));
        write_s15fixed16(b, 8, x);
        write_s15fixed16(b, 12, y);
        write_s15fixed16(b, 16, z);
        return b;
    };

    auto make_desc = [](const std::string& s) {
        const uint32_t len = static_cast<uint32_t>(s.size() + 1);
        std::vector<uint8_t> b(12 + len + 78, 0);
        write_be32(b, 0, tag4('d', 'e', 's', 'c'));
        write_be32(b, 8, len);
        std::memcpy(b.data() + 12, s.c_str(), s.size());
        return b;
    };

    std::vector<TagEntry> tags;
    tags.push_back({tag4('d', 'e', 's', 'c'), make_desc(description)});
    tags.push_back({tag4('w', 't', 'p', 't'), make_xyz(0.9642f, 1.0f, 0.8249f)});
    tags.push_back({tag4('r', 'X', 'Y', 'Z'), make_xyz(rgbToXyzD50.m[0], rgbToXyzD50.m[3], rgbToXyzD50.m[6])});
    tags.push_back({tag4('g', 'X', 'Y', 'Z'), make_xyz(rgbToXyzD50.m[1], rgbToXyzD50.m[4], rgbToXyzD50.m[7])});
    tags.push_back({tag4('b', 'X', 'Y', 'Z'), make_xyz(rgbToXyzD50.m[2], rgbToXyzD50.m[5], rgbToXyzD50.m[8])});
    tags.push_back({tag4('r', 'T', 'R', 'C'), trcPayload});
    tags.push_back({tag4('g', 'T', 'R', 'C'), trcPayload});
    tags.push_back({tag4('b', 'T', 'R', 'C'), trcPayload});

    const size_t headerAndTable = 132u + tags.size() * 12u;
    size_t cursor = (headerAndTable + 3u) & ~size_t(3u);

    std::vector<uint32_t> offsets(tags.size(), 0);
    for (size_t i = 0; i < tags.size(); ++i) {
        offsets[i] = static_cast<uint32_t>(cursor);
        cursor += (tags[i].payload.size() + 3u) & ~size_t(3u);
    }

    std::vector<uint8_t> icc(cursor, 0);
    write_be32(icc, 0, static_cast<uint32_t>(icc.size())); // Profile size
    write_be32(icc, 8, versionWord);                       // Profile version
    write_be32(icc, 12, tag4('m', 'n', 't', 'r'));         // Display device class
    write_be32(icc, 16, tag4('R', 'G', 'B', ' '));         // Data color space
    write_be32(icc, 20, tag4('X', 'Y', 'Z', ' '));         // PCS
    write_be32(icc, 36, tag4('a', 'c', 's', 'p'));         // Signature
    write_s15fixed16(icc, 68, 0.9642f);                    // PCS illuminant X
    write_s15fixed16(icc, 72, 1.0000f);                    // PCS illuminant Y
    write_s15fixed16(icc, 76, 0.8249f);                    // PCS illuminant Z

    write_be32(icc, 128, static_cast<uint32_t>(tags.size()));
    for (size_t i = 0; i < tags.size(); ++i) {
        const size_t entryOff = 132u + i * 12u;
        write_be32(icc, entryOff + 0, tags[i].sig);
        write_be32(icc, entryOff + 4, offsets[i]);
        write_be32(icc, entryOff + 8, static_cast<uint32_t>(tags[i].payload.size()));
        std::memcpy(icc.data() + offsets[i], tags[i].payload.data(), tags[i].payload.size());
    }
    return icc;
}

} // namespace

std::vector<uint8_t> build_synthetic_icc_v2_matrix_trc(
    const Mat3& rgbToXyzD50,
    float gamma,
    const std::string& description
) {
    std::vector<uint8_t> curv(14, 0);
    write_be32(curv, 0, tag4('c', 'u', 'r', 'v'));
    write_be32(curv, 8, 1u);
    const uint16_t u8f8 = static_cast<uint16_t>(std::llround(double(gamma) * 256.0));
    write_be16(curv, 12, u8f8);
    return build_icc_common(0x02400000u, rgbToXyzD50, curv, description);
}

std::vector<uint8_t> build_synthetic_icc_v4_para3(
    const Mat3& rgbToXyzD50,
    const std::array<float, 5>& para3_gabcd,
    const std::string& description
) {
    std::vector<uint8_t> para(12 + 5 * 4, 0);
    write_be32(para, 0, tag4('p', 'a', 'r', 'a'));
    write_be16(para, 8, 3u); // functionType 3
    for (size_t i = 0; i < 5; ++i) {
        write_s15fixed16(para, 12 + i * 4, para3_gabcd[i]);
    }
    return build_icc_common(0x04300000u, rgbToXyzD50, para, description);
}

// ---------------------------------------------------------------------------
// 33^3 Display 3D LUT Baker & Tetrahedral Interpolator
// ---------------------------------------------------------------------------

bool bake_display_lut_33(
    const IccMatrixTrcProfile& monitorProfile,
    ColorSpace workingSpace,
    DisplayLut33& outLut,
    bool workingInputIsLinear,
    float softKnee,
    std::string* outError
) {
    outLut = DisplayLut33{};
    if (!monitorProfile.valid) {
        if (outError) *outError = "Monitor ICC profile is not valid";
        return false;
    }

    outLut.inputSpace = workingSpace;
    outLut.inputIsLinear = workingInputIsLinear;

#ifdef KOMA_USE_LCMS2
    if (monitorProfile.isLutBased && !monitorProfile.rawBytes.empty()) {
        cmsHPROFILE hDst = cmsOpenProfileFromMem(
            monitorProfile.rawBytes.data(),
            static_cast<cmsUInt32Number>(monitorProfile.rawBytes.size())
        );
        if (!hDst) {
            if (outError) *outError = "LittleCMS failed to open monitor ICC profile";
            return false;
        }
        cmsCIExyY d65 = {0.3127, 0.3290, 1.0};
        cmsCIExyYTRIPLE primaries = {
            {0.7080, 0.2920, 1.0}, {0.1700, 0.7970, 1.0}, {0.1310, 0.0460, 1.0}
        };
        if (workingSpace == ColorSpace::DisplayP3 || workingSpace == ColorSpace::ExtendedLinearP3) {
            primaries = {{0.6800, 0.3200, 1.0}, {0.2650, 0.6900, 1.0}, {0.1500, 0.0600, 1.0}};
        } else if (workingSpace == ColorSpace::SRGB) {
            primaries = {{0.6400, 0.3300, 1.0}, {0.3000, 0.6000, 1.0}, {0.1500, 0.0600, 1.0}};
        }
        cmsToneCurve* linCurve = cmsBuildGamma(nullptr, 1.0);
        cmsToneCurve* curves[3] = {linCurve, linCurve, linCurve};
        cmsHPROFILE hSrc = cmsCreateRGBProfile(&d65, &primaries, curves);
        cmsHTRANSFORM xform = cmsCreateTransform(
            hSrc, TYPE_RGB_FLT, hDst, TYPE_RGB_FLT,
            INTENT_RELATIVE_COLORIMETRIC, cmsFLAGS_BLACKPOINTCOMPENSATION
        );
        cmsFreeToneCurve(linCurve);
        cmsCloseProfile(hSrc);
        cmsCloseProfile(hDst);
        if (!xform) {
            if (outError) *outError = "LittleCMS failed to create ICC transform";
            return false;
        }
        constexpr int N = DisplayLut33::kSize;
        for (int b = 0; b < N; ++b) {
            for (int g = 0; g < N; ++g) {
                for (int r = 0; r < N; ++r) {
                    Vec3 inVal{
                        static_cast<float>(r) / static_cast<float>(N - 1),
                        static_cast<float>(g) / static_cast<float>(N - 1),
                        static_cast<float>(b) / static_cast<float>(N - 1),
                    };
                    Vec3 lin = workingInputIsLinear ? inVal : eotf(workingSpace, inVal);
                    float inArr[3] = {lin.x, lin.y, lin.z};
                    float outArr[3] = {0.0f, 0.0f, 0.0f};
                    cmsDoTransform(xform, inArr, outArr, 1);
                    const size_t idx = (size_t(b) * N * N + size_t(g) * N + size_t(r)) * 3u;
                    outLut.data[idx + 0] = clamp01(outArr[0]);
                    outLut.data[idx + 1] = clamp01(outArr[1]);
                    outLut.data[idx + 2] = clamp01(outArr[2]);
                }
            }
        }
        cmsDeleteTransform(xform);
        outLut.valid = true;
        return true;
    }
#endif

    // Pure-C++ Matrix-TRC path:
    // Working RGB -> Linear -> XYZ D65 -> (Bradford D65 -> ICC PCS D50) -> Monitor Linear RGB
    // with constant-L/h OkLab gamut compression into the monitor's exact RGB primaries!
    const Mat3 workToXyzD65 = rgb_to_xyz_d65(workingSpace);
    const Mat3 xyzD65ToMonRgb = monitorProfile.xyzD50ToRgb * kBradfordD65ToIccD50;

    constexpr int N = DisplayLut33::kSize;
    constexpr float invNm1 = 1.0f / static_cast<float>(N - 1);

    for (int b = 0; b < N; ++b) {
        const float fb = static_cast<float>(b) * invNm1;
        for (int g = 0; g < N; ++g) {
            const float fg = static_cast<float>(g) * invNm1;
            for (int r = 0; r < N; ++r) {
                const float fr = static_cast<float>(r) * invNm1;
                const Vec3 workIn = {fr, fg, fb};
                const Vec3 workLin = workingInputIsLinear ? workIn : eotf(workingSpace, workIn);
                const Vec3 xyzD65 = workToXyzD65 * workLin;

                // Perceptual constant-hue/lightness gamut mapping into monitor's RGB primaries
                const Vec3 monLin = gamut_compress_to_matrix(xyzD65, xyzD65ToMonRgb, 1.0f, softKnee);

                // Encode through monitor's exact inverse TRC
                const Vec3 monEnc = {
                    monitorProfile.rTrc.eval_oetf(monLin.x),
                    monitorProfile.gTrc.eval_oetf(monLin.y),
                    monitorProfile.bTrc.eval_oetf(monLin.z),
                };

                const size_t idx = (size_t(b) * N * N + size_t(g) * N + size_t(r)) * 3u;
                outLut.data[idx + 0] = clamp01(monEnc.x);
                outLut.data[idx + 1] = clamp01(monEnc.y);
                outLut.data[idx + 2] = clamp01(monEnc.z);
            }
        }
    }

    outLut.valid = true;
    return true;
}

Vec3 sample_lut_33_tetrahedral(const DisplayLut33& lut, const Vec3& rgb) {
    if (!lut.valid) return clamp_vec3(rgb, 0.0f, 1.0f);

    constexpr int N = DisplayLut33::kSize;
    constexpr float scale = static_cast<float>(N - 1);

    const float rx = clamp01(rgb.x) * scale;
    const float gx = clamp01(rgb.y) * scale;
    const float bx = clamp01(rgb.z) * scale;

    const int r0 = std::min(static_cast<int>(rx), N - 2);
    const int g0 = std::min(static_cast<int>(gx), N - 2);
    const int b0 = std::min(static_cast<int>(bx), N - 2);
    const int r1 = r0 + 1;
    const int g1 = g0 + 1;
    const int b1 = b0 + 1;

    const float dr = rx - static_cast<float>(r0);
    const float dg = gx - static_cast<float>(g0);
    const float db = bx - static_cast<float>(b0);

    auto fetch = [&](int r, int g, int b) -> Vec3 {
        const size_t idx = (size_t(b) * N * N + size_t(g) * N + size_t(r)) * 3u;
        return {lut.data[idx + 0], lut.data[idx + 1], lut.data[idx + 2]};
    };

    const Vec3 c000 = fetch(r0, g0, b0);
    const Vec3 c111 = fetch(r1, g1, b1);

    // Exact 6-tetrahedron decomposition of the unit cube
    if (dr >= dg) {
        if (dg >= db) {
            // dr >= dg >= db
            const Vec3 c100 = fetch(r1, g0, b0);
            const Vec3 c110 = fetch(r1, g1, b0);
            return c000 + (c100 - c000) * dr + (c110 - c100) * dg + (c111 - c110) * db;
        } else if (dr >= db) {
            // dr >= db > dg
            const Vec3 c100 = fetch(r1, g0, b0);
            const Vec3 c101 = fetch(r1, g0, b1);
            return c000 + (c100 - c000) * dr + (c111 - c101) * dg + (c101 - c100) * db;
        } else {
            // db > dr >= dg
            const Vec3 c001 = fetch(r0, g0, b1);
            const Vec3 c101 = fetch(r1, g0, b1);
            return c000 + (c101 - c001) * dr + (c111 - c101) * dg + (c001 - c000) * db;
        }
    } else {
        if (db >= dg) {
            // db >= dg > dr
            const Vec3 c001 = fetch(r0, g0, b1);
            const Vec3 c011 = fetch(r0, g1, b1);
            return c000 + (c111 - c011) * dr + (c011 - c001) * dg + (c001 - c000) * db;
        } else if (db >= dr) {
            // dg > db >= dr
            const Vec3 c010 = fetch(r0, g1, b0);
            const Vec3 c011 = fetch(r0, g1, b1);
            return c000 + (c111 - c011) * dr + (c010 - c000) * dg + (c011 - c010) * db;
        } else {
            // dg > dr > db
            const Vec3 c010 = fetch(r0, g1, b0);
            const Vec3 c110 = fetch(r1, g1, b0);
            return c000 + (c110 - c010) * dr + (c010 - c000) * dg + (c111 - c110) * db;
        }
    }
}

// ---------------------------------------------------------------------------
// OutputTransform Pipeline
// ---------------------------------------------------------------------------

Vec3 output_transform_pixel(const Vec3& workingRgb, const OutputTransformOptions& opt) {
    // 1. Decode working space to Linear -> CIE XYZ (D65)
    const Vec3 workLin = opt.workingIsLinear
                             ? workingRgb
                             : (opt.workingUsesSrgbOetf
                                    ? eotf(ColorSpace::SRGB, workingRgb)
                                    : eotf(opt.workingSpace, workingRgb));
    Vec3 xyz = rgb_to_xyz_d65(opt.workingSpace) * workLin;

    // 2. Optional Soft-Proofing simulation
    bool didProof = false;
    ColorSpace proofCs = ColorSpace::SRGB;
    Vec3 proofLin{};
    if (opt.softProof != SoftProofMode::Off) {
        bool outOfProofGamut = false;
        if (opt.softProof == SoftProofMode::CustomIcc &&
            opt.customSoftProofIcc && opt.customSoftProofIcc->valid &&
            !opt.customSoftProofIcc->isLutBased) {
            const Mat3 xyzD65ToProof = opt.customSoftProofIcc->xyzD50ToRgb * kBradfordD65ToIccD50;
            const Mat3 proofToXyzD65 = kBradfordIccD50ToD65 * opt.customSoftProofIcc->rgbToXyzD50;
            const Vec3 rawProof = xyzD65ToProof * xyz;
            outOfProofGamut = !in_range(rawProof, -1e-4f, 1.0001f);
            const Vec3 clampedProof = gamut_compress_to_matrix(xyz, xyzD65ToProof, 1.0f, opt.softKnee);
            xyz = proofToXyzD65 * clampedProof;
        } else {
            didProof = true;
            switch (opt.softProof) {
                case SoftProofMode::SRGB:        proofCs = ColorSpace::SRGB; break;
                case SoftProofMode::DisplayP3:   proofCs = ColorSpace::DisplayP3; break;
                case SoftProofMode::AdobeRGB:    proofCs = ColorSpace::AdobeRGB; break;
                case SoftProofMode::ProPhotoRGB: proofCs = ColorSpace::ProPhotoRGB; break;
                case SoftProofMode::Rec2020:     proofCs = ColorSpace::Rec2020; break;
                default:                         proofCs = ColorSpace::SRGB; break;
            }
            const Vec3 rawProof = xyz_d65_to_rgb(proofCs) * xyz;
            outOfProofGamut = !in_range(rawProof, -1e-4f, 1.0001f);
            proofLin = gamut_compress(xyz, proofCs, opt.softKnee);
            xyz = rgb_to_xyz_d65(proofCs) * proofLin;
        }

        if (opt.showOutOfGamutOverlay && outOfProofGamut) {
            // Subtle magenta gamut-warning tint in XYZ D65
            const Vec3 warnXyz = rgb_to_xyz_d65(ColorSpace::SRGB) * Vec3{0.85f, 0.08f, 0.55f};
            xyz = xyz * 0.45f + warnXyz * 0.55f;
            didProof = false;
        }
    }

    // 3. Monitor ICC 33^3 Display LUT path (Windows Legacy SDR / Calibrated Monitor)
    if (opt.displayMode == DisplayMode::MonitorIccLut &&
        opt.monitorDisplayLut && opt.monitorDisplayLut->valid) {
        Vec3 lutInputLin = xyz_d65_to_rgb(opt.monitorDisplayLut->inputSpace) * xyz;
        Vec3 lutInput = opt.monitorDisplayLut->inputIsLinear
                            ? clamp_vec3(lutInputLin, 0.0f, 1.0f)
                            : oetf(opt.monitorDisplayLut->inputSpace, clamp_vec3(lutInputLin, 0.0f, 1.0f));
        return sample_lut_33_tetrahedral(*opt.monitorDisplayLut, lutInput);
    }

    // 4. Windows scRGB FP16 (linear sRGB / Rec.709 primaries, extended range, DWM ACM manages monitor)
    if (opt.displayMode == DisplayMode::ScRgbFp16) {
        return xyz_d65_to_rgb(ColorSpace::SRGB) * xyz;
    }

    // 5. Standard / Wide-Gamut Target Space Transform
    const bool isExtP3 = (opt.targetSpace == ColorSpace::ExtendedLinearP3 ||
                          opt.displayMode == DisplayMode::ExtendedLinearP3);
    if (isExtP3) {
        if (!opt.clampExtendedLinearP3) {
            return xyz_d65_to_rgb(ColorSpace::ExtendedLinearP3) * xyz;
        }
        if (didProof && proofCs == ColorSpace::DisplayP3) return proofLin;
        return gamut_compress(xyz, ColorSpace::DisplayP3, opt.softKnee);
    }

    if (didProof && proofCs == opt.targetSpace) {
        return oetf(opt.targetSpace, proofLin);
    }
    if (opt.targetSpace == ColorSpace::Rec2020 && opt.workingSpace == ColorSpace::Rec2020) {
        const Vec3 recLin = clamp_vec3(xyz_d65_to_rgb(ColorSpace::Rec2020) * xyz, 0.0f, 1.0f);
        return oetf(ColorSpace::Rec2020, recLin);
    }

    const Vec3 dstLin = gamut_compress(xyz, opt.targetSpace, opt.softKnee);
    return oetf(opt.targetSpace, dstLin);
}

void output_transform_buffer(
    const float* srcRgba,
    float* dstRgba,
    size_t pixelCount,
    const OutputTransformOptions& opt
) {
    if (!srcRgba || !dstRgba || pixelCount == 0) return;
    for (size_t i = 0; i < pixelCount; ++i) {
        const size_t base = i * 4u;
        const Vec3 inRgb = {srcRgba[base + 0], srcRgba[base + 1], srcRgba[base + 2]};
        const float alpha = srcRgba[base + 3];
        const Vec3 outRgb = output_transform_pixel(inRgb, opt);
        dstRgba[base + 0] = outRgb.x;
        dstRgba[base + 1] = outRgb.y;
        dstRgba[base + 2] = outRgb.z;
        dstRgba[base + 3] = alpha;
    }
}

} // namespace koma
