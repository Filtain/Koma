#import "KomaWebCommands.hpp"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "KomaCatalog.hpp"
#import "KomaImageCodec.hpp"
#import "KomaOutput.hpp"
#import "KomaExport.hpp"
#import "KomaOutputView.h"

@implementation ChromaFilmAppDelegate (WebVariants)

- (BOOL)dispatchVariantsAction:(NSString*)action body:(NSDictionary*)body {
    if ([action isEqualToString:@"createVariant"]) { [self web_createVariant:body]; return YES; }
    if ([action isEqualToString:@"renameVariant"]) { [self web_renameVariant:body]; return YES; }
    if ([action isEqualToString:@"exportAllVariants"]) { [self web_exportAllVariants:body]; return YES; }
    if ([action isEqualToString:@"deleteVariant"]) { [self web_deleteVariant:body]; return YES; }
    if ([action isEqualToString:@"compareVariant"]) { [self web_compareVariant:body]; return YES; }
    if ([action isEqualToString:@"clearVariantCompare"]) { [self web_clearVariantCompare:body]; return YES; }
    return NO;
}

- (void)web_createVariant:(NSDictionary*)body {
    NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
    NSString* name = [body[@"name"] isKindOfClass:[NSString class]] ? body[@"name"] : @"虚拟副本";
    NSDictionary* currentEdit = [body[@"currentEdit"] isKindOfClass:[NSDictionary class]] ? body[@"currentEdit"] : nil;
    NSDictionary* newEdit = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : currentEdit;
    if (!pid.length || !newEdit || !valid_catalog_edit(newEdit)) return;
    dispatch_async(self.catalog.queue, ^{
        NSDictionary* created = [self.catalog.library createVariantForPhotoId:pid name:name edit:newEdit
            currentEdit:currentEdit primaryName:body[@"primaryName"]];
        if (!created) { [self catalogWriteFailed]; return; }
        NSArray* updated = [self.catalog.library variantsForPhotoId:pid] ?: @[];
        [self.bridge callJS:@"onVariantsUpdated" withDict:@{
            @"photoId": pid,
            @"variants": updated,
            @"activeVariantId": created[@"id"] ?: @"",
        }];
    });
}

- (void)web_renameVariant:(NSDictionary*)body {
    NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
    NSString* vid = [body[@"variantId"] isKindOfClass:[NSString class]] ? body[@"variantId"] : nil;
    NSString* name = [body[@"name"] isKindOfClass:[NSString class]] ? body[@"name"] : nil;
    if (!pid.length || !vid.length || !name.length) return;
    dispatch_async(self.catalog.queue, ^{
        if (![self.catalog.library renameVariantId:vid photoId:pid toName:name]) { [self catalogWriteFailed]; return; }
        NSArray* updated = [self.catalog.library variantsForPhotoId:pid] ?: @[];
        [self.bridge callJS:@"onVariantsUpdated" withDict:@{@"photoId": pid, @"variants": updated}];
    });
}

- (void)web_exportAllVariants:(NSDictionary*)body {
    NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
    NSString* path = self.currentPhotoPath;
    if (!pid.length || !path.length || _exports.batchActive || _exports.singleActive || self.catalog.switching || self.catalog.migrating) return;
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
        NSDictionary* expOpts = [accessory settings];
        if (!expOpts) {
            [self.bridge callJS:@"onToast" withDict:@{@"message": en
                ? @"Invalid output dimensions. Check pixel/percent values."
                : @"输出尺寸无效，未导出。请检查像素值或百分比。"}];
            return;
        }
        NSURL* dirURL = panel.URL;
        NSString* fmt = [accessory tagName];
        NSString* ext = [accessory fileExtension];
        self->_exports.batchActive = true;
        self->_exports.batchCancelRequested.store(false);
        dispatch_async(self.catalog.queue, ^{
            NSArray* variants = [self.catalog.library variantsForPhotoId:pid];
            if (!variants.count) {
                dispatch_async(dispatch_get_main_queue(), ^{ self->_exports.batchActive = false; });
                return;
            }
            NSString* stem = path.lastPathComponent.stringByDeletingPathExtension;
            int total = (int)variants.count;
            [self.bridge callJS:@"onBatchExportProgress" withDict:@{@"state": @"working", @"done": @0, @"total": @(total)}];
            // Reuse the export engine for the entire set of variants.
            self->_exports.submit(^{
                int okCnt = 0;
                int processed = 0;
                for (int idx = 0; idx < total; ++idx) @autoreleasepool {
                    if (self->_exports.batchCancelRequested.load()) break;
                    NSDictionary* v = variants[idx];
                    NSString* vname = [v[@"name"] isKindOfClass:NSString.class] ? v[@"name"] : [NSString stringWithFormat:@"v%d", idx + 1];
                    [self.bridge callJS:@"onBatchExportProgress" withDict:@{
                        @"state": @"working", @"done": @(processed), @"total": @(total), @"fileName": vname
                    }];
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
                    ++processed;
                }
                const bool cancelled = self->_exports.batchCancelRequested.load();
                NSDictionary* doneInfo = @{
                    @"state": cancelled ? @"cancelled" : @"done",
                    @"done": @(okCnt),
                    @"total": @(total),
                    @"failed": @(processed - okCnt),
                    @"remaining": @(total - processed),
                    @"folderName": dirURL.lastPathComponent ?: @"",
                };
                dispatch_async(dispatch_get_main_queue(), ^{
                    self->_exports.batchActive = false;
                    [self.bridge callJS:@"onBatchExportProgress" withDict:doneInfo];
                });
            });
        });
    }];
}

- (void)web_deleteVariant:(NSDictionary*)body {
    NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
    NSString* vid = [body[@"variantId"] isKindOfClass:[NSString class]] ? body[@"variantId"] : nil;
    if (!pid.length || !vid.length) return;
    dispatch_async(self.catalog.queue, ^{
        if (![self.catalog.library deleteVariantId:vid photoId:pid]) { [self catalogWriteFailed]; return; }
        NSArray* updated = [self.catalog.library variantsForPhotoId:pid] ?: @[];
        [self.bridge callJS:@"onVariantsUpdated" withDict:@{
            @"photoId": pid,
            @"variants": updated,
            @"deletedId": vid,
        }];
    });
}

- (void)web_compareVariant:(NSDictionary*)body {
    NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
    NSString* vid = [body[@"variantId"] isKindOfClass:[NSString class]] ? body[@"variantId"] : @"";
    NSString* label = [body[@"label"] isKindOfClass:[NSString class]] ? body[@"label"] : @"对照方案";
    NSDictionary* vedit = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : nil;
    if (!pid.length || !vedit || !valid_catalog_edit(vedit)) return;
    dispatch_async(_render.gpuQueue, ^{
        if (!_render.activePreview || !_render.engine || _render.activePreview->photoId != pid.UTF8String) return;
        const int vver = render_version(vedit);
        const bool vJpegOff = jpeg_disabled(vedit);
        std::string vrid = profile_for_edit(vedit);
        const bool vDirect = (vrid == originalProfile);
        KomaDevelopOptions vdev = develop_options(vedit, _render.activePreview->meteredEv(vver));
        CFDarkroomOptions vdark = darkroom_options(vedit);
        KomaGradeOptions vgrade{};
        parse_grading_options([vedit[@"grading"] isKindOfClass:[NSDictionary class]] ? vedit[@"grading"] : nil, &vgrade);
        CFFilmFrameOptions vframe{};
        cf_parse_film_frame_options(vedit, _render.currentCapturedAt, pid, &vframe, _render.currentMetadata);
        vframe.recipe_id = frame_stock_id(vrid);
        vframe.format_width_mm = vdev.format_width_mm;

        // Render target variant into preview float buffers without mutating active edit state
        cf_engine_set_source(_render.engine, vver, (vDirect || vJpegOff) ? 0.f : _render.activePreview->jpegStrength);
        auto pixels = _render.activePreview->linearRgba.data();
        std::unique_ptr<float,decltype(&free)> corrected(nullptr,&free);
        const bool useInput = _render.isRaw && ((!vDirect && vdev.adjustRaw(_render.activePreview->trimFor(vver))) ||
                                         (vDirect && (vdev.hasRawWb() || vdev.rawHighlightMode != 0)));
        if (useInput || KomaPhoto::hasCorrections(vframe.corrections)) {
            const size_t bytes = size_t(_render.prevW) * _render.prevH * 4 * sizeof(float);
            corrected.reset(static_cast<float*>(malloc(bytes)));
            if (!corrected) return;
            memcpy(corrected.get(), pixels, bytes);
            pixels = corrected.get();
            if (useInput) vdev.applyRaw(pixels, size_t(_render.prevW) * _render.prevH, _render.activePreview->trimFor(vver), !vDirect);
            if (!KomaPhoto::correct(pixels, _render.prevW, _render.prevH, vframe.corrections)) return;
        }
        bool renderOk = false;
        if (vDirect) {
            renderOk = (cf_engine_prepare_original(_render.engine, pixels, _render.prevW, _render.prevH, _render.isRaw, vdev.base_exposure_ev, nullptr) == 0);
        } else {
            if (_render.loadedRecipeId != vrid) {
                char err[256]{};
                if (cf_engine_load_recipe(_render.engine, vrid.c_str(), err, sizeof(err)) != 0) return;
                _render.loadedRecipeId = vrid;
            }
            renderOk = (cf_engine_develop_negative(_render.engine, pixels, _render.prevW, _render.prevH, &vdev, nullptr) == 0) &&
                       (cf_engine_output_darkroom(_render.engine, &vdark, nullptr, nullptr, nullptr) == 0);
        }
        // Engine cache now holds the compare variant; clear active GPU markers so next active render re-binds cleanly.
        _render.gpuNegativePhotoId.clear();
        _render.gpuDarkroomPhotoId.clear();
        if (!renderOk) return;

        std::vector<float> outDisplay(size_t(_render.prevW) * _render.prevH * 4);
        CFHistogramData dummyHist{};
        const CFSoftProofMode proof = (vver >= 8) ? self.softProofMode : CF_SOFT_PROOF_NONE;
        if (render_grade_to_display(_render.engine, vver, &vgrade, proof, outDisplay.data(), &dummyHist, nullptr) != 0) return;

#ifdef KOMA_USE_METAL_CANVAS
        std::shared_ptr<float> cmpLinP3;
        uint32_t cmpW = _render.prevW, cmpH = _render.prevH;
        if (!_snapshotMode && self.metalCanvas) {
            std::vector<float> rawP3(size_t(_render.prevW) * _render.prevH * 4);
            if (cf_engine_render_canvas(_render.engine, vgrade.enabled ? 1 : 0, proof, rawP3.data(), nullptr) == 0) {
                KomaPhoto::Plane vplane(_render.prevW, _render.prevH, vframe.corrections);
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
        NSData* vJpg = finish_preview(*_render.activePreview, vver, vframe, outDisplay.data(), dummyHist, vInset, nullptr, false);
        if (!vJpg.length) return;
        uint64_t ver = ++_render.frameSeq;
        self.bridge.variant = vJpg;
        _render.variantCompareActive = true;
#ifdef KOMA_USE_METAL_CANVAS
        if (cmpLinP3) {
            id<MTLDevice> dev = (__bridge id<MTLDevice>)cf_engine_metal_device(_render.engine);
            id<MTLTexture> cmp = [KomaMetalCanvasView textureWithDevice:dev rgba:cmpLinP3.get() width:cmpW height:cmpH];
            if (cmp) dispatch_async(dispatch_get_main_queue(), ^{
                if (![self.currentPhotoId isEqual:pid]) return;
                self.metalCanvas.compareTexture = cmp;
                [self applyMetalCanvasPresentation];
            });
        }
#endif
        [self.bridge callJS:@"onVariantCompareReady" withDict:@{
            @"active": @YES,
            @"photoId": pid,
            @"variantId": vid,
            @"label": label,
            @"version": @(ver),
        }];
    });
}

- (void)web_clearVariantCompare:(NSDictionary*)body {
    NSString* pid = self.currentPhotoId;
    dispatch_async(_render.gpuQueue, ^{
        _render.variantCompareActive = false;
        self.bridge.variant = nil;
#ifdef KOMA_USE_METAL_CANVAS
        _render.canvasComparePhotoId.clear();
        _render.canvasCompareGeomKey.clear();
        if (_render.activePreview && _render.engine && pid.length && _render.activePreview->photoId == pid.UTF8String) {
            if ([self ensureGpuDarkroomReadyForPhoto:pid.UTF8String]) {
                if (!_render.lastGrading.enabled || cf_engine_apply_grading(_render.engine, &_render.lastGrading, nullptr, nullptr, nullptr) == 0) {
                    [self updateMetalCanvasTextureUseGraded:_render.lastGrading.enabled ? 1 : 0 photoId:pid.UTF8String];
                }
            }
        }
#endif
        [self.bridge callJS:@"onVariantCompareReady" withDict:@{@"active": @NO, @"photoId": pid ?: @""}];
    });
}

@end
