#import "KomaCatalog.hpp"
#import "KomaPresets.hpp"
#import "KomaSelection.hpp"
#include <fcntl.h>
#import "KomaExport.hpp"
#import "KomaRaw.hpp"
#import "KomaEditorIPC.hpp"
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#import <CoreImage/CoreImage.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "KomaOutput.hpp"
#import "KomaReferenceMatch.hpp"
#import "KomaExternalCatalog.hpp"

#include "chromafilm_metal.h"
#import "CFLibraryStore.hpp"
#import "CFFilmFrame.hpp"
#ifdef KOMA_USE_METAL_CANVAS
#import "KomaMetalCanvas.h"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <future>
#include <list>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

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
                                        CFSoftProofMode softProof = CF_SOFT_PROOF_NONE) {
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

static bool save_cgimage_to_url(CGImageRef img, NSURL* url, NSString* formatTag, NSURL* __strong* saved = nullptr, ExportDestination* expected=nullptr, double quality=.95, NSString* sourcePath = nil, BOOL keepMetadata = YES, BOOL stripGPS = YES) {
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
    if (NSDictionary* meta = build_export_metadata(sourcePath, img, keepMetadata, stripGPS)) {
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
    NSString* tmp = writeOnce(img, writeErr);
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
        *pixels=buf; *width=saved.w; *height=saved.h;
        return 0;
    }
    if (koma_raw(path,1600,pixels,width,height)) return -1;
    if (cache.length) {
        info.w=*width; info.h=*height;
        [fm createDirectoryAtPath:cache.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
        NSMutableData* data=[NSMutableData dataWithBytes:&info length:sizeof info];
        [data appendBytes:*pixels length:info.w*info.h*4*sizeof(float)];
        [data writeToFile:cache atomically:YES];
    }
    return 0;
}

// Drag-and-Drop Enabled WKWebView Subclass (Supports Multi-File & Folders!)
// ---------------------------------------------------------------------------

@protocol CFDropDelegate <NSObject>
- (void)handleDroppedFileURLs:(NSArray<NSURL*>*)urls;
- (void)handleDragHover:(BOOL)hovering;
@end

@interface CFDropWebView : WKWebView
@property (nonatomic, weak) id<CFDropDelegate> dropDelegate;
@end

@implementation CFDropWebView

- (instancetype)initWithFrame:(NSRect)frame configuration:(WKWebViewConfiguration*)configuration {
    self = [super initWithFrame:frame configuration:configuration];
    if (self) {
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    }
    return self;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    [self.dropDelegate handleDragHover:YES];
    return NSDragOperationCopy;
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
    [self.dropDelegate handleDragHover:NO];
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    [self.dropDelegate handleDragHover:NO];
    NSPasteboard* pb = [sender draggingPasteboard];
    NSArray<NSURL*>* urls = [pb readObjectsForClasses:@[[NSURL class]]
                                              options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    if (urls.count > 0) {
        [self.dropDelegate handleDroppedFileURLs:urls];
        return YES;
    }
    return NO;
}

@end

// ---------------------------------------------------------------------------
// Main macOS Application Delegate, Library Store & Metal Darkroom Controller
// ---------------------------------------------------------------------------

struct DecodedPreviewEntry {
    std::string photoId;
    std::string path;
    uint64_t size=0;
    double mtime=0;
    bool matches(NSString* file) const {
        NSDictionary* attrs=[NSFileManager.defaultManager attributesOfItemAtPath:file error:nil];
        return attrs && path==file.UTF8String && size==attrs.fileSize && mtime==attrs.fileModificationDate.timeIntervalSince1970;
    }
    std::vector<float> linearRgba;
    uint32_t width = 0;
    uint32_t height = 0;
    int isRaw = 0;
    float autoEv = 0.0f;
    float legacyAutoEv = 0.0f;
    float highlightTrim = 0.0f;
    float jpegStrength = 0.0f;
    float meteredEv(bool legacy) const { return legacy ? legacyAutoEv : autoEv; }
    NSData* origJpeg = nil;
    NSData* wideOrigJpeg = nil;
    NSData* legacyOrigJpeg = nil;
    std::mutex compareMutex;
    NSDictionary* compareSettings=nil;
    NSData* compareJpeg=nil;
    bool compareLegacy=false;
    bool compareWide=false;
    NSData* original(bool legacy,NSDictionary* corrections=nil,bool wideGamut=false) {
        if (legacy) wideGamut=false;
        NSData* base=legacy ? legacyOrigJpeg : (wideGamut && wideOrigJpeg ? wideOrigJpeg : origJpeg);
        if (!corrections.count) return base;
        std::lock_guard<std::mutex> lock(compareMutex);
        NSMutableDictionary* geometry=[corrections mutableCopy];
        [geometry removeObjectsForKeys:@[@"spots",@"caRed",@"caBlue"]];
        if (compareLegacy==legacy && compareWide==wideGamut && [compareSettings isEqual:geometry] && compareJpeg) return compareJpeg;
        KomaPhoto::Plane plane(width,height,geometry);
        if (plane.identity()) return base;
        compareLegacy=legacy;
        compareWide=wideGamut;
        compareSettings=geometry;
        compareJpeg=encode_linear_preview_to_srgb_jpeg(linearRgba.data(),width,height,isRaw,meteredEv(legacy),.88f,&plane,wideGamut);
        return compareJpeg;
    }
};

// Crop mode (64) exposes the entire corrected plane for its handles. It
// never changes the saved crop, filmstrip thumbnail or exported image.
static NSData* finish_preview(DecodedPreviewEntry& entry,bool legacy,const CFFilmFrameOptions& frame,
                              const float* pixels,CFHistogramData& hist,CFFrameInset& inset,
                              NSData* __strong* original,bool cropMode=false,bool wideGamut=false) {
    CFFilmFrameOptions visible=frame;
    if (cropMode) {
        NSMutableDictionary* c=[frame.corrections mutableCopy];
        [c removeObjectsForKeys:@[@"crop",@"aspect"]];
        visible=CFFilmFrameOptions{};
        visible.corrections=c;
    }
    KomaPhoto::Plane plane(entry.width,entry.height,visible.corrections);
    std::unique_ptr<float,decltype(&free)> mapped(nullptr,&free);
    if (!plane.identity()) {
        mapped.reset(KomaPhoto::project(pixels,plane));
        if (!mapped) return nil;
        pixels=mapped.get();
        KomaPhoto::histogram(pixels,plane.width,plane.height,hist);
    }
    if (original) *original=entry.original(legacy,visible.corrections,wideGamut);
    return encode_float_srgb_framed_to_jpeg(pixels,plane.width,plane.height,visible,.91f,&inset,
                                            wideGamut ? kCGColorSpaceDisplayP3 : kCGColorSpaceSRGB);
}

struct RenderedFrameEntry {
    std::string cacheKey;
    NSData* frameJpeg = nil;
    NSDictionary* histogram = nil;
    CFFrameInset inset{};
};

@interface ChromaFilmAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate, WKScriptMessageHandler, WKURLSchemeHandler, CFDropDelegate>
@property (nonatomic, strong) dispatch_source_t editorListener;
@property (nonatomic, strong) NSUUID* editorSession;
@property (nonatomic, strong) NSMenuItem* editorMenu;
@property (nonatomic, strong) NSWindow* window;
@property (nonatomic, strong) CFDropWebView* webView;
@property (nonatomic) CFSoftProofMode softProofMode;
#ifdef KOMA_USE_METAL_CANVAS
@property (nonatomic, strong) KomaMetalCanvasView* metalCanvas;
#endif
@property (nonatomic, strong) CFLibraryStore* library;
@property (nonatomic, copy) NSString* catalogRoot;
@property (nonatomic, copy) NSString* catalogKey;
@property (nonatomic, strong) NSString* resourceRoot;
@property (nonatomic, strong) NSString* webRoot;
@property (nonatomic, strong) NSString* cacheRoot;
@property (nonatomic, strong) NSString* currentPhotoId;
@property (nonatomic, strong) NSString* currentPhotoPath;
@property (nonatomic, strong) NSArray<NSURL*>* pendingOpenURLs;
@property (nonatomic, copy) NSString* pendingSnapshotCommand;
@property (nonatomic, strong) NSDictionary* lastLibraryFilter;
@end

@interface ChromaFilmAppDelegate (Agent)
- (void)setEditorControl:(BOOL)enabled;
- (BOOL)editorControlGranted;
- (BOOL)rememberEditorControl:(BOOL)enabled;
- (void)menuEditorControl:(id)sender;
- (int)runAgent:(NSArray<NSString*>*)args;
@end

static ChromaFilmAppDelegate* activeController;

@implementation ChromaFilmAppDelegate {
    CFEngineRef _engine;
    dispatch_queue_t _gpuQueue;
    dispatch_queue_t _decodeQueue;
    dispatch_queue_t _selectionQueue;
    std::atomic<uint64_t> _selectionTicket;
    dispatch_source_t _memoryEvents;
    std::atomic<unsigned long> _pressure;
    dispatch_semaphore_t _decodeSem;
    dispatch_queue_t _libQueue;
    dispatch_queue_t _thumbQueue;

    // Active preview photo buffers (zero-copy shared_ptr from LRU cache!)
    std::shared_ptr<DecodedPreviewEntry> _activePreview;
    uint32_t _prevW;
    uint32_t _prevH;
    int _isRaw;
    int _renderVersion;
    bool _jpegDisabled;
    std::atomic<int> _softProofAtomic;
    std::atomic<bool> _directForImport;
#ifdef KOMA_USE_METAL_CANVAS
    id<MTLTexture> _canvasDisplayTex[2];   // gpuQueue ping-pong double buffer
    uint32_t _canvasDisplayIdx;            // gpuQueue only
    std::string _canvasComparePhotoId;     // gpuQueue only
    std::string _canvasCompareGeomKey;     // gpuQueue only
    std::string _canvasDisplayPhotoId;     // main queue only
    bool _snapshotMode;
    bool _metalCanvasEligible;             // main queue only
    bool _metalCanvasVisibleJS;            // main queue only
    NSRect _metalCanvasRect;               // main queue only (WebView top-left coords)
#endif
    std::string _loadedRecipeId;
    std::string _gpuNegativePhotoId;
    std::string _gpuDarkroomPhotoId;
    std::string _activeRecipeId;
    KomaDevelopOptions _lastDevOpt;
    CFDarkroomOptions _lastDarkOpt;
    KomaGradeOptions _lastGrading;
    CFFilmFrameOptions _lastFrameOpt;
    NSString* _currentCapturedAt;
    NSDictionary* _currentMetadata;
    CGSize _currentSourceSize; // main queue, for the export accessory
    NSDictionary* _currentSourceMetadata;

    // Fast In-Memory LRU Caches (turns photo switching from 1-4s -> < 10 ms!)
    std::mutex _cacheMutex;
    std::list<std::shared_ptr<DecodedPreviewEntry>> _previewLRU;     // up to 6 previews
    std::list<RenderedFrameEntry> _frameLRU;                         // up to 32 frames (~10 MB max)
    std::unordered_map<std::string, std::shared_future<std::shared_ptr<DecodedPreviewEntry>>> _inflightDecodes;

    // Thread-safe encoded image buffers served via chromafilm:// scheme
    std::mutex _imgMutex;
    NSData* _origJpeg;
    NSData* _frameJpeg;
    NSData* _variantCompareJpeg;
    bool _variantCompareActive; // gpuQueue only
    uint64_t _originalVersion; // guarded by _imgMutex
    std::atomic<uint64_t> _frameSeq;
    std::atomic<uint64_t> _latestLoadTicket;
    std::atomic<uint64_t> _latestDevTicket;
    std::atomic<uint64_t> _latestDarkTicket;
    std::atomic<uint64_t> _latestGradeTicket;
    std::atomic<uint64_t> _latestFrameTicket;
    bool _singleActive, _switching, _migrating, _backingUp;
    std::atomic<bool> _saveFailed;
    NSMutableDictionary<NSString*,NSString*>* _pendingWrites; // confined to _libQueue
    bool _batchActive; // main queue only
    std::atomic<bool> _batchCancelRequested;

    // Track stopped async URL scheme tasks safely
    std::mutex _taskMutex;
    std::set<uintptr_t> _stoppedTasks;
}

- (instancetype)init {
    self = [super init];
    if (self) {
        _engine = nullptr;
        _gpuQueue    = dispatch_queue_create("com.chromafilm.metal.gpu", DISPATCH_QUEUE_SERIAL);
        _selectionQueue=dispatch_queue_create("dev.koma.selection",DISPATCH_QUEUE_SERIAL);
        _selectionTicket=0;
        _directForImport=false;
        _decodeQueue = dispatch_queue_create("com.chromafilm.preview.decode", DISPATCH_QUEUE_CONCURRENT);
        long decodeSlots = std::clamp<long>(static_cast<long>(NSProcessInfo.processInfo.activeProcessorCount / 2), 2, 4);
        _decodeSem   = dispatch_semaphore_create(decodeSlots);
        _pressure=0;
        _memoryEvents=dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE,0,
            DISPATCH_MEMORYPRESSURE_NORMAL|DISPATCH_MEMORYPRESSURE_WARN|DISPATCH_MEMORYPRESSURE_CRITICAL,
            dispatch_get_global_queue(QOS_CLASS_UTILITY,0));
        if (_memoryEvents) {
            __weak ChromaFilmAppDelegate* weakSelf=self;
            dispatch_source_set_event_handler(_memoryEvents,^{
                ChromaFilmAppDelegate* owner=weakSelf;
                if (owner) [owner handleMemoryPressure:dispatch_source_get_data(owner->_memoryEvents)];
            });
            dispatch_resume(_memoryEvents);
        }
        _libQueue    = dispatch_queue_create("com.chromafilm.library.db", DISPATCH_QUEUE_SERIAL);
        _thumbQueue  = dispatch_queue_create("com.chromafilm.library.thumbs", DISPATCH_QUEUE_CONCURRENT);
        _prevW = _prevH = 0;
        _isRaw = 0;
        _renderVersion = CF_RENDER_VERSION;
        _softProofAtomic.store(CF_SOFT_PROOF_NONE);
#ifdef KOMA_USE_METAL_CANVAS
        _snapshotMode = false;
        _metalCanvasEligible = false;
        _metalCanvasVisibleJS = false;
        _metalCanvasRect = NSZeroRect;
#endif
        _activeRecipeId = "portra400_documentary";
        std::memset(&_lastDevOpt, 0, sizeof(_lastDevOpt));
        _lastDevOpt.format_width_mm = 36.0f;
        _lastDevOpt.crop_fraction = 1.0f;
        _lastDevOpt.enable_grain = 1;
        _lastDevOpt.seed = 202;
        std::memset(&_lastDarkOpt, 0, sizeof(_lastDarkOpt));
        cf_grading_init_default(&_lastGrading);
        _lastFrameOpt = CFFilmFrameOptions{};
        _currentCapturedAt = @"";
        _saveFailed.store(false);
        _pendingWrites=[NSMutableDictionary dictionary];
        _frameSeq.store(0);
        _latestLoadTicket.store(0);
        _latestDevTicket.store(0);
        _latestDarkTicket.store(0);
        _latestGradeTicket.store(0);
        _latestFrameTicket.store(0);
        _batchCancelRequested.store(false);
        self.lastLibraryFilter = @{@"scope": @"all", @"sortBy": @"imported"};
    }
    return self;
}

- (CFSoftProofMode)softProofMode {
    return static_cast<CFSoftProofMode>(_softProofAtomic.load());
}

- (void)setSoftProofMode:(CFSoftProofMode)mode {
    _softProofAtomic.store(static_cast<int>(mode));
}

#ifdef KOMA_USE_METAL_CANVAS
- (void)applyMetalCanvasPresentation {
    if (!self.metalCanvas || !self.window) return;
    const bool show = (!_snapshotMode &&
                       _metalCanvasEligible &&
                       _metalCanvasRect.size.width > 16.0 &&
                       _metalCanvasRect.size.height > 16.0 &&
                       self.metalCanvas.displayTexture != nil &&
                       self.currentPhotoId.length > 0 &&
                       _canvasDisplayPhotoId == self.currentPhotoId.UTF8String);
    if (show) {
        CGFloat ch = self.window.contentView.bounds.size.height;
        NSRect targetFrame = NSMakeRect(std::round(_metalCanvasRect.origin.x),
                                        std::round(ch - _metalCanvasRect.origin.y - _metalCanvasRect.size.height),
                                        std::round(_metalCanvasRect.size.width),
                                        std::round(_metalCanvasRect.size.height));
        if (!NSEqualRects(self.metalCanvas.frame, targetFrame)) {
            self.metalCanvas.frame = targetFrame;
        }
        self.metalCanvas.hidden = NO;
        [self.metalCanvas renderNow];
    } else {
        self.metalCanvas.hidden = YES;
    }
    if (_metalCanvasVisibleJS != show) {
        _metalCanvasVisibleJS = show;
        [self callJS:@"onMetalCanvasState" withDict:@{@"active": @(show)}];
    }
}

// GPU queue only: copies the current display output into a ping-pong double-buffered
// private RGBA16Float ExtendedLinearDisplayP3 GPU texture for tear-free presentation.
// When geometric corrections (crop/rotate/straighten/perspective/distortion) are active,
// projects the ExtendedLinearDisplayP3 float32 frame so native 16-bit P3 rendering stays active!
- (void)updateMetalCanvasTextureUseGraded:(int)useGraded photoId:(const std::string&)pid {
    if (_snapshotMode || !self.metalCanvas || !_engine || _prevW == 0 || _prevH == 0 || pid.empty()) return;
    id<MTLDevice> dev = (__bridge id<MTLDevice>)cf_engine_metal_device(_engine);
    if (!dev) return;

    const CFSoftProofMode proof = (_renderVersion >= 8) ? self.softProofMode : CF_SOFT_PROOF_NONE;
    KomaPhoto::Plane plane(_prevW, _prevH, _lastFrameOpt.corrections);
    const bool identityPlane = plane.identity();

    id<MTLTexture> tex = nil;
    std::shared_ptr<float> projDisplay;
    uint32_t dispW = _prevW, dispH = _prevH;

    if (identityPlane) {
        const uint32_t slot = (_canvasDisplayIdx ^ 1u);
        if (!_canvasDisplayTex[slot] ||
            _canvasDisplayTex[slot].width != _prevW ||
            _canvasDisplayTex[slot].height != _prevH) {
            MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                          width:_prevW
                                                                                         height:_prevH
                                                                                      mipmapped:NO];
            td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            td.storageMode = MTLStorageModePrivate;
            _canvasDisplayTex[slot] = [dev newTextureWithDescriptor:td];
            if (!_canvasDisplayTex[slot]) return;
        }
        if (cf_engine_copy_output_texture(_engine, useGraded, CF_COLOR_SPACE_EXTENDED_LINEAR_P3, proof,
                                          (__bridge void*)_canvasDisplayTex[slot], nullptr) != 0) {
            return;
        }
        _canvasDisplayIdx = slot;
        tex = _canvasDisplayTex[slot];
    } else {
        std::vector<float> rawDisplay(static_cast<size_t>(_prevW) * _prevH * 4);
        if (cf_engine_output_transform(_engine, useGraded, CF_COLOR_SPACE_EXTENDED_LINEAR_P3, proof,
                                       rawDisplay.data(), nullptr) != 0) {
            return;
        }
        float* mapped = KomaPhoto::project_extended(rawDisplay.data(), plane);
        if (!mapped) return;
        projDisplay = std::shared_ptr<float>(mapped, free);
        dispW = static_cast<uint32_t>(plane.width);
        dispH = static_cast<uint32_t>(plane.height);
    }

    char gbuf[256];
    std::snprintf(gbuf, sizeof(gbuf), "%d:%d:%d:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f",
                  plane.width, plane.height, plane.turns, plane.left, plane.top, plane.wide, plane.high,
                  plane.scale, plane.co, plane.si, plane.kx, plane.ky, plane.lens);
    std::string geomKey(gbuf);

    std::shared_ptr<float> compareBuf;
    uint32_t cmpW = dispW, cmpH = dispH;
    if (!_variantCompareActive &&
        (_canvasComparePhotoId != pid || _canvasCompareGeomKey != geomKey) &&
        _activePreview && !_activePreview->linearRgba.empty()) {
        _canvasComparePhotoId = pid;
        _canvasCompareGeomKey = geomKey;
        size_t n = static_cast<size_t>(_prevW) * _prevH;
        std::vector<float> rawCompare(n * 4);
        const float* lin = _activePreview->linearRgba.data();
        const int isRaw = _activePreview->isRaw;
        const float gain = isRaw ? std::exp2(std::clamp(_activePreview->meteredEv(_renderVersion == 1) * 0.65f, 0.0f, 1.6f)) : 1.0f;
        float* dst = rawCompare.data();
        for (size_t i = 0; i < n; ++i) {
            float pr = 0.0f, pg = 0.0f, pb = 0.0f;
            extended_srgb_to_linear_p3_fit(lin[i * 4 + 0], lin[i * 4 + 1], lin[i * 4 + 2],
                                           isRaw, gain, pr, pg, pb);
            dst[i * 4 + 0] = pr;
            dst[i * 4 + 1] = pg;
            dst[i * 4 + 2] = pb;
            dst[i * 4 + 3] = 1.0f;
        }
        if (identityPlane) {
            float* copy = static_cast<float*>(malloc(rawCompare.size() * sizeof(float)));
            if (copy) {
                memcpy(copy, rawCompare.data(), rawCompare.size() * sizeof(float));
                compareBuf = std::shared_ptr<float>(copy, free);
            }
        } else {
            float* mappedCmp = KomaPhoto::project_extended(rawCompare.data(), plane);
            if (mappedCmp) {
                compareBuf = std::shared_ptr<float>(mappedCmp, free);
            }
        }
    }

    std::string pidCopy = pid;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!self.metalCanvas) return;
        self.metalCanvas.inputColorSpace = KomaCanvasInputExtendedLinearP3;
        self.metalCanvas.inputIsLinear = YES;
        if (tex) {
            self.metalCanvas.displayTexture = tex;
        } else if (projDisplay) {
            [self.metalCanvas uploadRGBAFloat32Buffer:projDisplay.get() width:dispW height:dispH isCompare:NO];
        }
        if (compareBuf) {
            [self.metalCanvas uploadRGBAFloat32Buffer:compareBuf.get() width:cmpW height:cmpH isCompare:YES];
        }
        self->_canvasDisplayPhotoId = pidCopy;
        [self applyMetalCanvasPresentation];
    });
}
#endif

- (void)handleMemoryPressure:(unsigned long)event {
    bool low=(event & (DISPATCH_MEMORYPRESSURE_WARN|DISPATCH_MEMORYPRESSURE_CRITICAL))!=0;
    _pressure=low ? event : 0;
    if (!low) return;
    std::lock_guard<std::mutex> lock(_cacheMutex);
    _previewLRU.clear();
    _frameLRU.clear();
}

- (void)resolvePaths {
    self.resourceRoot = NSBundle.mainBundle.resourcePath;
    self.webRoot = [self.resourceRoot stringByAppendingPathComponent:@"web"];
}

- (void)initializeEngine:(char*)err capacity:(size_t)capacity {
    NSString* shaderPath = [self.resourceRoot stringByAppendingPathComponent:@"shaders/chromafilm_kernels.metal"];
    NSString* recipesDir = [self.resourceRoot stringByAppendingPathComponent:@"recipes/v1"];
    _engine = cf_engine_create(shaderPath.UTF8String, recipesDir.UTF8String, err, capacity);
}

- (void)evalJS:(NSString*)js {
    dispatch_async(dispatch_get_main_queue(), ^{
        [self.webView evaluateJavaScript:js completionHandler:nil];
    });
}

- (void)callJS:(NSString*)fnName withDict:(NSDictionary*)dict {
    if (!dict) dict = @{};
    NSError* jerr = nil;
    NSData* json = [NSJSONSerialization dataWithJSONObject:dict options:0 error:&jerr];
    if (!json || jerr) return;
    NSString* jsonStr = [[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding];
    NSString* js = [NSString stringWithFormat:@"window.ChromaNative && window.ChromaNative.%@(%@);", fnName, jsonStr];
    [self evalJS:js];
}

- (NSString*)activeLanguage {
    const char* env = getenv("KOMA_LANG");
    if (env && *env) return strncasecmp(env, "en", 2) == 0 ? @"en" : @"zh";
    NSString* saved = [NSUserDefaults.standardUserDefaults stringForKey:@"koma.lang"];
    return [saved isEqualToString:@"en"] ? @"en" : @"zh";
}

- (void)applyLanguage:(NSString*)lang notifyWeb:(BOOL)notifyWeb {
    NSString* normalized = [lang isEqualToString:@"en"] ? @"en" : @"zh";
    if (!getenv("CHROMAFILM_SNAPSHOT_OUT") && !getenv("KOMA_LANG")) {
        [NSUserDefaults.standardUserDefaults setObject:normalized forKey:@"koma.lang"];
    }
    [self buildMainMenu];
    if (self.editorMenu) {
        self.editorMenu.state = self.editorListener ? NSControlStateValueOn :
            ([self editorControlGranted] ? NSControlStateValueMixed : NSControlStateValueOff);
    }
    if (notifyWeb) {
        [self callJS:@"onLanguageChanged" withDict:@{@"lang": normalized}];
    }
}

- (void)menuSetLanguageZh:(id)sender { [self applyLanguage:@"zh" notifyWeb:YES]; }
- (void)menuSetLanguageEn:(id)sender { [self applyLanguage:@"en" notifyWeb:YES]; }

- (void)buildMainMenu {
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    NSMenu* mainMenu = [NSMenu new];

    NSMenuItem* appItem = [NSMenuItem new];
    [mainMenu addItem:appItem];
    NSMenu* appMenu = [[NSMenu alloc] initWithTitle:@"Koma"];
    [appMenu addItemWithTitle:(en ? @"About Koma" : @"关于 Koma") action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [appMenu addItem:NSMenuItem.separatorItem];
    [appMenu addItemWithTitle:(en ? @"Quit Koma" : @"退出 Koma") action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = appMenu;

    NSMenuItem* fileItem = [NSMenuItem new];
    [mainMenu addItem:fileItem];
    NSMenu* fileMenu = [[NSMenu alloc] initWithTitle:(en ? @"File" : @"文件")];
    NSMenuItem* importItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Import Photos or Folders…" : @"批量导入照片或文件夹…") action:@selector(menuImportFiles:) keyEquivalent:@"i"];
    importItem.target = self;
    [fileMenu addItem:importItem];
    NSMenuItem* openItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Open Photo…" : @"打开照片…") action:@selector(menuImportFiles:) keyEquivalent:@"o"];
    openItem.target = self;
    [fileMenu addItem:openItem];
    [fileMenu addItemWithTitle:(en ? @"Import Legacy Catalog…" : @"从旧图库创建副本…") action:@selector(menuMigrate:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Mount Lightroom / Capture One Catalog…" : @"挂载 Lightroom / Capture One 目录…") action:@selector(menuMountExternalCatalog:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Import Legacy Presets…" : @"导入旧版预设…") action:@selector(menuImportPresets:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Back Up Catalog Now" : @"立即备份图库记录") action:@selector(menuBackup:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Restore Catalog from Backup…" : @"从备份恢复图库…") action:@selector(menuRestore:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Switch Catalog…" : @"切换图库…") action:@selector(menuCatalogs:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Refresh File Status" : @"刷新原片状态") action:@selector(refreshCatalog:) keyEquivalent:@"r"].target=self;
    [fileMenu addItem:[NSMenuItem separatorItem]];
    NSMenuItem* expItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Export Current Photo…" : @"导出当前成片…") action:@selector(menuExportFile:) keyEquivalent:@"e"];
    expItem.target = self;
    [fileMenu addItem:expItem];
    [fileMenu addItem:[NSMenuItem separatorItem]];
    [fileMenu addItemWithTitle:(en ? @"Copy Agent MCP Config…" : @"复制 Agent 连接配置…") action:@selector(menuAgentConfig:) keyEquivalent:@""].target=self;
    self.editorMenu=[fileMenu addItemWithTitle:(en ? @"Allow Agent to Control Editor Window" : @"允许 Agent 控制编辑窗口") action:@selector(menuEditorControl:) keyEquivalent:@""];
    self.editorMenu.target=self;
    fileItem.submenu = fileMenu;

    NSMenuItem* editItem = [NSMenuItem new];
    [mainMenu addItem:editItem];
    NSMenu* editMenu = [[NSMenu alloc] initWithTitle:(en ? @"Edit" : @"编辑")];
    [editMenu addItemWithTitle:(en ? @"Undo" : @"撤销") action:@selector(menuUndoEdit:) keyEquivalent:@"z"].target = self;
    NSMenuItem* redo = [editMenu addItemWithTitle:(en ? @"Redo" : @"重做") action:@selector(menuRedoEdit:) keyEquivalent:@"z"];
    redo.target = self;
    redo.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
    [editMenu addItem:[NSMenuItem separatorItem]];
    [editMenu addItemWithTitle:(en ? @"Cut" : @"剪切") action:@selector(cut:) keyEquivalent:@"x"];
    [editMenu addItemWithTitle:(en ? @"Copy" : @"复制") action:@selector(copy:) keyEquivalent:@"c"];
    [editMenu addItemWithTitle:(en ? @"Paste" : @"粘贴") action:@selector(paste:) keyEquivalent:@"v"];
    [editMenu addItemWithTitle:(en ? @"Select All" : @"全选") action:@selector(selectAll:) keyEquivalent:@"a"];
    editItem.submenu = editMenu;

    NSMenuItem* viewItem = [NSMenuItem new];
    [mainMenu addItem:viewItem];
    NSMenu* viewMenu = [[NSMenu alloc] initWithTitle:(en ? @"View" : @"视图")];
    NSMenuItem* libItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Toggle Library Sidebar" : @"切换图库目录") action:@selector(menuToggleLibrary:) keyEquivalent:@"l"];
    libItem.target = self;
    [viewMenu addItem:libItem];
    NSMenuItem* gridItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Toggle Grid View" : @"切换图库网格") action:@selector(menuToggleGrid:) keyEquivalent:@"g"];
    gridItem.target = self;
    [viewMenu addItem:gridItem];
    [viewMenu addItem:[NSMenuItem separatorItem]];
    NSMenuItem* langItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Language / 语言" : @"语言 / Language") action:nil keyEquivalent:@""];
    NSMenu* langMenu = [[NSMenu alloc] initWithTitle:@"Language"];
    NSMenuItem* zhItem = [langMenu addItemWithTitle:@"简体中文" action:@selector(menuSetLanguageZh:) keyEquivalent:@""];
    zhItem.target = self;
    zhItem.state = en ? NSControlStateValueOff : NSControlStateValueOn;
    NSMenuItem* enItem = [langMenu addItemWithTitle:@"English" action:@selector(menuSetLanguageEn:) keyEquivalent:@""];
    enItem.target = self;
    enItem.state = en ? NSControlStateValueOn : NSControlStateValueOff;
    langItem.submenu = langMenu;
    [viewMenu addItem:langItem];
    viewItem.submenu = viewMenu;

    NSMenuItem* winItem = [NSMenuItem new];
    [mainMenu addItem:winItem];
    NSMenu* winMenu = [[NSMenu alloc] initWithTitle:(en ? @"Window" : @"窗口")];
    [winMenu addItemWithTitle:(en ? @"Minimize" : @"最小化") action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [winMenu addItemWithTitle:(en ? @"Close Window" : @"关闭窗口") action:@selector(performClose:) keyEquivalent:@"w"];
    winItem.submenu = winMenu;

    [NSApp setMainMenu:mainMenu];
}

static NSData* agentConfig(NSURL* source, NSURL* output, BOOL images, BOOL editor) {
    NSMutableArray* args=[@[@"--mcp",source.path,output.path] mutableCopy];
    if (images) [args addObject:@"--include-images"];
    if (editor) [args addObject:@"--editor"];
    NSDictionary* command=@{@"command":NSBundle.mainBundle.executablePath, @"args":args};
    return [NSJSONSerialization dataWithJSONObject:@{@"mcpServers":@{@"koma":command}}
        options:NSJSONWritingPrettyPrinted|NSJSONWritingWithoutEscapingSlashes error:nil];
}

- (void)menuAgentConfig:(id)sender {
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    auto choose=[en](NSString* message, BOOL create) -> NSURL* {
        NSOpenPanel* panel=NSOpenPanel.openPanel;
        panel.canChooseFiles=NO;
        panel.canChooseDirectories=YES;
        panel.canCreateDirectories=create;
        panel.message=message;
        panel.prompt=en ? @"Choose" : @"选择";
        return [panel runModal]==NSModalResponseOK ? panel.URL : nil;
    };
    NSURL* source=choose(en ? @"Choose the input folder that the Agent may read. A dedicated working folder is recommended."
                            : @"选择允许 Agent 列出和处理照片的文件夹。建议使用单独的工作目录。",NO);
    if (!source) return;
    NSURL* output=choose(en ? @"Choose the output folder for previews and exports. Existing files are never overwritten."
                            : @"选择保存预览和成片的文件夹。重名时会保留已有文件。",YES);
    if (!output) return;
    NSAlert* alert=[NSAlert new];
    alert.messageText=en ? @"Copy Koma MCP Configuration" : @"复制 Koma 的 MCP 配置";
    alert.informativeText=en
        ? [NSString stringWithFormat:@"Input Folder: %@\nOutput Folder: %@\n\nOnce configured, the Agent can inspect quantitative curves/gamut diagnostics and render previews. If inline visual proofs are enabled, your Agent may send preview JPEGs to its vision model for Dual-Track Inspection.\n\nEnabling Editor Window Control allows local tools under your macOS account to switch library photos, edit, cull, manage variants/albums, and export. Revoke anytime from the File menu.",source.path,output.path]
        : [NSString stringWithFormat:@"读取照片　%@\n保存结果　%@\n\n配置生效后，Agent 可获取文件名和曲线/色域定量诊断。若允许返回实时视觉预览图，Agent 可启用「数据 + 实图」双路并行诊断（所用 Agent 可能将预览图发送给云端多模态模型）。\n\n开启窗口控制后，本机同账户程序还可切换图库列表中的照片、修改并保存编辑、选片打星、管理副本和批量导出。切换图库和重启后仍允许，可从文件菜单撤销。",source.path,output.path];
    NSButton* images=[NSButton checkboxWithTitle:(en ? @"Enable Dual-Track visual proofs (inline JPEGs & color samples)" : @"允许向 Agent 返回实时视觉预览图和局部取色（双路诊断）") target:nil action:nil];
    images.state=NSControlStateValueOn;
    [images sizeToFit];
    NSButton* live=[NSButton checkboxWithTitle:(en ? @"Allow Agent to control editor window (remember approval)" : @"允许 Agent 控制编辑窗口并记住授权") target:nil action:nil];
    live.state=[self editorControlGranted] ? NSControlStateValueOn : NSControlStateValueOff;
    NSStackView* options=[NSStackView stackViewWithViews:@[images,live]];
    options.orientation=NSUserInterfaceLayoutOrientationVertical;
    options.alignment=NSLayoutAttributeLeading;
    [options setFrameSize:options.fittingSize];
    alert.accessoryView=options;
    [alert addButtonWithTitle:(en ? @"Copy Config" : @"复制配置")];
    [alert addButtonWithTitle:(en ? @"Cancel" : @"取消")];
    if ([alert runModal]!=NSAlertFirstButtonReturn) return;
    BOOL editor=live.state==NSControlStateValueOn;
    if (![self rememberEditorControl:editor]) return;
    NSData* data=agentConfig(source,output,images.state==NSControlStateValueOn,editor);
    NSPasteboard* board=NSPasteboard.generalPasteboard;
    [board clearContents];
    BOOL ok=[board setString:[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] forType:NSPasteboardTypeString];
    [self callJS:@"onToast" withDict:@{@"message":ok ? (en ? @"Copied. Merge into your Agent's MCP config." : @"已复制。请合并到 Agent 的 MCP 配置中。")
                                                     : (en ? @"Failed to write to clipboard" : @"无法写入剪贴板")}];
}

- (void)libraryError:(NSString*)reason {
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    NSAlert* alert=[NSAlert new];
    alert.messageText=en ? @"Catalog Operation Failed" : @"图库操作未完成";
    alert.informativeText=reason;
    [alert beginSheetModalForWindow:self.window completionHandler:nil];
}

- (NSString*)catalogPath:(NSString*)key {
    return [key isEqual:@"main"] ? self.catalogRoot :
        [[self.catalogRoot stringByAppendingPathComponent:@"Catalogs"] stringByAppendingPathComponent:key];
}

- (NSString*)catalogTitle:(NSString*)key {
    if ([key isEqual:@"main"]) return [[self activeLanguage] isEqualToString:@"en"] ? @"Main Catalog" : @"主图库";
    return [NSString stringWithContentsOfFile:[[self catalogPath:key] stringByAppendingPathComponent:@"title.txt"]
        encoding:NSUTF8StringEncoding error:nil] ?: key;
}

- (void)retryPendingWrites {
    if (_pendingWrites.count && [self.library saveEditBatch:_pendingWrites]) [_pendingWrites removeAllObjects];
    _saveFailed=(_pendingWrites.count!=0);
}

- (NSString*)backupDirectory {
    return [[self.catalogRoot stringByAppendingPathComponent:@"Backups"] stringByAppendingPathComponent:self.catalogKey];
}

// _libQueue serializes backup with edits. Never advertise a stale snapshot as a successful save.
- (BOOL)automaticBackup {
    return [self.library backupInDirectory:self.backupDirectory automatic:YES]!=nil;
}

- (void)menuBackup:(id)sender {
    if (_switching || _migrating || _backingUp || _batchActive || _singleActive) {
        [self callJS:@"onToast" withDict:@{@"message":@"请等待当前任务完成后再备份。"}]; return;
    }
    _backingUp=true;
    NSString* folder=self.backupDirectory;
    [self.webView evaluateJavaScript:@"window.ChromaUI?.flushSaveEdit()" completionHandler:^(id value,NSError* error){
        dispatch_async(self->_libQueue,^{
            [self retryPendingWrites];
            NSString* file=(error || self->_saveFailed) ? nil : [self.library backupInDirectory:folder automatic:NO];
            dispatch_async(dispatch_get_main_queue(),^{
                self->_backingUp=false;
                if (!file) { [self libraryError:@"备份失败，请检查编辑保存状态、图库完整性及可用空间。"]; return; }
                [self callJS:@"onToast" withDict:@{@"message":@"已备份图库记录，不含原片。请另存一份到其他磁盘。"}];
                [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[[NSURL fileURLWithPath:file]]];
            });
        });
    }];
}

- (NSOpenPanel*)restorePanel {
    NSOpenPanel* panel=NSOpenPanel.openPanel;
    panel.title=@"从备份恢复为独立图库";
    panel.message=@"每天首次切换或退出非空图库时自动备份一次。恢复不会替换现有图库，原片须另行保管。";
    NSString* folder=self.backupDirectory;
    if (![NSFileManager.defaultManager fileExistsAtPath:folder]) folder=folder.stringByDeletingLastPathComponent;
    panel.directoryURL=[NSURL fileURLWithPath:folder isDirectory:YES];
    panel.allowedContentTypes=@[[UTType typeWithFilenameExtension:@"sqlite"]];
    return panel;
}

- (void)menuRestore:(id)sender {
    NSOpenPanel* panel=self.restorePanel;
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
        if (r==NSModalResponseOK) [self prepareMigration:panel.URL.path];
    }];
}

- (BOOL)installCatalogCopy:(NSString*)stage source:(NSString*)source key:(NSString*)key {
    NSFileManager* fm=NSFileManager.defaultManager;
    NSString* base=[source.lastPathComponent isEqual:@"library.sqlite"] ?
        source.stringByDeletingLastPathComponent.lastPathComponent : source.lastPathComponent.stringByDeletingPathExtension;
    NSString* name=[NSString stringWithFormat:@"%@ · %@",base,[key substringToIndex:8]];
    NSString* dest=[self catalogPath:key];
    return [name writeToFile:[stage stringByAppendingPathComponent:@"title.txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil] &&
        [fm createDirectoryAtPath:dest.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil] &&
        [fm moveItemAtPath:stage toPath:dest error:nil];
}

- (BOOL)recoverAtStartup {
    NSOpenPanel* panel=self.restorePanel;
    if ([panel runModal]!=NSModalResponseOK) return NO;
    NSString* key=NSUUID.UUID.UUIDString;
    NSString* stage=[self.catalogRoot stringByAppendingPathComponent:[@".stage-" stringByAppendingString:key]];
    NSDictionary* info=snapshot_catalog(panel.URL.path,stage);
    if (info) {
        NSAlert* confirm=[NSAlert new];
        confirm.messageText=@"恢复为独立图库？";
        confirm.informativeText=[NSString stringWithFormat:@"%@ 张照片，%@ 张有编辑，%@ 个相册，%@ 张离线。原图库将保留。",
            info[@"photos"],info[@"edited"],info[@"albums"],info[@"missing"]];
        [confirm addButtonWithTitle:@"恢复并打开"];
        [confirm addButtonWithTitle:@"取消"];
        if ([confirm runModal]!=NSAlertFirstButtonReturn) {
            [NSFileManager.defaultManager removeItemAtPath:stage error:nil];
            return NO;
        }
        if ([self installCatalogCopy:stage source:panel.URL.path key:key]) {
            self.catalogKey=key;
            return YES;
        }
    }
    [NSFileManager.defaultManager removeItemAtPath:stage error:nil];
    NSAlert* failure=[NSAlert new];
    failure.messageText=@"无法恢复，请检查备份完整性和可用空间。";
    [failure runModal];
    return NO;
}

- (void)switchCatalog:(NSString*)key {
    if ([key isEqual:self.catalogKey]) return;
    if (_batchActive || _singleActive || _switching || _migrating || _backingUp) { [self libraryError:@"请等当前导出或切换结束。"]; return; }
    _switching=true;
    [self.webView evaluateJavaScript:@"window.ChromaUI?.flushSaveEdit()" completionHandler:^(id value,NSError* error) {
        dispatch_async(self->_libQueue, ^{
            [self retryPendingWrites];
            BOOL backupOK=error || self->_saveFailed || [self automaticBackup];
            dispatch_async(dispatch_get_main_queue(), ^{
                self->_switching=false;
                if (error || self->_saveFailed || self->_batchActive || self->_singleActive) {
                    [self libraryError:@"请先完成当前导出并确认编辑已保存。"]; return;
                }
                if (!backupOK) {
                    NSAlert* alert=[NSAlert new];
                    alert.messageText=@"编辑已保存，但自动备份失败。";
                    [alert addButtonWithTitle:@"返回图库"];
                    [alert addButtonWithTitle:@"继续切换"];
                    if ([alert runModal]!=NSAlertSecondButtonReturn) return;
                }
                NSString* path=[self catalogPath:key];
                if (![NSFileManager.defaultManager fileExistsAtPath:[path stringByAppendingPathComponent:@"library.sqlite"]]) {
                    [self libraryError:@"未找到所选图库。"]; return;
                }
                ChromaFilmAppDelegate* next=[ChromaFilmAppDelegate new];
                next.catalogKey=key;
                [next startSession];
                if (!next.window) return;
                // Keep the socket bound while replacing the window. In-flight calls
                // on the old controller lose their session before the swap.
                if (self.editorListener && [next editorControlGranted]) {
                    next.editorListener=self.editorListener;
                    next.editorSession=self.editorSession;
                    next.editorMenu.state=NSControlStateValueOn;
                    self.editorSession=nil;
                    self.editorListener=nil;
                } else {
                    [self setEditorControl:NO];
                }
                activeController=next;
                NSApp.delegate=next;
                ++self->_latestLoadTicket;
                [self.webView.configuration.userContentController removeScriptMessageHandlerForName:@"chromafilm"];
                [self.webView stopLoading];
                [self.window close];
                self.window=nil;
                self.webView=nil;
#ifdef KOMA_USE_METAL_CANVAS
                self.metalCanvas=nil;
#endif
            });
        });
    }];
}

- (void)menuCatalogs:(id)sender {
    NSAlert* alert=[NSAlert new];
    alert.messageText=@"切换图库";
    alert.informativeText=@"各图库独立保存编辑。切回主图库时，其他副本仍会保留。";
    NSPopUpButton* picker=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,340,28) pullsDown:NO];
    NSMutableArray* keys=[NSMutableArray arrayWithObject:@"main"];
    NSString* dir=[self.catalogRoot stringByAppendingPathComponent:@"Catalogs"];
    for (NSString* key in [NSFileManager.defaultManager contentsOfDirectoryAtPath:dir error:nil]) {
        if ([[NSUUID alloc] initWithUUIDString:key]) [keys addObject:key];
    }
    for (NSString* key in keys) [picker addItemWithTitle:[self catalogTitle:key]];
    [picker selectItemAtIndex:[keys indexOfObject:self.catalogKey]];
    alert.accessoryView=picker;
    [alert addButtonWithTitle:@"切换"];
    [alert addButtonWithTitle:@"取消"];
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
        if (r==NSAlertFirstButtonReturn && picker.indexOfSelectedItem>=0) [self switchCatalog:keys[picker.indexOfSelectedItem]];
    }];
}

- (void)menuImportPresets:(id)sender {
    // Only read the version selected by the user. No library, image or Agent grant is copied.
    NSArray* sources=@[
        @[@"Koma P7",@"p7"],
        @[@"Koma Agent",@"agent1"], @[@"Koma Color 5.1",@"color5.1"], @[@"Koma Color 5",@"color5"],
        @[@"Koma Color 4",@"color4"], @[@"Koma Color 3",@"color3"], @[@"Koma Color 2",@"color2"],
        @[@"Koma Color",@"color1"], @[@"Koma P5",@"p5"], @[@"Koma P4.2",@"p42"],
        @[@"Koma P4.1",@"p41"], @[@"Koma P4",@"p4"],
        @[@"Koma P7.2 Color Lab",@"p72color"], @[@"Koma P8.1 Color Lab",@"p81color"]];
    NSAlert* panel=[NSAlert new];
    panel.messageText=@"导入旧版预设";
    panel.informativeText=@"可从旧版（P7–P10、Color Lab 或早期测试版）导入调色与装裱预设，保留现有内容。";
    NSPopUpButton* picker=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,300,28) pullsDown:NO];
    for (NSArray* entry in sources) [picker addItemWithTitle:entry[0]];
    panel.accessoryView=picker;
    [panel addButtonWithTitle:@"检查预设"];
    [panel addButtonWithTitle:@"取消"];
    if ([panel runModal]!=NSAlertFirstButtonReturn || picker.indexOfSelectedItem<0) return;
    NSArray* entry=sources[picker.indexOfSelectedItem];
    NSString* source=[self.catalogRoot.stringByDeletingLastPathComponent stringByAppendingPathComponent:entry[0]];
    NSUserDefaults* defaults=NSUserDefaults.standardUserDefaults;
    NSDictionary* legacy=[defaults persistentDomainForName:[@"dev.koma." stringByAppendingString:entry[1]]];
    NSArray* oldGrades=read_grade_presets(self.catalogRoot);
    NSArray* oldMounts=[defaults objectForKey:@"mountPresets"] ?: @[];
    NSArray* grades=merge_presets(oldGrades,read_grade_presets(source),@"grading");
    NSArray* mounts=merge_presets(oldMounts,legacy[@"mountPresets"] ?: @[],@"mount");
    if (!grades || !mounts) { [self libraryError:@"预设文件格式异常，未写入任何预设。"]; return; }
    if (grades.count>100) { [self libraryError:@"合并后超过 100 个调色预设（含归档），本次未导入。"]; return; }
    NSUInteger ng=grades.count-oldGrades.count, nm=mounts.count-oldMounts.count;
    if (!ng && !nm) {
        [self callJS:@"onToast" withDict:@{@"message":@"所选版本没有可新增的预设"}]; return;
    }
    NSAlert* confirm=[NSAlert new];
    confirm.messageText=[NSString stringWithFormat:@"从 %@ 导入预设？",entry[0]];
    confirm.informativeText=[NSString stringWithFormat:@"新增 %lu 个调色预设、%lu 个装裱预设。同名且参数相同的预设已跳过，参数不同的将自动编号。",(unsigned long)ng,(unsigned long)nm];
    [confirm addButtonWithTitle:@"导入"];
    [confirm addButtonWithTitle:@"取消"];
    if ([confirm runModal]!=NSAlertFirstButtonReturn) return;
    if (![oldGrades isEqual:read_grade_presets(self.catalogRoot)] ||
        ![oldMounts isEqual:([defaults objectForKey:@"mountPresets"] ?: @[])]) {
        [self libraryError:@"预设已变化，请重新检查。"]; return;
    }
    if (ng && ![[NSJSONSerialization dataWithJSONObject:grades options:0 error:nil]
            writeToFile:[self.catalogRoot stringByAppendingPathComponent:@"grade-presets.json"]
            options:NSDataWritingAtomic error:nil]) {
        [self libraryError:@"无法保存预设，请检查磁盘空间与权限。"]; return;
    }
    if (nm) [defaults setObject:mounts forKey:@"mountPresets"];
    [self callJS:@"onImportedPresets" withDict:@{@"gradePresets":grades,@"mountPresets":mounts}];
}

- (void)menuMigrate:(id)sender {
    NSOpenPanel* panel=[NSOpenPanel openPanel];
    panel.title=@"从旧图库创建副本";
    panel.message=@"请选择旧版 Koma 或 ChromaFilm 文件夹中的 library.sqlite。旧库和照片不会被移动。";
    panel.directoryURL=[NSURL fileURLWithPath:self.catalogRoot.stringByDeletingLastPathComponent isDirectory:YES];
    panel.allowedContentTypes=@[[UTType typeWithFilenameExtension:@"sqlite"]];
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
        if (r==NSModalResponseOK) [self prepareMigration:panel.URL.path];
    }];
}

- (void)prepareMigration:(NSString*)source {
    if (!source.length) return;
    if (_migrating || _batchActive || _singleActive || _switching || _backingUp) { [self libraryError:@"请等当前任务结束。"]; return; }
    _migrating=true;
    [self callJS:@"onToast" withDict:@{@"message":@"正在检查图库副本…"}];
    NSString* key=NSUUID.UUID.UUIDString;
    NSString* stage=[self.catalogRoot stringByAppendingPathComponent:[@".stage-" stringByAppendingString:key]];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSDictionary* info=snapshot_catalog(source,stage);
        dispatch_async(dispatch_get_main_queue(),^{
            self->_migrating=false;
            NSFileManager* fm=NSFileManager.defaultManager;
            if (!info || !self.window) {
                [fm removeItemAtPath:stage error:nil];
                if (self.window) [self libraryError:@"无法获得完整快照。请退出旧版，检查文件、可用空间及图库版本后重试。"];
                return;
            }
            NSAlert* alert=[NSAlert new];
            alert.messageText=@"创建并打开独立图库？";
            alert.informativeText=[NSString stringWithFormat:@"%@\n%@ 张照片，%@ 张有编辑，%@ 个相册，%@ 张原片离线。\n仅复制图库记录，保留原有文件与当前图库。",source,info[@"photos"],info[@"edited"],info[@"albums"],info[@"missing"]];
            [alert addButtonWithTitle:@"创建并打开"];
            [alert addButtonWithTitle:@"取消"];
            [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
                if (r!=NSAlertFirstButtonReturn) { [fm removeItemAtPath:stage error:nil]; return; }
                if (![self installCatalogCopy:stage source:source key:key]) {
                    [fm removeItemAtPath:stage error:nil];
                    [self libraryError:@"无法保存新图库，请检查目录权限与可用空间。"]; return;
                }
                [self switchCatalog:key];
            }];
        });
    });
}

- (void)locatePhoto:(NSString*)pid {
    NSDictionary* row=[self.library photoById:pid];
    if (!row || [row[@"exists"] boolValue]) { [self pushLibraryRefresh]; return; }
    NSOpenPanel* panel=[NSOpenPanel openPanel];
    panel.title=@"重新定位原片";
    panel.message=[NSString stringWithFormat:@"原路径：%@\n请核对所选照片。仅更新目录引用，保留编辑和相册。",row[@"path"]];
    panel.prompt=@"确认关联";
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
        if (r!=NSModalResponseOK) return;
        NSString* path=panel.URL.path;
        dispatch_async(self->_libQueue, ^{
            NSString* issue=[self.library relinkPhoto:pid toPath:path];
            if (issue) {
                dispatch_async(dispatch_get_main_queue(),^{ [self libraryError:issue]; });
                return;
            }
            {
                std::lock_guard<std::mutex> lock(self->_cacheMutex);
                self->_previewLRU.clear();
                self->_frameLRU.clear();
            }
            NSString* cached=[self rawPreviewCachePathForPhotoId:pid];
            if (cached) [NSFileManager.defaultManager removeItemAtPath:cached error:nil];
            [self callJS:@"onThumbUpdated" withDict:@{@"photoId":pid}];
            [self pushLibraryRefresh];
            [self loadPhotoById:pid fallbackEdit:nil prefetchIds:nil];
        });
    }];
}

- (void)refreshCatalog:(id)sender { [self pushLibraryRefresh]; }
- (void)menuImportFiles:(id)sender { [self presentImportDialog]; }
- (void)menuMountExternalCatalog:(id)sender { [self presentExternalCatalogDialog]; }
- (void)menuExportFile:(id)sender { [self evalJS:@"document.getElementById('btn-export')?.click();"]; }
- (void)menuToggleLibrary:(id)sender { [self evalJS:@"window.ChromaUI && window.ChromaUI.toggleLibrary();"]; }
- (void)menuUndoEdit:(id)sender { [self evalJS:@"window.ChromaUI?.historyStep(-1)"]; }
- (void)menuRedoEdit:(id)sender { [self evalJS:@"window.ChromaUI?.historyStep(1)"]; }
- (void)menuToggleGrid:(id)sender { [self evalJS:@"window.ChromaUI && window.ChromaUI.toggleGrid();"]; }

- (void)applicationDidFinishLaunching:(NSNotification*)notification { [self startSession]; }

- (void)startSession {
    [self resolvePaths];
    BOOL switching=self.catalogKey!=nil;

    // Initialize embedded SQLite Library Store
    NSFileManager* fm=NSFileManager.defaultManager;
    NSString* libraryName = [NSBundle.mainBundle objectForInfoDictionaryKey:@"KomaLibraryName"] ?: [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleName"] ?: @"Koma";
    NSString* appSupBase = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    NSString* cachesBase = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject;
    const char* dbOverride = getenv("CHROMAFILM_LIBRARY_DIR");
    // Seamless upgrade: if no fresh "Koma" catalog exists yet and a legacy P7-P10
    // catalog ("Koma P7") exists on this Mac, continue using it automatically.
    if ((!dbOverride || !dbOverride[0]) && [libraryName isEqual:@"Koma"] &&
        ![fm fileExistsAtPath:[appSupBase stringByAppendingPathComponent:@"Koma"]] &&
        [fm fileExistsAtPath:[appSupBase stringByAppendingPathComponent:@"Koma P7/library.sqlite"]]) {
        libraryName = @"Koma P7";
    }
    NSString* appSup = [appSupBase stringByAppendingPathComponent:libraryName];
    NSString* caches = [cachesBase stringByAppendingPathComponent:libraryName];
    if (dbOverride && dbOverride[0]) {
        appSup = [NSString stringWithUTF8String:dbOverride];
        caches = [appSup stringByAppendingPathComponent:@"cache"];
    }
    self.catalogRoot=appSup;
    NSString* marker=[appSup stringByAppendingPathComponent:@"current.txt"];
    NSString* last=[NSString stringWithContentsOfFile:marker encoding:NSUTF8StringEncoding error:nil];
    if (!self.catalogKey) self.catalogKey=[[NSUUID alloc] initWithUUIDString:last ?: @""] ? last : @"main";
    // Only a first launch may create a blank catalog. A vanished database is a recovery event.
    BOOL first=!switching && !last.length && ![fm fileExistsAtPath:[appSup stringByAppendingPathComponent:@"Backups"]];
    for (;;) {
        NSString* base=[self catalogPath:self.catalogKey];
        self.cacheRoot=[caches stringByAppendingPathComponent:self.catalogKey];
        if (first || [fm fileExistsAtPath:[base stringByAppendingPathComponent:@"library.sqlite"]])
            self.library=[[CFLibraryStore alloc] initWithBaseDirectory:base cacheDirectory:self.cacheRoot];
        if (self.library) break;
        first=NO;
        NSAlert* alert=[NSAlert new];
        alert.messageText=@"无法打开图库";
        alert.informativeText=@"请检查数据库、目录权限及剩余磁盘空间。可以用备份创建独立图库。";
        if (switching) { [alert runModal]; return; }
        [alert addButtonWithTitle:@"从备份恢复…"];
        [alert addButtonWithTitle:@"退出"];
        if (![self.catalogKey isEqual:@"main"]) [alert addButtonWithTitle:@"返回主图库"];
        NSModalResponse response=[alert runModal];
        if (response==NSAlertFirstButtonReturn) { [self recoverAtStartup]; continue; }
        if (response==NSAlertThirdButtonReturn) { self.catalogKey=@"main"; continue; }
        [NSApp terminate:nil];
        return;
    }

    char err[512]{};
    [self initializeEngine:err capacity:sizeof(err)];
    if (!_engine) {
        NSAlert* alert = [NSAlert new];
        alert.messageText = @"Metal 引擎初始化失败";
        alert.informativeText = [NSString stringWithUTF8String:err];
        [alert runModal];
        if (!switching) [NSApp terminate:nil];
        return;
    }
    [self buildMainMenu];
    BOOL remembered=[self.catalogKey writeToFile:marker atomically:YES encoding:NSUTF8StringEncoding error:nil];

    // Collect command-line file/folder arguments for immediate batch import
    NSMutableArray<NSURL*>* cliURLs = [NSMutableArray array];
    NSArray<NSString*>* args = [[NSProcessInfo processInfo] arguments];
    for (NSUInteger i = 1; !switching && i < args.count; ++i) {
        NSString* a = args[i];
        if (![a hasPrefix:@"-"] && [[NSFileManager defaultManager] fileExistsAtPath:a]) {
            [cliURLs addObject:[NSURL fileURLWithPath:a]];
        }
    }
    if (cliURLs.count > 0) {
        self.pendingOpenURLs = cliURLs;
    }

    // Create frameless full-bleed darkroom macOS window
    NSRect frame = NSMakeRect(0, 0, 1440, 900);
    NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                              NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable |
                              NSWindowStyleMaskFullSizeContentView;
    self.window = [[NSWindow alloc] initWithContentRect:frame styleMask:style backing:NSBackingStoreBuffered defer:NO];
    self.window.releasedWhenClosed=NO;
    self.window.delegate=self;
    self.window.title = [self catalogTitle:self.catalogKey];
    self.window.titleVisibility = NSWindowTitleHidden;
    self.window.titlebarAppearsTransparent = YES;
    self.window.movableByWindowBackground = YES;
    self.window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    self.window.backgroundColor = [NSColor colorWithSRGBRed:0.043 green:0.047 blue:0.059 alpha:1.0];
    self.window.minSize = NSMakeSize(1080, 700);
    [self.window center];

    WKWebViewConfiguration* cfg = [WKWebViewConfiguration new];
    [cfg setURLSchemeHandler:self forURLScheme:@"chromafilm"];
    [cfg.userContentController addScriptMessageHandler:self name:@"chromafilm"];

    const char* snapOutEnv = getenv("CHROMAFILM_SNAPSHOT_OUT");
#ifdef KOMA_USE_METAL_CANVAS
    _snapshotMode = (!switching && snapOutEnv && snapOutEnv[0]);
    if (!_snapshotMode) {
        id<MTLDevice> sharedDev = (__bridge id<MTLDevice>)cf_engine_metal_device(_engine);
        self.metalCanvas = [[KomaMetalCanvasView alloc] initWithFrame:NSZeroRect device:sharedDev];
        self.metalCanvas.inputColorSpace = KomaCanvasInputExtendedLinearP3;
        self.metalCanvas.inputIsLinear = YES;
        self.metalCanvas.hidden = YES;
        [self.window.contentView addSubview:self.metalCanvas];
    }
#endif
    if (!switching && snapOutEnv && snapOutEnv[0]) {
        NSString* errHook =
            @"window.addEventListener('error', e => { window.webkit?.messageHandlers?.chromafilm?.postMessage({action:'debugLog', level:'error', msg: String(e.message || e)}); });"
            @"window.addEventListener('unhandledrejection', e => { window.webkit?.messageHandlers?.chromafilm?.postMessage({action:'debugLog', level:'error', msg: String(e.reason || e)}); });";
        WKUserScript* script = [[WKUserScript alloc] initWithSource:errHook
                                                      injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                                                   forMainFrameOnly:YES];
        [cfg.userContentController addUserScript:script];
    }

    self.webView = [[CFDropWebView alloc] initWithFrame:self.window.contentView.bounds configuration:cfg];
    self.webView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    self.webView.dropDelegate = self;
    [self.webView setValue:@NO forKey:@"drawsBackground"];
    [self.window.contentView addSubview:self.webView];

    NSURL* startURL = [NSURL URLWithString:@"chromafilm://app/index.html"];
    [self.webView loadRequest:[NSURLRequest requestWithURL:startURL]];

    [self.window makeKeyAndOrderFront:nil];
    if (!switching && ([self editorControlGranted] || (args.count>1 && [args[1] isEqual:@"--editor"])))
        [self setEditorControl:YES];
    if (!remembered) [self libraryError:@"图库已打开，但无法记住本次选择。请检查可用空间，下次启动时核对图库名称。"];
    [NSApp activateIgnoringOtherApps:YES];

    // Automated visual verification snapshot harness
    if (!switching && snapOutEnv && snapOutEnv[0]) {
        NSString* snapOutPath = [NSString stringWithUTF8String:snapOutEnv];
        const char* recipeEnv = getenv("CHROMAFILM_RECIPE");
        NSString* recipeOverride = (recipeEnv && recipeEnv[0]) ? [NSString stringWithUTF8String:recipeEnv] : nil;
        const char* uiCmdEnv = getenv("CHROMAFILM_UI_CMD");
        NSString* uiCmd = (uiCmdEnv && uiCmdEnv[0]) ? [NSString stringWithUTF8String:uiCmdEnv] : nil;
        const char* waitEnv = getenv("CHROMAFILM_WAIT_MS");
        double waitSec = (waitEnv && waitEnv[0]) ? (atof(waitEnv) / 1000.0) : 3.2;

        if (recipeOverride) {
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.4 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                [self evalJS:[NSString stringWithFormat:@"window.ChromaUI && window.ChromaUI.selectRecipe('%@');", recipeOverride]];
            });
        }
        // WebKit can still be on its blank document two seconds after launch.
        // Only a snapshot test supplies this command. Consume it once on ready.
        self.pendingSnapshotCommand = uiCmd;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(waitSec * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            [self.webView evaluateJavaScript:
                @"JSON.stringify({ready: document.readyState, gpu: document.getElementById('gpu-badge-text')?.textContent, "
                @"title: document.getElementById('photo-title')?.textContent, "
                @"imgLoaded: Boolean(document.getElementById('film-photo')?.naturalWidth), "
                @"libCount: document.querySelectorAll('.lib-grid-card, .filmstrip-item').length, "
                @"histReady: Boolean(window.__chromaHistReady), "
                @"webgl: Boolean(window.__chromaGlass && window.__chromaGlass.gl)})"
                           completionHandler:^(id res, NSError* jsErr) {
                if (res) fprintf(stderr, "DOM_STATE: %s\n", [[NSString stringWithFormat:@"%@", res] UTF8String]);
                if (jsErr) fprintf(stderr, "JS_ERR: %s\n", jsErr.localizedDescription.UTF8String);
                WKSnapshotConfiguration* scfg = [WKSnapshotConfiguration new];
                scfg.rect = self.webView.bounds;
                [self.webView takeSnapshotWithConfiguration:scfg completionHandler:^(NSImage* image, NSError* snapErr) {
                    if (image && !snapErr) {
                        CGImageRef cg = [image CGImageForProposedRect:nullptr context:nil hints:nil];
                        if (cg) {
                            if (save_cgimage_to_url(cg, [NSURL fileURLWithPath:snapOutPath], @"png"))
                                fprintf(stderr, "SNAPSHOT_OK: %s\n", snapOutPath.UTF8String);
                            else fprintf(stderr, "SNAPSHOT_ERR: cannot save image\n");
                        }
                    } else {
                        fprintf(stderr, "SNAPSHOT_ERR: %s\n", snapErr.localizedDescription.UTF8String);
                    }
                    [NSApp terminate:nil];
                }];
            }];
        });
    }
}

- (void)application:(NSApplication*)application openURLs:(NSArray<NSURL*>*)urls {
    if (urls.count > 0) {
        if (self.webView && _engine) {
            [self importURLsAndRefresh:urls openFirst:YES];
        } else {
            self.pendingOpenURLs = urls;
        }
    }
}

// Keep the window available if the user cancels a quit after a failed save.
- (BOOL)windowShouldClose:(NSWindow*)window {
    [NSApp terminate:nil];
    return NO;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    return YES;
}

- (void)dealloc {
    if (_memoryEvents) dispatch_source_cancel(_memoryEvents);
    if (_engine) cf_engine_destroy(_engine);
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    if (!self.webView) return NSTerminateNow;
    if (_switching || _migrating || _backingUp) {
        [self callJS:@"onToast" withDict:@{@"message":@"请等图库操作完成后再退出。"}];
        return NSTerminateCancel;
    }
    if (_singleActive || _batchActive) {
        NSAlert* alert=[NSAlert new];
        alert.messageText=@"正在导出照片";
        alert.informativeText=@"退出时会等待当前照片完成，后续照片将不再导出。";
        [alert addButtonWithTitle:@"继续导出"];
        [alert addButtonWithTitle:@"停止并退出"];
        if ([alert runModal]!=NSAlertSecondButtonReturn) return NSTerminateCancel;
    }
    [self.webView evaluateJavaScript:@"window.ChromaUI?.flushSaveEdit()" completionHandler:^(id value,NSError* error){
        dispatch_async(self->_libQueue, ^{
            [self retryPendingWrites];
            BOOL backupOK=error || self->_saveFailed || [self automaticBackup];
            // AppKit spins a nested run loop for NSTerminateLater. The main dispatch
            // queue itself may be waiting inside terminate: and cannot drain again.
            CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{
                if (self->_saveFailed || error || !backupOK) {
                    NSAlert* alert=[NSAlert new];
                    alert.messageText=backupOK ? @"无法确认最后的编辑已保存" : @"编辑已保存，但自动备份失败。";
                    [alert addButtonWithTitle:@"返回图库"];
                    [alert addButtonWithTitle:@"仍然退出"];
                    [sender replyToApplicationShouldTerminate:([alert runModal]==NSAlertSecondButtonReturn)];
                } else [sender replyToApplicationShouldTerminate:YES];
            });
            CFRunLoopWakeUp(CFRunLoopGetMain());
        });
    }];
    return NSTerminateLater;
}

- (void)applicationWillTerminate:(NSNotification*)notification {
    [self setEditorControl:NO];
    _batchCancelRequested.store(true);
    dispatch_sync(_libQueue, ^{});
    dispatch_sync(_gpuQueue, ^{
        if (_engine) {
            cf_engine_destroy(_engine);
            _engine = nullptr;
        }
    });
    [self.library close];
}

// ---------------------------------------------------------------------------
// WKURLSchemeHandler: Web Assets, Live Frame & Async Thumbnails
// ---------------------------------------------------------------------------

- (void)webView:(WKWebView*)webView startURLSchemeTask:(id<WKURLSchemeTask>)urlSchemeTask {
    NSURL* url = urlSchemeTask.request.URL;
    NSString* host = url.host ?: @"";
    NSString* rel = url.path ?: @"";
    if ([rel hasPrefix:@"/"]) rel = [rel substringFromIndex:1];

    // Async Thumbnail Route: chromafilm://app/__thumb?id=<photoId>&orig=0
    if ([host isEqualToString:@"app"] && [rel isEqualToString:@"__thumb"]) {
        NSURLComponents* comps = [NSURLComponents componentsWithURL:url resolvingAgainstBaseURL:NO];
        NSString* pid = nil;
        BOOL preferOrig = NO;
        for (NSURLQueryItem* qi in comps.queryItems) {
            if ([qi.name isEqualToString:@"id"]) pid = qi.value;
            else if ([qi.name isEqualToString:@"orig"]) preferOrig = [qi.value boolValue];
        }
        uintptr_t taskKey = reinterpret_cast<uintptr_t>((__bridge const void*)urlSchemeTask);
        dispatch_async(_thumbQueue, ^{
            NSData* thumbData = [self.library thumbnailDataForPhotoId:pid preferOriginal:preferOrig];
            dispatch_async(dispatch_get_main_queue(), ^{
                {
                    std::lock_guard<std::mutex> lk(_taskMutex);
                    if (_stoppedTasks.erase(taskKey) > 0) return;
                }
                if (!thumbData || thumbData.length == 0) {
                    [urlSchemeTask didFailWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorFileDoesNotExist userInfo:nil]];
                    return;
                }
                NSDictionary* hdrs = @{
                    @"Content-Type": @"image/jpeg",
                    @"Content-Length": [NSString stringWithFormat:@"%lu", (unsigned long)thumbData.length],
                    @"Cache-Control": @"no-store",
                    @"Access-Control-Allow-Origin": @"*",
                };
                NSHTTPURLResponse* resp = [[NSHTTPURLResponse alloc] initWithURL:url statusCode:200 HTTPVersion:@"HTTP/1.1" headerFields:hdrs];
                [urlSchemeTask didReceiveResponse:resp];
                [urlSchemeTask didReceiveData:thumbData];
                [urlSchemeTask didFinish];
            });
        });
        return;
    }

    NSData* data = nil;
    NSString* mime = @"application/octet-stream";

    if ([host isEqualToString:@"app"]) {
        if ([rel isEqualToString:@"__frame"]) {
            std::lock_guard<std::mutex> lk(_imgMutex);
            data = _frameJpeg;
            mime = @"image/jpeg";
        } else if ([rel isEqualToString:@"__original"]) {
            std::lock_guard<std::mutex> lk(_imgMutex);
            data = _origJpeg;
            mime = @"image/jpeg";
        } else if ([rel isEqualToString:@"__variant_compare"]) {
            std::lock_guard<std::mutex> lk(_imgMutex);
            data = _variantCompareJpeg ?: _origJpeg;
            mime = @"image/jpeg";
        } else if ([rel isEqualToString:@"__manifest"]) {
            NSString* mpath = [self.resourceRoot stringByAppendingPathComponent:@"recipes/v1/manifest.json"];
            data = [NSData dataWithContentsOfFile:mpath];
            mime = @"application/json; charset=utf-8";
        } else {
            if (rel.length == 0) rel = @"index.html";
            NSString* full = [self.webRoot stringByAppendingPathComponent:rel];
            data = [NSData dataWithContentsOfFile:full];
            if ([rel hasSuffix:@".html"]) mime = @"text/html; charset=utf-8";
            else if ([rel hasSuffix:@".css"]) mime = @"text/css; charset=utf-8";
            else if ([rel hasSuffix:@".js"]) mime = @"application/javascript; charset=utf-8";
        }
    }

    if (!data) {
        [urlSchemeTask didFailWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorFileDoesNotExist userInfo:nil]];
        return;
    }

    NSDictionary* hdrs = @{
        @"Content-Type": mime,
        @"Content-Length": [NSString stringWithFormat:@"%lu", (unsigned long)data.length],
        @"Cache-Control": @"no-store",
        @"Access-Control-Allow-Origin": @"*",
    };
    NSHTTPURLResponse* resp = [[NSHTTPURLResponse alloc] initWithURL:url statusCode:200 HTTPVersion:@"HTTP/1.1" headerFields:hdrs];
    [urlSchemeTask didReceiveResponse:resp];
    [urlSchemeTask didReceiveData:data];
    [urlSchemeTask didFinish];
}

- (void)webView:(WKWebView*)webView stopURLSchemeTask:(id<WKURLSchemeTask>)urlSchemeTask {
    uintptr_t taskKey = reinterpret_cast<uintptr_t>((__bridge const void*)urlSchemeTask);
    std::lock_guard<std::mutex> lk(_taskMutex);
    _stoppedTasks.insert(taskKey);
}

// ---------------------------------------------------------------------------
// Batch Import, Drag & Drop, and Photo Loading
// ---------------------------------------------------------------------------

- (void)handleDragHover:(BOOL)hovering {
    [self evalJS:[NSString stringWithFormat:@"window.ChromaNative && window.ChromaNative.onDragHover(%@);",
                  hovering ? @"true" : @"false"]];
}

- (void)handleDroppedFileURLs:(NSArray<NSURL*>*)urls {
    [self importURLsAndRefresh:urls openFirst:YES];
}

- (void)presentImportDialog {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.canChooseFiles = YES;
    panel.canChooseDirectories = YES;
    panel.allowsMultipleSelection = YES;
    panel.title = @"批量导入照片或文件夹至 Koma 目录";
    panel.prompt = @"导入";
    panel.allowedContentTypes = @[UTTypeImage, UTTypeRAWImage, UTTypeFolder];
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp == NSModalResponseOK && panel.URLs.count > 0) {
            [self importURLsAndRefresh:panel.URLs openFirst:YES];
        }
    }];
}

- (void)catalogWriteFailed {
    [self pushLibraryRefresh];
    [self callJS:@"onError" withDict:@{@"message":@"图库更新失败，本次操作未提交。请检查记录和可用空间。"}];
}

- (void)pushLibraryRefresh {
    NSDictionary* filt = self.lastLibraryFilter ?: @{@"scope": @"all", @"sortBy": @"imported"};
    dispatch_async(_libQueue, ^{
        NSDictionary* snap = [self.library queryLibrary:filt];
        [self callJS:@"onLibraryData" withDict:snap];
    });
}

- (void)importURLsAndRefresh:(NSArray<NSURL*>*)urls openFirst:(BOOL)openFirst {
    [self callJS:@"onImportProgress" withDict:@{@"state": @"scanning"}];
    dispatch_async(_libQueue, ^{
        NSDictionary* res = [self.library importURLs:urls];
        if (res[@"error"]) { [self callJS:@"onError" withDict:@{@"message":res[@"error"]}]; return; }
        NSInteger count = [res[@"importedCount"] integerValue];
        NSString* firstId = res[@"firstPhotoId"] ?: @"";
        NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter ?: @{@"scope": @"all"}];
        // The native import opens its first file. Prevent a simultaneous
        // automatic selection from publishing a second editor revision.
        NSMutableDictionary* imported=[snap mutableCopy];
        if (openFirst && firstId.length) imported[@"openingPhotoId"]=firstId;
        [self callJS:@"onLibraryData" withDict:imported];
        [self callJS:@"onImportProgress" withDict:@{
            @"state": @"done",
            @"importedCount": @(count),
            @"firstPhotoId": firstId,
        }];
        if (openFirst && firstId.length > 0) {
            NSMutableArray<NSString*>* pf = [NSMutableArray array];
            NSArray* photos = [snap[@"photos"] isKindOfClass:[NSArray class]] ? snap[@"photos"] : nil;
            if (photos.count > 1) {
                for (NSUInteger i = 0; i < photos.count; ++i) {
                    NSString* pid = photos[i][@"id"];
                    if ([pid isEqualToString:firstId]) {
                        NSString* nextId = photos[(i + 1) % photos.count][@"id"];
                        if (nextId.length > 0 && ![nextId isEqualToString:firstId]) [pf addObject:nextId];
                        break;
                    }
                }
            }
            [self loadPhotoById:firstId fallbackEdit:nil prefetchIds:pf];
        }
    });
}

- (NSString*)rawPreviewCachePathForPhotoId:(NSString*)photoId {
    if (photoId.length == 0 || self.cacheRoot.length == 0) return nil;
    NSString* dir = [self.cacheRoot stringByAppendingPathComponent:@"raw_previews"];
    return [dir stringByAppendingPathComponent:[NSString stringWithFormat:@"%@.cfprev", photoId]];
}

- (std::shared_ptr<DecodedPreviewEntry>)cachedPreviewForPhotoId:(const std::string&)pid {
    std::lock_guard<std::mutex> lk(_cacheMutex);
    for (auto it = _previewLRU.begin(); it != _previewLRU.end(); ++it) {
        if ((*it)->photoId == pid) {
            auto entry = *it;
            _previewLRU.erase(it);
            _previewLRU.push_front(entry);
            return entry;
        }
    }
    return nullptr;
}

- (void)storePreviewEntry:(std::shared_ptr<DecodedPreviewEntry>)entry {
    if (!entry) return;
    std::lock_guard<std::mutex> lk(_cacheMutex);
    for (auto it = _previewLRU.begin(); it != _previewLRU.end(); ++it) {
        if ((*it)->photoId == entry->photoId) {
            _previewLRU.erase(it);
            break;
        }
    }
    _previewLRU.push_front(entry);
    while (_previewLRU.size() > (_pressure.load() ? 1u : 6u)) {
        _previewLRU.pop_back();
    }
}

// Tag the comparison with the geometry of the delivered pixels. A slider
// can advance ahead of the renderer, so JS cannot infer this from its state.
- (uint64_t)publishFrame:(NSData*)jpeg original:(NSData*)original version:(uint64_t)version {
    std::lock_guard<std::mutex> lk(_imgMutex);
    _frameJpeg=jpeg;
    if (_origJpeg!=original) {
        _origJpeg=original;
        _originalVersion=version;
    }
    return _originalVersion;
}

- (void)updateThumbnail:(NSData*)jpg photoId:(NSString*)pid {
    if (!pid.length || !jpg.length) return;
    dispatch_async(_thumbQueue,^{
        [self.library saveGradedThumbnailFromJPEG:jpg forPhotoId:pid];
        [self callJS:@"onThumbUpdated" withDict:@{@"photoId":pid}];
    });
}

- (bool)lookupFrameCache:(const std::string&)key
                 outJpeg:(NSData* __strong *)outJpg
                 outHist:(NSDictionary* __strong *)outHist
                outInset:(CFFrameInset*)outInset {
    std::lock_guard<std::mutex> lk(_cacheMutex);
    for (auto it = _frameLRU.begin(); it != _frameLRU.end(); ++it) {
        if (it->cacheKey == key) {
            RenderedFrameEntry hit = *it;
            _frameLRU.erase(it);
            _frameLRU.push_front(hit);
            if (outJpg) *outJpg = hit.frameJpeg;
            if (outHist) *outHist = hit.histogram;
            if (outInset) *outInset = hit.inset;
            return true;
        }
    }
    return false;
}

- (void)storeFrameCache:(const std::string&)key
                   jpeg:(NSData*)jpg
                   hist:(NSDictionary*)hist
                  inset:(const CFFrameInset&)inset {
    if (!jpg || key.empty()) return;
    std::lock_guard<std::mutex> lk(_cacheMutex);
    for (auto it = _frameLRU.begin(); it != _frameLRU.end(); ++it) {
        if (it->cacheKey == key) {
            _frameLRU.erase(it);
            break;
        }
    }
    RenderedFrameEntry e;
    e.cacheKey = key;
    e.frameJpeg = jpg;
    e.histogram = hist;
    e.inset = inset;
    _frameLRU.push_front(e);
    while (_frameLRU.size() > (_pressure.load() ? 1u : 32u)) {
        _frameLRU.pop_back();
    }
}

- (std::shared_ptr<DecodedPreviewEntry>)decodePreviewSyncAtPath:(NSString*)path
                                                        photoId:(NSString*)photoId
                                                        maxEdge:(uint32_t)maxEdge {
    if (path.length == 0) return nullptr;
    const uint32_t targetEdge = maxEdge > 0 ? maxEdge : 1600u;
    const bool isHD = targetEdge > 1600u;
    std::string pidStr = photoId ? photoId.UTF8String : path.UTF8String;
    if (!isHD) {
        if (auto hit = [self cachedPreviewForPhotoId:pidStr]) {
            if (hit->matches(path)) return hit;
        }
    }

    float* lin = nullptr;
    uint32_t w = 0, h = 0;
    int isRaw = 0;

    NSDictionary* attr=[NSFileManager.defaultManager attributesOfItemAtPath:path error:nil];
    if (!attr) return nullptr;
    int rc = -1;
    NSString* cachePath = isHD ? nil : [self rawPreviewCachePathForPhotoId:photoId];
    if (!isHD && cachePath.length > 0 && [[NSFileManager defaultManager] fileExistsAtPath:cachePath]) {
        isRaw = 1;
        rc = raw_preview(path, cachePath, true, &lin, &w, &h);
    }
    if (rc != 0 || !lin) {
        rc = cf_load_image_linear(path.UTF8String, targetEdge, &lin, &w, &h, &isRaw);
        if (isRaw && (rc != 0 || !lin)) {
            if (isHD) rc = koma_raw(path, targetEdge, &lin, &w, &h);
            else rc = raw_preview(path, cachePath, false, &lin, &w, &h);
        }
    }
    if (rc != 0 || !lin || w == 0 || h == 0) {
        if (lin) cf_free_image(lin);
        return nullptr;
    }

    auto entry = std::make_shared<DecodedPreviewEntry>();
    entry->photoId = pidStr;
    entry->path = path.UTF8String;
    entry->size=attr.fileSize;
    entry->mtime=attr.fileModificationDate.timeIntervalSince1970;
    if (!entry->matches(path)) { cf_free_image(lin); return nullptr; }
    entry->width = w;
    entry->height = h;
    entry->isRaw = isRaw;
    if (!isRaw) entry->jpegStrength = cf_measure_jpeg_strength(path.UTF8String, lin, w, h);
    // Both decoders feed the same comparison preview. Reuse the JPEG when
    // the two meters agree (all processed images and most daylight RAWs).
    entry->autoEv = cf_compute_scene_metering_ev(lin, w, h, isRaw);
    if (isRaw) entry->highlightTrim = KomaRawLight::trim(lin,size_t(w)*h,entry->autoEv);
    entry->legacyAutoEv = isRaw ? cf_compute_scene_metering_ev_v1(lin, w, h, isRaw) : entry->autoEv;
    entry->origJpeg = encode_linear_preview_to_srgb_jpeg(lin, w, h, isRaw, entry->autoEv, 0.88f, nullptr, false);
    entry->wideOrigJpeg = encode_linear_preview_to_srgb_jpeg(lin, w, h, isRaw, entry->autoEv, 0.88f, nullptr, true);
    entry->legacyOrigJpeg = entry->autoEv == entry->legacyAutoEv ? entry->origJpeg
        : encode_linear_preview_to_srgb_jpeg(lin, w, h, isRaw, entry->legacyAutoEv, 0.88f, nullptr, false);
    entry->linearRgba.assign(lin, lin + static_cast<size_t>(w) * h * 4);
    cf_free_image(lin);

    if (!isHD) [self storePreviewEntry:entry];
    return entry;
}

- (std::shared_ptr<DecodedPreviewEntry>)decodePreviewSyncAtPath:(NSString*)path photoId:(NSString*)photoId {
    return [self decodePreviewSyncAtPath:path photoId:photoId maxEdge:1600u];
}

// Coalesced preview acquisition: joins an already-running prefetch/decode instead of decoding twice!
- (std::shared_ptr<DecodedPreviewEntry>)acquirePreviewAtPath:(NSString*)path
                                                     photoId:(NSString*)photoId
                                                    hitCache:(bool*)outHitCache {
    if (outHitCache) *outHitCache = false;
    if (path.length == 0 || photoId.length == 0) return nullptr;
    std::string pidStr = photoId.UTF8String;

    if (auto cached = [self cachedPreviewForPhotoId:pidStr]) {
        if (cached->matches(path)) {
            if (outHitCache) *outHitCache=true;
            return cached;
        }
        std::lock_guard<std::mutex> lock(_cacheMutex);
        _frameLRU.clear();
    }

    pidStr+="|"+std::string(path.UTF8String);
    std::shared_future<std::shared_ptr<DecodedPreviewEntry>> fut;
    std::shared_ptr<std::promise<std::shared_ptr<DecodedPreviewEntry>>> prom;
    bool isOwner = false;
    {
        std::lock_guard<std::mutex> lk(_cacheMutex);
        auto it = _inflightDecodes.find(pidStr);
        if (it != _inflightDecodes.end()) {
            fut = it->second;
        } else {
            prom = std::make_shared<std::promise<std::shared_ptr<DecodedPreviewEntry>>>();
            fut = prom->get_future().share();
            _inflightDecodes[pidStr] = fut;
            isOwner = true;
        }
    }

    if (!isOwner) {
        return fut.get();
    }

    std::shared_ptr<DecodedPreviewEntry> res;
    dispatch_semaphore_wait(_decodeSem, DISPATCH_TIME_FOREVER);
    @autoreleasepool {
        res = [self decodePreviewSyncAtPath:path photoId:photoId];
    }
    dispatch_semaphore_signal(_decodeSem);

    {
        std::lock_guard<std::mutex> lk(_cacheMutex);
        _inflightDecodes.erase(pidStr);
    }
    prom->set_value(res);
    return res;
}

- (void)prefetchPhotoIds:(NSArray<NSString*>*)photoIds {
    if (_pressure.load() || ![photoIds isKindOfClass:[NSArray class]] || photoIds.count == 0) return;
    NSArray<NSString*>* idsCopy = [photoIds copy];
    dispatch_async(_libQueue, ^{
        for (NSString* pid in idsCopy) {
            if (![pid isKindOfClass:[NSString class]] || pid.length == 0) continue;
            std::string pidStr = pid.UTF8String;
            if ([self cachedPreviewForPhotoId:pidStr]) continue;
            NSDictionary* row = [self.library photoById:pid];
            NSString* path = row[@"path"];
            if (path.length == 0) continue;
            dispatch_async(_decodeQueue, ^{
                if (!_pressure.load()) [self acquirePreviewAtPath:path photoId:pid hitCache:nullptr];
            });
        }
    });
}

// GPU queue only. The grading input is either the original or a darkroom print.
- (bool)prepareGradeInput:(const std::string&)pid developMs:(double*)devMs darkMs:(double*)darkMs {
    if (!_activePreview || !_engine) return false;
    if (_gpuDarkroomPhotoId == pid && !pid.empty()) return true;
    const bool direct=_activeRecipeId==originalProfile;
    cf_engine_set_source(_engine,_renderVersion,(direct || _jpegDisabled) ? 0.f : _activePreview->jpegStrength);
    auto pixels=_activePreview->linearRgba.data();
    NSDictionary* c=_lastFrameOpt.corrections;
    if (!KomaPhoto::valid(c)) return false;
    std::unique_ptr<float,decltype(&free)> corrected(nullptr,&free);
    auto dev=_lastDevOpt;
    const bool useInput = _isRaw && ((!direct && dev.adjustRaw(_activePreview->highlightTrim)) ||
                                     (direct && (dev.hasRawWb() || dev.rawHighlightMode != 0)));
    if (useInput || KomaPhoto::hasCorrections(c)) {
        const size_t bytes=size_t(_prevW)*_prevH*4*sizeof(float);
        corrected.reset(static_cast<float*>(malloc(bytes)));
        if (!corrected) return false;
        memcpy(corrected.get(),pixels,bytes);
        pixels=corrected.get();
        if (useInput) dev.applyRaw(pixels,size_t(_prevW)*_prevH,_activePreview->highlightTrim,!direct);
        if (!KomaPhoto::correct(pixels,_prevW,_prevH,c)) return false;
    }
    if (direct) {
        _gpuNegativePhotoId.clear();
        if (cf_engine_prepare_original(_engine,pixels,_prevW,_prevH,_isRaw,_lastDevOpt.base_exposure_ev,devMs)) return false;
    } else {
        if (_gpuNegativePhotoId!=pid || pid.empty()) {
            if (_loadedRecipeId!=_activeRecipeId) {
                char err[256]{};
                if (cf_engine_load_recipe(_engine,_activeRecipeId.c_str(),err,sizeof(err))) {
                    [self callJS:@"onError" withDict:@{@"message":[NSString stringWithUTF8String:err]}];
                    return false;
                }
                _loadedRecipeId=_activeRecipeId;
            }
            if (cf_engine_develop_negative(_engine,pixels,_prevW,_prevH,&dev,devMs)) return false;
            _gpuNegativePhotoId=pid;
        }
        if (cf_engine_output_darkroom(_engine,&_lastDarkOpt,nullptr,nullptr,darkMs)) return false;
    }
    _gpuDarkroomPhotoId=pid;
    return true;
}

- (bool)ensureGpuDarkroomReadyForPhoto:(const std::string&)pid {
    return [self prepareGradeInput:pid developMs:nullptr darkMs:nullptr];
}

// Saving from the uncropped work surface must never store that surface as
// a thumbnail. Reuse the normal frame cache, or render the saved composition
// without publishing it to the main window or changing the comparison.
- (void)saveCompositionThumbnail:(NSDictionary*)edit photoId:(NSString*)pid {
    dispatch_async(_gpuQueue,^{
        if (!_activePreview || !_engine || _activePreview->photoId!=pid.UTF8String) return;
        CFFilmFrameOptions frame{};
        cf_parse_film_frame_options(edit,_currentCapturedAt,pid,&frame,_currentMetadata);
        frame.recipe_id=frame_stock_id(_activeRecipeId);
        frame.format_width_mm=_lastDevOpt.format_width_mm;
        KomaGradeOptions grade{};
        parse_grading_options(edit[@"grading"],&grade);
        auto key=make_frame_cache_key(pid.UTF8String,_activeRecipeId,_lastDevOpt,_lastDarkOpt,grade,frame,_renderVersion,_jpegDisabled,self.softProofMode);
        NSData* jpg=nil;
        if (![self lookupFrameCache:key outJpeg:&jpg outHist:nullptr outInset:nullptr]) {
            if (![self ensureGpuDarkroomReadyForPhoto:pid.UTF8String]) return;
            std::vector<float> pixels(size_t(_prevW)*_prevH*4);
            CFHistogramData hist{};
            CFFrameInset inset{};
            if (render_grade_to_display(_engine,_renderVersion,&grade,self.softProofMode,pixels.data(),&hist,nullptr)) return;
            jpg=finish_preview(*_activePreview,_renderVersion==1,frame,pixels.data(),hist,inset,nullptr,false,_renderVersion>=8);
            if (!jpg.length) return;
            [self storeFrameCache:key jpeg:jpg hist:histogram_to_dict(hist) inset:inset];
        }
        [self updateThumbnail:jpg photoId:pid];
    });
}

- (void)loadPhotoById:(NSString*)photoId {
    [self loadPhotoById:photoId fallbackEdit:nil prefetchIds:nil];
}

- (void)loadPhotoById:(NSString*)photoId
         fallbackEdit:(NSDictionary*)fallbackEdit
          prefetchIds:(NSArray<NSString*>*)prefetchIds {
    uint64_t loadTicket = ++_latestLoadTicket;
    NSDictionary* fbCopy = [fallbackEdit isKindOfClass:[NSDictionary class]] ? [fallbackEdit copy] : nil;
    NSArray<NSString*>* pfCopy = [prefetchIds isKindOfClass:[NSArray class]] ? [prefetchIds copy] : nil;

    dispatch_async(_libQueue, ^{
        if (loadTicket != _latestLoadTicket.load()) return;
        NSDictionary* row = [self.library photoById:photoId];
        if (!row || ![row[@"exists"] boolValue]) {
            [self callJS:@"onLoadFailed" withDict:@{@"id":photoId,@"message":@"原片离线，请在图库中重新定位。"}];
            [self pushLibraryRefresh]; return;
        }
        NSString* path = row[@"path"];
        NSString* editJson = _pendingWrites[photoId] ?: row[@"editJson"] ?: @"";

        id parsedEditObj = [NSNull null];
        NSDictionary* effectiveEdit = fbCopy.count ? fbCopy : @{
            @"recipeId": @"portra400_documentary", @"renderVersion": @(CF_RENDER_VERSION), @"stockCalibration": @"statusM1",
            @"filmDisabled": @(_directForImport.load()),
        };
        if (editJson.length && ![editJson isEqual:@"{}"]) {
            NSData* ed = [editJson dataUsingEncoding:NSUTF8StringEncoding];
            id obj = [NSJSONSerialization JSONObjectWithData:ed options:0 error:nil];
            if (!valid_catalog_edit(obj)) {
                [self callJS:@"onLoadFailed" withDict:@{@"id":photoId,@"message":@"编辑记录损坏或版本不兼容，已保留原记录。"}];
                return;
            }
            if ([obj count]) {
                parsedEditObj = obj;
                effectiveEdit = obj;
            }
        }

        NSString* fileName = path.lastPathComponent;
        std::string pidStr = photoId ? photoId.UTF8String : "";

        // Parse effective Metal parameters once so frameKey is 100% deterministic across nil / fallback / saved edits!
        std::string rid = profile_for_edit(effectiveEdit);
        KomaDevelopOptions dev = develop_options(effectiveEdit, 0.0f);

        const int version = render_version(effectiveEdit);
        const bool legacy = version == 1;
        CFDarkroomOptions dark = darkroom_options(effectiveEdit);

        KomaGradeOptions gopt{};
        NSDictionary* gdict = (effectiveEdit && [effectiveEdit[@"grading"] isKindOfClass:[NSDictionary class]])
            ? effectiveEdit[@"grading"] : nil;
        parse_grading_options(gdict, &gopt);

        std::string extractedDateStr = cf_extract_photo_date_ymd(path, row[@"capturedAt"]);
        NSString* extractedDateNS = [NSString stringWithUTF8String:extractedDateStr.c_str()];

        CFFilmFrameOptions fopt{};
        NSDictionary* metadata = cf_photo_metadata(path);
        cf_parse_film_frame_options(effectiveEdit, extractedDateNS, photoId ?: fileName, &fopt, metadata);
        fopt.recipe_id = frame_stock_id(rid);
        fopt.format_width_mm = dev.format_width_mm;

        const CFSoftProofMode activeProof = self.softProofMode;
        std::string frameKey = make_frame_cache_key(pidStr, rid, dev, dark, gopt, fopt, version, jpeg_disabled(effectiveEdit), activeProof);

        // Decode on dedicated concurrent _decodeQueue (or 0 ms hit from _previewLRU / coalesced prefetch!)
        dispatch_async(_decodeQueue, ^{
            if (loadTicket != _latestLoadTicket.load()) return;
            auto tDecode0 = std::chrono::steady_clock::now();
            bool cacheHitPreview = false;
            std::shared_ptr<DecodedPreviewEntry> entry = [self acquirePreviewAtPath:path photoId:photoId hitCache:&cacheHitPreview];
            if (loadTicket != _latestLoadTicket.load()) return;
            if (!entry || !entry->matches(path)) {
                [self callJS:@"onLoadFailed" withDict:@{@"id":photoId,@"message": [NSString stringWithFormat:@"无法读取照片：%@", fileName]}];
                return;
            }
            double decodeMs = cacheHitPreview ? 0.0 : std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tDecode0).count();
            KomaDevelopOptions devWithEv = dev;
            devWithEv.base_exposure_ev = entry->meteredEv(legacy);

            // Check rendered frame LRU cache (< 10 ms instant switch for already-viewed photos!)
            NSData* cachedFrameJpg = nil;
            NSDictionary* cachedHist = nil;
            CFFrameInset cachedInset{};
            bool hitFrame = [self lookupFrameCache:frameKey outJpeg:&cachedFrameJpg outHist:&cachedHist outInset:&cachedInset];

            NSData* original=entry->original(legacy,fopt.corrections,version>=8);
            uint64_t origVer = ++_frameSeq;
            {
                std::lock_guard<std::mutex> lk(_imgMutex);
                _origJpeg = original;
                _originalVersion=origVer;
                if (hitFrame) _frameJpeg = cachedFrameJpg;
            }

            // Keep export tied to the visible photo while a new RAW is decoding.
            dispatch_async(dispatch_get_main_queue(), ^{
                if (loadTicket != self->_latestLoadTicket.load()) return;
                self.currentPhotoId = photoId;
                self.currentPhotoPath = path;
                self->_currentSourceSize=CGSizeMake([row[@"width"] intValue],[row[@"height"] intValue]);
                self->_currentSourceMetadata=metadata;
            });
            NSArray* variantsList = [self.library variantsForPhotoId:photoId] ?: @[];
            // Notify JS immediately with skipAutoDevelop=YES (native renders directly, zero extra round-trip!)
            [self callJS:@"onPhotoLoaded" withDict:@{
                @"photoId": photoId ?: @"",
                @"fileName": fileName,
                @"origWidth": @(entry->width),
                @"origHeight": @(entry->height),
                @"sourceWidth":row[@"width"] ?: @0,
                @"sourceHeight":row[@"height"] ?: @0,
                @"isRaw": @(entry->isRaw != 0),
                @"isJpeg": @(entry->jpegStrength > 0.0f),
                @"autoEv": @(devWithEv.base_exposure_ev),
                @"version": @(origVer),
                @"camera": row[@"camera"] ?: @"",
                @"capturedAt": row[@"capturedAt"] ?: @"",
                @"metadata": metadata,
                @"extractedDate": extractedDateNS ?: @"",
                @"rating": row[@"rating"] ?: @0,
                @"colorTag": row[@"colorTag"] ?: @0,
                @"favorite": row[@"favorite"] ?: @NO,
                @"savedEdit": parsedEditObj,
                @"effectiveEdit": effectiveEdit,
                @"variants": variantsList,
                @"skipAutoDevelop": @YES,
            }];

            if (hitFrame) {
                uint64_t frameVer = ++_frameSeq;
                [self callJS:@"onFrameRendered" withDict:@{
                    @"version": @(frameVer), @"originalVersion": @(origVer),
                    @"photoId": photoId ?: @"",
                    @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_engine)],
                    @"developMs": @(0.0),
                    @"darkroomMs": @(decodeMs),
                    @"gradingMs": @(0.0),
                    @"stage": @"cached",
                    @"histogram": cachedHist ?: [NSNull null],
                    @"frameInset": frame_inset_to_dict(cachedInset),
                }];
                // Update active GPU state asynchronously (and pre-warm GPU cache only if user stays on this photo)
                dispatch_async(_gpuQueue, ^{
                    if (loadTicket != _latestLoadTicket.load()) return;
                    _variantCompareActive = false;
                    _activePreview = entry;
                    _prevW = entry->width;
                    _prevH = entry->height;
                    _isRaw = entry->isRaw;
                    _renderVersion = version;
                    _jpegDisabled = jpeg_disabled(effectiveEdit);
                    _activeRecipeId = rid;
                    _lastDevOpt = devWithEv;
                    _lastDarkOpt = dark;
                    _lastGrading = gopt;
                    _lastFrameOpt = fopt;
                    _currentMetadata = metadata;
                    _currentCapturedAt = extractedDateNS ?: @"";
                    // A cached JPEG doesn't imply GPU textures for the same edit/version.
                    _gpuNegativePhotoId.clear();
                    _gpuDarkroomPhotoId.clear();
#ifdef KOMA_USE_METAL_CANVAS
                    if (!_snapshotMode && self.metalCanvas && _engine) {
                        if ([self prepareGradeInput:pidStr developMs:nullptr darkMs:nullptr]) {
                            if (!_lastGrading.enabled || cf_engine_apply_grading(_engine, &_lastGrading, nullptr, nullptr, nullptr) == 0) {
                                [self updateMetalCanvasTextureUseGraded:_lastGrading.enabled ? 1 : 0 photoId:pidStr];
                            }
                        }
                    }
#endif
                });
                [self prefetchPhotoIds:pfCopy];
                return;
            }

            // Cache miss. Prepare the selected grading input on the GPU queue.
            uint64_t devTicket = ++_latestDevTicket;
            dispatch_async(_gpuQueue, ^{
                if (loadTicket != _latestLoadTicket.load() || devTicket != _latestDevTicket.load() || !_engine) return;
                _variantCompareActive = false;
                _activePreview = entry;
                _prevW = entry->width;
                _prevH = entry->height;
                _isRaw = entry->isRaw;
                _renderVersion = version;
                _jpegDisabled = jpeg_disabled(effectiveEdit);
                _activeRecipeId = rid;
                _lastDevOpt = devWithEv;
                _lastDarkOpt = dark;
                _lastGrading = gopt;
                _lastFrameOpt = fopt;
                _currentMetadata = metadata;
                _currentCapturedAt = extractedDateNS ?: @"";



                double devMs = 0.0, darkMs = 0.0, gradeMs = 0.0;
                std::vector<float> outSrgb(static_cast<size_t>(_prevW) * _prevH * 4);
                CFHistogramData hist{};
                _gpuNegativePhotoId.clear();
                _gpuDarkroomPhotoId.clear();
                if (![self prepareGradeInput:pidStr developMs:&devMs darkMs:&darkMs]) return;
                if (render_grade_to_display(_engine,_renderVersion,&_lastGrading,self.softProofMode,outSrgb.data(),&hist,&gradeMs)) return;
#ifdef KOMA_USE_METAL_CANVAS
                [self updateMetalCanvasTextureUseGraded:_lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

                CFFrameInset frameInset{};
                NSData* aligned=nil;
                NSData* jpg=finish_preview(*_activePreview,_renderVersion==1,_lastFrameOpt,outSrgb.data(),hist,frameInset,&aligned,false,_renderVersion>=8);
                if (!jpg.length) { [self callJS:@"onError" withDict:@{@"message":@"无法生成修整预览"}]; return; }
                NSDictionary* histDict = histogram_to_dict(hist);
                [self storeFrameCache:frameKey jpeg:jpg hist:histDict inset:frameInset];

                uint64_t ver = ++_frameSeq;
                uint64_t originalVersion=[self publishFrame:jpg original:aligned version:ver];
                [self updateThumbnail:jpg photoId:photoId];
                [self callJS:@"onFrameRendered" withDict:@{
                    @"version": @(ver), @"originalVersion": @(originalVersion),
                    @"photoId": photoId ?: @"",
                    @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_engine)],
                    @"developMs": @(devMs),
                    @"darkroomMs": @(darkMs),
                    @"gradingMs": @(gradeMs),
                    @"decodeMs": @(cacheHitPreview ? 0.0 : decodeMs),
                    @"stage": @"develop",
                    @"autoEv": @(_lastDevOpt.base_exposure_ev),
                    @"histogram": histDict,
                    @"frameInset": frame_inset_to_dict(frameInset),
                }];
                [self prefetchPhotoIds:pfCopy];
            });
        });
    });
}

// ---------------------------------------------------------------------------
// JS -> Native Bridge Messages
// ---------------------------------------------------------------------------

- (void)userContentController:(WKUserContentController*)userContentController
      didReceiveScriptMessage:(WKScriptMessage*)message {
    if (![message.body isKindOfClass:[NSDictionary class]]) return;
    NSDictionary* body = (NSDictionary*)message.body;
    NSString* action = body[@"action"];
    for (NSString* key in @[@"edit", @"fallbackEdit", @"fallbackParams"]) {
        NSDictionary* value=body[key];
        if (value && (![value isKindOfClass:NSDictionary.class] || !KomaPhoto::valid(value[@"corrections"]))) {
            [self callJS:@"onError" withDict:@{@"message":@"修整参数无效，请检查裁剪框和修复点。"}];
            return;
        }
    }
    if (!KomaPhoto::valid(body[@"corrections"])) {
        [self callJS:@"onError" withDict:@{@"message":@"修整参数无效，请检查裁剪框和修复点。"}];
        return;
    }

    if ([action isEqualToString:@"debugLog"]) {
        fprintf(stderr, "JS_%s: %s\n",
                [(body[@"level"] ?: @"log") UTF8String],
                [(body[@"msg"] ?: @"") UTF8String]);
        return;
    }

    if ([action isEqualToString:@"ready"]) {
        if (self.pendingSnapshotCommand) {
            NSString* command = self.pendingSnapshotCommand;
            self.pendingSnapshotCommand = nil;
            WKWebView* target = self.webView;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.8 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                if (target == self.webView) [self evalJS:command];
            });
        }
        NSMutableDictionary* info = [NSMutableDictionary dictionaryWithDictionary:@{
            @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_engine)],
        }];
        NSString* mpath = [self.resourceRoot stringByAppendingPathComponent:@"recipes/v1/manifest.json"];
        NSData* mdata = [NSData dataWithContentsOfFile:mpath];
        if (mdata) {
            id mobj = [NSJSONSerialization JSONObjectWithData:mdata options:0 error:nil];
            if ([mobj isKindOfClass:[NSDictionary class]]) info[@"manifest"] = mobj;
        }
        info[@"catalogTitle"]=[self catalogTitle:self.catalogKey];
        info[@"lang"]=[self activeLanguage];
        info[@"openColor"]=@([[NSBundle.mainBundle objectForInfoDictionaryKey:@"KomaLibraryName"] hasPrefix:@"Koma Color"]);
        info[@"gradePresets"]=read_grade_presets(self.catalogRoot) ?: NSNull.null;
        info[@"mountPresets"] = [NSUserDefaults.standardUserDefaults arrayForKey:@"mountPresets"] ?: @[];
#ifdef KOMA_USE_METAL_CANVAS
        info[@"metalCanvas"] = @(!_snapshotMode && self.metalCanvas != nil);
#else
        info[@"metalCanvas"] = @NO;
#endif
        [self callJS:@"onEngineReady" withDict:info];

        if (self.pendingOpenURLs.count > 0) {
            NSArray<NSURL*>* pending = self.pendingOpenURLs;
            self.pendingOpenURLs = nil;
            [self importURLsAndRefresh:pending openFirst:YES];
        } else {
            [self pushLibraryRefresh];
        }
        return;
    }

    if ([action isEqualToString:@"setLanguage"]) {
        NSString* lang = [body[@"lang"] isKindOfClass:NSString.class] ? body[@"lang"] : @"zh";
        [self applyLanguage:lang notifyWeb:NO];
        return;
    }

    if ([action isEqualToString:@"openFile"] || [action isEqualToString:@"importFiles"]) {
        [self presentImportDialog];
        return;
    }

    if ([action isEqual:@"migrateCatalog"]) { [self menuMigrate:nil]; return; }
    if ([action isEqual:@"switchCatalog"]) { [self menuCatalogs:nil]; return; }
    if ([action isEqual:@"relinkPhoto"] && [body[@"photoId"] isKindOfClass:NSString.class]) {
        [self locatePhoto:body[@"photoId"]]; return;
    }
    if ([action isEqualToString:@"queryLibrary"]) {
        NSDictionary* filt = [body[@"filter"] isKindOfClass:[NSDictionary class]] ? body[@"filter"] : @{@"scope": @"all"};
        self.lastLibraryFilter = filt;
        [self pushLibraryRefresh];
        return;
    }

    if ([action isEqualToString:@"selectPhoto"]) {
        NSString* pid = body[@"photoId"];
        NSDictionary* fbEdit = [body[@"fallbackEdit"] isKindOfClass:[NSDictionary class]] ? body[@"fallbackEdit"] : nil;
        NSArray* pfIds = [body[@"prefetchIds"] isKindOfClass:[NSArray class]] ? body[@"prefetchIds"] : nil;
        if (pid.length > 0) [self loadPhotoById:pid fallbackEdit:fbEdit prefetchIds:pfIds];
        return;
    }

    if ([action isEqual:@"saveGradePresets"]) {
        NSArray* list=body[@"presets"];
        NSArray* old=read_grade_presets(self.catalogRoot);
        BOOL ok=NO;
        if (old && valid_grade_presets(list)) {
            NSData* data=[NSJSONSerialization dataWithJSONObject:list options:0 error:nil];
            ok=[data writeToFile:[self.catalogRoot stringByAppendingPathComponent:@"grade-presets.json"]
                        options:NSDataWritingAtomic error:nil];
        }
        [self callJS:@"onGradePresets" withDict:@{@"ok":@(ok),@"list":ok ? list : (old ?: NSNull.null)}];
        return;
    }

    if ([action isEqualToString:@"saveMountPresets"]) {
        NSArray* presets = body[@"presets"];
        if ([presets isKindOfClass:NSArray.class] && [NSPropertyListSerialization propertyList:presets
                isValidForFormat:NSPropertyListBinaryFormat_v1_0]) {
            [NSUserDefaults.standardUserDefaults setObject:presets forKey:@"mountPresets"];
        }
        return;
    }

    if ([action isEqualToString:@"saveEdit"]) {
        NSString* pid = body[@"photoId"] ?: self.currentPhotoId;
        NSString* vid = [body[@"variantId"] isKindOfClass:[NSString class]] ? body[@"variantId"] : nil;
        NSDictionary* editObj = body[@"edit"];
        if (pid.length > 0 && [editObj isKindOfClass:[NSDictionary class]]) {
            NSData* jd = [NSJSONSerialization dataWithJSONObject:editObj options:0 error:nil];
            NSString* jstr = jd ? [[NSString alloc] initWithData:jd encoding:NSUTF8StringEncoding] : nil;
            if (jstr) {
                if ([body[@"refreshThumbnail"] boolValue]) [self saveCompositionThumbnail:editObj photoId:pid];
                dispatch_async(_libQueue, ^{
                    if ([self.library saveEditJSON:jstr forPhotoId:pid]) [_pendingWrites removeObjectForKey:pid];
                    else _pendingWrites[pid]=jstr;
                    if (vid.length > 0) [self.library saveVariantEditJSON:jstr forVariantId:vid];
                    _saveFailed=(_pendingWrites.count!=0);
                    if (_saveFailed) [self callJS:@"onError" withDict:@{@"message":@"未能保存编辑，请检查图库位置和可用空间。"}];
                });
            }
        }
        return;
    }

    if ([action isEqualToString:@"createVariant"]) {
        NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
        NSString* name = [body[@"name"] isKindOfClass:[NSString class]] ? body[@"name"] : @"虚拟副本";
        NSDictionary* currentEdit = [body[@"currentEdit"] isKindOfClass:[NSDictionary class]] ? body[@"currentEdit"] : nil;
        NSDictionary* newEdit = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : currentEdit;
        if (!pid.length || !newEdit || !valid_catalog_edit(newEdit)) return;
        dispatch_async(_libQueue, ^{
            NSArray* existing = [self.library variantsForPhotoId:pid];
            if (existing.count == 0 && currentEdit && valid_catalog_edit(currentEdit)) {
                NSData* cjd = [NSJSONSerialization dataWithJSONObject:currentEdit options:0 error:nil];
                NSString* cjstr = cjd ? [[NSString alloc] initWithData:cjd encoding:NSUTF8StringEncoding] : @"{}";
                NSString* primaryName = [body[@"primaryName"] isKindOfClass:[NSString class]] ? body[@"primaryName"] : @"主方案";
                [self.library createVariantForPhotoId:pid name:primaryName editJSON:cjstr];
            }
            NSData* njd = [NSJSONSerialization dataWithJSONObject:newEdit options:0 error:nil];
            NSString* njstr = njd ? [[NSString alloc] initWithData:njd encoding:NSUTF8StringEncoding] : @"{}";
            NSDictionary* created = [self.library createVariantForPhotoId:pid name:name editJSON:njstr];
            if (created) {
                [self.library saveEditJSON:njstr forPhotoId:pid];
            }
            NSArray* updated = [self.library variantsForPhotoId:pid] ?: @[];
            [self callJS:@"onVariantsUpdated" withDict:@{
                @"photoId": pid,
                @"variants": updated,
                @"activeVariantId": created[@"id"] ?: @"",
            }];
        });
        return;
    }

    if ([action isEqualToString:@"renameVariant"]) {
        NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
        NSString* vid = [body[@"variantId"] isKindOfClass:[NSString class]] ? body[@"variantId"] : nil;
        NSString* name = [body[@"name"] isKindOfClass:[NSString class]] ? body[@"name"] : nil;
        if (!pid.length || !vid.length || !name.length) return;
        dispatch_async(_libQueue, ^{
            [self.library renameVariantId:vid toName:name];
            NSArray* updated = [self.library variantsForPhotoId:pid] ?: @[];
            [self callJS:@"onVariantsUpdated" withDict:@{@"photoId": pid, @"variants": updated}];
        });
        return;
    }

    if ([action isEqualToString:@"upgradePreviewHD"]) {
        NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
        uint32_t reqEdge = body[@"maxEdge"] ? std::clamp<uint32_t>([body[@"maxEdge"] unsignedIntValue], 1800u, 3200u) : 3200u;
        NSString* path = self.currentPhotoPath;
        if (!pid.length || !path.length || ![pid isEqualToString:self.currentPhotoId] || _pressure.load()) return;
        dispatch_async(_decodeQueue, ^{
            if (_pressure.load()) return;
            dispatch_semaphore_wait(_decodeSem, DISPATCH_TIME_FOREVER);
            std::shared_ptr<DecodedPreviewEntry> hdEntry;
            @autoreleasepool {
                hdEntry = [self decodePreviewSyncAtPath:path photoId:pid maxEdge:reqEdge];
            }
            dispatch_semaphore_signal(_decodeSem);
            if (!hdEntry) return;
            dispatch_async(_gpuQueue, ^{
                if (!_activePreview || _activePreview->photoId != pid.UTF8String) return;
                if (std::max(hdEntry->width, hdEntry->height) <= std::max(_prevW, _prevH)) return;
                _activePreview = hdEntry;
                _prevW = hdEntry->width;
                _prevH = hdEntry->height;
                _gpuNegativePhotoId.clear();
                _gpuDarkroomPhotoId.clear();
                {
                    std::lock_guard<std::mutex> lk(_imgMutex);
                    _origJpeg = hdEntry->origJpeg;
                }
                [self callJS:@"onPreviewHDReady" withDict:@{
                    @"photoId": pid,
                    @"width": @(hdEntry->width),
                    @"height": @(hdEntry->height),
                }];
            });
        });
        return;
    }

    if ([action isEqualToString:@"exportAllVariants"]) {
        NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
        NSString* path = self.currentPhotoPath;
        if (!pid.length || !path.length || _batchActive || _singleActive) return;
        const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = NO;
        panel.canChooseDirectories = YES;
        panel.canCreateDirectories = YES;
        panel.title = en ? @"Export All Virtual Copies" : @"导出当前照片的全部虚拟副本";
        panel.prompt = en ? @"Export All" : @"全部导出";
        KomaOutputView* accessory = [[KomaOutputView alloc] initWithPanel:panel];
        panel.accessoryView = accessory;
        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
            if (resp != NSModalResponseOK || !panel.URL) return;
            NSURL* dirURL = panel.URL;
            NSString* fmt = [accessory tagName];
            NSString* ext = [accessory fileExtension];
            NSDictionary* expOpts = [accessory settings];
            dispatch_async(self->_libQueue, ^{
                NSArray* variants = [self.library variantsForPhotoId:pid];
                if (!variants.count) return;
                NSString* stem = path.lastPathComponent.stringByDeletingPathExtension;
                self->_batchActive = true;
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
                    int okCnt = 0;
                    int total = (int)variants.count;
                    for (int idx = 0; idx < total; ++idx) @autoreleasepool {
                        NSDictionary* v = variants[idx];
                        NSString* vname = [v[@"name"] isKindOfClass:NSString.class] ? v[@"name"] : [NSString stringWithFormat:@"v%d", idx + 1];
                        NSMutableCharacterSet* bad = [NSMutableCharacterSet characterSetWithCharactersInString:@"/\\:*?\"<>|"];
                        [bad formUnionWithCharacterSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
                        NSString* safe = [[vname componentsSeparatedByCharactersInSet:bad] componentsJoinedByString:@"_"];
                        if (!safe.length) safe = [NSString stringWithFormat:@"v%d", idx + 1];
                        NSURL* target = [dirURL URLByAppendingPathComponent:[NSString stringWithFormat:@"%@_%@.%@", stem, safe, ext]];
                        NSMutableDictionary* p = [v[@"edit"] isKindOfClass:NSDictionary.class] ? [v[@"edit"] mutableCopy] : [NSMutableDictionary dictionary];
                        if (expOpts.count) p[@"exportOptions"] = expOpts;
                        ExportDestination dest(dirURL);
                        NSURL* saved = nil;
                        if ([self exportPhoto:path photoId:pid params:p formatTag:fmt targetURL:target savedURL:&saved destination:&dest]) {
                            ++okCnt;
                        }
                    }
                    self->_batchActive = false;
                    NSString* msg = en
                        ? [NSString stringWithFormat:@"Exported %d/%d virtual copies", okCnt, total]
                        : [NSString stringWithFormat:@"已导出 %d/%d 个虚拟副本", okCnt, total];
                    [self callJS:@"onToast" withDict:@{@"message": msg}];
                });
            });
        }];
        return;
    }

    if ([action isEqualToString:@"deleteVariant"]) {
        NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
        NSString* vid = [body[@"variantId"] isKindOfClass:[NSString class]] ? body[@"variantId"] : nil;
        if (!pid.length || !vid.length) return;
        dispatch_async(_libQueue, ^{
            [self.library deleteVariantId:vid];
            NSArray* updated = [self.library variantsForPhotoId:pid] ?: @[];
            [self callJS:@"onVariantsUpdated" withDict:@{
                @"photoId": pid,
                @"variants": updated,
                @"deletedId": vid,
            }];
        });
        return;
    }

    if ([action isEqualToString:@"compareVariant"]) {
        NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
        NSString* vid = [body[@"variantId"] isKindOfClass:[NSString class]] ? body[@"variantId"] : @"";
        NSString* label = [body[@"label"] isKindOfClass:[NSString class]] ? body[@"label"] : @"对照方案";
        NSDictionary* vedit = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : nil;
        if (!pid.length || !vedit || !valid_catalog_edit(vedit)) return;
        dispatch_async(_gpuQueue, ^{
            if (!_activePreview || !_engine || _activePreview->photoId != pid.UTF8String) return;
            const int vver = render_version(vedit);
            const bool vJpegOff = jpeg_disabled(vedit);
            std::string vrid = profile_for_edit(vedit);
            const bool vDirect = (vrid == originalProfile);
            KomaDevelopOptions vdev = develop_options(vedit, _activePreview->meteredEv(vver == 1));
            CFDarkroomOptions vdark = darkroom_options(vedit);
            KomaGradeOptions vgrade{};
            parse_grading_options([vedit[@"grading"] isKindOfClass:[NSDictionary class]] ? vedit[@"grading"] : nil, &vgrade);
            CFFilmFrameOptions vframe{};
            cf_parse_film_frame_options(vedit, _currentCapturedAt, pid, &vframe, _currentMetadata);
            vframe.recipe_id = frame_stock_id(vrid);
            vframe.format_width_mm = vdev.format_width_mm;

            // Render target variant into preview float buffers without mutating active edit state
            cf_engine_set_source(_engine, vver, (vDirect || vJpegOff) ? 0.f : _activePreview->jpegStrength);
            auto pixels = _activePreview->linearRgba.data();
            std::unique_ptr<float,decltype(&free)> corrected(nullptr,&free);
            const bool useInput = _isRaw && !vDirect && vdev.adjustRaw(_activePreview->highlightTrim);
            if (useInput || KomaPhoto::hasCorrections(vframe.corrections)) {
                const size_t bytes = size_t(_prevW) * _prevH * 4 * sizeof(float);
                corrected.reset(static_cast<float*>(malloc(bytes)));
                if (!corrected) return;
                memcpy(corrected.get(), pixels, bytes);
                pixels = corrected.get();
                if (useInput) vdev.applyRaw(pixels, size_t(_prevW) * _prevH, _activePreview->highlightTrim);
                if (!KomaPhoto::correct(pixels, _prevW, _prevH, vframe.corrections)) return;
            }
            bool renderOk = false;
            if (vDirect) {
                renderOk = (cf_engine_prepare_original(_engine, pixels, _prevW, _prevH, _isRaw, vdev.base_exposure_ev, nullptr) == 0);
            } else {
                if (_loadedRecipeId != vrid) {
                    char err[256]{};
                    if (cf_engine_load_recipe(_engine, vrid.c_str(), err, sizeof(err)) != 0) return;
                    _loadedRecipeId = vrid;
                }
                renderOk = (cf_engine_develop_negative(_engine, pixels, _prevW, _prevH, &vdev, nullptr) == 0) &&
                           (cf_engine_output_darkroom(_engine, &vdark, nullptr, nullptr, nullptr) == 0);
            }
            // Engine cache now holds the compare variant; clear active GPU markers so next active render re-binds cleanly.
            _gpuNegativePhotoId.clear();
            _gpuDarkroomPhotoId.clear();
            if (!renderOk) return;

            std::vector<float> outDisplay(size_t(_prevW) * _prevH * 4);
            CFHistogramData dummyHist{};
            const CFSoftProofMode proof = (vver >= 8) ? self.softProofMode : CF_SOFT_PROOF_NONE;
            if (render_grade_to_display(_engine, vver, &vgrade, proof, outDisplay.data(), &dummyHist, nullptr) != 0) return;

#ifdef KOMA_USE_METAL_CANVAS
            std::shared_ptr<float> cmpLinP3;
            uint32_t cmpW = _prevW, cmpH = _prevH;
            if (!_snapshotMode && self.metalCanvas) {
                std::vector<float> rawP3(size_t(_prevW) * _prevH * 4);
                if (cf_engine_output_transform(_engine, vgrade.enabled ? 1 : 0, CF_COLOR_SPACE_EXTENDED_LINEAR_P3, proof, rawP3.data(), nullptr) == 0) {
                    KomaPhoto::Plane vplane(_prevW, _prevH, vframe.corrections);
                    if (vplane.identity()) {
                        float* copy = static_cast<float*>(malloc(rawP3.size() * sizeof(float)));
                        if (copy) {
                            memcpy(copy, rawP3.data(), rawP3.size() * sizeof(float));
                            cmpLinP3 = std::shared_ptr<float>(copy, free);
                        }
                    } else {
                        float* mapped = KomaPhoto::project_extended(rawP3.data(), vplane);
                        if (mapped) {
                            cmpLinP3 = std::shared_ptr<float>(mapped, free);
                            cmpW = static_cast<uint32_t>(vplane.width);
                            cmpH = static_cast<uint32_t>(vplane.height);
                        }
                    }
                }
            }
#endif
            CFFrameInset vInset{};
            NSData* vJpg = finish_preview(*_activePreview, vver == 1, vframe, outDisplay.data(), dummyHist, vInset, nullptr, false, vver >= 8);
            if (!vJpg.length) return;
            uint64_t ver = ++_frameSeq;
            {
                std::lock_guard<std::mutex> lk(_imgMutex);
                _variantCompareJpeg = vJpg;
            }
            _variantCompareActive = true;
#ifdef KOMA_USE_METAL_CANVAS
            if (cmpLinP3) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (!self.metalCanvas) return;
                    [self.metalCanvas uploadRGBAFloat32Buffer:cmpLinP3.get() width:cmpW height:cmpH isCompare:YES];
                });
            }
#endif
            [self callJS:@"onVariantCompareReady" withDict:@{
                @"active": @YES,
                @"photoId": pid,
                @"variantId": vid,
                @"label": label,
                @"version": @(ver),
            }];
        });
        return;
    }

    if ([action isEqualToString:@"clearVariantCompare"]) {
        NSString* pid = self.currentPhotoId;
        dispatch_async(_gpuQueue, ^{
            _variantCompareActive = false;
            {
                std::lock_guard<std::mutex> lk(_imgMutex);
                _variantCompareJpeg = nil;
            }
#ifdef KOMA_USE_METAL_CANVAS
            _canvasComparePhotoId.clear();
            _canvasCompareGeomKey.clear();
            if (_activePreview && _engine && pid.length && _activePreview->photoId == pid.UTF8String) {
                if ([self ensureGpuDarkroomReadyForPhoto:pid.UTF8String]) {
                    if (!_lastGrading.enabled || cf_engine_apply_grading(_engine, &_lastGrading, nullptr, nullptr, nullptr) == 0) {
                        [self updateMetalCanvasTextureUseGraded:_lastGrading.enabled ? 1 : 0 photoId:pid.UTF8String];
                    }
                }
            }
#endif
            [self callJS:@"onVariantCompareReady" withDict:@{@"active": @NO, @"photoId": pid ?: @""}];
        });
        return;
    }

    if ([action isEqualToString:@"pasteMount"]) {
        NSArray* ids = body[@"photoIds"];
        NSDictionary* mount = body[@"mount"];
        NSDictionary* fallback = body[@"fallbackEdit"];
        if (![ids isKindOfClass:NSArray.class] || ![mount isKindOfClass:NSDictionary.class] ||
            ![fallback isKindOfClass:NSDictionary.class]) return;
        dispatch_async(_libQueue, ^{
            NSMutableDictionary* edits=[NSMutableDictionary dictionary];
            for (NSString* pid in ids) {
                @autoreleasepool {
                    NSDictionary* row = [self.library photoById:pid];
                    if (!row) continue;
                    NSString* json = _pendingWrites[pid] ?: row[@"editJson"];
                    NSDictionary* saved = json.length && ![json isEqual:@"{}"] ? [NSJSONSerialization
                        JSONObjectWithData:[json dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil] : fallback;
                    if (!valid_catalog_edit(saved)) continue;
                    NSMutableDictionary* edit = [saved mutableCopy];
                    NSMutableDictionary* next = [mount mutableCopy];
                    NSMutableDictionary* values = [edit[@"mount"][@"values"] mutableCopy] ?: [NSMutableDictionary dictionary];
                    values[@"signature"] = mount[@"values"][@"signature"];
                    next[@"values"] = values;
                    edit[@"mount"] = next;
                    edit[@"withMat"] = @0;
                    edit[@"filmBorder"] = @([mount[@"style"] isEqual:@"film"]);
                    NSData* data = [NSJSONSerialization dataWithJSONObject:edit options:0 error:nil];
                    if (data) edits[pid]=[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
                }
            }
            if (edits.count!=ids.count || ![self.library saveEditBatch:edits]) { [self catalogWriteFailed]; return; }
            NSInteger count=edits.count;
            [self callJS:@"onLibraryData" withDict:[self.library queryLibrary:self.lastLibraryFilter]];
            [_pendingWrites removeObjectsForKeys:ids]; _saveFailed=(_pendingWrites.count!=0);
            [self callJS:@"onToast" withDict:@{@"message":[NSString stringWithFormat:@"已为 %ld 张照片应用装裱",(long)count]}];
        });
        return;
    }

    if ([action isEqualToString:@"pasteEdit"]) {
        NSArray* pids = body[@"photoIds"];
        NSDictionary* editObj = body[@"edit"];
        if ([pids isKindOfClass:[NSArray class]] && pids.count > 0 && [editObj isKindOfClass:[NSDictionary class]]) {
            dispatch_async(_libQueue, ^{
                // Composition, repairs and RAW calibration belong to the target, even
                // when replacing all portable color and darkroom settings.
                NSMutableDictionary* edits=[NSMutableDictionary dictionary];
                for (NSString* pid in pids) @autoreleasepool {
                    NSDictionary* row=[self.library photoById:pid];
                    if (!row) continue;
                    NSString* json=_pendingWrites[pid] ?: row[@"editJson"];
                    NSDictionary* saved=json.length ? [NSJSONSerialization JSONObjectWithData:
                        [json dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil] : @{};
                    if (!valid_catalog_edit(saved)) continue;
                    NSMutableDictionary* next=[editObj mutableCopy];
                    next[@"corrections"]=saved[@"corrections"];
                    next[@"rawGray"]=[row[@"isRaw"] boolValue] && render_version(next)>=7 &&
                        render_version(saved)>=7 ? saved[@"rawGray"] : nil;
                    NSData* data=[NSJSONSerialization dataWithJSONObject:next options:0 error:nil];
                    if (data) edits[pid]=[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
                }
                NSInteger cnt=edits.count;
                if (edits.count!=pids.count || ![self.library saveEditBatch:edits]) { [self catalogWriteFailed]; return; }
                [_pendingWrites removeObjectsForKeys:pids]; _saveFailed=(_pendingWrites.count!=0);
                NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                [self callJS:@"onLibraryData" withDict:snap];
                [self callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:@"已将胶卷与色彩配方应用到 %ld 张照片", (long)cnt]}];
            });
        }
        return;
    }

    if ([action isEqualToString:@"updateMeta"]) {
        NSArray* pids = body[@"photoIds"];
        NSNumber* rating = body[@"rating"];
        NSNumber* colorTag = body[@"colorTag"];
        NSNumber* fav = body[@"favorite"];
        if ([pids isKindOfClass:[NSArray class]] && pids.count > 0) {
            dispatch_async(_libQueue, ^{
                if (![self.library updateMetaForPhotoIds:pids rating:rating colorTag:colorTag favorite:fav]) { [self catalogWriteFailed]; return; }
                NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                [self callJS:@"onLibraryData" withDict:snap];
            });
        }
        return;
    }

    if ([action isEqualToString:@"createAlbum"]) {
        NSString* name = body[@"name"];
        if (name.length > 0) {
            dispatch_async(_libQueue, ^{
                if (![self.library createAlbumWithName:name]) { [self catalogWriteFailed]; return; }
                NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                [self callJS:@"onLibraryData" withDict:snap];
            });
        }
        return;
    }

    if ([action isEqualToString:@"deleteAlbum"]) {
        NSString* aid = body[@"albumId"];
        if (aid.length > 0) {
            dispatch_async(_libQueue, ^{
                if (![self.library deleteAlbum:aid]) { [self catalogWriteFailed]; return; }
                NSMutableDictionary* remaining = [self.lastLibraryFilter mutableCopy];
                remaining[@"scope"] = @"all";
                [remaining removeObjectForKey:@"albumId"];
                self.lastLibraryFilter = remaining;
                NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                [self callJS:@"onLibraryData" withDict:snap];
            });
        }
        return;
    }

    if ([action isEqualToString:@"addToAlbum"]) {
        NSString* aid = body[@"albumId"];
        NSArray* pids = body[@"photoIds"];
        if (aid.length > 0 && [pids isKindOfClass:[NSArray class]] && pids.count > 0) {
            dispatch_async(_libQueue, ^{
                if (![self.library addPhotoIds:pids toAlbum:aid]) { [self catalogWriteFailed]; return; }
                NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                [self callJS:@"onLibraryData" withDict:snap];
                [self callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:@"已将 %lu 张照片加入相册", (unsigned long)pids.count]}];
            });
        }
        return;
    }

    if ([action isEqualToString:@"removeFromLibrary"]) {
        NSArray* pids = body[@"photoIds"];
        if ([pids isKindOfClass:[NSArray class]] && pids.count > 0) {
            dispatch_async(_libQueue, ^{
                if (![self.library removePhotoIdsFromLibrary:pids]) { [self catalogWriteFailed]; return; }
                [_pendingWrites removeObjectsForKeys:pids]; _saveFailed=(_pendingWrites.count!=0);
                NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                [self callJS:@"onLibraryData" withDict:snap];
                [self callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:@"已从目录移出 %lu 张记录（原片未删除）", (unsigned long)pids.count]}];
            });
        }
        return;
    }

    // Finder and drag imports do not carry the JS fallback edit. Match the current
    // source for unedited photos only. Stored edits always win.
    if ([action isEqual:@"setImportSource"]) {
        _directForImport.store([body[@"filmDisabled"] boolValue]);
        return;
    }
    if ([action isEqualToString:@"develop"]) {
        std::string rid = profile_for_edit(body);
        float userEv = [body[@"userExposureEv"] floatValue];
        float pushStops = [body[@"pushStops"] floatValue];
        float formatMm = [body[@"formatMm"] floatValue];
        int enableGrain = [body[@"enableGrain"] intValue];
        CFDarkroomOptions dark = darkroom_options(body);
        NSDictionary* gradingDict = [body[@"grading"] isKindOfClass:[NSDictionary class]] ? body[@"grading"] : nil;
        NSDictionary* editDict = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : body;
        NSString* activePid = [self.currentPhotoId copy];

        KomaGradeOptions gopt{};
        parse_grading_options(gradingDict, &gopt);

        uint64_t ticket = ++_latestDevTicket;
        dispatch_async(_gpuQueue, ^{
            if (ticket != _latestDevTicket.load() || !_activePreview || !_engine) return;

            KomaDevelopOptions dev=develop_options(editDict,0.f);
            _renderVersion = render_version(editDict);
            _jpegDisabled = jpeg_disabled(editDict);
            dev.base_exposure_ev = _activePreview->meteredEv(_renderVersion == 1);
            dev.user_exposure_ev = userEv;
            dev.push_stops = pushStops;
            dev.format_width_mm = formatMm;
            dev.crop_fraction = 1.0f;
            dev.enable_grain = enableGrain;
            dev.seed = 202;

            CFFilmFrameOptions fopt{};
            cf_parse_film_frame_options(editDict, _currentCapturedAt, activePid, &fopt, _currentMetadata);
            fopt.recipe_id = frame_stock_id(rid);
            fopt.format_width_mm = formatMm;

            _activeRecipeId = rid;
            _lastDevOpt = dev;
            _lastDarkOpt = dark;
            _lastGrading = gopt;
            _lastFrameOpt = fopt;

            double devMs = 0.0, darkMs = 0.0, gradeMs = 0.0;
            std::vector<float> outSrgb(static_cast<size_t>(_prevW) * _prevH * 4);
            CFHistogramData hist{};
            std::string pidStr = activePid ? activePid.UTF8String : "";
            _gpuNegativePhotoId.clear();
            _gpuDarkroomPhotoId.clear();
            if (![self prepareGradeInput:pidStr developMs:&devMs darkMs:&darkMs]) return;
            if (render_grade_to_display(_engine,_renderVersion,&_lastGrading,self.softProofMode,outSrgb.data(),&hist,&gradeMs)) return;
#ifdef KOMA_USE_METAL_CANVAS
            [self updateMetalCanvasTextureUseGraded:_lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

            CFFrameInset frameInset{};
            NSData* aligned=nil;
            NSData* jpg=finish_preview(*_activePreview,_renderVersion==1,_lastFrameOpt,outSrgb.data(),hist,frameInset,&aligned,false,_renderVersion>=8);
            if (!jpg.length) { [self callJS:@"onError" withDict:@{@"message":@"无法生成修整预览"}]; return; }
            NSDictionary* histDict = histogram_to_dict(hist);
            if (!pidStr.empty()) {
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, self.softProofMode);
                [self storeFrameCache:fkey jpeg:jpg hist:histDict inset:frameInset];
            }
            uint64_t ver = ++_frameSeq;
            uint64_t originalVersion=[self publishFrame:jpg original:aligned version:ver];
            [self updateThumbnail:jpg photoId:activePid];
            [self callJS:@"onFrameRendered" withDict:@{
                @"version": @(ver), @"originalVersion": @(originalVersion),
                @"photoId": activePid ?: @"",
                @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_engine)],
                @"developMs": @(devMs),
                @"darkroomMs": @(darkMs),
                @"gradingMs": @(gradeMs),
                @"stage": @"develop",
                @"autoEv": @(_lastDevOpt.base_exposure_ev),
                @"histogram": histDict,
                @"frameInset": frame_inset_to_dict(frameInset),
            }];
        });
        return;
    }

    if ([action isEqualToString:@"darkroom"]) {
        CFDarkroomOptions dark = darkroom_options(body);
        NSDictionary* gradingDict = [body[@"grading"] isKindOfClass:[NSDictionary class]] ? body[@"grading"] : nil;
        NSDictionary* editDict = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : nil;
        NSString* activePid = [self.currentPhotoId copy];

        KomaGradeOptions gopt{};
        if (gradingDict) {
            parse_grading_options(gradingDict, &gopt);
        }

        uint64_t ticket = ++_latestDarkTicket;
        dispatch_async(_gpuQueue, ^{
            if (ticket != _latestDarkTicket.load() || !_activePreview || !_engine) return;
            std::string pidStr = activePid ? activePid.UTF8String : "";
            if (_activeRecipeId==originalProfile) return;

            _lastDarkOpt = dark;
            if (gradingDict) _lastGrading = gopt;
            if (editDict) {
                cf_parse_film_frame_options(editDict, _currentCapturedAt, activePid, &_lastFrameOpt, _currentMetadata);
                _lastFrameOpt.recipe_id = frame_stock_id(_activeRecipeId);
                _lastFrameOpt.format_width_mm = _lastDevOpt.format_width_mm;
            }

            double darkMs = 0.0, gradeMs = 0.0;
            std::vector<float> outSrgb(static_cast<size_t>(_prevW) * _prevH * 4);
            CFHistogramData hist{};
            _gpuDarkroomPhotoId.clear();
            if (![self prepareGradeInput:pidStr developMs:nullptr darkMs:&darkMs]) return;
            if (render_grade_to_display(_engine, _renderVersion, &_lastGrading, self.softProofMode, outSrgb.data(), &hist, &gradeMs)) return;
#ifdef KOMA_USE_METAL_CANVAS
            [self updateMetalCanvasTextureUseGraded:_lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

            CFFrameInset frameInset{};
            NSData* aligned=nil;
            NSData* jpg=finish_preview(*_activePreview,_renderVersion==1,_lastFrameOpt,outSrgb.data(),hist,frameInset,&aligned,false,_renderVersion>=8);
            if (!jpg.length) { [self callJS:@"onError" withDict:@{@"message":@"无法生成修整预览"}]; return; }
            NSDictionary* histDict = histogram_to_dict(hist);
            if (!pidStr.empty()) {
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, self.softProofMode);
                [self storeFrameCache:fkey jpeg:jpg hist:histDict inset:frameInset];
            }
            uint64_t ver = ++_frameSeq;
            uint64_t originalVersion=[self publishFrame:jpg original:aligned version:ver];
            [self callJS:@"onFrameRendered" withDict:@{
                @"version": @(ver), @"originalVersion": @(originalVersion),
                @"photoId": activePid ?: @"",
                @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_engine)],
                @"developMs": @(0.0),
                @"darkroomMs": @(darkMs),
                @"gradingMs": @(gradeMs),
                @"stage": @"darkroom",
                @"histogram": histDict,
                @"frameInset": frame_inset_to_dict(frameInset),
            }];
        });
        return;
    }

    // Sample the actual Metal input of each tool, before JPEG, mat and split view.
    if ([action isEqual:@"cancelSelection"]) { ++_selectionTicket;return; }
    if ([action isEqual:@"selectRegion"]) {
        NSString* pid=[self.currentPhotoId copy];
        int kind=[body[@"kind"] intValue];
        if ((kind!=5 && kind!=6) || !pid.length || ![pid isEqual:body[@"photoId"]]) return;
        uint64_t ticket=++_selectionTicket;
        NSString* root=self.resourceRoot;
        NSNumber* token=body[@"token"];
        // Snapshot the matching preview on the GPU queue, then release the queue immediately.
        dispatch_async(_gpuQueue,^{
            NSData* source=(_activePreview && _activePreview->photoId==pid.UTF8String) ? _activePreview->origJpeg : nil;
            dispatch_async(_selectionQueue,^{ @autoreleasepool {
                if (ticket!=_selectionTicket.load()) return;
                NSString* reason=nil;
                NSString* raster=KomaSelection::generate(source,kind,root,&reason);
                if (ticket!=_selectionTicket.load()) return;
                [self callJS:@"onSelection" withDict:@{@"token":token ?: @0,@"photoId":pid,@"kind":@(kind),
                    @"raster":raster ?: @"", @"reason":reason ?: @""}];
            }});
        });
        return;
    }

    if ([action isEqual:@"gradeSample"]) {
        NSString* pid=[self.currentPhotoId copy];
        if (!pid.length || ![pid isEqual:body[@"photoId"]]) return;
        if ([body[@"stage"] intValue]==9) {
            // Sample the untouched linear decode. Reject clipped or dark patches in the UI.
            dispatch_async(_gpuQueue,^{
                auto entry=_activePreview;
                if (!entry || !entry->isRaw || entry->photoId!=pid.UTF8String) return;
                int w=int(entry->width), h=int(entry->height);
                int x=int([body[@"x"] doubleValue]*w), y=int([body[@"y"] doubleValue]*h);
                NSMutableArray* sample=[NSMutableArray array];
                for (int c=0;c<3;++c) {
                    std::vector<float> v;
                    for (int j=std::max(y-4,0);j<=std::min(y+4,h-1);++j)
                        for (int i=std::max(x-4,0);i<=std::min(x+4,w-1);++i) {
                            float value=entry->linearRgba[(size_t(j)*w+i)*4+c];
                            if (std::isfinite(value)) v.push_back(value);
                        }
                    if (v.empty()) return;
                    auto mid=v.begin()+v.size()/2;
                    std::nth_element(v.begin(),mid,v.end());
                    [sample addObject:@(*mid)];
                }
                [self callJS:@"onGradeSample" withDict:@{@"photoId":pid,@"token":body[@"token"] ?: @0,@"rgb":sample}];
            });
            return;
        }
        KomaGradeOptions probe{};
        parse_grading_options(body[@"grading"],&probe);
        probe.enabled=1;
        probe.tools.diagnostic=std::clamp([body[@"stage"] intValue],1,7);
        dispatch_async(_gpuQueue,^{
            if (!_activePreview || !_engine || ![self ensureGpuDarkroomReadyForPhoto:pid.UTF8String]) return;
            std::vector<float> pixels(size_t(_prevW)*_prevH*4);
            if (render_grade_to_srgb(_engine,_renderVersion,&probe,pixels.data(),nullptr,nullptr)!=0) return;
            int x=int([body[@"x"] doubleValue]*_prevW), y=int([body[@"y"] doubleValue]*_prevH);
            double rgb[3]={}; int n=0;
            for (int j=std::max(y-2,0);j<=std::min(y+2,int(_prevH)-1);++j)
                for (int i=std::max(x-2,0);i<=std::min(x+2,int(_prevW)-1);++i) {
                    for (int k=0;k<3;++k) rgb[k]+=pixels[(j*_prevW+i)*4+k];
                    ++n;
                }
            if (n) [self callJS:@"onGradeSample" withDict:@{@"photoId":pid,@"token":body[@"token"] ?: @0,
                @"rgb":@[@(rgb[0]/n),@(rgb[1]/n),@(rgb[2]/n)]}];
        });
        return;
    }

    // Sub-millisecond Layer 2 Color Grading on cached Stage B print texture!
    if ([action isEqualToString:@"grading"]) {
        NSDictionary* gradingDict = [body[@"grading"] isKindOfClass:[NSDictionary class]] ? body[@"grading"] : nil;
        NSDictionary* editDict = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : nil;
        NSString* activePid = [self.currentPhotoId copy];
        KomaGradeOptions gopt{};
        parse_grading_options(gradingDict, &gopt);

        int view=[body[@"gradeView"] intValue]; // 1/2 clip flags, 4 point range, 8 before, 16 solo compare
        uint64_t ticket = ++_latestGradeTicket;
        dispatch_async(_gpuQueue, ^{
            if (ticket != _latestGradeTicket.load() || !_activePreview || !_engine) return;
            std::string pidStr = activePid ? activePid.UTF8String : "";
            if (![self ensureGpuDarkroomReadyForPhoto:pidStr]) return;
            _lastGrading = gopt;
            if (editDict) {
                cf_parse_film_frame_options(editDict, _currentCapturedAt, activePid, &_lastFrameOpt, _currentMetadata);
                _lastFrameOpt.recipe_id = frame_stock_id(_activeRecipeId);
                _lastFrameOpt.format_width_mm = _lastDevOpt.format_width_mm;
            }

            double gradeMs = 0.0;
            std::vector<float> outSrgb(static_cast<size_t>(_prevW) * _prevH * 4);
            CFHistogramData hist{};
            KomaGradeOptions display=gopt;
            if (view==4 && display.tools.range_h>0) {
                display.enabled=1; display.tools.diagnostic=4;
            }
            if ((view==16 || (view>=32 && view<44)) && [body[@"previewGrade"] isKindOfClass:NSDictionary.class])
                parse_grading_options(body[@"previewGrade"],&display);
            if (view>=32 && view<44 && display.masks) {
                display.enabled=1;
                display.tools.diagnostic=view;
            }
            if (view==8) display.enabled=0;
            if (render_grade_to_display(_engine, _renderVersion, &display, self.softProofMode, outSrgb.data(), &hist, &gradeMs) != 0) return;
#ifdef KOMA_USE_METAL_CANVAS
            if (!view || view == 8) {
                [self updateMetalCanvasTextureUseGraded:display.enabled ? 1 : 0 photoId:pidStr];
            }
#endif

            // Apply the same quantization as the histogram, before framing.
            if (view>=1 && view<=3) for (size_t i=0;i<outSrgb.size();i+=4) {
                float* c=&outSrgb[i];
                bool lo=(view&1) && std::min({c[0],c[1],c[2]})<.5f/255.f;
                bool hi=(view&2) && std::max({c[0],c[1],c[2]})>=254.5f/255.f;
                if (lo||hi) { c[0]=hi; c[1]=.13f; c[2]=lo; }
            }
            CFFrameInset frameInset{};
            NSData* aligned=nil;
            NSData* jpg=finish_preview(*_activePreview,_renderVersion==1,_lastFrameOpt,outSrgb.data(),hist,frameInset,&aligned,view==64,_renderVersion>=8);
            if (!jpg.length) { [self callJS:@"onError" withDict:@{@"message":@"无法生成修整预览"}]; return; }
            NSDictionary* histDict = histogram_to_dict(hist);
            if (!view && !pidStr.empty()) {
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, self.softProofMode);
                [self storeFrameCache:fkey jpeg:jpg hist:histDict inset:frameInset];
            }
            uint64_t ver = ++_frameSeq;
            uint64_t originalVersion=[self publishFrame:jpg original:aligned version:ver];
            [self callJS:@"onFrameRendered" withDict:@{
                @"version": @(ver), @"originalVersion": @(originalVersion),
                @"photoId": activePid ?: @"",
                @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_engine)],
                @"developMs": @(0.0),
                @"darkroomMs": @(0.0),
                @"gradingMs": @(gradeMs),
                @"stage": @"grading", @"gradeView": @(view),
                @"histogram": histDict,
                @"frameInset": frame_inset_to_dict(frameInset),
            }];
        });
        return;
    }

    // Ultra-fast Film Border / Quartz Date Back re-composite on cached Stage B/C texture!
    if ([action isEqualToString:@"framing"]) {
        NSDictionary* editDict = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : body;
        NSString* activePid = [self.currentPhotoId copy];
        uint64_t ticket = ++_latestFrameTicket;
        dispatch_async(_gpuQueue, ^{
            if (ticket != _latestFrameTicket.load() || !_activePreview || !_engine) return;
            std::string pidStr = activePid ? activePid.UTF8String : "";
            if (![self ensureGpuDarkroomReadyForPhoto:pidStr]) return;

            cf_parse_film_frame_options(editDict, _currentCapturedAt, activePid, &_lastFrameOpt, _currentMetadata);
            _lastFrameOpt.recipe_id = frame_stock_id(_activeRecipeId);
            _lastFrameOpt.format_width_mm = _lastDevOpt.format_width_mm;

            double gradeMs = 0.0;
            std::vector<float> outSrgb(static_cast<size_t>(_prevW) * _prevH * 4);
            CFHistogramData hist{};
            if (render_grade_to_display(_engine, _renderVersion, &_lastGrading, self.softProofMode, outSrgb.data(), &hist, &gradeMs) != 0) return;
#ifdef KOMA_USE_METAL_CANVAS
            [self updateMetalCanvasTextureUseGraded:_lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

            CFFrameInset frameInset{};
            NSData* aligned=nil;
            NSData* jpg=finish_preview(*_activePreview,_renderVersion==1,_lastFrameOpt,outSrgb.data(),hist,frameInset,&aligned,false,_renderVersion>=8);
            if (!jpg.length) { [self callJS:@"onError" withDict:@{@"message":@"无法生成修整预览"}]; return; }
            NSDictionary* histDict = histogram_to_dict(hist);
            if (!pidStr.empty()) {
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, self.softProofMode);
                [self storeFrameCache:fkey jpeg:jpg hist:histDict inset:frameInset];
            }
            uint64_t ver = ++_frameSeq;
            uint64_t originalVersion=[self publishFrame:jpg original:aligned version:ver];
            [self callJS:@"onFrameRendered" withDict:@{
                @"version": @(ver), @"originalVersion": @(originalVersion),
                @"photoId": activePid ?: @"",
                @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_engine)],
                @"developMs": @(0.0),
                @"darkroomMs": @(0.0),
                @"gradingMs": @(gradeMs),
                @"stage": @"grading",
                @"histogram": histDict,
                @"frameInset": frame_inset_to_dict(frameInset),
            }];
        });
        return;
    }

    if ([action isEqualToString:@"setSoftProof"]) {
        CFSoftProofMode nextMode = parse_soft_proof_mode(body[@"mode"]);
        self.softProofMode = nextMode;
        NSString* activePid = [self.currentPhotoId copy];
        uint64_t ticket = ++_latestGradeTicket;
        dispatch_async(_gpuQueue, ^{
            if (ticket != _latestGradeTicket.load() || !_activePreview || !_engine) return;
            std::string pidStr = activePid ? activePid.UTF8String : "";
            if (![self ensureGpuDarkroomReadyForPhoto:pidStr]) return;

            double gradeMs = 0.0;
            std::vector<float> outSrgb(static_cast<size_t>(_prevW) * _prevH * 4);
            CFHistogramData hist{};
            if (render_grade_to_display(_engine, _renderVersion, &_lastGrading, nextMode, outSrgb.data(), &hist, &gradeMs) != 0) return;
#ifdef KOMA_USE_METAL_CANVAS
            [self updateMetalCanvasTextureUseGraded:_lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

            CFFrameInset frameInset{};
            NSData* aligned = nil;
            NSData* jpg = finish_preview(*_activePreview, _renderVersion == 1, _lastFrameOpt, outSrgb.data(), hist, frameInset, &aligned, false, _renderVersion >= 8);
            if (!jpg.length) return;
            NSDictionary* histDict = histogram_to_dict(hist);
            if (!pidStr.empty()) {
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, nextMode);
                [self storeFrameCache:fkey jpeg:jpg hist:histDict inset:frameInset];
            }
            uint64_t ver = ++_frameSeq;
            uint64_t originalVersion = [self publishFrame:jpg original:aligned version:ver];
            [self callJS:@"onFrameRendered" withDict:@{
                @"version": @(ver), @"originalVersion": @(originalVersion),
                @"photoId": activePid ?: @"",
                @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_engine)],
                @"developMs": @(0.0),
                @"darkroomMs": @(0.0),
                @"gradingMs": @(gradeMs),
                @"stage": @"grading",
                @"histogram": histDict,
                @"frameInset": frame_inset_to_dict(frameInset),
            }];
        });
        return;
    }

    if ([action isEqualToString:@"syncMetalCanvas"]) {
#ifdef KOMA_USE_METAL_CANVAS
        if (!self.metalCanvas || _snapshotMode) return;
        _metalCanvasEligible = [body[@"active"] boolValue];
        _metalCanvasRect = NSMakeRect([body[@"x"] doubleValue],
                                      [body[@"y"] doubleValue],
                                      [body[@"width"] doubleValue],
                                      [body[@"height"] doubleValue]);
        BOOL holdOrig = [body[@"holdOriginal"] boolValue];
        BOOL comparing = [body[@"comparing"] boolValue] || holdOrig;
        float split = holdOrig ? 1.0f : (body[@"split"] ? [body[@"split"] floatValue] : 0.5f);
        float zoom = body[@"zoom"] ? [body[@"zoom"] floatValue] : 1.0f;
        double panX = body[@"panX"] ? [body[@"panX"] doubleValue] : 0.0;
        double panY = body[@"panY"] ? [body[@"panY"] doubleValue] : 0.0;
        self.metalCanvas.compareEnabled = comparing;
        self.metalCanvas.splitRatio = std::clamp(split, 0.0f, 1.0f);
        self.metalCanvas.zoomScale = std::clamp(zoom, 1.0f, 8.0f);
        self.metalCanvas.panOffset = CGPointMake(panX, panY);
        [self applyMetalCanvasPresentation];
#endif
        return;
    }

    if ([action isEqualToString:@"exportFile"]) {
        if (!self.currentPhotoPath) return;
        [self presentExportDialogWithParams:body];
        return;
    }

    if ([action isEqualToString:@"batchExport"]) {
        NSArray* pids = body[@"photoIds"];
        NSDictionary* fallbackParams = [body[@"fallbackParams"] isKindOfClass:[NSDictionary class]] ? body[@"fallbackParams"] : @{};
        if ([pids isKindOfClass:[NSArray class]] && pids.count > 0) {
            [self presentBatchExportDialogForPhotoIds:pids fallbackParams:fallbackParams];
        }
        return;
    }

    if ([action isEqualToString:@"cancelBatchExport"]) {
        _batchCancelRequested.store(true);
        return;
    }

    if ([action isEqualToString:@"pickReferencePhoto"]) {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.title = @"选择参考图进行智能仿色";
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = NO;
        panel.allowsMultipleSelection = NO;
        panel.allowedContentTypes = @[UTTypeImage];
        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
            if (resp != NSModalResponseOK || !panel.URL) return;
            NSData* refData = [NSData dataWithContentsOfURL:panel.URL];
            if (!refData.length) {
                [self callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"无法读取参考图文件"}];
                return;
            }
            NSString* refName = panel.URL.lastPathComponent ?: @"参考图";
            dispatch_async(_gpuQueue, ^{
                auto entry = _activePreview;
                NSData* srcData = entry ? entry->origJpeg : nil;
                if (!srcData.length) {
                    [self callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"请先打开一张要调色的照片"}];
                    return;
                }
                NSData* thumb = nil;
                auto refStats = KomaReferenceMatch::analyze_image_data(refData, &thumb);
                auto srcStats = KomaReferenceMatch::analyze_image_data(srcData, nullptr);
                NSString* dataUrl = thumb.length
                    ? [@"data:image/jpeg;base64," stringByAppendingString:[thumb base64EncodedStringWithOptions:0]]
                    : @"";
                NSDictionary* res = [self runClosedLoopReferenceMatch:refStats srcStats:srcStats
                                                                entry:*entry thumbDataUrl:dataUrl forAgent:NO];
                if (!res) {
                    [self callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"参考图解码失败，请换一张常见图片格式"}];
                    return;
                }
                NSMutableDictionary* out = [res mutableCopy];
                out[@"name"] = refName;
                [self callJS:@"onReferenceAnalyzed" withDict:out];
            });
        }];
        return;
    }

    if ([action isEqualToString:@"analyzeReferencePhoto"]) {
        NSString* b64 = [body[@"base64"] isKindOfClass:[NSString class]] ? body[@"base64"] : nil;
        NSString* refPath = [body[@"path"] isKindOfClass:[NSString class]] ? body[@"path"] : nil;
        NSString* refName = [body[@"name"] isKindOfClass:[NSString class]] ? body[@"name"] : @"参考图";
        NSData* refData = nil;
        if (b64.length > 0) {
            NSRange comma = [b64 rangeOfString:@","];
            NSString* rawB64 = comma.location != NSNotFound ? [b64 substringFromIndex:comma.location + 1] : b64;
            refData = [[NSData alloc] initWithBase64EncodedString:rawB64 options:NSDataBase64DecodingIgnoreUnknownCharacters];
        } else if (refPath.length > 0) {
            refData = [NSData dataWithContentsOfFile:refPath];
            if (!body[@"name"]) refName = refPath.lastPathComponent;
        }
        if (!refData.length) {
            [self callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"未读取到有效的参考图数据"}];
            return;
        }
        dispatch_async(_gpuQueue, ^{
            auto entry = _activePreview;
            NSData* srcData = entry ? entry->origJpeg : nil;
            if (!srcData.length) {
                [self callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"请先打开一张要调色的照片"}];
                return;
            }
            NSData* thumb = nil;
            auto refStats = KomaReferenceMatch::analyze_image_data(refData, &thumb);
            auto srcStats = KomaReferenceMatch::analyze_image_data(srcData, nullptr);
            NSString* dataUrl = thumb.length
                ? [@"data:image/jpeg;base64," stringByAppendingString:[thumb base64EncodedStringWithOptions:0]]
                : @"";
            NSDictionary* res = [self runClosedLoopReferenceMatch:refStats srcStats:srcStats
                                                            entry:*entry thumbDataUrl:dataUrl forAgent:NO];
            if (!res) {
                [self callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"参考图解码失败，请尝试 JPG / PNG / HEIC 格式"}];
                return;
            }
            NSMutableDictionary* out = [res mutableCopy];
            out[@"name"] = refName;
            [self callJS:@"onReferenceAnalyzed" withDict:out];
        });
        return;
    }

    if ([action isEqualToString:@"mountExternalCatalog"]) {
        [self presentExternalCatalogDialog];
        return;
    }

    if ([action isEqualToString:@"previewDiptych"]) {
        NSString* leftId = [body[@"leftPhotoId"] isKindOfClass:NSString.class] ? body[@"leftPhotoId"] : nil;
        NSString* rightId = [body[@"rightPhotoId"] isKindOfClass:NSString.class] ? body[@"rightPhotoId"] : nil;
        int style = [body[@"style"] intValue];
        double septum = body[@"septum"] ? [body[@"septum"] doubleValue] : 0.022;
        BOOL crop34 = body[@"crop34"] ? [body[@"crop34"] boolValue] : YES;
        if (!leftId.length || !rightId.length) return;
        dispatch_async(_gpuQueue, ^{
            float fmtL = 18.f, fmtR = 18.f;
            std::string ridL, codeL;
            CGImageRef imgL = [self renderPhotoImageForId:leftId fullRes:NO bits16:NO outFormatMm:&fmtL outRecipeId:&ridL outFilmCode:&codeL];
            CGImageRef imgR = [self renderPhotoImageForId:rightId fullRes:NO bits16:NO outFormatMm:&fmtR outRecipeId:nullptr outFilmCode:nullptr];
            if (!imgL || !imgR) {
                if (imgL) CGImageRelease(imgL);
                if (imgR) CGImageRelease(imgR);
                [self callJS:@"onDiptychPreview" withDict:@{@"ok": @NO, @"message": @"无法渲染半格双联预览"}];
                return;
            }
            CFFilmFrameOptions fopt{};
            fopt.recipe_id = ridL.empty() ? "portra400_documentary" : ridL;
            fopt.film_code = codeL.empty() ? "KOMA HALF-FRAME" : codeL;
            fopt.frame_number = 24;
            CGImageRef composed = cf_compose_half_frame_diptych(imgL, imgR, fopt, false, septum, style, crop34);
            CGImageRelease(imgL);
            CGImageRelease(imgR);
            NSData* jpg = composed ? encode_cgimage_to_jpeg(composed, 0.88f) : nil;
            if (composed) CGImageRelease(composed);
            if (!jpg.length) {
                [self callJS:@"onDiptychPreview" withDict:@{@"ok": @NO, @"message": @"双联预览编码失败"}];
                return;
            }
            NSString* dataUrl = [@"data:image/jpeg;base64," stringByAppendingString:[jpg base64EncodedStringWithOptions:0]];
            [self callJS:@"onDiptychPreview" withDict:@{@"ok": @YES, @"dataUrl": dataUrl}];
        });
        return;
    }

    if ([action isEqualToString:@"exportDiptych"]) {
        NSString* leftId = [body[@"leftPhotoId"] isKindOfClass:NSString.class] ? body[@"leftPhotoId"] : nil;
        NSString* rightId = [body[@"rightPhotoId"] isKindOfClass:NSString.class] ? body[@"rightPhotoId"] : nil;
        int style = [body[@"style"] intValue];
        double septum = body[@"septum"] ? [body[@"septum"] doubleValue] : 0.022;
        BOOL crop34 = body[@"crop34"] ? [body[@"crop34"] boolValue] : YES;
        if (!leftId.length || !rightId.length) return;
        NSSavePanel* panel = [NSSavePanel savePanel];
        panel.title = @"导出半格双联拼图";
        panel.nameFieldStringValue = @"Koma_HalfFrame_Diptych.jpg";
        panel.allowedContentTypes = @[UTTypeJPEG, UTTypePNG, UTTypeTIFF];
        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
            if (resp != NSModalResponseOK || !panel.URL) return;
            NSURL* targetURL = panel.URL;
            NSString* ext = targetURL.pathExtension.lowercaseString;
            NSString* fmtTag = [ext isEqualToString:@"png"] ? @"png"
                             : (([ext isEqualToString:@"tif"] || [ext isEqualToString:@"tiff"]) ? @"tiff16" : @"jpg");
            BOOL bits16 = [fmtTag isEqualToString:@"tiff16"];
            [self callJS:@"onToast" withDict:@{@"message": @"正在高分辨率冲印半格双联…"}];
            dispatch_async(_gpuQueue, ^{
                std::string ridL, codeL;
                CGImageRef imgL = [self renderPhotoImageForId:leftId fullRes:YES bits16:bits16 outFormatMm:nullptr outRecipeId:&ridL outFilmCode:&codeL];
                CGImageRef imgR = [self renderPhotoImageForId:rightId fullRes:YES bits16:bits16 outFormatMm:nullptr outRecipeId:nullptr outFilmCode:nullptr];
                if (!imgL || !imgR) {
                    if (imgL) CGImageRelease(imgL);
                    if (imgR) CGImageRelease(imgR);
                    [self callJS:@"onToast" withDict:@{@"message": @"半格双联渲染失败，请检查原片是否在线"}];
                    return;
                }
                CFFilmFrameOptions fopt{};
                fopt.recipe_id = ridL.empty() ? "portra400_documentary" : ridL;
                fopt.film_code = codeL.empty() ? "KOMA HALF-FRAME" : codeL;
                fopt.frame_number = 24;
                CGImageRef composed = cf_compose_half_frame_diptych(imgL, imgR, fopt, bits16, septum, style, crop34);
                CGImageRelease(imgL);
                CGImageRelease(imgR);
                NSURL* saved = nil;
                ExportDestination dest(targetURL.URLByDeletingLastPathComponent);
                bool ok = composed && save_cgimage_to_url(composed, targetURL, fmtTag, &saved, &dest, 0.95);
                if (composed) CGImageRelease(composed);
                [self callJS:@"onToast" withDict:@{@"message": ok
                    ? [NSString stringWithFormat:@"已导出半格双联：%@", saved.lastPathComponent]
                    : dest.message()}];
            });
        }];
        return;
    }

    if ([action isEqualToString:@"exportContactSheet"]) {
        NSArray* pids = [body[@"photoIds"] isKindOfClass:NSArray.class] ? body[@"photoIds"] : nil;
        NSString* title = [body[@"title"] isKindOfClass:NSString.class] ? body[@"title"] : @"KOMA LIGHT TABLE · CONTACT SHEET";
        int theme = [body[@"theme"] intValue];
        if (!pids.count) return;
        NSSavePanel* panel = [NSSavePanel savePanel];
        panel.title = @"导出物理比例灯箱接触印相表";
        panel.nameFieldStringValue = @"Koma_ContactSheet.jpg";
        panel.allowedContentTypes = @[UTTypeJPEG, UTTypePNG, UTTypeTIFF];
        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
            if (resp != NSModalResponseOK || !panel.URL) return;
            NSURL* targetURL = panel.URL;
            NSString* ext = targetURL.pathExtension.lowercaseString;
            NSString* fmtTag = [ext isEqualToString:@"png"] ? @"png"
                             : (([ext isEqualToString:@"tif"] || [ext isEqualToString:@"tiff"]) ? @"tiff16" : @"jpg");
            BOOL bits16 = [fmtTag isEqualToString:@"tiff16"];
            NSArray* capped = pids.count > 48 ? [pids subarrayWithRange:NSMakeRange(0, 48)] : pids;
            [self callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:@"正在冲印 %lu 张接触印相表…", (unsigned long)capped.count]}];
            dispatch_async(_gpuQueue, ^{
                NSMutableArray* items = [NSMutableArray arrayWithCapacity:capped.count];
                std::vector<CGImageRef> owned;
                owned.reserve(capped.count);
                for (NSUInteger i = 0; i < capped.count; ++i) @autoreleasepool {
                    NSString* pid = capped[i];
                    if (![pid isKindOfClass:NSString.class]) continue;
                    float fmtMm = 36.f;
                    std::string code;
                    CGImageRef img = [self renderPhotoImageForId:pid fullRes:NO bits16:bits16 outFormatMm:&fmtMm outRecipeId:nullptr outFilmCode:&code];
                    if (!img) continue;
                    owned.push_back(img);
                    [items addObject:@{
                        @"image": (__bridge id)img,
                        @"formatMm": @(fmtMm),
                        @"frameNum": @(i + 1),
                        @"label": code.empty() ? @"KOMA" : [NSString stringWithUTF8String:code.c_str()],
                    }];
                }
                CGImageRef sheet = cf_render_contact_sheet(items, title, theme, bits16);
                for (CGImageRef r : owned) CGImageRelease(r);
                NSURL* saved = nil;
                ExportDestination dest(targetURL.URLByDeletingLastPathComponent);
                bool ok = sheet && save_cgimage_to_url(sheet, targetURL, fmtTag, &saved, &dest, 0.95);
                if (sheet) CGImageRelease(sheet);
                [self callJS:@"onToast" withDict:@{@"message": ok
                    ? [NSString stringWithFormat:@"已导出灯箱接触印相表：%@", saved.lastPathComponent]
                    : dest.message()}];
            });
        }];
        return;
    }
}

// ---------------------------------------------------------------------------
// Closed-Loop GPU Reference Matching, External Catalog Mount & Composition Helpers
// ---------------------------------------------------------------------------

// GPU queue only: runs analytical 35-stock prediction followed by 3-round real Metal
// closed-loop refinement on a fast ~320px downsampled linear buffer (~30-80ms total).
- (NSDictionary*)runClosedLoopReferenceMatch:(const KomaReferenceMatch::ImageStats&)refStats
                                    srcStats:(const KomaReferenceMatch::ImageStats&)srcStats
                                       entry:(const DecodedPreviewEntry&)entry
                                thumbDataUrl:(NSString*)dataUrl
                                    forAgent:(BOOL)forAgent {
    if (!refStats.valid || !srcStats.valid) return nil;
    if (!_engine || entry.linearRgba.empty() || !entry.width || !entry.height) {
        return forAgent
            ? KomaReferenceMatch::build_agent_match(refStats, srcStats)
            : KomaReferenceMatch::build_proposals(refStats, srcStats, dataUrl);
    }

    // Build a fast ~320px box-downsampled linear RGBA copy once for all Metal trial iterations
    const uint32_t maxDim = std::max(entry.width, entry.height);
    const uint32_t step = std::max<uint32_t>(1, maxDim / 320);
    const uint32_t tw = std::max<uint32_t>(1, entry.width / step);
    const uint32_t th = std::max<uint32_t>(1, entry.height / step);
    std::vector<float> smallLin(size_t(tw) * th * 4, 0.f);
    for (uint32_t y = 0; y < th; ++y) {
        uint32_t sy = std::min(y * step, entry.height - 1);
        for (uint32_t x = 0; x < tw; ++x) {
            uint32_t sx = std::min(x * step, entry.width - 1);
            const float* sp = entry.linearRgba.data() + (size_t(sy) * entry.width + sx) * 4;
            float* dp = smallLin.data() + (size_t(y) * tw + x) * 4;
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 1.f;
        }
    }

    std::string cachedNegKey;
    std::vector<float> outBuf(size_t(tw) * th * 4, 0.f);
    auto renderTrial = [&](NSDictionary* edit) -> KomaReferenceMatch::ImageStats {
        if (!edit || !_engine) return {};
        NSMutableDictionary* p = [edit mutableCopy];
        p[@"renderVersion"] = @(CF_RENDER_VERSION);
        p[@"filmDisabled"] = @NO;
        std::string rid = profile_for_edit(p);
        KomaDevelopOptions dev = develop_options(p, entry.autoEv);
        dev.enable_grain = 0; // Deterministic grain-free trial for clean residual optimization
        CFDarkroomOptions dark = darkroom_options(p);
        KomaGradeOptions grade{};
        parse_grading_options([p[@"grading"] isKindOfClass:NSDictionary.class] ? p[@"grading"] : nil, &grade);

        char err[256]{};
        if (_loadedRecipeId != rid) {
            if (cf_engine_load_recipe(_engine, rid.c_str(), err, sizeof(err)) != 0) return {};
            _loadedRecipeId = rid;
            cachedNegKey.clear();
        }
        std::string negKey = rid + "|" + std::to_string(int(std::lround(dev.user_exposure_ev * 100))) + "|" +
                             std::to_string(int(std::lround(dark.user_warmth * 100))) + "|" +
                             std::to_string(dark.output_mode);
        if (cachedNegKey != negKey) {
            cf_engine_set_source(_engine, CF_RENDER_VERSION, entry.isRaw ? 0.f : entry.jpegStrength);
            std::vector<float> work = smallLin;
            if (entry.isRaw && dev.adjustRaw(entry.highlightTrim)) {
                dev.applyRaw(work.data(), size_t(tw) * th, entry.highlightTrim);
            }
            if (cf_engine_develop_negative(_engine, work.data(), tw, th, &dev, nullptr) != 0) return {};
            if (cf_engine_output_darkroom(_engine, &dark, nullptr, nullptr, nullptr) != 0) return {};
            cachedNegKey = negKey;
        }
        if (render_grade_to_srgb(_engine, CF_RENDER_VERSION, &grade, outBuf.data(), nullptr, nullptr) != 0) return {};
        return KomaReferenceMatch::analyze_float_rgba(outBuf.data(), tw, th, false);
    };

    NSDictionary* out = nil;
    if (forAgent) {
        out = KomaReferenceMatch::build_agent_match(refStats, srcStats, renderTrial);
    } else {
        NSDictionary* base = KomaReferenceMatch::build_proposals(refStats, srcStats, dataUrl);
        out = KomaReferenceMatch::refine_proposals_closed_loop(base, refStats, renderTrial, 3);
    }
    // Always invalidate live preview GPU cache after temporary 320px trial renders
    _gpuNegativePhotoId.clear();
    _gpuDarkroomPhotoId.clear();
    return out;
}

// GPU queue only: render any library photo with its own saved non-destructive edit into a CGImageRef
// for Half-Frame Diptych or Light Table Contact Sheet composition.
- (CGImageRef)renderPhotoImageForId:(NSString*)pid
                            fullRes:(BOOL)fullRes
                             bits16:(BOOL)bits16
                        outFormatMm:(float*)outFmt
                        outRecipeId:(std::string*)outRid
                        outFilmCode:(std::string*)outCode {
    if (!pid.length || !_engine) return nullptr;
    __block NSDictionary* row = nil;
    __block NSString* editJson = nil;
    dispatch_sync(_libQueue, ^{
        row = [self.library photoById:pid];
        editJson = _pendingWrites[pid] ?: row[@"editJson"];
    });
    if (!row || ![row[@"exists"] boolValue]) return nullptr;
    NSString* srcPath = row[@"path"];
    NSDictionary* params = @{@"recipeId": @"portra400_documentary", @"renderVersion": @(CF_RENDER_VERSION), @"stockCalibration": @"statusM1"};
    if (editJson.length && ![editJson isEqualToString:@"{}"]) {
        id parsed = [NSJSONSerialization JSONObjectWithData:[editJson dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
        if (valid_catalog_edit(parsed) && [parsed count]) params = parsed;
    }

    auto preview = [self acquirePreviewAtPath:srcPath photoId:pid hitCache:nullptr];
    if (!preview || !preview->matches(srcPath)) return nullptr;

    float* linBuf = nullptr;
    uint32_t w = 0, h = 0;
    int isRaw = preview->isRaw;
    bool ownedLin = false;
    if (fullRes) {
        int rc = cf_load_image_linear(srcPath.UTF8String, 0, &linBuf, &w, &h, &isRaw);
        if (isRaw && rc != 0) rc = koma_raw(srcPath, 0, &linBuf, &w, &h);
        if (rc != 0 || !linBuf || !w || !h) { cf_free_image(linBuf); return nullptr; }
        ownedLin = true;
    } else {
        w = preview->width;
        h = preview->height;
        linBuf = static_cast<float*>(malloc(size_t(w) * h * 4 * sizeof(float)));
        if (!linBuf) return nullptr;
        memcpy(linBuf, preview->linearRgba.data(), size_t(w) * h * 4 * sizeof(float));
        ownedLin = true;
    }

    const int version = render_version(params);
    const float baseEv = preview->meteredEv(version == 1);
    std::string recipeId = profile_for_edit(params);
    const bool direct = (recipeId == originalProfile);
    float jpegStrength = direct ? 0.f : preview->jpegStrength;
    cf_engine_set_source(_engine, version, (isRaw || jpeg_disabled(params)) ? 0.f : jpegStrength);
    _gpuNegativePhotoId.clear();
    _gpuDarkroomPhotoId.clear();

    char err[256]{};
    if (!direct && _loadedRecipeId != recipeId) {
        if (cf_engine_load_recipe(_engine, recipeId.c_str(), err, sizeof(err)) != 0) {
            if (ownedLin) cf_free_image(linBuf);
            return nullptr;
        }
        _loadedRecipeId = recipeId;
    }

    KomaDevelopOptions dev = develop_options(params, baseEv);
    if (isRaw && ((!direct && dev.adjustRaw(preview->highlightTrim)) || (direct && (dev.hasRawWb() || dev.rawHighlightMode != 0)))) {
        dev.applyRaw(linBuf, size_t(w) * h, preview->highlightTrim, !direct);
    }
    CFDarkroomOptions dark = darkroom_options(params);
    KomaGradeOptions grade{};
    parse_grading_options([params[@"grading"] isKindOfClass:NSDictionary.class] ? params[@"grading"] : nil, &grade);

    NSDictionary* corrections = params[@"corrections"];
    if (KomaPhoto::valid(corrections) && KomaPhoto::hasCorrections(corrections)) {
        KomaPhoto::correct(linBuf, int(w), int(h), corrections);
    }

    const size_t bpp = bits16 ? 8 : 4;
    const size_t bytes = size_t(w) * h * bpp;
    void* outMem = malloc(bytes);
    if (!outMem) { if (ownedLin) cf_free_image(linBuf); return nullptr; }
    CFColorSpace targetSpace = (version >= 8) ? CF_COLOR_SPACE_DISPLAY_P3 : CF_COLOR_SPACE_SRGB;
    CFStringRef cgSpace = KomaOutput::cgColorSpaceName(targetSpace);
    int rc = 0;
    if (version >= 8) {
        rc = direct ? cf_engine_render_original_packed_ex(_engine, linBuf, w, h, 1024, isRaw, baseEv, &grade, targetSpace, outMem, bits16 ? 16 : 8, bytes)
                    : cf_engine_render_packed_ex(_engine, linBuf, w, h, 1024, &dev, &dark, &grade, targetSpace, outMem, bits16 ? 16 : 8, bytes);
    } else {
        rc = direct ? cf_engine_render_original_packed(_engine, linBuf, w, h, 1024, isRaw, baseEv, &grade, outMem, bits16 ? 16 : 8, bytes)
                    : cf_engine_render_packed(_engine, linBuf, w, h, 1024, &dev, &dark, &grade, outMem, bits16 ? 16 : 8, bytes);
    }
    if (ownedLin) cf_free_image(linBuf);
    if (rc != 0) { free(outMem); return nullptr; }

    KomaPhoto::Plane plane(int(w), int(h), corrections);
    if (!plane.identity()) {
        void* mapped = bits16 ? static_cast<void*>(KomaPhoto::project(static_cast<uint16_t*>(outMem), plane))
                              : static_cast<void*>(KomaPhoto::project(static_cast<uint8_t*>(outMem), plane));
        free(outMem);
        if (!mapped) return nullptr;
        outMem = mapped;
        w = uint32_t(plane.width);
        h = uint32_t(plane.height);
    }

    CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, outMem, size_t(w) * h * bpp,
        [](void*, const void* d, size_t){ free(const_cast<void*>(d)); });
    if (!prov) { free(outMem); return nullptr; }
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(cgSpace);
    CGBitmapInfo bi = (bits16 ? kCGBitmapByteOrder16Host : kCGBitmapByteOrderDefault) | kCGImageAlphaNoneSkipLast;
    CGImageRef cg = CGImageCreate(w, h, bits16 ? 16 : 8, bpp * 8, w * bpp, cs, bi, prov, nullptr, false, kCGRenderingIntentDefault);
    CGDataProviderRelease(prov);
    CGColorSpaceRelease(cs);

    // Preserve individual Quartz Date Back if enabled on that photo (skip outer mount/border so Diptych/Sheet owns framing)
    if (cg && [params[@"dateBack"] intValue] != 0) {
        std::string dateYmd = cf_extract_photo_date_ymd(srcPath, row[@"capturedAt"]);
        CFFilmFrameOptions df{};
        cf_parse_film_frame_options(params, [NSString stringWithUTF8String:dateYmd.c_str()], pid, &df, nil);
        df.enable_film_border = false;
        df.mount = nil;
        df.enable_date_back = true;
        df.recipe_id = frame_stock_id(recipeId);
        CGImageRef dated = cf_apply_film_frame(cg, df, bits16, nullptr);
        CGImageRelease(cg);
        cg = dated;
    }

    if (outFmt) *outFmt = dev.format_width_mm;
    if (outRid) *outRid = frame_stock_id(recipeId);
    if (outCode) {
        NSString* fc = [params[@"filmCode"] isKindOfClass:NSString.class] ? params[@"filmCode"] : @"KOMA";
        *outCode = direct ? "ORIGINAL" : fc.UTF8String;
    }
    return cg;
}

// Read-only Lightroom Classic (.lrcat) & Capture One (.cocatalog/.cocatalogdb/.cosessiondb) mount dialog
- (void)presentExternalCatalogDialog {
    if (_migrating || _batchActive || _singleActive || _switching) {
        [self callJS:@"onToast" withDict:@{@"message": @"请等待当前任务完成"}];
        return;
    }
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.title = @"只读挂载 Lightroom / Capture One 目录";
    panel.message = @"选择 .lrcat、.cocatalog、.cocatalogdb 或 .cosessiondb。Koma 仅只读复制快照，绝不修改原目录或原片。";
    panel.canChooseFiles = YES;
    panel.canChooseDirectories = NO;
    panel.treatsFilePackagesAsDirectories = NO;
    panel.allowsMultipleSelection = NO;
    NSMutableArray<UTType*>* types = [NSMutableArray array];
    for (NSString* ext in @[@"lrcat", @"cocatalog", @"cocatalogdb", @"cosessiondb"]) {
        UTType* t = [UTType typeWithFilenameExtension:ext];
        if (t) [types addObject:t];
    }
    if (types.count) panel.allowedContentTypes = types;

    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSModalResponseOK || !panel.URL) return;
        NSString* path = panel.URL.path;
        [self callJS:@"onToast" withDict:@{@"message": @"正在只读解析外部图库快照…"}];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            NSDictionary* info = KomaExternalCatalog::inspect_readonly(path, cf_supported_extensions());
            dispatch_async(dispatch_get_main_queue(), ^{
                if (![info[@"ok"] boolValue]) {
                    [self libraryError:info[@"error"] ?: @"无法解析该外部目录"];
                    return;
                }
                NSArray* entries = info[@"entries"];
                NSArray* collections = info[@"collections"];
                NSUInteger online = [info[@"onlineCount"] unsignedIntegerValue];
                NSUInteger offline = [info[@"offlineCount"] unsignedIntegerValue];
                if (online == 0) {
                    [self libraryError:[NSString stringWithFormat:@"检测到 %@ 目录「%@」，但磁盘上未找到可读取的在线原片（%lu 张离线）。",
                        info[@"kind"], info[@"name"], (unsigned long)offline]];
                    return;
                }
                NSAlert* alert = [NSAlert new];
                alert.messageText = [NSString stringWithFormat:@"只读挂载 %@ 目录「%@」？", info[@"kind"], info[@"name"]];
                alert.informativeText = [NSString stringWithFormat:
                    @"找到 %lu 张在线原片（%lu 张离线已跳过）、%lu 个收藏集/相册。\n\n"
                    @"Koma 将以非破坏方式引用磁盘原片，并同步星标、色标与相册，不会修改原 %@ 目录或移动任何照片文件。",
                    (unsigned long)online, (unsigned long)offline, (unsigned long)collections.count, info[@"kind"]];
                [alert addButtonWithTitle:@"确认挂载"];
                [alert addButtonWithTitle:@"取消"];
                [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r) {
                    if (r != NSAlertFirstButtonReturn) return;
                    dispatch_async(self->_libQueue, ^{
                        NSDictionary* res = [self.library importExternalEntries:entries
                                                                    collections:collections
                                                                     sourceName:info[@"name"]];
                        if (res[@"error"]) {
                            dispatch_async(dispatch_get_main_queue(), ^{ [self libraryError:res[@"error"]]; });
                            return;
                        }
                        self.lastLibraryFilter = @{@"scope": @"all", @"sortBy": @"imported"};
                        NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                        [self callJS:@"onLibraryData" withDict:snap];
                        NSString* msg = [NSString stringWithFormat:@"已挂载 %@：%@ 张照片，%@ 个相册",
                            info[@"kind"], res[@"importedCount"], res[@"albumsCreated"]];
                        [self callJS:@"onToast" withDict:@{@"message": msg}];
                        NSString* firstId = res[@"firstPhotoId"];
                        if (firstId.length > 0 && !self.currentPhotoId.length) {
                            [self loadPhotoById:firstId];
                        }
                    });
                }];
            });
        });
    }];
}

// ---------------------------------------------------------------------------
// Shared Full-Res Render Helper (Used by Single Export & Batch Export)
// ---------------------------------------------------------------------------

- (bool)renderFullPhotoAtPath:(NSString*)srcPath photoId:(NSString*)photoId
                   withParams:(NSDictionary*)params
                previewMeter:(const DecodedPreviewEntry*)preview
                    formatTag:(NSString*)fmtTag
                    targetURL:(NSURL*)targetURL savedURL:(NSURL* __strong*)saved destination:(ExportDestination*)outputDir {
    if (!KomaOutput::valid(params[@"exportOptions"])) return false;
    float* fullLin = nullptr;
    uint32_t fw = 0, fh = 0;
    int isRaw = 0;
    int rc = cf_load_image_linear(srcPath.UTF8String, 0, &fullLin, &fw, &fh, &isRaw);
    if (isRaw && rc != 0) {
        rc = koma_raw(srcPath, 0, &fullLin, &fw, &fh);
    }
    if (rc != 0 || !fullLin || !fw || !fh) {
        if (rc==-5) outputDir->error=ENOMEM;
        cf_free_image(fullLin); return false;
    }
    if (_pressure.load() & DISPATCH_MEMORYPRESSURE_CRITICAL) {
        outputDir->error=ENOMEM;
        cf_free_image(fullLin); return false;
    }

    const int version = render_version(params);
    const auto meter = version == 1 ? cf_compute_scene_metering_ev_v1 : cf_compute_scene_metering_ev;
    float baseEv = preview ? preview->meteredEv(version == 1) : meter(fullLin, fw, fh, isRaw);
    std::string recipeId = profile_for_edit(params);
    const bool direct=recipeId==originalProfile;
    float jpegStrength = direct ? 0.f : preview ? preview->jpegStrength :
        cf_measure_jpeg_strength(srcPath.UTF8String, fullLin, fw, fh);
    cf_engine_set_source(_engine, version, (isRaw || jpeg_disabled(params)) ? 0.0f : jpegStrength);
    // Exports replace the active GPU textures, including on a partial render failure.
    _gpuNegativePhotoId.clear();
    _gpuDarkroomPhotoId.clear();

    char err[256]{};
    if (!direct && _loadedRecipeId != recipeId) {
        if (cf_engine_load_recipe(_engine, recipeId.c_str(), err, sizeof(err)) != 0) {
            cf_free_image(fullLin);
            return false;
        }
        _loadedRecipeId = recipeId;
    }

    KomaDevelopOptions dev = develop_options(params, baseEv);
    if (isRaw && ((!direct && dev.adjustRaw(preview ? preview->highlightTrim : KomaRawLight::trim(fullLin, size_t(fw)*fh, baseEv))) ||
                  (direct && (dev.hasRawWb() || dev.rawHighlightMode != 0)))) {
        float trim=preview ? preview->highlightTrim : KomaRawLight::trim(fullLin,size_t(fw)*fh,baseEv);
        dev.applyRaw(fullLin,size_t(fw)*fh,trim,!direct);
    }
    CFDarkroomOptions dark = darkroom_options(params);

    KomaGradeOptions grade{};
    parse_grading_options([params[@"grading"] isKindOfClass:[NSDictionary class]] ? params[@"grading"] : nil, &grade);

    const bool bits16 = [fmtTag isEqualToString:@"tiff16"] || [fmtTag isEqualToString:@"heic"];
    bool withMat = [params[@"withMat"] intValue] != 0;
    NSDictionary* corrections=params[@"corrections"];
    if (!KomaPhoto::valid(corrections)) { cf_free_image(fullLin); return false; }
    if (!KomaPhoto::correct(fullLin,fw,fh,corrections)) { cf_free_image(fullLin);outputDir->error=ENOMEM;return false; }
    const size_t bytesPerPixel = bits16 ? 8 : 4;
    const size_t size = size_t(fw)*fh*bytesPerPixel;
    void* output = malloc(size);
    if (!output) { outputDir->error=ENOMEM; cf_free_image(fullLin); return false; }
    NSDictionary* exportOpts = [params[@"exportOptions"] isKindOfClass:[NSDictionary class]] ? params[@"exportOptions"] : nil;
    CFColorSpace targetSpace = (version >= 8) ? KomaOutput::engineColorSpace(exportOpts[@"colorSpace"])
                                              : CF_COLOR_SPACE_SRGB;
    CFStringRef cgSpaceName = KomaOutput::cgColorSpaceName(targetSpace);
    if (version >= 8) {
        rc = direct ? cf_engine_render_original_packed_ex(_engine,fullLin,fw,fh,1024,isRaw,baseEv,&grade,targetSpace,output,bits16?16:8,size)
                    : cf_engine_render_packed_ex(_engine,fullLin,fw,fh,1024,&dev,&dark,&grade,targetSpace,output,bits16?16:8,size);
    } else {
        rc = direct ? cf_engine_render_original_packed(_engine,fullLin,fw,fh,1024,isRaw,baseEv,&grade,output,bits16?16:8,size)
                    : cf_engine_render_packed(_engine,fullLin,fw,fh,1024,&dev,&dark,&grade,output,bits16?16:8,size);
    }
    cf_free_image(fullLin);
    if (rc) { if (rc==-5) outputDir->error=ENOMEM; free(output); return false; }
    KomaPhoto::Plane plane(fw,fh,corrections);
    if (!plane.identity()) {
        void* mapped=bits16 ? static_cast<void*>(KomaPhoto::project(static_cast<uint16_t*>(output),plane))
                            : static_cast<void*>(KomaPhoto::project(static_cast<uint8_t*>(output),plane));
        free(output);
        if (!mapped) { outputDir->error=ENOMEM; return false; }
        output=mapped;fw=plane.width;fh=plane.height;
    }
    auto provider=CGDataProviderCreateWithData(nullptr,output,size_t(fw)*fh*bytesPerPixel,[](void*,const void* data,size_t){
        free(const_cast<void*>(data));
    });
    if (!provider) { free(output); return false; }
    auto cs=CGColorSpaceCreateWithName(cgSpaceName);
    CGBitmapInfo layout=bits16 ? kCGBitmapByteOrder16Host : kCGBitmapByteOrderDefault;
    CGImageRef cg=CGImageCreate(fw,fh,bits16?16:8,bytesPerPixel*8,fw*bytesPerPixel,cs,
        layout | kCGImageAlphaNoneSkipLast,provider,nullptr,false,kCGRenderingIntentDefault);
    CGDataProviderRelease(provider);
    CGColorSpaceRelease(cs);
    if (cg) {
        std::string dateYmd = cf_extract_photo_date_ymd(srcPath, nil);
        NSString* dateNS = [NSString stringWithUTF8String:dateYmd.c_str()];
        CFFilmFrameOptions fopt{};
        cf_parse_film_frame_options(params, dateNS, photoId ?: srcPath.lastPathComponent, &fopt, cf_photo_metadata(srcPath));
        fopt.recipe_id = frame_stock_id(recipeId);
        fopt.format_width_mm = dev.format_width_mm;
        if (fopt.mount || fopt.enable_film_border || fopt.enable_date_back) {
            CGImageRef framed = cf_apply_film_frame(cg, fopt, bits16, nullptr);
            CGImageRelease(cg);
            cg = framed;
        }
    }
    if (withMat && cg) {
        NSString* filmCode = params[@"filmCode"] ?: @"KOMA";
        NSString* filmMood = params[@"filmMood"] ?: @"";
        float formatMm = dev.format_width_mm;
        NSString* fmtLabel = (formatMm <= 20) ? @"HALF FRAME" : ((formatMm <= 40) ? @"35MM" : ((formatMm <= 70) ? @"120" : @"4×5"));
        NSString* capR = filmMood.length > 0 ? [NSString stringWithFormat:@"%@ · %@", filmMood, fmtLabel] : fmtLabel;
        CGImageRef matted = create_matted_cgimage(cg, direct ? @"ORIGINAL" : filmCode, direct ? @"" : capR, bits16);
        CGImageRelease(cg);
        cg = matted;
    }
    NSDictionary* settings=params[@"exportOptions"];
    if (cg && settings.count) {
        auto crop=plane.outputExtent([corrections[@"aspect"] doubleValue]>0);
        auto result=KomaOutput::convert(cg,settings,bits16,outputDir->error,crop);
        CGImageRelease(cg);cg=result;
    }
    double quality=settings[@"jpegQuality"]?[settings[@"jpegQuality"] doubleValue]/100.:.95;
    BOOL keepMetadata = settings[@"keepMetadata"] ? [settings[@"keepMetadata"] boolValue] : YES;
    BOOL stripGPS = settings[@"stripGPS"] ? [settings[@"stripGPS"] boolValue] : YES;
    bool ok = cg && (!preview || preview->matches(srcPath)) && save_cgimage_to_url(cg, targetURL, fmtTag, saved, outputDir, quality, srcPath, keepMetadata, stripGPS);
    if (cg) CGImageRelease(cg);
    return ok;
}

// Use exactly the same per-photo, 1600px metering input as the editor, even
// for batch photos that were evicted from the preview cache or never viewed.
- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params
          formatTag:(NSString*)fmtTag targetURL:(NSURL*)url {
    return [self exportPhoto:path photoId:pid params:params formatTag:fmtTag targetURL:url savedURL:nullptr];
}

- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params
          formatTag:(NSString*)fmtTag targetURL:(NSURL*)url savedURL:(NSURL* __strong*)saved {
    ExportDestination output(url.URLByDeletingLastPathComponent);
    return [self exportPhoto:path photoId:pid params:params formatTag:fmtTag targetURL:url savedURL:saved destination:&output];
}

- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params
          formatTag:(NSString*)fmtTag targetURL:(NSURL*)url savedURL:(NSURL* __strong*)saved destination:(ExportDestination*)output {
    @autoreleasepool {
        if (_pressure.load() & DISPATCH_MEMORYPRESSURE_CRITICAL) { output->error=ENOMEM; return false; }
        if (!output->available(url.URLByDeletingLastPathComponent)) return false;
        // Keep only the current preview during full-resolution work.
        {
            std::lock_guard<std::mutex> lock(_cacheMutex);
            _previewLRU.remove_if([&](const auto& item){return item->photoId!=pid.UTF8String;});
        }
        auto preview = [self acquirePreviewAtPath:path photoId:pid hitCache:nullptr];
        if (!preview || !preview->matches(path)) return false;
        if (_pressure.load() & DISPATCH_MEMORYPRESSURE_CRITICAL) { output->error=ENOMEM; return false; }
        return [self renderFullPhotoAtPath:path photoId:pid withParams:params previewMeter:preview.get()
                                 formatTag:fmtTag targetURL:url savedURL:saved destination:output];
    }
}

- (void)presentExportDialogWithParams:(NSDictionary*)params {
    if (_singleActive || _batchActive || _switching || _migrating) {
        [self callJS:@"onToast" withDict:@{@"message":@"请等待当前任务完成。"}]; return;
    }
    NSString* srcPath = [self.currentPhotoPath copy];
    NSString* sourceId = [self.currentPhotoId copy];
    NSSavePanel* panel = [NSSavePanel savePanel];
    panel.title = @"导出成片";
    panel.message = @"重名时自动编号，保留已有文件。";
    panel.nameFieldStringValue = export_name(srcPath,params,@"jpg");

    KomaOutputView* options=[[KomaOutputView alloc] initWithPanel:panel];
    if (_currentSourceSize.width>0 && _currentSourceSize.height>0) {
        CFFilmFrameOptions frame{};
        cf_parse_film_frame_options(params,nil,sourceId,&frame,_currentSourceMetadata);
        frame.recipe_id=frame_stock_id(profile_for_edit(params));
        KomaPhoto::Plane plane(_currentSourceSize.width,_currentSourceSize.height,frame.corrections);
        auto extent=cf_frame_extent(plane.outputExtent(false),frame);
        if ([params[@"withMat"] boolValue]) {
            auto [side,bottom]=legacy_mat_padding(std::min(extent.width,extent.height));
            extent.width+=2*side;extent.height+=side+bottom;
        }
        if (extent.width==plane.width && extent.height==plane.height)
            extent=plane.outputExtent([frame.corrections[@"aspect"] doubleValue]>0);
        options.extent=extent;
    }
    panel.accessoryView=options;

    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSModalResponseOK || !panel.URL) return;
        NSDictionary* settings=options.settings;
        if (!settings) {
            [self callJS:@"onToast" withDict:@{@"message":@"输出尺寸无效，未导出。请检查像素值或百分比。"}];return;
        }
        NSString* fmtTag=options.tagName;
        NSURL* targetURL = panel.URL;
        NSString* wantedExt=options.fileExtension;
        if (![targetURL.pathExtension.lowercaseString isEqualToString:wantedExt]) {
            targetURL = [[targetURL URLByDeletingPathExtension] URLByAppendingPathExtension:wantedExt];
        }

        [self callJS:@"onExportState" withDict:@{@"state": @"working"}];
        self->_singleActive=true;
        NSMutableDictionary* pCopy = [params mutableCopy];
        pCopy[@"exportOptions"]=settings;
        ExportDestination selected(targetURL.URLByDeletingLastPathComponent);

        dispatch_async(_gpuQueue, ^{
            NSURL* saved=nil;
            auto output=selected;
            bool ok = [self exportPhoto:srcPath photoId:sourceId params:pCopy formatTag:fmtTag targetURL:targetURL savedURL:&saved destination:&output];
            dispatch_async(dispatch_get_main_queue(), ^{ self->_singleActive=false; });
            if (ok) {
                [self callJS:@"onExportState" withDict:@{@"state": @"done", @"fileName": saved.lastPathComponent}];
            } else {
                [self callJS:@"onExportState" withDict:@{@"state": @"idle", @"error": output.message()}];
            }
        });
    }];
}

- (void)presentBatchExportDialogForPhotoIds:(NSArray<NSString*>*)photoIds fallbackParams:(NSDictionary*)fallbackParams {
    if (_batchActive || _singleActive || _switching || _migrating) {
        [self callJS:@"onToast" withDict:@{@"message":@"已有一批照片正在导出"}];
        return;
    }
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.message = @"重名时自动编号，保留已有文件。";
    panel.canChooseFiles = NO;
    panel.canChooseDirectories = YES;
    panel.canCreateDirectories = YES;
    panel.allowsMultipleSelection = NO;
    panel.title = [NSString stringWithFormat:@"选择批量导出目标文件夹（共 %lu 张）", (unsigned long)photoIds.count];
    panel.prompt = @"批量导出到此处";

    KomaOutputView* options=[[KomaOutputView alloc] initWithPanel:panel];
    panel.accessoryView=options;
    panel.accessoryViewDisclosed=YES;

    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSModalResponseOK || !panel.URL) return;
        NSURL* outDir = panel.URL;
        NSDictionary* settings=options.settings;
        if (!settings) {
            [self callJS:@"onToast" withDict:@{@"message":@"输出尺寸无效，未导出。请检查像素值或百分比。"}];return;
        }
        NSString* fmtTag=options.tagName;
        NSString* ext=options.fileExtension;
        NSMutableDictionary* params=[fallbackParams mutableCopy];
        params[@"exportOptions"]=settings;
        [self startBatch:[photoIds copy] fallback:[params copy] folder:outDir format:fmtTag ext:ext];
    }];
}

// Retry reads the selected rows again, so a recovered drive or corrected edit
// takes effect. Successful rows are never resubmitted.
- (void)startBatch:(NSArray*)ids fallback:(NSDictionary*)fallback folder:(NSURL*)folder
            format:(NSString*)fmt ext:(NSString*)ext {
    if (_batchActive || _singleActive || _switching || !ids.count) return;
    ExportDestination selected(folder);
    _batchActive=true;
    _batchCancelRequested.store(false);
    [self callJS:@"onBatchExportProgress" withDict:@{@"state":@"working",@"done":@0,@"total":@(ids.count)}];
    dispatch_async(_libQueue, ^{
        NSMutableArray* rows=[NSMutableArray arrayWithCapacity:ids.count];
        for (NSString* pid in ids)
        {
            NSMutableDictionary* record=[[self.library photoById:pid] mutableCopy];
            if (_pendingWrites[pid]) record[@"editJson"]=_pendingWrites[pid];
            [rows addObject:record ?: @{@"id":pid}];
        }
        dispatch_async(_gpuQueue, ^{
            NSMutableArray* failed=[NSMutableArray array];
            NSMutableArray* messages=[NSMutableArray array];
            auto output=selected;
            NSUInteger processed=0, numbered=0;
            for (NSDictionary* row in rows) {
                if (_batchCancelRequested.load()) break;
                @autoreleasepool {
                    NSString* path=row[@"path"];
                    NSString* name=path.lastPathComponent ?: row[@"id"];
                    [self callJS:@"onBatchExportProgress" withDict:@{@"state":@"working",@"done":@(processed),
                        @"total":@(ids.count),@"fileName":name}];
                    NSString* issue=nil;
                    NSDictionary* edit=fallback;
                    if (!path.length) issue=@"图库记录已移除";
                    else if (![NSFileManager.defaultManager isReadableFileAtPath:path]) issue=@"原片不存在或无法读取";
                    NSString* json=row[@"editJson"];
                    if (!issue && json.length && ![json isEqual:@"{}"]) {
                        id parsed=[NSJSONSerialization JSONObjectWithData:[json dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
                        if (valid_catalog_edit(parsed)) edit=parsed;
                        else issue=@"编辑记录损坏";
                    }
                    if (!issue) {
                        if (fallback[@"exportOptions"]) {
                            NSMutableDictionary* batchEdit=[edit mutableCopy];
                            batchEdit[@"exportOptions"]=fallback[@"exportOptions"];
                            edit=batchEdit;
                        }
                        NSString* filename=export_name(name,edit,ext);
                        NSURL* target=[folder URLByAppendingPathComponent:filename isDirectory:NO];
                        NSURL* actual=nil;
                        if (![self exportPhoto:path photoId:row[@"id"] params:edit formatTag:fmt targetURL:target savedURL:&actual destination:&output])
                            issue=output.message();
                        else if (![actual.lastPathComponent isEqual:filename]) ++numbered;
                    }
                    if (issue) {
                        [failed addObject:row[@"id"]];
                        [messages addObject:[NSString stringWithFormat:@"%@　%@",path ?: name,issue]];
                    }
                    ++processed;
                    if (output.error) break;
                }
            }
            NSDictionary* info=@{@"state":output.error ? @"paused" : (processed<ids.count ? @"cancelled":@"done"),
                @"done":@(processed-failed.count),@"total":@(ids.count),@"numbered":@(numbered),
                @"failed":@(failed.count),@"remaining":@(ids.count-processed),@"folderName":folder.lastPathComponent ?: @""};
            dispatch_async(dispatch_get_main_queue(), ^{
                self->_batchActive=false;
                [self callJS:@"onBatchExportProgress" withDict:info];
                if (!failed.count) return;
                if (output.error) {
                    if (processed<ids.count) [failed addObjectsFromArray:[ids subarrayWithRange:NSMakeRange(processed,ids.count-processed)]];
                    [self presentInterrupted:messages remaining:ids.count-processed resume:^(NSURL* newFolder) {
                        [self startBatch:failed fallback:fallback folder:newFolder format:fmt ext:ext];
                    }];
                    return;
                }
                [self presentFailures:messages retry:^{
                    [self startBatch:failed fallback:fallback folder:folder format:fmt ext:ext];
                }];
            });
        });
    });
}

- (void)presentInterrupted:(NSArray*)messages remaining:(NSUInteger)remaining resume:(void (^)(NSURL*))resume {
    NSAlert* alert=[NSAlert new];
    alert.messageText=@"已暂停批量导出";
    alert.informativeText=[NSString stringWithFormat:@"%@\n%lu 张失败，%lu 张未处理。选择目标文件夹后只重试这些照片。已成功的文件保留在原目录。",
        messages.lastObject,(unsigned long)messages.count,(unsigned long)remaining];
    [alert addButtonWithTitle:@"选择文件夹并继续…"];
    [alert addButtonWithTitle:@"结束任务"];
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse response){
        if (response!=NSAlertFirstButtonReturn) return;
        NSOpenPanel* panel=NSOpenPanel.openPanel;
        panel.canChooseFiles=NO;
        panel.canChooseDirectories=YES;
        panel.canCreateDirectories=YES;
        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
            if (r==NSModalResponseOK) resume(panel.URL);
            else [self presentInterrupted:messages remaining:remaining resume:resume];
        }];
    }];
}

- (void)presentFailures:(NSArray*)messages retry:(dispatch_block_t)retry {
    NSAlert* alert=[NSAlert new];
    alert.messageText=[NSString stringWithFormat:@"%lu 张照片未能导出",(unsigned long)messages.count];
    alert.informativeText=@"请检查原片、目标文件夹权限和可用空间。重试只处理失败的照片。";
    NSScrollView* scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(0,0,430,160)];
    scroll.hasVerticalScroller=YES;
    NSTextView* text=[[NSTextView alloc] initWithFrame:scroll.contentView.bounds];
    text.editable=NO;
    text.verticallyResizable=YES;
    text.textContainer.widthTracksTextView=YES;
    text.string=[messages componentsJoinedByString:@"\n\n"];
    scroll.documentView=text;
    alert.accessoryView=scroll;
    [alert addButtonWithTitle:@"重试失败项"];
    [alert addButtonWithTitle:@"关闭"];
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse result){
        if (result==NSAlertFirstButtonReturn) retry();
    }];
}

@end

#include "KomaAgentSession.inc"

int main(int argc, const char* argv[]) {
    @autoreleasepool {
        if (argc>1 && (!strcmp(argv[1],"--mcp") || !strcmp(argv[1],"--agent") || !strcmp(argv[1],"--mcp-config")))
            return [[ChromaFilmAppDelegate new] runAgent:NSProcessInfo.processInfo.arguments];
        NSApplication* app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        activeController = [ChromaFilmAppDelegate new];
        app.delegate = activeController;
        [app run];
    }
    return 0;
}
