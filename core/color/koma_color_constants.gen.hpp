// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.
#pragma once
#include "koma_color_space.hpp"
#include <algorithm>

namespace koma::color_spec {

inline constexpr Vec3 white_d65 = {0.9504559271f, 1.0f, 1.0890577508f};
inline constexpr Vec3 white_d50_romm = {0.9642956764f, 1.0f, 0.8251046025f};
inline constexpr Vec3 white_icc_d50 = {0.9642f, 1.0f, 0.8249f};
inline constexpr float softKnee = 0.96f;

inline constexpr std::array<float,5> kSRGBIccPara3 = {2.4f, 0.9478672985781991f, 0.05213270142180095f, 0.07739938080495357f, 0.04045f};

inline constexpr Mat3 kSRGBToXYZ = {{
    0.4123907993f, 0.3575843394f, 0.1804807884f,
    0.2126390059f, 0.7151686788f, 0.0721923154f,
    0.0193308187f, 0.1191947798f, 0.9505321522f,
}};

inline constexpr Mat3 kXYZToSRGB = {{
    3.2409699419f, -1.5373831776f, -0.4986107603f,
    -0.9692436363f, 1.8759675015f, 0.0415550574f,
    0.0556300797f, -0.2039769589f, 1.0569715142f,
}};

inline constexpr Mat3 kDisplayP3ToXYZ = {{
    0.4865709486f, 0.2656676932f, 0.1982172852f,
    0.2289745641f, 0.6917385218f, 0.0792869141f,
    0.0f, 0.0451133819f, 1.0439443689f,
}};

inline constexpr Mat3 kXYZToDisplayP3 = {{
    2.4934969119f, -0.9313836179f, -0.4027107845f,
    -0.8294889696f, 1.7626640603f, 0.0236246858f,
    0.0358458302f, -0.0761723893f, 0.956884524f,
}};

inline constexpr Mat3 kAdobeRGBToXYZ = {{
    0.5766690429f, 0.1855582379f, 0.1882286462f,
    0.2973449753f, 0.6273635663f, 0.0752914585f,
    0.0270313614f, 0.0706888525f, 0.9913375368f,
}};

inline constexpr Mat3 kXYZToAdobeRGB = {{
    2.0415879038f, -0.5650069743f, -0.3447313508f,
    -0.9692436363f, 1.8759675015f, 0.0415550574f,
    0.0134442806f, -0.1183623922f, 1.0151749944f,
}};

inline constexpr Mat3 kRec2020ToXYZ = {{
    0.6369580483f, 0.1446169036f, 0.1688809752f,
    0.262700212f, 0.6779980715f, 0.0593017165f,
    0.0f, 0.028072693f, 1.0609850577f,
}};

inline constexpr Mat3 kXYZToRec2020 = {{
    1.716651188f, -0.3556707838f, -0.2533662814f,
    -0.6666843518f, 1.6164812366f, 0.0157685458f,
    0.0176398574f, -0.0427706133f, 0.9421031212f,
}};

inline constexpr Mat3 kProPhotoToXYZD50 = {{
    0.7977604897f, 0.1351858372f, 0.0313493496f,
    0.2880711282f, 0.7118432178f, 8.5654e-05f,
    0.0f, 0.0f, 0.8251046025f,
}};

inline constexpr Mat3 kXYZD50ToProPhoto = {{
    1.3457989731f, -0.2555801001f, -0.0511062851f,
    -0.5446224939f, 1.5082327413f, 0.0205360324f,
    0.0f, 0.0f, 1.2119675456f,
}};

inline constexpr Mat3 kBradfordD65ToD50 = {{
    1.0479297925f, 0.0229468706f, -0.0501922663f,
    0.0296278088f, 0.9904344268f, -0.0170737991f,
    -0.0092430406f, 0.0150551915f, 0.7518742814f,
}};

inline constexpr Mat3 kBradfordD50ToD65 = {{
    0.9554734215f, -0.0230984549f, 0.0632592432f,
    -0.0283697093f, 1.0099953981f, 0.0210414412f,
    0.0123140149f, -0.0205076493f, 1.3303659262f,
}};

inline constexpr Mat3 kProPhotoToXYZD65 = {{
    0.7555849466f, 0.1127239959f, 0.0821469845f,
    0.2683182806f, 0.7151231912f, 0.0165585281f,
    0.0039159729f, -0.0129335507f, 1.0980753286f,
}};

inline constexpr Mat3 kXYZD65ToProPhoto = {{
    1.4032029378f, -0.2230228699f, -0.1016104785f,
    -0.5262303212f, 1.4816174226f, 0.0170250891f,
    -0.0112022653f, 0.0182464035f, 0.9112472275f,
}};

inline constexpr Mat3 kBradfordD65ToIccD50 = {{
    1.0478860032f, 0.0229187652f, -0.0502160953f,
    0.0295817825f, 0.9904835185f, -0.0170787077f,
    -0.0092518808f, 0.0150726075f, 0.7516781336f,
}};

inline constexpr Mat3 kBradfordIccD50ToD65 = {{
    0.9555125889f, -0.0230729752f, 0.0633090847f,
    -0.0283247593f, 1.0099429264f, 0.0210544388f,
    0.0123287032f, -0.0205353077f, 1.3307136899f,
}};

inline constexpr Mat3 kBradfordCone = {{
    0.8951f, 0.2664f, -0.1614f,
    -0.7502f, 1.7135f, 0.0367f,
    0.0389f, -0.0685f, 1.0296f,
}};

inline constexpr Mat3 kOkLabM1 = {{
    0.8190224426f, 0.3619062605f, -0.128873786f,
    0.0329836559f, 0.9292868603f, 0.0361446659f,
    0.0481771938f, 0.2642395277f, 0.6335478283f,
}};

inline constexpr Mat3 kOkLabM1Inv = {{
    1.2268798682f, -0.5578149935f, 0.2813910523f,
    -0.0405757473f, 1.1122868054f, -0.0717110581f,
    -0.0763729441f, -0.4214933224f, 1.5869240172f,
}};

inline constexpr Mat3 kOkLabM2 = {{
    0.2104542553f, 0.793617785f, -0.0040720468f,
    1.9779984951f, -2.428592205f, 0.4505937099f,
    0.0259040371f, 0.7827717662f, -0.808675766f,
}};

inline constexpr Mat3 kOkLabM2Inv = {{
    0.9999999985f, 0.3963377922f, 0.2158037581f,
    1.0000000089f, -0.1055613423f, -0.0638541748f,
    1.0000000547f, -0.0894841821f, -1.2914855379f,
}};

inline constexpr Mat3 kRec2020ToSRGB = {{
    1.660491002110835f, -0.5876411387114905f, -0.07284986325468136f,
    -0.1245504745556828f, 1.1328998970669504f, -0.00834942259430601f,
    -0.018150763353659838f, -0.10057889806351783f, 1.1187296613017133f,
}};

inline constexpr Mat3 kSRGBToDisplayP3 = {{
    0.8224619687650169f, 0.1775380312866317f, -7.408790247964703e-11f,
    0.03319419885201653f, 0.9668058011607671f, 2.143334121296192e-11f,
    0.017082630680250076f, 0.07239744062779913f, 0.9105199285468238f,
}};

inline constexpr Mat3 kSRGBToRec2020 = {{
    0.6274038959932721f, 0.3292830383829809f, 0.04331306566132899f,
    0.0690972893870448f, 0.9195403951018893f, 0.01136231562034054f,
    0.016391438831500023f, 0.0880133078305892f, 0.895595253154184f,
}};

inline constexpr Mat3 kDisplayP3ToSRGB = {{
    1.224940176068737f, -0.22494017616696294f, -1.310692387956891e-10f,
    -0.04205695461727582f, 1.042056954602211f, 3.31061983382952e-11f,
    -0.019637554600248516f, -0.07863604550678831f, 1.0982736000917064f,
}};

static inline float oetf_1(ColorSpace cs, float v) {
    if (cs == ColorSpace::ExtendedLinearP3) { return v; }
    const float x = std::clamp(v, 0.0f, 1.0f);
    if (cs == ColorSpace::AdobeRGB) {
        return std::pow(x, 256.0f / 563.0f);
    }
    if (cs == ColorSpace::ProPhotoRGB) {
        if (x < 0.001953125f) { return x * 16.0f; }
        return std::pow(x, 1.0f / 1.8f);
    }
    if (cs == ColorSpace::Rec2020) {
        if (x < 0.018053968510807f) { return x * 4.5f; }
        return 1.09929682680944f * std::pow(x, 0.45f) - (1.09929682680944f - 1.0f);
    }
    if (x <= 0.0031308f) { return x * 12.92f; }
    return 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f;
}

static inline float kc_decode_srgb_positive(float x) {
    if (x <= 0.04045f) { return x / 12.92f; }
    return std::pow((x + 0.055f) / 1.055f, 2.4f);
}
static inline float kc_decode_extended_srgb(float v) {
    return std::copysign(kc_decode_srgb_positive(std::abs(v)), v);
}
static inline float eotf_1(ColorSpace cs, float v) {
    if (cs == ColorSpace::ExtendedLinearP3) { return v; }
    const float x = std::clamp(v, 0.0f, 1.0f);
    if (cs == ColorSpace::AdobeRGB) {
        return std::pow(x, 563.0f / 256.0f);
    }
    if (cs == ColorSpace::ProPhotoRGB) {
        if (x < 0.001953125f * 16.0f) { return x / 16.0f; }
        return std::pow(x, 1.8f);
    }
    if (cs == ColorSpace::Rec2020) {
        if (x < 4.5f * 0.018053968510807f) { return x / 4.5f; }
        return std::pow((x + (1.09929682680944f - 1.0f)) / 1.09929682680944f, 1.0f / 0.45f);
    }
    return kc_decode_srgb_positive(x);
}

} // namespace koma::color_spec
