#pragma once
#include "koma_engine.h"
#include "koma_raw_light.hpp"
#include <cmath>

namespace koma::edit {

struct DevelopOptions : CFDevelopOptions {
    int version = CF_RENDER_VERSION;
    float gray[3];
    bool balanceDaylight;
    float rawTempK;
    float rawTint;
    int rawHighlightMode;
    bool hasRawWb() const {
        return (rawTempK >= 2000.f && rawTempK <= 12000.f && std::fabs(rawTempK - 5500.f) > 1.f) ||
               std::fabs(rawTint) > 0.01f;
    }
    bool adjustRaw(float trim) const {
        return hasCard() || hasRawWb() || rawHighlightMode != 0 || (balanceDaylight && trim > 0.f);
    }
    bool hasCard() const { return gray[0] > 0.f; }
    void applyRaw(float* rgba, size_t count, float trim, bool applyCard = true) {
        if (hasRawWb()) {
            KomaRawLight::apply_wb_kelvin_tint(rgba, count, rawTempK, rawTint, version);
        }
        if (applyCard && hasCard()) {
            float k[3]={.18f/gray[0],.18f/gray[1],.18f/gray[2]};
            for (size_t i=0; i<count; ++i)
                for (size_t j=0; j<3; ++j) rgba[4*i+j]*=k[j];
            base_exposure_ev=0.f;
            if (rawHighlightMode == 1 || rawHighlightMode == 2) {
                KomaRawLight::recover_highlights(rgba, count, 0.f, 0.f, false, rawHighlightMode, version);
            }
            return;
        }
        KomaRawLight::recover_highlights(rgba, count, base_exposure_ev, trim, balanceDaylight && applyCard, rawHighlightMode, version);
    }
};

} // namespace koma::edit
