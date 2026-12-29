#import "KomaLutExport.hpp"
#import "KomaImageCodec.hpp"
// KomaLutExport.hpp — Standards-Compliant Adobe .cube 3D LUT Baker (33^3 / 65^3)
// Evaluates Koma's exact Metal v8 81-band optical film darkroom + Stage C global grading
// on a point-wise 3D color lattice (with spatial effects disabled so adjacent LUT nodes never bleed).

#import <Foundation/Foundation.h>
#include "chromafilm_metal.h"
#include "../../../core/edit/koma_lut.hpp"
#import "KomaOutput.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace KomaLutExport {

static NSString* sanitize_title(NSString* raw) {
    if (![raw isKindOfClass:[NSString class]] || !raw.length) return @"Koma Film Look";
    NSMutableString* out = [NSMutableString string];
    for (NSUInteger i = 0; i < raw.length && out.length < 64; ++i) {
        unichar ch = [raw characterAtIndex:i];
        // Strict printable ASCII (excluding double-quote) for maximum Resolve / in-camera LUT compatibility
        if (ch < 0x20 || ch > 0x7E || ch == '"') continue;
        [out appendFormat:@"%C", ch];
    }
    NSString* trimmed = [out stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
    return trimmed.length ? trimmed : @"Koma Film Look";
}

// Bake current Koma edit into a standards-compliant Adobe .cube 3D LUT string.
// Must be called on the thread owning `engine` (typically _gpuQueue or headless agent thread).
// `size` supports 17, 33 (recommended standard), or 65 (cinema high-precision).
NSData* bake_cube_lut(CFEngineRef engine,
                             std::string& loadedRecipeId,
                             NSDictionary* edit,
                             int size,
                             NSString* colorSpaceName,
                             NSString* title,
                             NSString* __autoreleasing* outError) {
    if (!engine) {
        if (outError) *outError = @"Metal engine unavailable.";
        return nil;
    }
    const int version = render_version(edit);
    const int N = (size == 65) ? 65 : ((size == 17) ? 17 : 33);
    const uint32_t w = static_cast<uint32_t>(N);
    const uint32_t h = static_cast<uint32_t>(N * N);
    // Legacy v1-v7 renderers only produce sRGB display output; lock both input & header to sRGB
    // so P3-in / sRGB-out gamut mismatch can never occur on older catalog edits.
    const bool useP3 = (version >= 8) && [colorSpaceName isEqualToString:@"displayP3"];
    NSString* effectiveCSName = useP3 ? @"displayP3" : @"sRGB";
    CFColorSpace targetCS = KomaOutput::engineColorSpace(effectiveCSName);

    // 2. Prepare point-wise darkroom + global grading options (disable all spatial filters so nodes never bleed)
    std::string rid = profile_for_edit(edit);
    const bool direct = (rid == originalProfile);

    char err[256]{};
    if (!direct && loadedRecipeId != rid) {
        if (cf_engine_load_recipe(engine, rid.c_str(), err, sizeof(err)) != 0) {
            if (outError) *outError = [NSString stringWithFormat:@"Failed to load recipe: %s", err];
            return nil;
        }
        loadedRecipeId = rid;
    }

    KomaGradeOptions grade{};
    parse_grading_options([edit[@"grading"] isKindOfClass:NSDictionary.class] ? edit[@"grading"] : nil, &grade);
    std::vector<float> outRgba;
    if (koma::edit::bakeLut(engine,N,direct,targetCS,develop_options(edit,0.0f),darkroom_options(edit),grade,outRgba)) {
        if (outError) *outError = @"Darkroom or grading pass failed during 3D LUT baking.";
        return nil;
    }

    // 4. Serialize clean Adobe .cube text
    NSString* ver = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ?: @"1.3.2";
    NSString* safeTitle = sanitize_title(title);
    std::string text;
    text.reserve(size_t(N) * N * N * 30 + 256);
    text += "# Created by Koma ";
    text += ver.UTF8String;
    text += " — Physical 81-Band Optical Film Darkroom\n";
    text += "# Color Space: ";
    text += effectiveCSName.UTF8String;
    text += "\nTITLE \"";
    text += safeTitle.UTF8String;
    text += "\"\nDOMAIN_MIN 0.0 0.0 0.0\nDOMAIN_MAX 1.0 1.0 1.0\nLUT_3D_SIZE ";
    text += std::to_string(N);
    text += "\n";

    char line[64];
    const size_t total = size_t(w) * h;
    for (size_t i = 0; i < total; ++i) {
        const float* p = outRgba.data() + i * 4;
        const float r = std::clamp(p[0], 0.0f, 1.0f);
        const float g = std::clamp(p[1], 0.0f, 1.0f);
        const float b = std::clamp(p[2], 0.0f, 1.0f);
        int len = std::snprintf(line, sizeof(line), "%.6f %.6f %.6f\n", r, g, b);
        if (len > 0) text.append(line, size_t(len));
    }

    return [NSData dataWithBytes:text.data() length:text.size()];
}

} // namespace KomaLutExport
