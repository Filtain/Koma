#import "KomaAppPrivate.hpp"
#import "KomaCatalog.hpp"
#import "KomaImageCodec.hpp"
#import "KomaRaw.hpp"
#import "KomaOutput.hpp"

// Diptychs and contact sheets use the export queue, including their reduced
// previews. Keep the user's active negative and cached grading input intact.
@implementation ChromaFilmAppDelegate (Composition)

- (CGImageRef)renderPhotoImageForId:(NSString*)pid
                            fullRes:(BOOL)fullRes
                             bits16:(BOOL)bits16
                        outFormatMm:(float*)outFmt
                        outRecipeId:(std::string*)outRid
                        outFilmCode:(std::string*)outCode {
    if (!pid.length || !_exports.onQueue() || _sessionStopped.load() ||
        (_render.pressure.load() & DISPATCH_MEMORYPRESSURE_CRITICAL)) return nullptr;
    char initError[256]{};
    if (!_exports.session.open(self.resourceRoot, initError, sizeof(initError))) return nullptr;
    __block NSDictionary* row = nil;
    __block NSString* editJson = nil;
    dispatch_sync(self.catalog.queue, ^{
        row = [self.catalog.library photoById:pid];
        editJson = [self.catalog pendingEdit:pid] ?: row[@"editJson"];
    });
    if (!row || ![row[@"exists"] boolValue]) return nullptr;
    NSString* srcPath = row[@"path"];
    NSDictionary* params = default_film_edit(false);
    if (editJson.length && ![editJson isEqualToString:@"{}"]) {
        id parsed = [NSJSONSerialization JSONObjectWithData:[editJson dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
        if (valid_catalog_edit(parsed) && [parsed count]) params = parsed;
    }

    auto preview = [self acquirePreviewAtPath:srcPath photoId:pid hitCache:nullptr];
    if (!preview || !preview->matches(srcPath)) return nullptr;

    float* linBuf = nullptr;
    uint32_t w = 0, h = 0;
    int isRaw = preview->isRaw;
    if (fullRes) {
        int rc = cf_load_image_linear(srcPath.UTF8String, 0, &linBuf, &w, &h, &isRaw);
        if (isRaw && rc != 0) rc = koma_raw(srcPath, 0, &linBuf, &w, &h);
        if (rc != 0 || !linBuf || !w || !h) { cf_free_image(linBuf); return nullptr; }
    } else {
        w = preview->width;
        h = preview->height;
        linBuf = static_cast<float*>(malloc(size_t(w) * h * 4 * sizeof(float)));
        if (!linBuf) return nullptr;
        memcpy(linBuf, preview->linearRgba.data(), size_t(w) * h * 4 * sizeof(float));
    }

    const int version = render_version(params);
    const float baseEv = preview->meteredEv(version);
    std::string recipeId = profile_for_edit(params);
    const bool direct = (recipeId == originalProfile);
    float jpegStrength = direct ? 0.f : preview->jpegStrength;
    cf_engine_set_source(_exports.session.engine, version, (isRaw || jpeg_disabled(params)) ? 0.f : jpegStrength);

    char err[256]{};
    if (!direct && _exports.session.loadedRecipeId != recipeId) {
        if (cf_engine_load_recipe(_exports.session.engine, recipeId.c_str(), err, sizeof(err)) != 0) {
            cf_free_image(linBuf);
            return nullptr;
        }
        _exports.session.loadedRecipeId = recipeId;
    }

    KomaDevelopOptions dev = develop_options(params, baseEv);
    if (isRaw && ((!direct && dev.adjustRaw(preview->trimFor(version))) || (direct && (dev.hasRawWb() || dev.rawHighlightMode != 0)))) {
        dev.applyRaw(linBuf, size_t(w) * h, preview->trimFor(version), !direct);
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
    if (!outMem) { cf_free_image(linBuf); return nullptr; }
    CFColorSpace targetSpace = (version >= 8) ? CF_COLOR_SPACE_DISPLAY_P3 : CF_COLOR_SPACE_SRGB;
    CFStringRef cgSpace = KomaOutput::cgColorSpaceName(targetSpace);
    int rc = 0;
    if (version >= 8) {
        rc = direct ? cf_engine_render_original_packed_ex(_exports.session.engine, linBuf, w, h, 1024, isRaw, baseEv, &grade, targetSpace, outMem, bits16 ? 16 : 8, bytes)
                    : cf_engine_render_packed_ex(_exports.session.engine, linBuf, w, h, 1024, &dev, &dark, &grade, targetSpace, outMem, bits16 ? 16 : 8, bytes);
    } else {
        rc = direct ? cf_engine_render_original_packed(_exports.session.engine, linBuf, w, h, 1024, isRaw, baseEv, &grade, outMem, bits16 ? 16 : 8, bytes)
                    : cf_engine_render_packed(_exports.session.engine, linBuf, w, h, 1024, &dev, &dark, &grade, outMem, bits16 ? 16 : 8, bytes);
    }
    cf_free_image(linBuf);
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
    if (!cs) { CGDataProviderRelease(prov); return nullptr; }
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

@end
