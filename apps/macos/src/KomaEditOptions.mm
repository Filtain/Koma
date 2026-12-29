#import "KomaImageCodec.hpp"
#include "../../../core/recipes/koma_catalog.hpp"
#import "KomaCatalog.hpp"
#import "KomaOutput.hpp"
#import "KomaPhoto.hpp"

#include "koma_edit.hpp"

bool valid_grade_presets(NSArray* list) {
    if (![list isKindOfClass:NSArray.class] || list.count>100) return false;
    for (NSDictionary* item in list) {
        if (![item isKindOfClass:NSDictionary.class] || ![item[@"name"] isKindOfClass:NSString.class] ||
            !item[@"grading"] || !valid_catalog_edit(item,true)) return false;
    }
    return true;
}

NSArray* read_grade_presets(NSString* root) {
    NSString* path=[root stringByAppendingPathComponent:@"grade-presets.json"];
    if (![NSFileManager.defaultManager fileExistsAtPath:path]) return @[];
    NSData* data=[NSData dataWithContentsOfFile:path];
    NSArray* list=data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
    return valid_grade_presets(list) ? list : nil;
}

int render_grade_to_srgb(CFEngineRef eng, int version, const CFGradingOptions* grade,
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

int render_grade_to_display(CFEngineRef eng, int version, const CFGradingOptions* grade,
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

CFSoftProofMode parse_soft_proof_mode(NSString* mode) {
    return koma::edit::softProof([mode isKindOfClass:NSString.class] ? mode.UTF8String : "");
}

namespace {
void readNumbers(NSDictionary* dict, koma::edit::Numbers& numbers) {
    for (NSString* key in dict) {
        id value = dict[key];
        if ([value isKindOfClass:NSNumber.class] || [value isKindOfClass:NSString.class])
            numbers.values[key.UTF8String] = [value floatValue];
    }
}

koma::edit::Points readPoints(NSArray* array) {
    koma::edit::Points points;
    for (NSArray* p in array) {
        if ([p isKindOfClass:NSArray.class] && p.count==2 &&
            [p[0] isKindOfClass:NSNumber.class] && [p[1] isKindOfClass:NSNumber.class])
            points.emplace_back([p[0] floatValue], [p[1] floatValue]);
    }
    return points;
}

koma::edit::Film readFilm(NSDictionary* edit) {
    koma::edit::Film result;
    if (![edit isKindOfClass:NSDictionary.class]) return result;
    result.saved = edit.count > 0;
    readNumbers(edit, result);
    auto string = [&](NSString* key, std::string& out) {
        NSString* value = edit[key];
        if ([value isKindOfClass:NSString.class]) out = value.UTF8String;
    };
    string(@"recipeId", result.recipe);
    string(@"stockCalibration", result.calibration);
    string(@"scannerHead", result.scanner);
    if (valid_raw_gray(edit[@"rawGray"]))
        for (NSNumber* v in edit[@"rawGray"]) result.card.push_back(v.doubleValue);
    return result;
}
} // namespace

void parse_grading_options(NSDictionary* dict, KomaGradeOptions* out) {
    if (![dict isKindOfClass:NSDictionary.class]) dict = nil;
    koma::edit::Grade controls;
    readNumbers(dict, controls);
    for (NSString* key in dict) {
        NSArray* values = dict[key];
        if (![values isKindOfClass:NSArray.class]) continue;
        if ([key isEqual:@"muted"]) {
            for (NSString* v in values) if ([v isKindOfClass:NSString.class]) controls.muted.emplace(v.UTF8String);
        } else if ([key hasPrefix:@"curve"]) {
            controls.curves[key.UTF8String] = readPoints(values);
        } else if ([key hasPrefix:@"wheel"] || [key hasPrefix:@"hsl"]) {
            for (NSNumber* v in values) if ([v isKindOfClass:NSNumber.class])
                controls.vectors[key.UTF8String].push_back(v.floatValue);
        }
    }
    NSArray* masks = dict[@"masks"];
    if (valid_masks(masks)) for (NSDictionary* m in masks) {
        auto& layer = controls.layers.emplace_back();
        readNumbers(m, layer);
        for (NSDictionary* s in m[@"strokes"]) {
            layer.strokes.push_back({[s[@"radius"] floatValue], [s[@"softness"] floatValue],
                                     [s[@"flow"] floatValue], readPoints(s[@"points"])});
        }
        if (m[@"raster"]) {
            auto r = unpack_selection(m[@"raster"]);
            layer.width = r.width;
            layer.height = r.height;
            auto start = static_cast<const uint8_t*>(r.pixels.bytes) + 4;
            layer.raster.assign(start, start + size_t(r.width)*r.height);
        }
    }
    koma::edit::grading(std::move(controls), *out);
}

int render_version(NSDictionary* edit) {
    return koma::edit::version(edit.count>0, [edit[@"renderVersion"] intValue]);
}

bool jpeg_disabled(NSDictionary* edit) { return readFilm(edit).jpegDisabled(); }

std::string profile_for_edit(NSDictionary* edit) { return readFilm(edit).profile(); }

std::string frame_stock_id(const std::string& profile) {
    return koma::recipes::stock_for(profile);
}

NSString* stock_calibration(NSString* rid, bool autoGrade) {
    const auto* s = rid ? koma::recipes::find_stock(rid.UTF8String) : nullptr;
    return s ? @(autoGrade ? s->autoGradeCalibration : s->calibration) : @"original";
}

NSDictionary* default_film_edit(bool disabled) {
    NSString* rid = @(koma::recipes::defaultRecipe);
    return @{@"recipeId":rid, @"stockCalibration":stock_calibration(rid, false),
             @"renderVersion":@(CF_RENDER_VERSION), @"filmDisabled":@(disabled)};
}

KomaDevelopOptions develop_options(NSDictionary* params, float baseEv) {
    return readFilm(params).develop(baseEv);
}

CFDarkroomOptions darkroom_options(NSDictionary* edit) { return readFilm(edit).darkroom(); }

std::string make_frame_cache_key(const std::string& pid,
                                        const std::string& recipeId,
                                        const KomaDevelopOptions& dev,
                                        const CFDarkroomOptions& dark,
                                        const KomaGradeOptions& g,
                                        const CFFilmFrameOptions& fopt,
                                        int renderVersion, bool jpegDisabled,
                                        CFSoftProofMode softProof,
                                        uint32_t frameW, uint32_t frameH) {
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
