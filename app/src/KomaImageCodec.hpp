#pragma once
#include <sys/time.h>
// KomaImageCodec.hpp — Tone-curve spline, color-space conversion, option parsers,
// render cache hashing, EXIF metadata preservation, RAW preview cache, and image codecs.

// ---------------------------------------------------------------------------
// Utility: Monotonic Cubic Hermite Spline (Fritsch-Carlson) for Tone Curves
// ---------------------------------------------------------------------------

static bool eval_monotonic_curve_lut(NSArray* ptsArr, float out[256]) {
    for (int i = 0; i < 256; ++i) out[i] = static_cast<float>(i) / 255.0f;
    if (![ptsArr isKindOfClass:[NSArray class]] || ptsArr.count < 2) return false;

    std::vector<std::pair<float, float>> pts;
    pts.reserve(ptsArr.count);
    for (id item in ptsArr) {
        if ([item isKindOfClass:[NSArray class]] && [(NSArray*)item count] >= 2) {
            float x = std::clamp([item[0] floatValue], 0.0f, 1.0f);
            float y = std::clamp([item[1] floatValue], 0.0f, 1.0f);
            pts.emplace_back(x, y);
        }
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

static bool valid_grade_presets(NSArray* list) {
    if (![list isKindOfClass:NSArray.class] || list.count>100) return false;
    for (NSDictionary* item in list) {
        if (![item isKindOfClass:NSDictionary.class] || ![item[@"name"] isKindOfClass:NSString.class] ||
            !item[@"grading"] || !valid_catalog_edit(item,true)) return false;
    }
    return true;
}

static NSArray* read_grade_presets(NSString* root) {
    NSString* path=[root stringByAppendingPathComponent:@"grade-presets.json"];
    if (![NSFileManager.defaultManager fileExistsAtPath:path]) return @[];
    NSData* data=[NSData dataWithContentsOfFile:path];
    NSArray* list=data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
    return valid_grade_presets(list) ? list : nil;
}

static int render_grade_to_srgb(CFEngineRef eng, int version, const CFGradingOptions* grade,
                                float* out_srgb, CFHistogramData* out_hist, double* out_grade_ms) {
    if (version < 8) {
        return cf_engine_apply_grading(eng, grade, out_srgb, out_hist, out_grade_ms);
    }
    int rc = cf_engine_apply_grading(eng, grade, nullptr, nullptr, out_grade_ms);
    if (rc != 0) return rc;
    int useGraded = (grade && grade->enabled) ? 1 : 0;
    return cf_engine_output_transform_hist(eng, useGraded, CF_COLOR_SPACE_SRGB, CF_SOFT_PROOF_NONE,
                                           out_srgb, out_hist, nullptr);
}

static int render_grade_to_display(CFEngineRef eng, int version, const CFGradingOptions* grade,
                                   CFSoftProofMode softProof,
                                   float* out_rgba, CFHistogramData* out_hist, double* out_grade_ms) {
    if (version < 8) {
        return cf_engine_apply_grading(eng, grade, out_rgba, out_hist, out_grade_ms);
    }
    double gms = 0.0, tms = 0.0;
    int rc = cf_engine_apply_grading(eng, grade, nullptr, nullptr, &gms);
    if (rc != 0) return rc;
    int useGraded = (grade && grade->enabled) ? 1 : 0;
    rc = cf_engine_output_transform_hist(eng, useGraded, CF_COLOR_SPACE_DISPLAY_P3, softProof,
                                         out_rgba, out_hist, &tms);
    if (out_grade_ms) *out_grade_ms = gms + tms;
    return rc;
}

static CFSoftProofMode parse_soft_proof_mode(NSString* mode) {
    if (![mode isKindOfClass:[NSString class]]) return CF_SOFT_PROOF_NONE;
    if ([mode isEqualToString:@"sRGB"] || [mode isEqualToString:@"srgb"]) return CF_SOFT_PROOF_SRGB;
    if ([mode isEqualToString:@"displayP3"] || [mode isEqualToString:@"p3"]) return CF_SOFT_PROOF_DISPLAY_P3;
    if ([mode isEqualToString:@"adobeRGB"] || [mode isEqualToString:@"adobe"]) return CF_SOFT_PROOF_ADOBE_RGB;
    if ([mode isEqualToString:@"proPhotoRGB"] || [mode isEqualToString:@"prophoto"]) return CF_SOFT_PROOF_PROPHOTO_RGB;
    return CF_SOFT_PROOF_NONE;
}

static void parse_grading_options(NSDictionary* gdict, KomaGradeOptions* out) {
    out->owner.reset();
    cf_grading_init_default(out);
    if (![gdict isKindOfClass:[NSDictionary class]]) return;

    // Keep disabled groups intact in the catalog and neutralize them at render time.
    NSArray* muted=gdict[@"muted"];
    if ([muted isKindOfClass:NSArray.class] && muted.count) {
        NSDictionary* groups=@{
            @"light": @[@"exposureEv",@"contrast",@"highlights",@"shadows",@"whites",@"blacks"],
            @"color": @[@"temp",@"tint",@"vibrance",@"saturation"],
            @"presence": @[@"texture",@"clarity",@"dehaze"],
            @"detail": @[@"sharpen",@"lumaNR",@"chromaNR"],
            @"curves": @[@"curveLuma",@"curveLight",@"curveR",@"curveG",@"curveB"],
            @"mixer": @[@"hslHue",@"hslSat",@"hslLum",@"pointHue"],
            @"wheels": @[@"wheelGlobal",@"wheelShadows",@"wheelMidtones",@"wheelHighlights",@"balance",@"blending"],
            @"vignette": @[@"vignetteAmount"],
            @"atmosphere": @[@"mistAmount",@"flashAmount"]
        };
        NSMutableDictionary* effective=[gdict mutableCopy];
        for (NSString* group in groups)
            if ([muted containsObject:group]) [effective removeObjectsForKeys:groups[group]];
        gdict=effective;
    }

    auto readF = [&](NSString* key, float defv = 0.0f) -> float {
        id v = gdict[key];
        return (v && [v respondsToSelector:@selector(floatValue)]) ? [v floatValue] : defv;
    };

    out->temp             = readF(@"temp");
    out->tint             = readF(@"tint");
    out->exposure_ev      = readF(@"exposureEv");
    out->contrast         = readF(@"contrast");
    out->highlights       = readF(@"highlights");
    out->shadows          = readF(@"shadows");
    out->whites           = readF(@"whites");
    out->blacks           = readF(@"blacks");
    out->vibrance         = readF(@"vibrance");
    out->saturation       = readF(@"saturation");
    out->vignette_amount  = readF(@"vignetteAmount");
    out->vignette_feather = readF(@"vignetteFeather", 0.55f);

    auto readWheel = [&](NSString* key, float dst[4]) {
        NSArray* arr = gdict[key];
        if ([arr isKindOfClass:[NSArray class]]) {
            for (NSUInteger i = 0; i < std::min<NSUInteger>(arr.count, 3); ++i) {
                dst[i] = [arr[i] floatValue];
            }
        }
    };
    auto& t=out->tools;
    auto unit=[&](NSString* k,float low=-1.f){ return std::clamp(readF(k),low,1.f); };
    t.texture=unit(@"texture"); t.clarity=unit(@"clarity"); t.dehaze=unit(@"dehaze");
    t.sharpen=unit(@"sharpen",0); t.luma_nr=unit(@"lumaNR",0); t.chroma_nr=unit(@"chromaNR",0);
    t.blending=unit(@"blending"); t.balance=unit(@"balance");
    t.vignette_mid=unit(@"vignetteMid"); t.vignette_round=unit(@"vignetteRound");
    t.vignette_protect=unit(@"vignetteProtect",0);
    t.mist_amount=unit(@"mistAmount",0);
    t.mist_radius=std::clamp(readF(@"mistRadius",0.45f),0.f,1.f);
    t.mist_threshold=std::clamp(readF(@"mistThreshold",0.52f),0.f,1.f);
    t.mist_warmth=unit(@"mistWarmth");
    t.flash_amount=unit(@"flashAmount",0);
    t.flash_falloff=std::clamp(readF(@"flashFalloff",0.5f),0.f,1.f);
    if (readF(@"pointHue",-1)>=0) {
        t.point_h=std::clamp(readF(@"pointHue"),0.f,360.f);
        t.point_s=unit(@"pointSat",0); t.point_l=unit(@"pointLum",0);
        t.range_h=std::clamp(readF(@"pointRange",35),1.f,180.f);
        t.range_s=std::clamp(readF(@"pointSatRange",.5),.01f,1.f);
        t.range_l=std::clamp(readF(@"pointLumRange",.4),.01f,1.f);
        t.shift_h=unit(@"pointShift"); t.shift_s=unit(@"pointSaturation"); t.shift_l=unit(@"pointLight");
    }
    t.light_curve=eval_monotonic_curve_lut(gdict[@"curveLight"],out->light_lut);
    readWheel(@"wheelGlobal", t.global_wheel);
    readWheel(@"wheelShadows",    out->wheel_shadows);
    readWheel(@"wheelMidtones",   out->wheel_midtones);
    readWheel(@"wheelHighlights", out->wheel_highlights);

    auto readHSL = [&](NSString* key, float dst[8]) {
        NSArray* arr = gdict[key];
        if ([arr isKindOfClass:[NSArray class]]) {
            for (NSUInteger i = 0; i < std::min<NSUInteger>(arr.count, 8); ++i) {
                dst[i] = [arr[i] floatValue];
            }
        }
    };
    readHSL(@"hslHue", out->hsl_hue);
    readHSL(@"hslSat", out->hsl_sat);
    readHSL(@"hslLum", out->hsl_lum);

    bool cL = eval_monotonic_curve_lut(gdict[@"curveLuma"], out->curve_luma);
    bool cR = eval_monotonic_curve_lut(gdict[@"curveR"],    out->curve_r);
    bool cG = eval_monotonic_curve_lut(gdict[@"curveG"],    out->curve_g);
    bool cB = eval_monotonic_curve_lut(gdict[@"curveB"],    out->curve_b);
    out->curve_enabled = (cL || cR || cG || cB) ? 1 : 0;

    // Auto-enable only if at least one control is non-neutral (bit-exact bypass when all 0)
    attach_masks(gdict[@"masks"],out);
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
    id enObj = gdict[@"enabled"];
    if (enObj && [enObj respondsToSelector:@selector(boolValue)] && ![enObj boolValue]) {
        active = false;
    }
    out->enabled = active ? 1 : 0;
}

static NSDictionary* histogram_to_dict(const CFHistogramData& h) {
    // Normalize using 99.2th percentile interior peak (ignore extreme bin 0/255 spikes so midtones stay legible!)
    uint32_t peak = 1;
    for (int i = 2; i < 254; ++i) {
        peak = std::max(peak, std::max(std::max(h.r[i], h.g[i]), std::max(h.b[i], h.luma[i])));
    }
    if (peak < 8) {
        for (int i = 0; i < 256; ++i) {
            peak = std::max(peak, std::max(std::max(h.r[i], h.g[i]), std::max(h.b[i], h.luma[i])));
        }
    }
    double invPeak = 255.0 / static_cast<double>(std::max<uint32_t>(peak, 1));

    NSMutableArray* ar = [NSMutableArray arrayWithCapacity:256];
    NSMutableArray* ag = [NSMutableArray arrayWithCapacity:256];
    NSMutableArray* ab = [NSMutableArray arrayWithCapacity:256];
    NSMutableArray* al = [NSMutableArray arrayWithCapacity:256];
    for (int i = 0; i < 256; ++i) {
        [ar addObject:@(std::min<int>(255, static_cast<int>(std::lround(h.r[i] * invPeak))))];
        [ag addObject:@(std::min<int>(255, static_cast<int>(std::lround(h.g[i] * invPeak))))];
        [ab addObject:@(std::min<int>(255, static_cast<int>(std::lround(h.b[i] * invPeak))))];
        [al addObject:@(std::min<int>(255, static_cast<int>(std::lround(h.luma[i] * invPeak))))];
    }
    return @{
        @"r": ar,
        @"g": ag,
        @"b": ab,
        @"luma": al,
        @"shadowClipPct": @(h.shadow_clip_pct),
        @"highlightClipPct": @(h.highlight_clip_pct),
    };
}

// ---------------------------------------------------------------------------
// Utility: Fast Hardware JPEG/PNG Encoding & Optional Archival Museum Mat
// ---------------------------------------------------------------------------

static NSData* encode_float_srgb_to_jpeg(const float* rgba, uint32_t w, uint32_t h,
                                         float quality = 0.92f, CFStringRef colorSpaceName = kCGColorSpaceSRGB) {
    size_t n = static_cast<size_t>(w) * h;
    std::vector<uint8_t> bytes(n * 4);
    for (size_t i = 0; i < n; ++i) {
        bytes[i * 4 + 0] = static_cast<uint8_t>(std::lround(std::clamp(rgba[i * 4 + 0], 0.0f, 1.0f) * 255.0f));
        bytes[i * 4 + 1] = static_cast<uint8_t>(std::lround(std::clamp(rgba[i * 4 + 1], 0.0f, 1.0f) * 255.0f));
        bytes[i * 4 + 2] = static_cast<uint8_t>(std::lround(std::clamp(rgba[i * 4 + 2], 0.0f, 1.0f) * 255.0f));
        bytes[i * 4 + 3] = 255;
    }
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(colorSpaceName ?: kCGColorSpaceSRGB);
    CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, bytes.data(), bytes.size(), nullptr);
    CGImageRef cg = CGImageCreate(w, h, 8, 32, w * 4, cs,
                                  kCGBitmapByteOrderDefault | kCGImageAlphaNoneSkipLast,
                                  prov, nullptr, false, kCGRenderingIntentDefault);
    NSMutableData* out = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out,
                                                                 (__bridge CFStringRef)UTTypeJPEG.identifier,
                                                                 1, nullptr);
    if (dst && cg) {
        NSDictionary* opts = @{(__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality)};
        CGImageDestinationAddImage(dst, cg, (__bridge CFDictionaryRef)opts);
        CGImageDestinationFinalize(dst);
    }
    if (dst) CFRelease(dst);
    if (cg) CGImageRelease(cg);
    CGDataProviderRelease(prov);
    CGColorSpaceRelease(cs);
    return out;
}

static inline void extended_srgb_to_linear_p3_fit(float r, float g, float b,
                                                  int is_raw, float gain,
                                                  float& out_r, float& out_g, float& out_b) {
    float pr = 0.8224620f * r + 0.1775380f * g;
    float pg = 0.0331942f * r + 0.9668058f * g;
    float pb = 0.0170826f * r + 0.0723974f * g + 0.9105199f * b;
    // Luminance-preserving soft gamut fit for any negative P3 excursion (NO hard max(0) sRGB clip).
    float Y = 0.2289746f * pr + 0.6917385f * pg + 0.0792869f * pb;
    if (Y <= 0.0f) {
        pr = pg = pb = 0.0f;
    } else {
        float mn = std::min({pr, pg, pb});
        if (mn < 0.0f) {
            float t = Y / (Y - mn);
            pr = std::max(0.0f, Y + t * (pr - Y));
            pg = std::max(0.0f, Y + t * (pg - Y));
            pb = std::max(0.0f, Y + t * (pb - Y));
        }
    }
    pr *= gain; pg *= gain; pb *= gain;
    if (is_raw) {
        auto roll = [](float v) -> float {
            if (v > 0.75f) {
                float d = v - 0.75f;
                return 0.75f + 0.25f * (d / (d + 0.35f));
            }
            return v;
        };
        pr = roll(pr); pg = roll(pg); pb = roll(pb);
    }
    out_r = std::clamp(pr, 0.0f, 1.0f);
    out_g = std::clamp(pg, 0.0f, 1.0f);
    out_b = std::clamp(pb, 0.0f, 1.0f);
}

// Fast single-pass linear -> sRGB/Display P3 JPEG encoder (eliminates 2nd full-file decode for split-compare original!)
static NSData* encode_linear_preview_to_srgb_jpeg(
    const float* lin_rgba,
    uint32_t w,
    uint32_t h,
    int is_raw,
    float auto_ev,
    float quality = 0.88f,
    const KomaPhoto::Plane* projection = nullptr,
    bool wideGamut = false
) {
    static std::once_flag s_once;
    static uint8_t s_lut[4097];
    std::call_once(s_once, []() {
        for (int i = 0; i <= 4096; ++i) {
            float x = static_cast<float>(i) / 4096.0f;
            float s = (x <= 0.0031308f) ? (12.92f * x) : (1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f);
            s_lut[i] = static_cast<uint8_t>(std::lround(std::clamp(s, 0.0f, 1.0f) * 255.0f));
        }
    });

    size_t n = static_cast<size_t>(w) * h;
    std::vector<uint8_t> bytes(n * 4);
    float gain = is_raw ? std::exp2(std::clamp(auto_ev * 0.65f, 0.0f, 1.6f)) : 1.0f;
    if (wideGamut) {
        for (size_t i = 0; i < n; ++i) {
            float pr = 0.0f, pg = 0.0f, pb = 0.0f;
            extended_srgb_to_linear_p3_fit(lin_rgba[i * 4 + 0], lin_rgba[i * 4 + 1], lin_rgba[i * 4 + 2],
                                           is_raw, gain, pr, pg, pb);
            bytes[i * 4 + 0] = s_lut[static_cast<int>(pr * 4096.0f + 0.5f)];
            bytes[i * 4 + 1] = s_lut[static_cast<int>(pg * 4096.0f + 0.5f)];
            bytes[i * 4 + 2] = s_lut[static_cast<int>(pb * 4096.0f + 0.5f)];
            bytes[i * 4 + 3] = 255;
        }
    } else {
        for (size_t i = 0; i < n; ++i) {
            for (int c = 0; c < 3; ++c) {
                float v = std::max(lin_rgba[i * 4 + c], 0.0f) * gain;
                if (is_raw && v > 0.75f) {
                    // Soft highlight rolloff for HDR linear RAW original preview
                    float d = v - 0.75f;
                    v = 0.75f + 0.25f * (d / (d + 0.35f));
                }
                int idx = static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 4096.0f + 0.5f);
                bytes[i * 4 + c] = s_lut[idx];
            }
            bytes[i * 4 + 3] = 255;
        }
    }
    std::unique_ptr<uint8_t,decltype(&free)> mapped(nullptr,&free);
    if (projection && !projection->identity()) {
        mapped.reset(KomaPhoto::project(bytes.data(),*projection));
        if (!mapped) return nil;
        w=projection->width;h=projection->height;
    }
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(wideGamut ? kCGColorSpaceDisplayP3 : kCGColorSpaceSRGB);
    CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, mapped?mapped.get():bytes.data(), size_t(w)*h*4, nullptr);
    CGImageRef cg = CGImageCreate(w, h, 8, 32, w * 4, cs,
                                  kCGBitmapByteOrderDefault | kCGImageAlphaNoneSkipLast,
                                  prov, nullptr, false, kCGRenderingIntentDefault);
    NSMutableData* out = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out,
                                                                 (__bridge CFStringRef)UTTypeJPEG.identifier,
                                                                 1, nullptr);
    if (dst && cg) {
        NSDictionary* opts = @{(__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality)};
        CGImageDestinationAddImage(dst, cg, (__bridge CFDictionaryRef)opts);
        CGImageDestinationFinalize(dst);
    }
    if (dst) CFRelease(dst);
    if (cg) CGImageRelease(cg);
    CGDataProviderRelease(prov);
    CGColorSpaceRelease(cs);
    return out;
}

static NSData* encode_cgimage_to_jpeg(CGImageRef cg, float quality = 0.92f) {
    if (!cg) return nil;
    NSMutableData* out = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out,
                                                                 (__bridge CFStringRef)UTTypeJPEG.identifier,
                                                                 1, nullptr);
    bool complete=false;
    if (dst) {
        NSDictionary* opts = @{(__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality)};
        CGImageDestinationAddImage(dst, cg, (__bridge CFDictionaryRef)opts);
        complete=CGImageDestinationFinalize(dst);
        CFRelease(dst);
    }
    return complete ? out : nil;
}

static NSDictionary* frame_inset_to_dict(const CFFrameInset& ins) {
    return @{
        @"top": @(ins.top),
        @"right": @(ins.right),
        @"bottom": @(ins.bottom),
        @"left": @(ins.left),
    };
}

// Pre-versioned saved edits retain their original metering and paper grade.
// New photos have no edit yet. Do not copy a source photo's meter reading.
static int render_version(NSDictionary* edit) {
    return edit.count ? std::clamp([edit[@"renderVersion"] intValue], 1, CF_RENDER_VERSION) : CF_RENDER_VERSION;
}

static bool jpeg_disabled(NSDictionary* edit) {
    return render_version(edit) >= 6 && [edit[@"jpegDisabled"] boolValue];
}

// Keep the catalog/film border ID stable. The engine and frame cache use
// a distinct, immutable profile ID so the two versions can coexist.
static constexpr const char* originalProfile = "@original";
static std::string profile_for_edit(NSDictionary* edit) {
    if ([edit[@"filmDisabled"] boolValue]) return originalProfile;
    NSString* rid = [edit[@"recipeId"] isKindOfClass:[NSString class]]
        ? edit[@"recipeId"] : @"portra400_documentary";
    if (render_version(edit) >= 6 && [@"rms2" isEqual:edit[@"stockCalibration"]]) {
        if ([rid isEqualToString:@"pro400h_airy"]) return "pro400h_airy_statusm2";
        if ([rid isEqualToString:@"acros100ii_bw"]) return "acros100ii_bw_monom2";
    }
    if (render_version(edit) >= 6 && [@"statusM1" isEqual:edit[@"stockCalibration"]] &&
        ([rid isEqualToString:@"portra400_documentary"] || [rid isEqualToString:@"gold200_vintage"] ||
         [rid isEqualToString:@"ektar100_vivid"] || [rid isEqualToString:@"pro400h_airy"])) {
        return std::string(rid.UTF8String) + "_statusm1";
    }
    if (render_version(edit) >= 6 && [@"monoM1" isEqual:edit[@"stockCalibration"]] &&
        [rid isEqualToString:@"acros100ii_bw"]) return "acros100ii_bw_monom1";
    if (render_version(edit) >= 6 && [@"night1" isEqual:edit[@"stockCalibration"]] &&
        [rid isEqualToString:@"cinestill800t_cinema"]) return "cinestill800t_cinema_night1";
    return rid.UTF8String;
}

static std::string frame_stock_id(const std::string& profile) {
    return profile.substr(0, std::min({profile.find("_statusm"), profile.find("_monom"), profile.find("_night1")}));
}

// Keep the C engine ABI stable. Preview memory belongs to the decode cache and
// must remain unmodified. The full-size buffer is owned by this export alone.
struct KomaDevelopOptions : CFDevelopOptions {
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
            KomaRawLight::apply_wb_kelvin_tint(rgba, count, rawTempK, rawTint);
        }
        if (applyCard && hasCard()) {
            float k[3]={.18f/gray[0],.18f/gray[1],.18f/gray[2]};
            for (size_t i=0; i<count; ++i)
                for (size_t j=0; j<3; ++j) rgba[4*i+j]*=k[j];
            base_exposure_ev=0.f;
            if (rawHighlightMode == 1 || rawHighlightMode == 2) {
                KomaRawLight::recover_highlights(rgba, count, 0.f, 0.f, false, rawHighlightMode);
            }
            return;
        }
        KomaRawLight::recover_highlights(rgba, count, base_exposure_ev, trim, balanceDaylight && applyCard, rawHighlightMode);
    }
};

static KomaDevelopOptions develop_options(NSDictionary* params, float baseEv) {
    KomaDevelopOptions dev{};
    dev.base_exposure_ev = baseEv;
    const auto stock=profile_for_edit(params);
    dev.balanceDaylight=render_version(params)>=7 && (stock=="gold200_vintage" || stock=="pro400h_airy" ||
        stock=="cinestill800t_cinema" || stock=="portra400_documentary_statusm1");
    NSArray* card=params[@"rawGray"];
    if (render_version(params)>=7 && valid_raw_gray(card) && card.count==3)
        for (int i=0;i<3;++i) dev.gray[i]=[card[i] floatValue];
    if (render_version(params)>=8) {
        float tK = params[@"rawTemp"] ? [params[@"rawTemp"] floatValue] : 0.f;
        dev.rawTempK = (tK >= 2000.f && tK <= 12000.f) ? tK : 0.f;
        dev.rawTint  = params[@"rawTint"] ? std::clamp([params[@"rawTint"] floatValue], -100.f, 100.f) : 0.f;
        int hm = params[@"rawHighlightMode"] ? [params[@"rawHighlightMode"] intValue] : 0;
        dev.rawHighlightMode = (hm >= 0 && hm <= 3) ? hm : 0;
    }
    dev.user_exposure_ev = [params[@"userExposureEv"] floatValue];
    dev.push_stops       = [params[@"pushStops"] floatValue];
    dev.format_width_mm  = params[@"formatMm"] ? [params[@"formatMm"] floatValue] : 36.0f;
    dev.crop_fraction    = 1.0f;
    dev.enable_grain     = params[@"enableGrain"] ? [params[@"enableGrain"] intValue] : 1;
    dev.seed             = 202;
    if (params[@"grainAmount"] && [params[@"grainAmount"] isKindOfClass:[NSNumber class]]) {
        dev.optics_flags |= CF_OPTICS_FLAG_GRAIN_AMOUNT;
        dev.grain_amount = std::clamp([params[@"grainAmount"] floatValue], 0.0f, 2.0f);
    }
    if (params[@"halationAmount"] && [params[@"halationAmount"] isKindOfClass:[NSNumber class]]) {
        dev.optics_flags |= CF_OPTICS_FLAG_HALATION_AMOUNT;
        dev.halation_amount = std::clamp([params[@"halationAmount"] floatValue], 0.0f, 2.0f);
    }
    return dev;
}

static CFDarkroomOptions darkroom_options(NSDictionary* edit) {
    CFDarkroomOptions opt{};
    int mode = [edit[@"outputMode"] intValue];
    opt.output_mode = (mode >= CF_OUTPUT_SCANNER && mode <= CF_OUTPUT_BARYTA_MATTE) ? mode : CF_OUTPUT_SCANNER;
    if (mode == 0 && render_version(edit) >= 6) {
        if ([@"portraScan1" isEqual:edit[@"scannerHead"]] &&
            [@"portra400_documentary" isEqual:edit[@"recipeId"]] &&
            [@"statusM1" isEqual:edit[@"stockCalibration"]]) opt.output_mode = CF_OUTPUT_SCAN_PORTRA_1;
        if ([@"narrow" isEqual:edit[@"scannerHead"]]) opt.output_mode = CF_OUTPUT_SCAN_NARROW;
        if ([@"broad" isEqual:edit[@"scannerHead"]]) opt.output_mode = CF_OUTPUT_SCAN_BROAD;
    }
    opt.print_exposure_ev = [edit[@"printExposureEv"] floatValue];
    opt.user_warmth = [edit[@"userWarmth"] floatValue];
    return opt;
}

static std::string make_frame_cache_key(const std::string& pid,
                                        const std::string& recipeId,
                                        const KomaDevelopOptions& dev,
                                        const CFDarkroomOptions& dark,
                                        const KomaGradeOptions& g,
                                        const CFFilmFrameOptions& fopt,
                                        int renderVersion, bool jpegDisabled,
                                        CFSoftProofMode softProof = CF_SOFT_PROOF_NONE,
                                        uint32_t frameW = 0, uint32_t frameH = 0) {
    uint64_t h = 14695981039346656037ULL;
    auto mixInt = [&](int64_t v) {
        uint64_t u = static_cast<uint64_t>(v);
        for (int i = 0; i < 8; ++i) {
            h ^= (u & 0xFFULL);
            h *= 1099511628211ULL;
            u >>= 8;
        }
    };
    auto mixF = [&](float f) {
        mixInt(static_cast<int64_t>(std::llround(static_cast<double>(f) * 1000.0)));
    };
    auto mixStr = [&](const std::string& s) {
        mixInt(static_cast<int64_t>(s.size()));
        for (unsigned char c : s) {
            h ^= c;
            h *= 1099511628211ULL;
        }
    };
    if (frameW || frameH) {
        mixInt(frameW);
        mixInt(frameH);
    }
    if (fopt.corrections.count) {
        NSData* json=[NSJSONSerialization dataWithJSONObject:fopt.corrections options:NSJSONWritingSortedKeys error:nil];
        if (json) mixStr(std::string(static_cast<const char*>(json.bytes),json.length));
    }
    mixInt(renderVersion);
    mixInt(jpegDisabled);
    mixInt(renderVersion >= 8 ? static_cast<int>(softProof) : 0);
    if (dev.hasCard()) for (float x : dev.gray) mixInt(std::llround(x*10000000.));
    if (dev.hasRawWb() || dev.rawHighlightMode != 0) {
        mixF(dev.rawTempK);
        mixF(dev.rawTint);
        mixInt(dev.rawHighlightMode);
    }
    mixF(dev.user_exposure_ev);
    mixF(dev.push_stops);
    mixF(dev.format_width_mm);
    mixInt(dev.enable_grain ? 1 : 0);
    if (dev.optics_flags) {
        mixInt(dev.optics_flags);
        mixF(dev.grain_amount);
        mixF(dev.halation_amount);
    }
    mixInt(dark.output_mode);
    mixF(dark.print_exposure_ev);
    mixF(dark.user_warmth);
    mixInt(g.enabled ? 1 : 0);
    if (g.enabled) {
        // All LUT samples and extension fields count. The parser zero-initializes
        // the entire options block, including unused fields and padding.
        const auto* bytes=reinterpret_cast<const unsigned char*>(&g);
        if (g.owner) mixInt(g.owner->hash);
        for (size_t i=0;i<offsetof(CFGradingOptions,masks);++i) {
            h ^= bytes[i];
            h *= 1099511628211ULL;
        }
    }
    mixInt(fopt.enable_film_border ? 1 : 0);
    mixInt(fopt.enable_date_back ? 1 : 0);
    if (fopt.mount || fopt.enable_film_border || fopt.enable_date_back) {
        mixF(fopt.format_width_mm);
        mixInt(fopt.date_style);
        mixInt(fopt.frame_number);
        mixStr(fopt.date_text);
        mixStr(fopt.captured_at);
        mixStr(fopt.film_code);
        if (fopt.mount) {
            NSData* layout = [NSJSONSerialization dataWithJSONObject:@[fopt.mount, fopt.metadata ?: @{}]
                options:NSJSONWritingSortedKeys error:nil];
            if (layout) mixStr(std::string((const char*)layout.bytes, layout.length));
        }
    }
    char hex[32];
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(h));
    return pid + "|" + recipeId + "|" + hex;
}

static CGImageRef create_cgimage_from_srgb_float(const float* rgba, uint32_t w, uint32_t h, bool bits16,
                                                 CFStringRef colorSpaceName = kCGColorSpaceSRGB) {
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(colorSpaceName ?: kCGColorSpaceSRGB);
    size_t n = static_cast<size_t>(w) * h;
    CGImageRef cg = nullptr;
    if (bits16) {
        uint16_t* raw = static_cast<uint16_t*>(std::malloc(n * 4 * sizeof(uint16_t)));
        if (!raw) { CGColorSpaceRelease(cs); return nullptr; }
        for (size_t i = 0; i < n; ++i) {
            raw[i * 4 + 0] = static_cast<uint16_t>(std::lround(std::clamp(rgba[i * 4 + 0], 0.0f, 1.0f) * 65535.0f));
            raw[i * 4 + 1] = static_cast<uint16_t>(std::lround(std::clamp(rgba[i * 4 + 1], 0.0f, 1.0f) * 65535.0f));
            raw[i * 4 + 2] = static_cast<uint16_t>(std::lround(std::clamp(rgba[i * 4 + 2], 0.0f, 1.0f) * 65535.0f));
            raw[i * 4 + 3] = 65535;
        }
        CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, raw, n * 8, [](void*, const void* d, size_t){ std::free(const_cast<void*>(d)); });
        if (!prov) { std::free(raw); CGColorSpaceRelease(cs); return nullptr; }
        cg = CGImageCreate(w, h, 16, 64, w * 8, cs,
                           kCGBitmapByteOrder16Host | kCGImageAlphaNoneSkipLast,
                           prov, nullptr, false, kCGRenderingIntentDefault);
        CGDataProviderRelease(prov);
    } else {
        uint8_t* raw = static_cast<uint8_t*>(std::malloc(n * 4));
        if (!raw) { CGColorSpaceRelease(cs); return nullptr; }
        for (size_t i = 0; i < n; ++i) {
            raw[i * 4 + 0] = static_cast<uint8_t>(std::lround(std::clamp(rgba[i * 4 + 0], 0.0f, 1.0f) * 255.0f));
            raw[i * 4 + 1] = static_cast<uint8_t>(std::lround(std::clamp(rgba[i * 4 + 1], 0.0f, 1.0f) * 255.0f));
            raw[i * 4 + 2] = static_cast<uint8_t>(std::lround(std::clamp(rgba[i * 4 + 2], 0.0f, 1.0f) * 255.0f));
            raw[i * 4 + 3] = 255;
        }
        CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, raw, n * 4, [](void*, const void* d, size_t){ std::free(const_cast<void*>(d)); });
        if (!prov) { std::free(raw); CGColorSpaceRelease(cs); return nullptr; }
        cg = CGImageCreate(w, h, 8, 32, w * 4, cs,
                           kCGBitmapByteOrderDefault | kCGImageAlphaNoneSkipLast,
                           prov, nullptr, false, kCGRenderingIntentDefault);
        CGDataProviderRelease(prov);
    }
    CGColorSpaceRelease(cs);
    return cg;
}

static NSData* encode_float_srgb_framed_to_jpeg(const float* rgba,
                                                uint32_t w,
                                                uint32_t h,
                                                const CFFilmFrameOptions& fopt,
                                                float quality,
                                                CFFrameInset* outInset,
                                                CFStringRef colorSpaceName = kCGColorSpaceSRGB) {
    if (outInset) *outInset = CFFrameInset{};
    if (!fopt.mount && !fopt.enable_film_border && !fopt.enable_date_back) {
        return encode_float_srgb_to_jpeg(rgba, w, h, quality, colorSpaceName);
    }
    CGImageRef base = create_cgimage_from_srgb_float(rgba, w, h, false, colorSpaceName);
    if (!base) return encode_float_srgb_to_jpeg(rgba, w, h, quality, colorSpaceName);
    CGImageRef framed = cf_apply_film_frame(base, fopt, false, outInset);
    CGImageRelease(base);
    NSData* jpg = framed ? encode_cgimage_to_jpeg(framed, quality) : nil;
    if (framed) CGImageRelease(framed);
    return jpg ?: encode_float_srgb_to_jpeg(rgba, w, h, quality, colorSpaceName);
}

static std::pair<size_t,size_t> legacy_mat_padding(size_t shortEdge) {
    size_t side=std::max<size_t>(std::lround(shortEdge*.065),32);
    return {side,side+std::max<size_t>(std::lround(shortEdge*.055),38)};
}

static CGImageRef create_matted_cgimage(
    CGImageRef photo,
    NSString* filmCode,
    NSString* rightCaption,
    bool bits16
) {
    size_t W = CGImageGetWidth(photo);
    size_t H = CGImageGetHeight(photo);
    size_t shortEdge = std::min(W, H);
    auto [padSide,padBottom]=legacy_mat_padding(shortEdge);
    size_t padTop=padSide;
    size_t cw = W + 2 * padSide;
    size_t ch = H + padTop + padBottom;

    CGContextRef ctx = cf_create_canvas_context(cw, ch, bits16, photo);
    if (!ctx) return CGImageRetain(photo);

    cf_set_srgb_fill(ctx, 248.0 / 255.0, 247.0 / 255.0, 244.0 / 255.0, 1.0);
    CGContextFillRect(ctx, CGRectMake(0, 0, cw, ch));

    CGRect photoRect = CGRectMake(padSide, padBottom, W, H);
    cf_set_srgb_stroke(ctx, 222.0 / 255.0, 219.0 / 255.0, 213.0 / 255.0, 1.0);
    CGContextSetLineWidth(ctx, std::max<CGFloat>(1.0, shortEdge * 0.0012));
    CGContextStrokeRect(ctx, CGRectInset(photoRect, -1.0, -1.0));
    CGContextDrawImage(ctx, photoRect, photo);

    NSGraphicsContext* nsCtx = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:nsCtx];

    CGFloat fontSize = std::max<CGFloat>(shortEdge * 0.020, 14.0);
    NSDictionary* attrL = @{
        NSFontAttributeName: [NSFont systemFontOfSize:fontSize weight:NSFontWeightBold],
        NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:52/255.0 green:50/255.0 blue:47/255.0 alpha:1.0],
        NSKernAttributeName: @(fontSize * 0.12),
    };
    NSDictionary* attrR = @{
        NSFontAttributeName: [NSFont systemFontOfSize:fontSize * 0.90 weight:NSFontWeightRegular],
        NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:134/255.0 green:130/255.0 blue:123/255.0 alpha:1.0],
        NSKernAttributeName: @(fontSize * 0.06),
    };
    NSSize szL = [filmCode sizeWithAttributes:attrL];
    NSSize szR = [rightCaption sizeWithAttributes:attrR];
    CGFloat textY = (padBottom - szL.height) * 0.50;
    [filmCode drawAtPoint:NSMakePoint(padSide, textY) withAttributes:attrL];
    [rightCaption drawAtPoint:NSMakePoint(padSide + W - szR.width, textY) withAttributes:attrR];

    [NSGraphicsContext restoreGraphicsState];
    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out;
}

static NSDictionary* build_export_metadata(NSString* sourcePath, CGImageRef img, BOOL keepMetadata, BOOL stripGPS) {
    if (!keepMetadata || !sourcePath.length || !img) return nil;
    NSURL* url = [NSURL fileURLWithPath:sourcePath];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    if (!src) return nil;
    NSDictionary* rawProps = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(src, 0, nullptr));
    CFRelease(src);
    if (![rawProps isKindOfClass:[NSDictionary class]] || !rawProps.count) return nil;

    NSMutableDictionary* meta = [NSMutableDictionary dictionary];
    meta[(__bridge NSString*)kCGImagePropertyOrientation] = @1;

    NSString* ver = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ?: @"1.0.0";
    NSString* software = [NSString stringWithFormat:@"Koma %@", ver];

    NSDictionary* srcTiff = rawProps[(__bridge NSString*)kCGImagePropertyTIFFDictionary];
    NSMutableDictionary* tiff = [srcTiff isKindOfClass:[NSDictionary class]] ? [srcTiff mutableCopy] : [NSMutableDictionary dictionary];
    tiff[(__bridge NSString*)kCGImagePropertyTIFFOrientation] = @1;
    tiff[(__bridge NSString*)kCGImagePropertyTIFFSoftware] = software;
    meta[(__bridge NSString*)kCGImagePropertyTIFFDictionary] = tiff;

    NSDictionary* srcExif = rawProps[(__bridge NSString*)kCGImagePropertyExifDictionary];
    if ([srcExif isKindOfClass:[NSDictionary class]] && srcExif.count) {
        NSMutableDictionary* exif = [srcExif mutableCopy];
        exif[(__bridge NSString*)kCGImagePropertyExifPixelXDimension] = @(CGImageGetWidth(img));
        exif[(__bridge NSString*)kCGImagePropertyExifPixelYDimension] = @(CGImageGetHeight(img));
        [exif removeObjectForKey:(__bridge NSString*)kCGImagePropertyExifColorSpace];
        meta[(__bridge NSString*)kCGImagePropertyExifDictionary] = exif;
    }

    NSDictionary* srcExifAux = rawProps[(__bridge NSString*)kCGImagePropertyExifAuxDictionary];
    if ([srcExifAux isKindOfClass:[NSDictionary class]] && srcExifAux.count) {
        meta[(__bridge NSString*)kCGImagePropertyExifAuxDictionary] = [srcExifAux copy];
    }

    NSDictionary* srcIptc = rawProps[(__bridge NSString*)kCGImagePropertyIPTCDictionary];
    if ([srcIptc isKindOfClass:[NSDictionary class]] && srcIptc.count) {
        meta[(__bridge NSString*)kCGImagePropertyIPTCDictionary] = [srcIptc copy];
    }

    if (!stripGPS) {
        NSDictionary* srcGps = rawProps[(__bridge NSString*)kCGImagePropertyGPSDictionary];
        if ([srcGps isKindOfClass:[NSDictionary class]] && srcGps.count) {
            meta[(__bridge NSString*)kCGImagePropertyGPSDictionary] = [srcGps copy];
        }
    }
    return meta;
}

struct KomaSceneHdrMap {
    std::vector<float> headroom; // per-pixel scene-referred linear highlight boost [1.0 .. 3.2]
    uint32_t width = 0;
    uint32_t height = 0;
    float maxHeadroom = 2.4f;
    CFFrameInset inset{};        // normalized inner photo rect inside mounted/framed output
    bool valid() const { return width > 0 && height > 0 && headroom.size() == size_t(width) * height; }
};

// Extract a compact scene-referred linear highlight headroom map directly from pre-tonemap linear float32 RGB
// (capturing true RAW/Extended-Linear >1.0 sky, cloud, and specular radiance before SDR shoulder roll-off).
static KomaSceneHdrMap build_scene_hdr_headroom_map(const float* linRgba, uint32_t w, uint32_t h,
                                                    float totalEv, const KomaPhoto::Plane& plane) {
    KomaSceneHdrMap out;
    if (!linRgba || !w || !h) return out;
    const uint32_t dstW = plane.identity() ? w : uint32_t(plane.width);
    const uint32_t dstH = plane.identity() ? h : uint32_t(plane.height);
    constexpr uint32_t kMaxEdge = 1024;
    double scale = std::min(1.0, double(kMaxEdge) / double(std::max(dstW, dstH)));
    const uint32_t mw = std::max<uint32_t>(1, uint32_t(std::lround(dstW * scale)));
    const uint32_t mh = std::max<uint32_t>(1, uint32_t(std::lround(dstH * scale)));
    out.width = mw;
    out.height = mh;
    out.headroom.resize(size_t(mw) * mh, 1.0f);

    const float expGain = std::pow(2.0f, std::clamp(totalEv, -6.0f, 6.0f));
    float peakHeadroom = 1.0f;
    std::mutex peakMu;
    float* hrData = out.headroom.data();
    float* peakPtr = &peakHeadroom;
    std::mutex* muPtr = &peakMu;

    dispatch_apply(mh, DISPATCH_APPLY_AUTO, ^(size_t y) {
        float localPeak = 1.0f;
        const float dy = (float(y) + 0.5f) / float(mh) * float(dstH);
        for (uint32_t x = 0; x < mw; ++x) {
            const float dx = (float(x) + 0.5f) / float(mw) * float(dstW);
            float sx = dx, sy = dy;
            if (!plane.identity()) {
                auto p = plane.sample(int(std::clamp(dx, 0.f, float(dstW - 1))),
                                      int(std::clamp(dy, 0.f, float(dstH - 1))));
                sx = p.x;
                sy = p.y;
            }
            const int ix = std::clamp(int(std::lround(sx)), 0, int(w) - 1);
            const int iy = std::clamp(int(std::lround(sy)), 0, int(h) - 1);
            const float* px = linRgba + (size_t(iy) * w + ix) * 4;
            const float lum = std::max(0.0f, 0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2]) * expGain;
            float hr = 1.0f;
            if (lum > 0.80f) {
                // Smooth physical shoulder mapping real scene radiance > 0.80 into [1.0 .. 3.2x] XDR headroom
                hr = 1.0f + 2.2f * (1.0f - std::exp(-(lum - 0.80f) * 0.72f));
            }
            hrData[y * mw + x] = hr;
            if (hr > localPeak) localPeak = hr;
        }
        if (localPeak > 1.0f) {
            std::lock_guard<std::mutex> lk(*muPtr);
            if (localPeak > *peakPtr) *peakPtr = localPeak;
        }
    });
    out.maxHeadroom = std::clamp(std::max(2.4f, peakHeadroom), 2.4f, 3.2f);
    return out;
}

// Synthesize an ISO 21496-1 / Apple HDR Gain Map JPEG or HEIC from an SDR CGImage
// combined with optional true scene-referred linear RAW highlight headroom (keeping gallery mats paper-white).
static NSData* encode_hdr_gain_map_data(CGImageRef sdrCG, NSString* formatTag, double quality, NSDictionary* meta, size_t* outBits, const KomaSceneHdrMap* sceneHdr = nullptr) {
    if (!sdrCG) return nil;
    const bool isHeic = [formatTag isEqualToString:@"heic"];
    const bool isJpg = [formatTag isEqualToString:@"jpg"];
    if (!isHeic && !isJpg) return nil;

    if (@available(macOS 15.0, *)) {
        const size_t w = CGImageGetWidth(sdrCG);
        const size_t h = CGImageGetHeight(sdrCG);
        if (!w || !h) return nil;

        CGColorSpaceRef extLinP3 = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearDisplayP3);
        if (!extLinP3) return nil;
        const size_t bytesPerRow = w * 4 * sizeof(float);
        NSMutableData* hdrBuf = [NSMutableData dataWithLength:bytesPerRow * h];
        if (!hdrBuf) { CGColorSpaceRelease(extLinP3); return nil; }

        CGContextRef ctx = CGBitmapContextCreate(hdrBuf.mutableBytes, w, h, 32, bytesPerRow, extLinP3,
            kCGBitmapFloatComponents | kCGBitmapByteOrder32Host | kCGImageAlphaPremultipliedLast);
        if (!ctx) { CGColorSpaceRelease(extLinP3); return nil; }
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), sdrCG);

        float* px = static_cast<float*>(hdrBuf.mutableBytes);
        const bool hasScene = (sceneHdr && sceneHdr->valid());
        const float targetHeadroom = hasScene ? sceneHdr->maxHeadroom : 2.4f;
        const CFFrameInset ins = hasScene ? sceneHdr->inset : CFFrameInset{};
        const float uMin = std::clamp(ins.left, 0.0f, 0.45f);
        const float uMax = std::clamp(1.0f - ins.right, 0.55f, 1.0f);
        const float vMin = std::clamp(ins.top, 0.0f, 0.45f);
        const float vMax = std::clamp(1.0f - ins.bottom, 0.55f, 1.0f);
        const float uSpan = std::max(1e-4f, uMax - uMin);
        const float vSpan = std::max(1e-4f, vMax - vMin);

        dispatch_apply(h, DISPATCH_APPLY_AUTO, ^(size_t y) {
            const float v = (float(y) + 0.5f) / float(h);
            const bool insideY = (v >= vMin && v <= vMax);
            const float mv = insideY ? ((v - vMin) / vSpan) * float(hasScene ? (sceneHdr->height - 1) : 0) : 0.f;
            float* row = px + y * w * 4;
            for (size_t x = 0; x < w; ++x) {
                float r = std::max(0.0f, row[4*x + 0]);
                float g = std::max(0.0f, row[4*x + 1]);
                float b = std::max(0.0f, row[4*x + 2]);
                const float u = (float(x) + 0.5f) / float(w);
                if (insideY && u >= uMin && u <= uMax) {
                    const float lum = 0.2289745641f * r + 0.6917385218f * g + 0.0792869141f * b;
                    float boost = 1.0f;
                    if (lum > 0.70f) {
                        float t = std::clamp((lum - 0.70f) / 0.30f, 0.0f, 1.0f);
                        float knee = t * t * (3.0f - 2.0f * t);
                        boost = 1.0f + (2.4f - 1.0f) * std::pow(knee, 1.35f);
                    }
                    if (hasScene) {
                        const float mu = ((u - uMin) / uSpan) * float(sceneHdr->width - 1);
                        const uint32_t x0 = std::min<uint32_t>(uint32_t(mu), sceneHdr->width - 1);
                        const uint32_t y0 = std::min<uint32_t>(uint32_t(mv), sceneHdr->height - 1);
                        const uint32_t x1 = std::min<uint32_t>(x0 + 1, sceneHdr->width - 1);
                        const uint32_t y1 = std::min<uint32_t>(y0 + 1, sceneHdr->height - 1);
                        const float fx = mu - float(x0), fy = mv - float(y0);
                        const float s00 = sceneHdr->headroom[size_t(y0) * sceneHdr->width + x0];
                        const float s10 = sceneHdr->headroom[size_t(y0) * sceneHdr->width + x1];
                        const float s01 = sceneHdr->headroom[size_t(y1) * sceneHdr->width + x0];
                        const float s11 = sceneHdr->headroom[size_t(y1) * sceneHdr->width + x1];
                        const float sceneBoost = (s00 * (1.f - fx) + s10 * fx) * (1.f - fy) +
                                                 (s01 * (1.f - fx) + s11 * fx) * fy;
                        // Combine real scene-referred RAW >1.0 highlight gradient with optical specular knee,
                        // gated by final graded SDR luminance so darkened skies/masks stay properly suppressed.
                        if (sceneBoost > 1.005f) {
                            const float finalGate = std::clamp((lum - 0.12f) / 0.30f, 0.0f, 1.0f);
                            const float gatedScene = 1.0f + (sceneBoost - 1.0f) * finalGate;
                            boost = std::max(boost, gatedScene);
                        }
                    }
                    r *= boost;
                    g *= boost;
                    b *= boost;
                }
                row[4*x + 0] = r;
                row[4*x + 1] = g;
                row[4*x + 2] = b;
                row[4*x + 3] = 1.0f;
            }
        });

        CGImageRef hdrCG = CGBitmapContextCreateImage(ctx);
        CGContextRelease(ctx);
        if (!hdrCG) { CGColorSpaceRelease(extLinP3); return nil; }
        CIImage* hdrCI = [CIImage imageWithCGImage:hdrCG options:@{
            kCIImageContentHeadroom: @(targetHeadroom),
        }];
        CGImageRelease(hdrCG);
        CIImage* sdrCI = [CIImage imageWithCGImage:sdrCG];
        if (meta.count) {
            sdrCI = [sdrCI imageBySettingProperties:meta];
        }
        CIContext* ciCtx = [CIContext contextWithOptions:@{
            kCIContextWorkingFormat: @(kCIFormatRGBAh),
            kCIContextWorkingColorSpace: (__bridge id)extLinP3,
        }];
        CGColorSpaceRef outCS = CGImageGetColorSpace(sdrCG);
        bool releaseOutCS = false;
        if (!outCS) {
            outCS = CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
            releaseOutCS = true;
        }
        NSDictionary* repOpts = @{
            (__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality),
            kCIImageRepresentationHDRImage: hdrCI,
        };
        NSData* encoded = nil;
        if (isHeic) {
            // Use HEIFRepresentationOfImage with kCIFormatRGBA16 to emit true 10-bit HEIC
            // WITH an embedded ISO/Apple HDR Gain Map (HEIF10RepresentationOfImage drops Gain Maps).
            if (CGImageGetBitsPerComponent(sdrCG) == 16) {
                encoded = [ciCtx HEIFRepresentationOfImage:sdrCI format:kCIFormatRGBA16 colorSpace:outCS options:repOpts];
                if (encoded && outBits) *outBits = 10;
            }
            if (!encoded) {
                encoded = [ciCtx HEIFRepresentationOfImage:sdrCI format:kCIFormatRGBA8 colorSpace:outCS options:repOpts];
                if (encoded && outBits) *outBits = 8;
            }
        } else {
            encoded = [ciCtx JPEGRepresentationOfImage:sdrCI colorSpace:outCS options:repOpts];
            if (encoded && outBits) *outBits = 8;
        }
        if (releaseOutCS && outCS) CGColorSpaceRelease(outCS);
        CGColorSpaceRelease(extLinP3);
        return encoded;
    }
    return nil;
}

static bool save_cgimage_to_url(CGImageRef img, NSURL* url, NSString* formatTag, NSURL* __strong* saved = nullptr, ExportDestination* expected=nullptr, double quality=.95, NSString* sourcePath = nil, BOOL keepMetadata = YES, BOOL stripGPS = YES, BOOL hdrGainMap = NO, const KomaSceneHdrMap* sceneHdr = nullptr) {
    CFStringRef uti = (__bridge CFStringRef)UTTypePNG.identifier;
    NSMutableDictionary* opts = [NSMutableDictionary dictionary];
    const bool isHeic = [formatTag isEqualToString:@"heic"];
    if ([formatTag isEqualToString:@"jpg"]) {
        uti = (__bridge CFStringRef)UTTypeJPEG.identifier;
        opts[(__bridge NSString*)kCGImageDestinationLossyCompressionQuality] = @(quality);
    } else if (isHeic) {
        uti = (__bridge CFStringRef)UTTypeHEIC.identifier;
        opts[(__bridge NSString*)kCGImageDestinationLossyCompressionQuality] = @(quality);
    } else if ([formatTag isEqualToString:@"tiff16"]) {
        uti = (__bridge CFStringRef)UTTypeTIFF.identifier;
    }
    NSDictionary* meta = build_export_metadata(sourcePath, img, keepMetadata, stripGPS);
    if (meta) {
        [opts addEntriesFromDictionary:meta];
    }
    NSURL* dir=url.URLByDeletingLastPathComponent;
    ExportDestination local(dir);
    auto& output=expected ? *expected : local;
    if (saved) *saved=nil;
    if (!output.available(dir)) return false;
    int folder=open(dir.fileSystemRepresentation,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if (folder<0) { output.error=errno; return false; }
    struct stat now{};
    if (fstat(folder,&now)!=0 || !output.matches(now)) {
        close(folder); output.error=ESTALE; return false;
    }
    auto writeRawData = [&](NSData* blob, int& outErr) -> NSString* {
        if (!blob.length) { outErr = EIO; return nil; }
        NSString* tmp=[@".koma-" stringByAppendingString:NSUUID.UUID.UUIDString];
        int fd=openat(folder,tmp.fileSystemRepresentation,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
        if (fd<0) { outErr=errno; return nil; }
        ExportWriter sink{fd};
        ExportWriter::writeBytes(&sink, blob.bytes, blob.length);
        if (!sink.error && fsync(fd)!=0) sink.error=errno;
        if (close(fd)!=0 && !sink.error) sink.error=errno;
        outErr=sink.error;
        if (outErr) {
            unlinkat(folder,tmp.fileSystemRepresentation,0);
            return nil;
        }
        return tmp;
    };
    auto writeOnce = [&](CGImageRef candidate, int& outErr) -> NSString* {
        NSString* tmp=[@".koma-" stringByAppendingString:NSUUID.UUID.UUIDString];
        int fd=openat(folder,tmp.fileSystemRepresentation,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
        if (fd<0) { outErr=errno; return nil; }
        ExportWriter sink{fd};
        CGDataConsumerCallbacks callbacks{ExportWriter::writeBytes,nullptr};
        auto consumer=CGDataConsumerCreate(&sink,&callbacks);
        auto dst=consumer ? CGImageDestinationCreateWithDataConsumer(consumer,uti,1,nullptr) : nullptr;
        bool complete=false;
        if (dst) {
            CGImageDestinationAddImage(dst,candidate,(__bridge CFDictionaryRef)opts);
            complete=CGImageDestinationFinalize(dst);
            CFRelease(dst);
        }
        if (consumer) CGDataConsumerRelease(consumer);
        if (!sink.error && fsync(fd)!=0) sink.error=errno;
        if (close(fd)!=0 && !sink.error) sink.error=errno;
        outErr=sink.error;
        if (!complete && !outErr) outErr=EIO;
        if (!complete || outErr) {
            unlinkat(folder,tmp.fileSystemRepresentation,0);
            return nil;
        }
        return tmp;
    };

    int writeErr = 0;
    size_t encodedBits = isHeic ? (CGImageGetBitsPerComponent(img) == 16 ? 10 : 8) : CGImageGetBitsPerComponent(img);
    NSString* tmp = nil;
    if (hdrGainMap && (isHeic || [formatTag isEqualToString:@"jpg"])) {
        size_t hdrBits = encodedBits;
        NSData* hdrBlob = encode_hdr_gain_map_data(img, formatTag, quality, meta, &hdrBits, sceneHdr);
        if (hdrBlob.length) {
            tmp = writeRawData(hdrBlob, writeErr);
            if (tmp) encodedBits = hdrBits;
        }
    }
    if (!tmp) {
        writeErr = 0;
        tmp = writeOnce(img, writeErr);
    }
    // Graceful fallback to 8-bit HEIC if 10-bit HEVC encoding is unavailable on a given GPU/VM.
    if (!tmp && isHeic && CGImageGetBitsPerComponent(img) == 16) {
        size_t w = CGImageGetWidth(img), h = CGImageGetHeight(img);
        CGColorSpaceRef cs = CGImageGetColorSpace(img);
        CGContextRef ctx8 = CGBitmapContextCreate(nullptr, w, h, 8, w * 4, cs,
                                                  kCGBitmapByteOrderDefault | kCGImageAlphaNoneSkipLast);
        if (ctx8) {
            CGContextDrawImage(ctx8, CGRectMake(0, 0, w, h), img);
            CGImageRef img8 = CGBitmapContextCreateImage(ctx8);
            CGContextRelease(ctx8);
            if (img8) {
                writeErr = 0;
                tmp = writeOnce(img8, writeErr);
                if (tmp) encodedBits = 8;
                CGImageRelease(img8);
            }
        }
    }
    output.error = writeErr;
    NSURL* actual = (tmp && output.available(dir)) ? publish_export(folder,tmp,url,output.error) : nil;
    if (actual) {
        output.width=CGImageGetWidth(img);
        output.height=CGImageGetHeight(img);
        output.bitsPerChannel=encodedBits;
    }
    if (!actual && tmp) unlinkat(folder,tmp.fileSystemRepresentation,0);
    close(folder);
    if (saved) *saved=actual;
    return actual!=nil;
}

// Evict least-recently-used RAW preview cache files when total disk usage exceeds cap (default 2 GiB).
static void prune_raw_preview_cache(NSString* dir, uint64_t maxBytes = 2ULL * 1024ULL * 1024ULL * 1024ULL) {
    if (!dir.length) return;
    static std::atomic<bool> pruning{false};
    bool expected = false;
    if (!pruning.compare_exchange_strong(expected, true)) return;
    struct Guard { std::atomic<bool>& f; ~Guard() { f.store(false); } } guard{pruning};
    NSFileManager* fm = NSFileManager.defaultManager;
    NSURL* dirURL = [NSURL fileURLWithPath:dir isDirectory:YES];
    NSArray<NSURL*>* files = [fm contentsOfDirectoryAtURL:dirURL
                               includingPropertiesForKeys:@[NSURLFileSizeKey, NSURLContentModificationDateKey]
                                                  options:NSDirectoryEnumerationSkipsHiddenFiles
                                                    error:nil];
    if (!files.count) return;
    struct CacheFile { NSURL* url; uint64_t size; NSTimeInterval mtime; };
    std::vector<CacheFile> entries;
    uint64_t total = 0;
    entries.reserve(files.count);
    for (NSURL* u in files) {
        if (![u.pathExtension isEqualToString:@"cfprev"]) continue;
        NSNumber* sz = nil; NSDate* dt = nil;
        [u getResourceValue:&sz forKey:NSURLFileSizeKey error:nil];
        [u getResourceValue:&dt forKey:NSURLContentModificationDateKey error:nil];
        uint64_t b = sz ? sz.unsignedLongLongValue : 0;
        total += b;
        entries.push_back({u, b, dt ? dt.timeIntervalSince1970 : 0.0});
    }
    if (total <= maxBytes) return;
    std::sort(entries.begin(), entries.end(), [](const CacheFile& a, const CacheFile& b) {
        return a.mtime < b.mtime;
    });
    const uint64_t target = (maxBytes * 3ULL) / 4ULL;
    for (const auto& e : entries) {
        if (total <= target) break;
        if ([fm removeItemAtURL:e.url error:nil]) {
            total = (total > e.size) ? (total - e.size) : 0;
        }
    }
}

// A cache hit must match the same source size and modification time.
static int raw_preview(NSString* path, NSString* cache, bool readOnly,
                       float** pixels, uint32_t* width, uint32_t* height) {
    auto fm = NSFileManager.defaultManager;
    NSDictionary* attrs = [fm attributesOfItemAtPath:path error:nil];
    if (!attrs) return -1;
    struct Header {
        uint64_t size;
        double modified;
        uint32_t w, h;
    } info{attrs.fileSize,attrs.fileModificationDate.timeIntervalSince1970,0,0};
    if (readOnly) {
        if (!cache.length) return -1;
        NSData* file = [NSData dataWithContentsOfFile:cache options:NSDataReadingMappedIfSafe error:nil];
        if (file.length<sizeof info) return -1;
        Header saved{};
        [file getBytes:&saved length:sizeof saved];
        if (saved.size!=info.size || saved.modified!=info.modified ||
            !saved.w || !saved.h || saved.w>1600 || saved.h>1600) return -1;
        size_t bytes = saved.w*saved.h*4*sizeof(float);
        if (file.length!=sizeof saved+bytes) return -1;
        auto* buf = static_cast<float*>(malloc(bytes));
        if (!buf) return -1;
        memcpy(buf,static_cast<const char*>(file.bytes)+sizeof saved,bytes);
        // Touch mtime on cache hit so disk eviction behaves as true LRU.
        utimes(cache.fileSystemRepresentation, nullptr);
        *pixels=buf; *width=saved.w; *height=saved.h;
        return 0;
    }
    if (koma_raw(path,1600,pixels,width,height)) return -1;
    if (cache.length) {
        info.w=*width; info.h=*height;
        NSString* dir = cache.stringByDeletingLastPathComponent;
        [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        NSMutableData* data=[NSMutableData dataWithBytes:&info length:sizeof info];
        [data appendBytes:*pixels length:info.w*info.h*4*sizeof(float)];
        if ([data writeToFile:cache atomically:YES]) {
            static std::atomic<uint32_t> writeCounter{0};
            if ((writeCounter.fetch_add(1) & 15u) == 0u) {
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_BACKGROUND, 0), ^{
                    prune_raw_preview_cache(dir);
                });
            }
        }
    }
    return 0;
}

