#include "koma_engine.h"
#include "koma_measurement.hpp"
#include <cstring>
#ifdef _WIN32
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

float cf_measure_jpeg_strength(const char* path, const float* rgba, uint32_t w, uint32_t h) {
    if (!path || !rgba || !w || !h) return 0.0f;
    const char* ext = std::strrchr(path, '.');
    if (!ext || (strcasecmp(ext, ".jpg") && strcasecmp(ext, ".jpeg"))) return 0.0f;

    // A large near-white area usually indicates a deliberately bright image.
    // Ease off smoothly to avoid turning bright backgrounds and stone grey.
    constexpr float y92 = (108.f / 116.f) * (108.f / 116.f) * (108.f / 116.f);
    const size_t count = size_t(w) * h;
    size_t bright = 0;
    for (size_t i = 0; i < count; ++i) {
        const float* rgb = rgba + 4 * i;
        bright += 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2] > y92;
    }
    const float t = std::max(0.0f, 1.0f - float(bright) / (0.165f * count));
    return 0.30f + 0.70f * t * t;
}

float cf_compute_scene_metering_ev_for_version(const float* rgba, uint32_t w, uint32_t h, int is_raw, int version) {
    return koma::scene_metering_ev(rgba, w, h, is_raw, version);
}

float cf_compute_scene_metering_ev(const float* rgba, uint32_t w, uint32_t h, int is_raw) {
    return koma::scene_metering_ev(rgba, w, h, is_raw, CF_RENDER_VERSION);
}

float cf_compute_scene_metering_ev_v1(const float* rgba, uint32_t w, uint32_t h, int is_raw) {
    return koma::scene_metering_ev(rgba, w, h, is_raw, 1);
}
