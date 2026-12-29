#pragma once
#include "koma_color_constants.gen.hpp"
#include "koma_measurement.hpp"

namespace koma {

// Original-image previews use a scene-referred shoulder before display encoding.
// Construct once per image. Input is signed extended-linear sRGB, outputs are SDR.
class OriginalPreview {
public:
    OriginalPreview(bool raw, float ev, int version)
        : raw_(raw), gain_(raw ? std::exp2(std::clamp(finite_sample(ev) * .65f, 0.f, 1.6f)) : 1.f),
          p3_(color_spec::kSRGBToDisplayP3), y_(luma_weights(ColorSpace::DisplayP3)) {
        if (version < 9) {
            // Frozen v8 comparison path. Keep its rounded coefficients for replay.
            p3_ = Mat3{{.8224620f,.1775380f,0.f, .0331942f,.9668058f,0.f,
                        .0170826f,.0723974f,.9105199f}};
            y_ = {.2289746f, .6917385f, .0792869f};
        }
    }

    float srgb_linear(float v) const {
        v = std::max(0.f, finite_sample(v)) * gain_;
        if (raw_ && v > .75f) {
            const float d = v - .75f;
            v = .75f + .25f * (d / (d + .35f));
        }
        return unit_sample(v);
    }

    Vec3 p3_linear(Vec3 rgb) const {
        Vec3 p = p3_ * Vec3{finite_sample(rgb.x), finite_sample(rgb.y), finite_sample(rgb.z)};
        // Fit negative excursions toward the neutral axis at constant Y.
        const float y = dot(y_, p);
        if (!(y > 0.f)) return {};
        const float lo = std::min({p.x,p.y,p.z});
        if (lo < 0.f) p = Vec3(y) + (p - Vec3(y)) * (y / (y - lo));
        return {srgb_linear(p.x), srgb_linear(p.y), srgb_linear(p.z)};
    }

private:
    bool raw_;
    float gain_;
    Mat3 p3_;
    Vec3 y_;
};

} // namespace koma
