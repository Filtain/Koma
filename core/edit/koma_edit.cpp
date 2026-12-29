#include "koma_edit.hpp"
#include "koma_mask_rules.hpp"
#include "koma_catalog.hpp"
#include "koma_grade_defaults.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace koma::edit {

float Numbers::number(std::string_view key, float fallback) const {
    auto i = values.find(key);
    return i != values.end() && std::isfinite(i->second) ? i->second : fallback;
}

int Numbers::integer(std::string_view key, int fallback) const {
    const double n = number(key, static_cast<float>(fallback));
    return n < std::numeric_limits<int>::min() || n > std::numeric_limits<int>::max() ? fallback : int(n);
}

bool validCard(const std::vector<double>& sample) {
    if (sample.empty()) return true;
    return sample.size()==3 && std::all_of(sample.begin(), sample.end(), [](double v) {
        return v >= .012 && v <= .95;
    });
}

int version(bool saved, int value) {
    // No saved edit means a new photo. Pre-versioned edits use the v1 meter.
    return saved ? std::clamp(value, 1, CF_RENDER_VERSION) : CF_RENDER_VERSION;
}
int Film::version() const { return edit::version(saved, integer("renderVersion")); }
bool Film::jpegDisabled() const { return version()>=6 && number("jpegDisabled"); }
std::string Film::profile() const {
    return number("filmDisabled") ? originalProfile : recipes::profile_for(recipe,calibration,version());
}

DevelopOptions Film::develop(float baseEv) const {
    DevelopOptions dev{};
    dev.version = version();
    dev.base_exposure_ev = baseEv;
    dev.balanceDaylight = dev.version >= 7 && recipes::tuning_for(profile()).balanceDaylight;
    if (dev.version >= 7 && card.size()==3 && validCard(card))
        for (int i=0;i<3;++i) dev.gray[i]=float(card[i]);
    if (dev.version >= 8) {
        const float temp = number("rawTemp");
        dev.rawTempK = (temp >= 2000.f && temp <= 12000.f) ? temp : 0.f;
        dev.rawTint = std::clamp(number("rawTint"), -100.f, 100.f);
        const int mode = integer("rawHighlightMode");
        dev.rawHighlightMode = (mode >= 0 && mode <= 3) ? mode : 0;
    }
    dev.user_exposure_ev = number("userExposureEv");
    dev.push_stops = number("pushStops");
    dev.format_width_mm = number("formatMm", 36);
    dev.crop_fraction = 1.f;
    dev.enable_grain = integer("enableGrain", 1);
    dev.seed = 202;
    if (has("grainAmount")) {
        dev.optics_flags |= CF_OPTICS_FLAG_GRAIN_AMOUNT;
        dev.grain_amount = std::clamp(number("grainAmount"), 0.f, 2.f);
    }
    if (has("halationAmount")) {
        dev.optics_flags |= CF_OPTICS_FLAG_HALATION_AMOUNT;
        dev.halation_amount = std::clamp(number("halationAmount"), 0.f, 2.f);
    }
    return dev;
}

CFDarkroomOptions Film::darkroom() const {
    CFDarkroomOptions opt{};
    int mode = integer("outputMode");
    opt.output_mode = mode >= CF_OUTPUT_SCANNER && mode <= CF_OUTPUT_BARYTA_MATTE ? mode : CF_OUTPUT_SCANNER;
    if (mode == 0 && version() >= 6) {
        if (scanner == "portraScan1" && recipes::tuning_for(profile()).portraScan) opt.output_mode = CF_OUTPUT_SCAN_PORTRA_1;
        if (scanner == "narrow") opt.output_mode = CF_OUTPUT_SCAN_NARROW;
        if (scanner == "broad") opt.output_mode = CF_OUTPUT_SCAN_BROAD;
    }
    opt.print_exposure_ev = number("printExposureEv");
    opt.user_warmth = number("userWarmth");
    return opt;
}

CFSoftProofMode softProof(std::string_view mode) {
    if (mode == "sRGB" || mode == "srgb") return CF_SOFT_PROOF_SRGB;
    if (mode == "displayP3" || mode == "p3") return CF_SOFT_PROOF_DISPLAY_P3;
    if (mode == "adobeRGB" || mode == "adobe") return CF_SOFT_PROOF_ADOBE_RGB;
    if (mode == "proPhotoRGB" || mode == "prophoto") return CF_SOFT_PROOF_PROPHOTO_RGB;
    if (mode == "rec2020") return CF_SOFT_PROOF_REC2020;
    return CF_SOFT_PROOF_NONE;
}

// ---------------------------------------------------------------------------
// Utility: Monotonic Cubic Hermite Spline (Fritsch-Carlson) for Tone Curves
// ---------------------------------------------------------------------------

static bool curve(Points pts, float out[256]) {
    for (int i = 0; i < 256; ++i) out[i] = static_cast<float>(i) / 255.0f;
    for (auto& p : pts) {
        if (!std::isfinite(p.first) || !std::isfinite(p.second)) return false;
        p.first = std::clamp(p.first, 0.f, 1.f);
        p.second = std::clamp(p.second, 0.f, 1.f);
    }
    if (pts.size() < 2) return false;
    std::sort(pts.begin(), pts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    // Deduplicate closely spaced X values
    std::vector<std::pair<float, float>> clean;
    for (const auto& p : pts) {
        if (!clean.empty() && std::fabs(p.first - clean.back().first) < 1e-4f) {
            clean.back().second = p.second;
        } else {
            clean.push_back(p);
        }
    }
    if (clean.size() < 2) return false;

    // Detect exact identity curve (2 points at (0,0) and (1,1))
    bool is_identity = true;
    for (const auto& p : clean) {
        if (std::fabs(p.first - p.second) > 1e-4f) { is_identity = false; break; }
    }
    if (is_identity) return false;

    size_t n = clean.size();
    std::vector<float> dx(n - 1), dy(n - 1), d(n - 1), m(n, 0.0f);
    for (size_t i = 0; i < n - 1; ++i) {
        dx[i] = std::max(clean[i + 1].first - clean[i].first, 1e-5f);
        dy[i] = clean[i + 1].second - clean[i].second;
        d[i]  = dy[i] / dx[i];
    }
    m[0] = d[0];
    m[n - 1] = d[n - 2];
    for (size_t i = 1; i < n - 1; ++i) {
        if (d[i - 1] * d[i] <= 0.0f) {
            m[i] = 0.0f;
        } else {
            m[i] = 0.5f * (d[i - 1] + d[i]);
        }
    }
    for (size_t i = 0; i < n - 1; ++i) {
        if (std::fabs(d[i]) < 1e-6f) {
            m[i] = 0.0f;
            m[i + 1] = 0.0f;
        } else {
            float a = m[i] / d[i];
            float b = m[i + 1] / d[i];
            float h = std::hypot(a, b);
            if (h > 3.0f) {
                float t = 3.0f / h;
                m[i] = t * a * d[i];
                m[i + 1] = t * b * d[i];
            }
        }
    }

    for (int i = 0; i < 256; ++i) {
        float x = static_cast<float>(i) / 255.0f;
        if (x <= clean.front().first) {
            out[i] = clean.front().second;
            continue;
        }
        if (x >= clean.back().first) {
            out[i] = clean.back().second;
            continue;
        }
        size_t seg = 0;
        while (seg + 1 < n && clean[seg + 1].first < x) seg++;
        float h = dx[seg];
        float t = (x - clean[seg].first) / h;
        float t2 = t * t;
        float t3 = t2 * t;
        float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
        float h10 = t3 - 2.0f * t2 + t;
        float h01 = -2.0f * t3 + 3.0f * t2;
        float h11 = t3 - t2;
        float y = h00 * clean[seg].second + h10 * h * m[seg] +
                  h01 * clean[seg + 1].second + h11 * h * m[seg + 1];
        out[i] = std::clamp(y, 0.0f, 1.0f);
    }
    return true;
}

static void attachMasks(const std::vector<Layer>& masks, GradeOptions* out) {
    if (masks.empty() || masks.size() > mask::maxLayers) return;
    auto store = std::make_shared<MaskStorage>();
    std::vector<std::vector<uint32_t>> cells(256 * masks.size());
    uint32_t stroke = 0;
    size_t totalPoints = 0;
    for (const auto& m : masks) {
        auto val = [&](const char* key, float def=0, float lo=0, float hi=1) {
            return std::clamp(m.number(key,def),lo,hi);
        };
        CFMask layer{val("kind",0,0,6),val("inverse"),val("opacity",1),val("feather",.5),
            val("x"),val("y"),val("u"),val("v"),val("low"),val("high",1),
            val("red"),val("green"),val("blue"),val("tolerance",.1,.01,.5),
            val("ev",0,-4,4),val("contrast",0,-1),val("highlights",0,-1),val("shadows",0,-1),
            val("temp",0,-1),val("tint",0,-1),val("saturation",0,-1),uint32_t(val("enabled",1)),0,0,0};
        size_t base=store->layers.size()*256;
        store->layers.push_back(layer);
        for (const auto& s : m.strokes) {
            ++stroke;
            const float r = std::clamp(s.radius, .001f, .5f);
            const auto& points = s.points;
            totalPoints += points.size();
            if (points.empty() || totalPoints > 16000 || !std::isfinite(r) ||
                !std::isfinite(s.softness) || !std::isfinite(s.flow)) return;
            auto cell = [](float t) { return int(std::clamp(t*16,0.f,15.f)); };
            // Expand by a short-side radius to cover all aspect ratios.
            for (size_t i=points.size()>1 ? 1 : 0; i<points.size(); ++i) {
                const auto& p = points[i ? i-1 : 0];
                const auto& q = points[i];
                if (!std::isfinite(p.first) || !std::isfinite(p.second) ||
                    !std::isfinite(q.first) || !std::isfinite(q.second)) return;
                CFSegment b{p.first, p.second, q.first, q.second, r,
                    std::clamp(s.softness,0.f,1.f),std::clamp(s.flow,-1.f,1.f),stroke};
                for(int y=cell(std::min(b.y,b.v)-r);y<=cell(std::max(b.y,b.v)+r);++y)
                    for(int x=cell(std::min(b.x,b.u)-r);x<=cell(std::max(b.x,b.u)+r);++x)
                        cells[base+y*16+x].push_back(store->segments.size());
                store->segments.push_back(b);
            }
        }
    }
    auto& grid=store->grid;
    grid.resize(cells.size()+1);
    for(size_t i=0;i<cells.size();++i) {
        grid[i]=grid.size();
        grid.insert(grid.end(),cells[i].begin(),cells[i].end());
    }
    grid[cells.size()]=grid.size();
    // The last cell ends before the byte-packed rasters. Offsets are in uint32_t words.
    for(size_t i=0;i<masks.size();++i) {
        auto& layer=store->layers[i];
        if (layer.kind<5) continue;
        const auto& r=masks[i];
        if (r.width == 0 || r.height == 0 || r.width>2048 || r.height>2048 ||
            r.raster.size()!=size_t(r.width)*r.height) return;
        layer.raster_offset=grid.size();
        layer.raster_width=r.width;
        layer.raster_height=r.height;
        size_t bytes=size_t(r.width)*r.height;
        grid.resize(grid.size()+(bytes+3)/4);
        std::memcpy(grid.data()+layer.raster_offset, r.raster.data(), bytes);
    }
    store->data={store->layers.data(),store->segments.data(),grid.data(),uint32_t(masks.size()),
        uint32_t(store->segments.size()),uint32_t(grid.size())};
    auto mix=[&](auto& v) {
        auto p=reinterpret_cast<const unsigned char*>(v.data());
        for(size_t i=0;i<v.size()*sizeof(v[0]);++i) store->hash=(store->hash^p[i])*1099511628211ULL;
    };
    mix(store->layers); mix(store->segments); mix(grid);
    out->owner=store;
    out->masks=&store->data;
}

void grading(Grade g, GradeOptions& result) {
    auto* out = &result;
    out->owner.reset();
    resetGrade(out);

    // Muting preserves the stored controls and changes only this render.
    if (!g.muted.empty()) {
        static const std::map<std::string, std::vector<std::string>> groups{
            {"light", {"exposureEv","contrast","highlights","shadows","whites","blacks"}},
            {"color", {"temp","tint","vibrance","saturation"}},
            {"presence", {"texture","clarity","dehaze"}},
            {"detail", {"sharpen","lumaNR","chromaNR"}},
            {"curves", {"curveLuma","curveLight","curveR","curveG","curveB"}},
            {"mixer", {"hslHue","hslSat","hslLum","pointHue"}},
            {"wheels", {"wheelGlobal","wheelShadows","wheelMidtones","wheelHighlights","balance","blending"}},
            {"vignette", {"vignetteAmount"}},
            {"atmosphere", {"mistAmount","flashAmount"}}
        };
        for (const auto& group : g.muted) {
            auto it=groups.find(group);
            if (it == groups.end()) continue;
            for (const auto& key : it->second) {
                g.values.erase(key);
                g.curves.erase(key);
                g.vectors.erase(key);
            }
        }
    }
    auto readF = [&](const char* key, float defv = 0.f) { return g.number(key, defv); };
    auto readVector = [&](const char* key, float* dst, size_t n) {
        const auto it = g.vectors.find(key);
        if (it == g.vectors.end()) return;
        const auto& v = it->second;
        for (size_t i=0; i<std::min(n,v.size()); ++i) if (std::isfinite(v[i])) dst[i]=v[i];
    };
    auto readWheel = [&](const char* key, float dst[4]) { readVector(key,dst,3); };
    auto readHSL = [&](const char* key, float dst[8]) { readVector(key,dst,8); };

    out->temp             = readF("temp");
    out->tint             = readF("tint");
    out->exposure_ev      = readF("exposureEv");
    out->contrast         = readF("contrast");
    out->highlights       = readF("highlights");
    out->shadows          = readF("shadows");
    out->whites           = readF("whites");
    out->blacks           = readF("blacks");
    out->vibrance         = readF("vibrance");
    out->saturation       = readF("saturation");
    out->vignette_amount  = readF("vignetteAmount");
    out->vignette_feather = readF("vignetteFeather", 0.55f);

    auto& t=out->tools;
    auto unit=[&](const char* k,float low=-1.f){ return std::clamp(readF(k),low,1.f); };
    t.texture=unit("texture"); t.clarity=unit("clarity"); t.dehaze=unit("dehaze");
    t.sharpen=unit("sharpen",0); t.luma_nr=unit("lumaNR",0); t.chroma_nr=unit("chromaNR",0);
    t.blending=unit("blending"); t.balance=unit("balance");
    t.vignette_mid=unit("vignetteMid"); t.vignette_round=unit("vignetteRound");
    t.vignette_protect=unit("vignetteProtect",0);
    t.mist_amount=unit("mistAmount",0);
    t.mist_radius=std::clamp(readF("mistRadius",0.45f),0.f,1.f);
    t.mist_threshold=std::clamp(readF("mistThreshold",0.52f),0.f,1.f);
    t.mist_warmth=unit("mistWarmth");
    t.flash_amount=unit("flashAmount",0);
    t.flash_falloff=std::clamp(readF("flashFalloff",0.5f),0.f,1.f);
    if (readF("pointHue",-1)>=0) {
        t.point_h=std::clamp(readF("pointHue"),0.f,360.f);
        t.point_s=unit("pointSat",0); t.point_l=unit("pointLum",0);
        t.range_h=std::clamp(readF("pointRange",35),1.f,180.f);
        t.range_s=std::clamp(readF("pointSatRange",.5),.01f,1.f);
        t.range_l=std::clamp(readF("pointLumRange",.4),.01f,1.f);
        t.shift_h=unit("pointShift"); t.shift_s=unit("pointSaturation"); t.shift_l=unit("pointLight");
    }
    t.light_curve=curve(g.curves["curveLight"],out->light_lut);
    readWheel("wheelGlobal", t.global_wheel);
    readWheel("wheelShadows",    out->wheel_shadows);
    readWheel("wheelMidtones",   out->wheel_midtones);
    readWheel("wheelHighlights", out->wheel_highlights);

    readHSL("hslHue", out->hsl_hue);
    readHSL("hslSat", out->hsl_sat);
    readHSL("hslLum", out->hsl_lum);

    bool cL = curve(g.curves["curveLuma"], out->curve_luma);
    bool cR = curve(g.curves["curveR"],    out->curve_r);
    bool cG = curve(g.curves["curveG"],    out->curve_g);
    bool cB = curve(g.curves["curveB"],    out->curve_b);
    out->curve_enabled = (cL || cR || cG || cB) ? 1 : 0;

    // Auto-enable only if at least one control is non-neutral (bit-exact bypass when all 0)
    attachMasks(g.layers,out);
    bool active = t.light_curve || t.texture || t.clarity || t.dehaze || t.sharpen || t.luma_nr || t.chroma_nr ||
                  t.mist_amount > 1e-4f || t.flash_amount > 1e-4f ||
                  t.shift_h || t.shift_s || t.shift_l || t.global_wheel[0] || t.global_wheel[1] || t.global_wheel[2] ||
                  (out->curve_enabled != 0) ||
                  std::fabs(out->temp) > 1e-4f || std::fabs(out->tint) > 1e-4f ||
                  std::fabs(out->exposure_ev) > 1e-4f || std::fabs(out->contrast) > 1e-4f ||
                  std::fabs(out->highlights) > 1e-4f || std::fabs(out->shadows) > 1e-4f ||
                  std::fabs(out->whites) > 1e-4f || std::fabs(out->blacks) > 1e-4f ||
                  std::fabs(out->vibrance) > 1e-4f || std::fabs(out->saturation) > 1e-4f ||
                  std::fabs(out->vignette_amount) > 1e-4f;
    for (int i = 0; !active && i < 3; ++i) {
        if (std::fabs(out->wheel_shadows[i]) > 1e-4f ||
            std::fabs(out->wheel_midtones[i]) > 1e-4f ||
            std::fabs(out->wheel_highlights[i]) > 1e-4f) active = true;
    }
    for (int i = 0; !active && i < 8; ++i) {
        if (std::fabs(out->hsl_hue[i]) > 1e-4f ||
            std::fabs(out->hsl_sat[i]) > 1e-4f ||
            std::fabs(out->hsl_lum[i]) > 1e-4f) active = true;
    }

    if (out->owner && !active) {
        for (const auto& m : out->owner->layers) {
            if (m.enabled && m.opacity && (m.ev || m.contrast || m.highlights || m.shadows || m.temp || m.tint || m.saturation)) {
                active=true;
                break;
            }
        }
    }
    // Honor explicit grading bypass toggle if provided
    if (!g.number("enabled", 1.f)) active = false;
    out->enabled = active ? 1 : 0;
}

} // namespace koma::edit
