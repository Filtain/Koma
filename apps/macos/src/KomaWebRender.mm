#include "koma_sample.hpp"
#import "KomaWebCommands.hpp"
#import "KomaImageCodec.hpp"
#import "KomaSelection.hpp"

@implementation ChromaFilmAppDelegate (WebRender)

- (BOOL)dispatchRenderAction:(NSString*)action body:(NSDictionary*)body {
    // Ignore messages that crossed a photo switch on their way from WebKit.
    NSString* target = [body[@"photoId"] isKindOfClass:NSString.class] ? body[@"photoId"] : nil;
    if (target.length && ![target isEqual:self.currentPhotoId] &&
        ([action isEqual:@"develop"] || [action isEqual:@"darkroom"] ||
         [action isEqual:@"grading"] || [action isEqual:@"framing"])) return YES;
    if ([action isEqualToString:@"upgradePreviewHD"]) { [self web_upgradePreviewHD:body]; return YES; }
    if ([action isEqualToString:@"develop"]) { [self web_develop:body]; return YES; }
    if ([action isEqualToString:@"darkroom"]) { [self web_darkroom:body]; return YES; }
    if ([action isEqualToString:@"cancelSelection"]) { [self web_cancelSelection:body]; return YES; }
    if ([action isEqualToString:@"selectRegion"]) { [self web_selectRegion:body]; return YES; }
    if ([action isEqualToString:@"gradeSample"]) { [self web_gradeSample:body]; return YES; }
    if ([action isEqualToString:@"grading"]) { [self web_grading:body]; return YES; }
    if ([action isEqualToString:@"framing"]) { [self web_framing:body]; return YES; }
    if ([action isEqualToString:@"setSoftProof"]) { [self web_setSoftProof:body]; return YES; }
    if ([action isEqualToString:@"setEdrDisplay"]) { [self web_setEdrDisplay:body]; return YES; }
    if ([action isEqualToString:@"syncMetalCanvas"]) { [self web_syncMetalCanvas:body]; return YES; }
    return NO;
}

- (void)web_upgradePreviewHD:(NSDictionary*)body {
    NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
    uint32_t reqEdge = body[@"maxEdge"] ? std::clamp<uint32_t>([body[@"maxEdge"] unsignedIntValue], 1800u, 3200u) : 3200u;
    NSString* path = self.currentPhotoPath;
    if (!pid.length || ![pid isEqualToString:self.currentPhotoId]) return;
    const uint64_t ticket = _render.tasks.load.current();
    const uint64_t request = [body[@"requestId"] unsignedLongLongValue];
    KomaWebBridgeRouter* bridge = self.bridge;
    // Every live request must release the UI's pending flag, including a
    // decode rejected under memory pressure. A new load owns its own state.
    auto finish = ^(bool ready, uint32_t w, uint32_t h, uint64_t originalVersion) {
        if (_sessionStopped.load() || ticket != _render.tasks.load.current()) return;
        [bridge callJS:@"onPreviewHDReady" withDict:@{
            @"photoId":pid, @"requestId":@(request), @"ready":@(ready),
            @"width":@(w), @"height":@(h), @"originalVersion":@(originalVersion),
        }];
    };
    if (!path.length || _render.pressure.load()) return finish(false, 0, 0, 0);
    dispatch_async(_render.decodeQueue, ^{
        if (ticket != _render.tasks.load.current()) return;
        dispatch_semaphore_wait(_render.decodeSem, DISPATCH_TIME_FOREVER);
        std::shared_ptr<DecodedPreviewEntry> hdEntry;
        if (!_render.pressure.load() && ticket == _render.tasks.load.current()) {
            @autoreleasepool {
                hdEntry = [self decodePreviewSyncAtPath:path photoId:pid maxEdge:reqEdge];
            }
        }
        dispatch_semaphore_signal(_render.decodeSem);
        if (!hdEntry) return finish(false, 0, 0, 0);
        dispatch_async(_render.gpuQueue, ^{
            if (ticket != _render.tasks.load.current()) return;
            if (_render.pressure.load() || !_render.activePreview || _render.activePreview->photoId != pid.UTF8String)
                return finish(false, 0, 0, 0);
            // Keep the exposure locked to the same meter as the export and
            // normal preview when the user zooms in. The HD resample can
            // otherwise change metering, trim and JPEG-noise estimates.
            const auto& base = *_render.activePreview;
            if (hdEntry->path != base.path || hdEntry->mtime != base.mtime || hdEntry->size != base.size)
                return finish(false, 0, 0, 0);
            const auto edge = std::max(_render.prevW, _render.prevH);
            if (std::max(hdEntry->width, hdEntry->height) <= edge)
                return finish(edge > 1600, _render.prevW, _render.prevH, 0);
            hdEntry->autoEv = base.autoEv;
            hdEntry->v8AutoEv = base.v8AutoEv;
            hdEntry->legacyAutoEv = base.legacyAutoEv;
            hdEntry->highlightTrim = base.highlightTrim;
            hdEntry->v8Trim = base.v8Trim;
            hdEntry->jpegStrength = base.jpegStrength;
            _render.activePreview = hdEntry;
            _render.prevW = hdEntry->width;
            _render.prevH = hdEntry->height;
            _render.gpuNegativePhotoId.clear();
            _render.gpuDarkroomPhotoId.clear();
#ifdef KOMA_USE_METAL_CANVAS
            _render.canvasComparePhotoId.clear();
            _render.canvasCompareGeomKey.clear();
#endif
            NSData* alignedOrig = hdEntry->original(_render.renderVersion, _render.lastFrameOpt.corrections);
            uint64_t origVer = ++_render.frameSeq;
            [bridge updateOriginal:alignedOrig version:origVer cachedFrame:nil];
            finish(true, hdEntry->width, hdEntry->height, origVer);
        });
    });
}

- (void)web_develop:(NSDictionary*)body {
    std::string rid = profile_for_edit(body);
    float userEv = [body[@"userExposureEv"] floatValue];
    float pushStops = [body[@"pushStops"] floatValue];
    float formatMm = [body[@"formatMm"] floatValue];
    int enableGrain = [body[@"enableGrain"] intValue];
    NSNumber* grainAmtNum = [body[@"grainAmount"] isKindOfClass:[NSNumber class]] ? body[@"grainAmount"] : nil;
    NSNumber* halationAmtNum = [body[@"halationAmount"] isKindOfClass:[NSNumber class]] ? body[@"halationAmount"] : nil;
    CFDarkroomOptions dark = darkroom_options(body);
    NSDictionary* gradingDict = [body[@"grading"] isKindOfClass:[NSDictionary class]] ? body[@"grading"] : nil;
    NSDictionary* editDict = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : body;
    NSString* activePid = [self.currentPhotoId copy];

    KomaGradeOptions gopt{};
    parse_grading_options(gradingDict, &gopt);

    uint64_t ticket = _render.tasks.develop.issue();
    dispatch_async(_render.gpuQueue, ^{
        if (ticket != _render.tasks.develop.current() || !_render.activePreview || !_render.engine) return;
        std::string pidStr = activePid ? activePid.UTF8String : "";
        if (!pidStr.empty() && _render.activePreview->photoId != pidStr) return;

        KomaDevelopOptions dev=develop_options(editDict,0.f);
        _render.renderVersion = render_version(editDict);
        _render.jpegDisabled = jpeg_disabled(editDict);
        dev.base_exposure_ev = _render.activePreview->meteredEv(_render.renderVersion);
        if (body[@"userExposureEv"]) dev.user_exposure_ev = userEv;
        if (body[@"pushStops"]) dev.push_stops = pushStops;
        if (body[@"formatMm"] && formatMm > 0.f) dev.format_width_mm = formatMm;
        dev.crop_fraction = 1.0f;
        if (body[@"enableGrain"]) dev.enable_grain = enableGrain;
        if (grainAmtNum) {
            dev.optics_flags |= CF_OPTICS_FLAG_GRAIN_AMOUNT;
            dev.grain_amount = std::clamp([grainAmtNum floatValue], 0.0f, 2.0f);
        }
        if (halationAmtNum) {
            dev.optics_flags |= CF_OPTICS_FLAG_HALATION_AMOUNT;
            dev.halation_amount = std::clamp([halationAmtNum floatValue], 0.0f, 2.0f);
        }
        dev.seed = 202;

        CFFilmFrameOptions fopt{};
        cf_parse_film_frame_options(editDict, _render.currentCapturedAt, activePid, &fopt, _render.currentMetadata);
        fopt.recipe_id = frame_stock_id(rid);
        fopt.format_width_mm = dev.format_width_mm;

        _render.activeRecipeId = rid;
        _render.lastDevOpt = dev;
        _render.lastDarkOpt = dark;
        _render.lastGrading = gopt;
        _render.lastFrameOpt = fopt;

        double devMs = 0.0, darkMs = 0.0, gradeMs = 0.0;
        std::vector<float> outSrgb(static_cast<size_t>(_render.prevW) * _render.prevH * 4);
        CFHistogramData hist{};
        _render.gpuNegativePhotoId.clear();
        _render.gpuDarkroomPhotoId.clear();
        if (![self prepareGradeInput:pidStr developMs:&devMs darkMs:&darkMs]) return;
        if (render_grade_to_display(_render.engine,_render.renderVersion,&_render.lastGrading,self.softProofMode,outSrgb.data(),&hist,&gradeMs)) return;
        if (!_render.tasks.develop.accepts(ticket)) return;
#ifdef KOMA_USE_METAL_CANVAS
        [self updateMetalCanvasTextureUseGraded:_render.lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

        CFFrameInset frameInset{};
        NSData* aligned=nil;
        NSData* jpg=finish_preview(*_render.activePreview,_render.renderVersion,_render.lastFrameOpt,outSrgb.data(),hist,frameInset,&aligned,false);
        if (!_render.tasks.develop.accepts(ticket)) return;
        if (!jpg.length) { [self.bridge callJS:@"onError" withDict:@{@"message":@"无法生成修整预览"}]; return; }
        NSDictionary* histDict = histogram_to_dict(hist);
        if (!pidStr.empty()) {
            std::string fkey = make_frame_cache_key(pidStr, _render.activeRecipeId, _render.lastDevOpt, _render.lastDarkOpt, _render.lastGrading, _render.lastFrameOpt, _render.renderVersion, _render.jpegDisabled, self.softProofMode, _render.prevW, _render.prevH);
            _render.storeFrame(fkey, *_render.activePreview, jpg, histDict, frameInset);
        }
        uint64_t ver = ++_render.frameSeq;
        uint64_t originalVersion=[self.bridge publishFrame:jpg original:aligned version:ver];
        [self updateThumbnail:jpg photoId:activePid];
        [self.bridge callJS:@"onFrameRendered" withDict:@{
            @"version": @(ver), @"originalVersion": @(originalVersion),
            @"photoId": activePid ?: @"",
            @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_render.engine)],
            @"developMs": @(devMs),
            @"darkroomMs": @(darkMs),
            @"gradingMs": @(gradeMs),
            @"stage": @"develop",
            @"autoEv": @(_render.lastDevOpt.base_exposure_ev),
            @"histogram": histDict,
            @"frameInset": frame_inset_to_dict(frameInset),
        }];
    });
}

- (void)web_darkroom:(NSDictionary*)body {
    CFDarkroomOptions dark = darkroom_options(body);
    NSDictionary* gradingDict = [body[@"grading"] isKindOfClass:[NSDictionary class]] ? body[@"grading"] : nil;
    NSDictionary* editDict = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : nil;
    NSString* activePid = [self.currentPhotoId copy];

    KomaGradeOptions gopt{};
    if (gradingDict) {
        parse_grading_options(gradingDict, &gopt);
    }

    uint64_t ticket = _render.tasks.darkroom.issue();
    dispatch_async(_render.gpuQueue, ^{
        if (ticket != _render.tasks.darkroom.current() || !_render.activePreview || !_render.engine) return;
        std::string pidStr = activePid ? activePid.UTF8String : "";
        if (!pidStr.empty() && _render.activePreview->photoId != pidStr) return;
        if (_render.activeRecipeId==originalProfile) return;

        _render.lastDarkOpt = dark;
        if (gradingDict) _render.lastGrading = gopt;
        if (editDict) {
            cf_parse_film_frame_options(editDict, _render.currentCapturedAt, activePid, &_render.lastFrameOpt, _render.currentMetadata);
            _render.lastFrameOpt.recipe_id = frame_stock_id(_render.activeRecipeId);
            _render.lastFrameOpt.format_width_mm = _render.lastDevOpt.format_width_mm;
        }

        double darkMs = 0.0, gradeMs = 0.0;
        std::vector<float> outSrgb(static_cast<size_t>(_render.prevW) * _render.prevH * 4);
        CFHistogramData hist{};
        _render.gpuDarkroomPhotoId.clear();
        if (![self prepareGradeInput:pidStr developMs:nullptr darkMs:&darkMs]) return;
        if (render_grade_to_display(_render.engine, _render.renderVersion, &_render.lastGrading, self.softProofMode, outSrgb.data(), &hist, &gradeMs)) return;
        if (!_render.tasks.darkroom.accepts(ticket)) return;
#ifdef KOMA_USE_METAL_CANVAS
        [self updateMetalCanvasTextureUseGraded:_render.lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

        CFFrameInset frameInset{};
        NSData* aligned=nil;
        NSData* jpg=finish_preview(*_render.activePreview,_render.renderVersion,_render.lastFrameOpt,outSrgb.data(),hist,frameInset,&aligned,false);
        if (!_render.tasks.darkroom.accepts(ticket)) return;
        if (!jpg.length) { [self.bridge callJS:@"onError" withDict:@{@"message":@"无法生成修整预览"}]; return; }
        NSDictionary* histDict = histogram_to_dict(hist);
        if (!pidStr.empty()) {
            std::string fkey = make_frame_cache_key(pidStr, _render.activeRecipeId, _render.lastDevOpt, _render.lastDarkOpt, _render.lastGrading, _render.lastFrameOpt, _render.renderVersion, _render.jpegDisabled, self.softProofMode, _render.prevW, _render.prevH);
            _render.storeFrame(fkey, *_render.activePreview, jpg, histDict, frameInset);
        }
        uint64_t ver = ++_render.frameSeq;
        uint64_t originalVersion=[self.bridge publishFrame:jpg original:aligned version:ver];
        [self.bridge callJS:@"onFrameRendered" withDict:@{
            @"version": @(ver), @"originalVersion": @(originalVersion),
            @"photoId": activePid ?: @"",
            @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_render.engine)],
            @"developMs": @(0.0),
            @"darkroomMs": @(darkMs),
            @"gradingMs": @(gradeMs),
            @"stage": @"darkroom",
            @"histogram": histDict,
            @"frameInset": frame_inset_to_dict(frameInset),
        }];
    });
}

- (void)web_cancelSelection:(NSDictionary*)body {
    // Sample the actual Metal input of each tool, before JPEG, mat and split view.
    _render.tasks.selection.issue();
}

- (void)web_selectRegion:(NSDictionary*)body {
    NSString* pid=[self.currentPhotoId copy];
    int kind=[body[@"kind"] intValue];
    if ((kind!=5 && kind!=6) || !pid.length || ![pid isEqual:body[@"photoId"]]) return;
    uint64_t ticket=_render.tasks.selection.issue();
    NSString* root=self.resourceRoot;
    NSNumber* token=body[@"token"];
    // Snapshot the matching preview on the GPU queue, then release the queue immediately.
    dispatch_async(_render.gpuQueue,^{
        NSData* source=(_render.activePreview && _render.activePreview->photoId==pid.UTF8String) ? _render.activePreview->analysisJpeg() : nil;
        dispatch_async(_render.selectionQueue,^{ @autoreleasepool {
            if (ticket!=_render.tasks.selection.current()) return;
            NSString* reason=nil;
            NSString* raster=KomaSelection::generate(source,kind,root,&reason);
            if (ticket!=_render.tasks.selection.current()) return;
            [self.bridge callJS:@"onSelection" withDict:@{@"token":token ?: @0,@"photoId":pid,@"kind":@(kind),
                @"raster":raster ?: @"", @"reason":reason ?: @""}];
        }});
    });
}

- (void)web_gradeSample:(NSDictionary*)body {
    NSString* pid=[self.currentPhotoId copy];
    if (!pid.length || ![pid isEqual:body[@"photoId"]]) return;
    if ([body[@"stage"] intValue]==9) {
        // Sample the untouched linear decode. Reject clipped or dark patches in the UI.
        dispatch_async(_render.gpuQueue,^{
            auto entry=_render.activePreview;
            if (!entry || !entry->isRaw || entry->photoId!=pid.UTF8String) return;
            auto rgb=koma::edit::samplePatch(entry->linearRgba.data(),int(entry->width),int(entry->height),
                                           [body[@"x"] doubleValue],[body[@"y"] doubleValue],true);
            if (rgb) [self.bridge callJS:@"onGradeSample" withDict:@{@"photoId":pid,@"token":body[@"token"] ?: @0,
                @"rgb":@[@((*rgb)[0]),@((*rgb)[1]),@((*rgb)[2])]}];
        });
        return;
    }
    KomaGradeOptions probe{};
    parse_grading_options(body[@"grading"],&probe);
    probe.enabled=1;
    probe.tools.diagnostic=std::clamp([body[@"stage"] intValue],1,7);
    dispatch_async(_render.gpuQueue,^{
        if (!_render.activePreview || !_render.engine || ![self ensureGpuDarkroomReadyForPhoto:pid.UTF8String]) return;
        std::vector<float> pixels(size_t(_render.prevW)*_render.prevH*4);
        if (render_grade_to_srgb(_render.engine,_render.renderVersion,&probe,pixels.data(),nullptr,nullptr)!=0) return;
        auto rgb=koma::edit::samplePatch(pixels.data(),int(_render.prevW),int(_render.prevH),
                                        [body[@"x"] doubleValue],[body[@"y"] doubleValue],false);
        if (rgb) [self.bridge callJS:@"onGradeSample" withDict:@{@"photoId":pid,@"token":body[@"token"] ?: @0,
            @"rgb":@[@((*rgb)[0]),@((*rgb)[1]),@((*rgb)[2])]}];
    });
}

- (void)web_grading:(NSDictionary*)body {
    // Sub-millisecond Layer 2 Color Grading on cached Stage B print texture!
    NSDictionary* gradingDict = [body[@"grading"] isKindOfClass:[NSDictionary class]] ? body[@"grading"] : nil;
    NSDictionary* editDict = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : nil;
    NSString* activePid = [self.currentPhotoId copy];
    KomaGradeOptions gopt{};
    parse_grading_options(gradingDict, &gopt);

    int view=[body[@"gradeView"] intValue]; // 1/2 clip flags, 4 point range, 8 before, 16 solo compare
    uint64_t ticket = _render.tasks.grade.issue();
    dispatch_async(_render.gpuQueue, ^{
        if (ticket != _render.tasks.grade.current() || !_render.activePreview || !_render.engine) return;
        std::string pidStr = activePid ? activePid.UTF8String : "";
        if (!pidStr.empty() && _render.activePreview->photoId != pidStr) return;
        if (![self ensureGpuDarkroomReadyForPhoto:pidStr]) return;
        _render.lastGrading = gopt;
        if (editDict) {
            cf_parse_film_frame_options(editDict, _render.currentCapturedAt, activePid, &_render.lastFrameOpt, _render.currentMetadata);
            _render.lastFrameOpt.recipe_id = frame_stock_id(_render.activeRecipeId);
            _render.lastFrameOpt.format_width_mm = _render.lastDevOpt.format_width_mm;
        }

        double gradeMs = 0.0;
        std::vector<float> outSrgb(static_cast<size_t>(_render.prevW) * _render.prevH * 4);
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
        if (render_grade_to_display(_render.engine, _render.renderVersion, &display, self.softProofMode, outSrgb.data(), &hist, &gradeMs) != 0) return;
        if (!_render.tasks.grade.accepts(ticket)) return;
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
        NSData* jpg=finish_preview(*_render.activePreview,_render.renderVersion,_render.lastFrameOpt,outSrgb.data(),hist,frameInset,&aligned,view==64);
        if (!_render.tasks.grade.accepts(ticket)) return;
        if (!jpg.length) { [self.bridge callJS:@"onError" withDict:@{@"message":@"无法生成修整预览"}]; return; }
        NSDictionary* histDict = histogram_to_dict(hist);
        if (!view && !pidStr.empty()) {
            std::string fkey = make_frame_cache_key(pidStr, _render.activeRecipeId, _render.lastDevOpt, _render.lastDarkOpt, _render.lastGrading, _render.lastFrameOpt, _render.renderVersion, _render.jpegDisabled, self.softProofMode, _render.prevW, _render.prevH);
            _render.storeFrame(fkey, *_render.activePreview, jpg, histDict, frameInset);
        }
        uint64_t ver = ++_render.frameSeq;
        uint64_t originalVersion=[self.bridge publishFrame:jpg original:aligned version:ver];
        [self.bridge callJS:@"onFrameRendered" withDict:@{
            @"version": @(ver), @"originalVersion": @(originalVersion),
            @"photoId": activePid ?: @"",
            @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_render.engine)],
            @"developMs": @(0.0),
            @"darkroomMs": @(0.0),
            @"gradingMs": @(gradeMs),
            @"stage": @"grading", @"gradeView": @(view),
            @"histogram": histDict,
            @"frameInset": frame_inset_to_dict(frameInset),
        }];
    });
}

- (void)web_framing:(NSDictionary*)body {
    // Ultra-fast Film Border / Quartz Date Back re-composite on cached Stage B/C texture!
    NSDictionary* editDict = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : body;
    NSString* activePid = [self.currentPhotoId copy];
    uint64_t ticket = _render.tasks.frame.issue();
    dispatch_async(_render.gpuQueue, ^{
        if (ticket != _render.tasks.frame.current() || !_render.activePreview || !_render.engine) return;
        std::string pidStr = activePid ? activePid.UTF8String : "";
        if (!pidStr.empty() && _render.activePreview->photoId != pidStr) return;
        if (![self ensureGpuDarkroomReadyForPhoto:pidStr]) return;

        cf_parse_film_frame_options(editDict, _render.currentCapturedAt, activePid, &_render.lastFrameOpt, _render.currentMetadata);
        _render.lastFrameOpt.recipe_id = frame_stock_id(_render.activeRecipeId);
        _render.lastFrameOpt.format_width_mm = _render.lastDevOpt.format_width_mm;

        double gradeMs = 0.0;
        std::vector<float> outSrgb(static_cast<size_t>(_render.prevW) * _render.prevH * 4);
        CFHistogramData hist{};
        if (render_grade_to_display(_render.engine, _render.renderVersion, &_render.lastGrading, self.softProofMode, outSrgb.data(), &hist, &gradeMs) != 0) return;
        if (!_render.tasks.frame.accepts(ticket)) return;
#ifdef KOMA_USE_METAL_CANVAS
        [self updateMetalCanvasTextureUseGraded:_render.lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

        CFFrameInset frameInset{};
        NSData* aligned=nil;
        NSData* jpg=finish_preview(*_render.activePreview,_render.renderVersion,_render.lastFrameOpt,outSrgb.data(),hist,frameInset,&aligned,false);
        if (!_render.tasks.frame.accepts(ticket)) return;
        if (!jpg.length) { [self.bridge callJS:@"onError" withDict:@{@"message":@"无法生成修整预览"}]; return; }
        NSDictionary* histDict = histogram_to_dict(hist);
        if (!pidStr.empty()) {
            std::string fkey = make_frame_cache_key(pidStr, _render.activeRecipeId, _render.lastDevOpt, _render.lastDarkOpt, _render.lastGrading, _render.lastFrameOpt, _render.renderVersion, _render.jpegDisabled, self.softProofMode, _render.prevW, _render.prevH);
            _render.storeFrame(fkey, *_render.activePreview, jpg, histDict, frameInset);
        }
        uint64_t ver = ++_render.frameSeq;
        uint64_t originalVersion=[self.bridge publishFrame:jpg original:aligned version:ver];
        [self.bridge callJS:@"onFrameRendered" withDict:@{
            @"version": @(ver), @"originalVersion": @(originalVersion),
            @"photoId": activePid ?: @"",
            @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_render.engine)],
            @"developMs": @(0.0),
            @"darkroomMs": @(0.0),
            @"gradingMs": @(gradeMs),
            @"stage": @"grading",
            @"histogram": histDict,
            @"frameInset": frame_inset_to_dict(frameInset),
        }];
    });
}

- (void)web_setSoftProof:(NSDictionary*)body {
    CFSoftProofMode nextMode = parse_soft_proof_mode(body[@"mode"]);
    self.softProofMode = nextMode;
    NSString* activePid = [self.currentPhotoId copy];
    uint64_t ticket = _render.tasks.grade.issue();
    dispatch_async(_render.gpuQueue, ^{
        if (ticket != _render.tasks.grade.current() || !_render.activePreview || !_render.engine) return;
        std::string pidStr = activePid ? activePid.UTF8String : "";
        if (!pidStr.empty() && _render.activePreview->photoId != pidStr) return;
        if (![self ensureGpuDarkroomReadyForPhoto:pidStr]) return;

        double gradeMs = 0.0;
        std::vector<float> outSrgb(static_cast<size_t>(_render.prevW) * _render.prevH * 4);
        CFHistogramData hist{};
        if (render_grade_to_display(_render.engine, _render.renderVersion, &_render.lastGrading, nextMode, outSrgb.data(), &hist, &gradeMs) != 0) return;
        if (!_render.tasks.grade.accepts(ticket)) return;
#ifdef KOMA_USE_METAL_CANVAS
        [self updateMetalCanvasTextureUseGraded:_render.lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

        CFFrameInset frameInset{};
        NSData* aligned = nil;
        NSData* jpg = finish_preview(*_render.activePreview, _render.renderVersion, _render.lastFrameOpt, outSrgb.data(), hist, frameInset, &aligned, false);
        if (!_render.tasks.grade.accepts(ticket)) return;
        if (!jpg.length) return;
        NSDictionary* histDict = histogram_to_dict(hist);
        if (!pidStr.empty()) {
            std::string fkey = make_frame_cache_key(pidStr, _render.activeRecipeId, _render.lastDevOpt, _render.lastDarkOpt, _render.lastGrading, _render.lastFrameOpt, _render.renderVersion, _render.jpegDisabled, nextMode, _render.prevW, _render.prevH);
            _render.storeFrame(fkey, *_render.activePreview, jpg, histDict, frameInset);
        }
        uint64_t ver = ++_render.frameSeq;
        uint64_t originalVersion = [self.bridge publishFrame:jpg original:aligned version:ver];
        [self.bridge callJS:@"onFrameRendered" withDict:@{
            @"version": @(ver), @"originalVersion": @(originalVersion),
            @"photoId": activePid ?: @"",
            @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_render.engine)],
            @"developMs": @(0.0),
            @"darkroomMs": @(0.0),
            @"gradingMs": @(gradeMs),
            @"stage": @"grading",
            @"histogram": histDict,
            @"frameInset": frame_inset_to_dict(frameInset),
        }];
    });
}

- (void)web_setEdrDisplay:(NSDictionary*)body {
#ifdef KOMA_USE_METAL_CANVAS
    BOOL enabled = [body[@"enabled"] boolValue];
    if (self.metalCanvas) {
        self.metalCanvas.edrEnabled = enabled;
    }
#endif
}

- (void)web_syncMetalCanvas:(NSDictionary*)body {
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
    if (_render.compareRequested.exchange(comparing) != comparing && comparing) {
        NSString* photo = self.currentPhotoId;
        const auto ticket = _render.tasks.load.current();
        dispatch_async(_render.gpuQueue, ^{
            if (photo.length && _render.tasks.load.accepts(ticket))
                [self prepareCanvasComparisonForPhoto:photo.UTF8String];
        });
    }
    self.metalCanvas.compareEnabled = comparing;
    self.metalCanvas.splitRatio = std::clamp(split, 0.0f, 1.0f);
    self.metalCanvas.zoomScale = std::clamp(zoom, 1.0f, 8.0f);
    self.metalCanvas.panOffset = CGPointMake(panX, panY);
    [self applyMetalCanvasPresentation];
#endif
}

@end
