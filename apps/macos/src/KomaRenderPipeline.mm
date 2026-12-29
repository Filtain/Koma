#import "KomaAppPrivate.hpp"
#import "KomaImageCodec.hpp"
#include "koma_preview_color.hpp"
#import "KomaCatalog.hpp"
#import "KomaRaw.hpp"
#import "KomaAutoGrade.hpp"
#import "KomaOutput.hpp"

// KomaRenderPipeline.mm — MetalCanvas presentation, preview/HD 3200px decode,
// LRU frame/preview caches, GPU darkroom pipeline, photo loading, and closed-loop reference matching.

@implementation ChromaFilmAppDelegate (RenderPipeline)

- (CFSoftProofMode)softProofMode {
    return static_cast<CFSoftProofMode>(_render.softProofAtomic.load());
}

- (void)setSoftProofMode:(CFSoftProofMode)mode {
    _render.softProofAtomic.store(static_cast<int>(mode));
}

#ifdef KOMA_USE_METAL_CANVAS
- (void)applyMetalCanvasPresentation {
    if (!self.metalCanvas || !self.window) return;
    const bool show = (!_snapshotMode &&
                       _metalCanvasEligible &&
                       _metalCanvasRect.size.width > 16.0 &&
                       _metalCanvasRect.size.height > 16.0 &&
                       self.metalCanvas.displayTexture != nil &&
                       (!self.metalCanvas.compareEnabled || self.metalCanvas.compareTexture != nil) &&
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
        [self.bridge callJS:@"onMetalCanvasState" withDict:@{@"active": @(show)}];
    }
}

// Publish immutable textures. The main queue and in-flight draw commands retain
// each frame until presentation ends, without recycling an in-use render target.
- (void)updateMetalCanvasTextureUseGraded:(int)useGraded photoId:(const std::string&)pid {
    const auto ticket = _render.tasks.load.current();
    if (_snapshotMode || !self.metalCanvas || !_render.engine || !_render.prevW || !_render.prevH || pid.empty()) return;
    id<MTLDevice> dev = (__bridge id<MTLDevice>)cf_engine_metal_device(_render.engine);
    if (!dev) return;
    const CFSoftProofMode proof = _render.renderVersion >= 8 ? self.softProofMode : CF_SOFT_PROOF_NONE;
    KomaPhoto::Plane plane(_render.prevW, _render.prevH, _render.lastFrameOpt.corrections);
    const bool identityPlane = plane.identity();
    uint32_t dispW = _render.prevW, dispH = _render.prevH;
    id<MTLTexture> tex = nil;
    if (identityPlane) {
        MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                   width:_render.prevW height:_render.prevH mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        td.storageMode = MTLStorageModePrivate;
        tex = [dev newTextureWithDescriptor:td];
        if (!tex || cf_engine_render_canvas(_render.engine, useGraded, proof, nullptr, (__bridge void*)tex)) return;
    } else {
        std::vector<float> rawDisplay(static_cast<size_t>(_render.prevW) * _render.prevH * 4);
        if (cf_engine_render_canvas(_render.engine, useGraded, proof, rawDisplay.data(), nullptr)) return;
        std::unique_ptr<float, decltype(&free)> mapped(KomaPhoto::project_extended(rawDisplay.data(), plane), &free);
        if (!mapped) return;
        dispW = plane.width;
        dispH = plane.height;
        tex = [KomaMetalCanvasView textureWithDevice:dev rgba:mapped.get() width:dispW height:dispH];
        if (!tex) return;
    }

    if (_render.compareRequested.load()) [self prepareCanvasComparisonForPhoto:pid];
    std::string pidCopy = pid;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!self.metalCanvas || !_render.tasks.load.accepts(ticket)) return;
        self.metalCanvas.inputColorSpace = KomaCanvasInputExtendedLinearP3;
        self.metalCanvas.inputIsLinear = YES;
        self.metalCanvas.displayTexture = tex;
        self->_canvasDisplayPhotoId = pidCopy;
        [self applyMetalCanvasPresentation];
    });
}

// GPU queue. Generate the linear P3 comparison only for split view / Space.
- (void)prepareCanvasComparisonForPhoto:(const std::string&)pid {
    if (!_render.compareRequested.load() || _render.variantCompareActive ||
        !_render.activePreview || _render.activePreview->photoId != pid || !_render.engine) return;
    const auto ticket = _render.tasks.load.current();
    id<MTLDevice> dev = (__bridge id<MTLDevice>)cf_engine_metal_device(_render.engine);
    KomaPhoto::Plane plane(_render.prevW, _render.prevH, _render.lastFrameOpt.corrections);
    char gbuf[256];
    std::snprintf(gbuf, sizeof(gbuf), "%d:%d:%d:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f:%.5f",
                  plane.width, plane.height, plane.turns, plane.left, plane.top, plane.wide, plane.high,
                  plane.scale, plane.co, plane.si, plane.kx, plane.ky, plane.lens);
    std::string geomKey = std::to_string(_render.renderVersion) + ":" + gbuf;

    if ((_render.canvasComparePhotoId == pid && _render.canvasCompareGeomKey == geomKey) ||
        _render.activePreview->linearRgba.empty()) return;

    const size_t n = static_cast<size_t>(_render.prevW) * _render.prevH;
    using Pixels = std::unique_ptr<float, decltype(&free)>;
    Pixels pixels(static_cast<float*>(malloc(n * 4 * sizeof(float))), &free);
    if (!pixels) return;
    const float* lin = _render.activePreview->linearRgba.data();
    const koma::OriginalPreview preview(_render.activePreview->isRaw,
        _render.activePreview->meteredEv(_render.renderVersion), _render.renderVersion);
    float* dst = pixels.get();
    for (size_t i = 0; i < n; ++i) {
        const auto rgb = preview.p3_linear({lin[i*4], lin[i*4+1], lin[i*4+2]});
        dst[i*4] = rgb.x;
        dst[i*4+1] = rgb.y;
        dst[i*4+2] = rgb.z;
        dst[i*4+3] = 1.0f;
    }
    if (!plane.identity()) pixels.reset(KomaPhoto::project_extended(pixels.get(), plane));
    if (!pixels || !_render.tasks.load.accepts(ticket)) return;
    id<MTLTexture> compare = [KomaMetalCanvasView textureWithDevice:dev rgba:pixels.get()
                                                             width:plane.width height:plane.height];
    if (!compare) return;
    _render.canvasComparePhotoId = pid;
    _render.canvasCompareGeomKey = geomKey;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!_render.tasks.load.accepts(ticket)) return;
        self.metalCanvas.compareTexture = compare;
        [self applyMetalCanvasPresentation];
    });
}
#endif

- (void)resolvePaths {
    self.resourceRoot = NSBundle.mainBundle.resourcePath;
    self.bridge.resourceRoot = self.resourceRoot;
    self.bridge.webRoot = [self.resourceRoot stringByAppendingPathComponent:@"web"];
}

- (void)initializeEngine:(char*)err capacity:(size_t)capacity {
    _render.open(self.resourceRoot, err, capacity);
}

- (void)updateThumbnail:(NSData*)jpg photoId:(NSString*)pid {
    if (!pid.length || !jpg.length) return;
    dispatch_async(self.catalog.thumbQueue,^{
        [self.catalog.library saveGradedThumbnailFromJPEG:jpg forPhotoId:pid];
        [self.bridge callJS:@"onThumbUpdated" withDict:@{@"photoId":pid}];
    });
}

- (std::shared_ptr<DecodedPreviewEntry>)decodePreviewSyncAtPath:(NSString*)path
                                                        photoId:(NSString*)photoId
                                                        maxEdge:(uint32_t)maxEdge {
    if (path.length == 0) return nullptr;
    const uint32_t targetEdge = maxEdge > 0 ? maxEdge : 1600u;
    const bool isHD = targetEdge > 1600u;
    std::string pidStr = photoId ? photoId.UTF8String : path.UTF8String;
    if (!isHD) {
        if (auto hit = _render.cachedPreview(pidStr)) {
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
    // Keep the old and current meters. Encode comparison JPEGs only on demand.
    entry->autoEv = cf_compute_scene_metering_ev(lin, w, h, isRaw);
    entry->v8AutoEv = cf_compute_scene_metering_ev_for_version(lin, w, h, isRaw, 8);
    entry->legacyAutoEv = isRaw ? cf_compute_scene_metering_ev_v1(lin, w, h, isRaw) : entry->v8AutoEv;
    if (isRaw) {
        entry->highlightTrim = KomaRawLight::trim(lin, size_t(w)*h, entry->autoEv, CF_RENDER_VERSION);
        entry->v8Trim = KomaRawLight::trim(lin, size_t(w)*h, entry->v8AutoEv, 8);
    }
    entry->linearRgba.assign(lin, lin + static_cast<size_t>(w) * h * 4);
    cf_free_image(lin);

    if (!isHD) _render.storePreview(entry);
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

    if (auto cached = _render.cachedPreview(pidStr)) {
        if (cached->matches(path)) {
            if (outHitCache) *outHitCache=true;
            return cached;
        }
        _render.invalidateFrames();
    }

    pidStr+="|"+std::string(path.UTF8String);
    return _render.acquire(pidStr, [&] {
        return [self decodePreviewSyncAtPath:path photoId:photoId];
    });
}

- (void)prefetchPhotoIds:(NSArray<NSString*>*)photoIds {
    if (_render.pressure.load() || ![photoIds isKindOfClass:[NSArray class]] || photoIds.count == 0) return;
    const auto ticket = _render.tasks.load.current();
    NSArray<NSString*>* idsCopy = [photoIds copy];
    dispatch_async(self.catalog.queue, ^{
        for (NSString* pid in idsCopy) {
            if (!_render.tasks.load.accepts(ticket) || _render.pressure.load()) return;
            if (![pid isKindOfClass:[NSString class]] || pid.length == 0) continue;
            std::string pidStr = pid.UTF8String;
            if (_render.cachedPreview(pidStr)) continue;
            NSDictionary* row = [self.catalog.library photoById:pid];
            NSString* path = row[@"path"];
            if (path.length == 0) continue;
            dispatch_async(_render.decodeQueue, ^{
                if (_render.tasks.load.accepts(ticket) && !_render.pressure.load()) [self acquirePreviewAtPath:path photoId:pid hitCache:nullptr];
            });
        }
    });
}

// GPU queue only. The grading input is either the original or a darkroom print.
- (bool)prepareGradeInput:(const std::string&)pid developMs:(double*)devMs darkMs:(double*)darkMs {
    if (!_render.activePreview || !_render.engine) return false;
    if (_render.gpuDarkroomPhotoId == pid && !pid.empty()) return true;
    const bool direct=_render.activeRecipeId==originalProfile;
    cf_engine_set_source(_render.engine,_render.renderVersion,(direct || _render.jpegDisabled) ? 0.f : _render.activePreview->jpegStrength);
    auto pixels=_render.activePreview->linearRgba.data();
    NSDictionary* c=_render.lastFrameOpt.corrections;
    if (!KomaPhoto::valid(c)) return false;
    std::unique_ptr<float,decltype(&free)> corrected(nullptr,&free);
    auto dev=_render.lastDevOpt;
    const bool useInput = _render.isRaw && ((!direct && dev.adjustRaw(_render.activePreview->trimFor(_render.renderVersion))) ||
                                     (direct && (dev.hasRawWb() || dev.rawHighlightMode != 0)));
    if (useInput || KomaPhoto::hasCorrections(c)) {
        const size_t bytes=size_t(_render.prevW)*_render.prevH*4*sizeof(float);
        corrected.reset(static_cast<float*>(malloc(bytes)));
        if (!corrected) return false;
        memcpy(corrected.get(),pixels,bytes);
        pixels=corrected.get();
        if (useInput) dev.applyRaw(pixels,size_t(_render.prevW)*_render.prevH,_render.activePreview->trimFor(_render.renderVersion),!direct);
        if (!KomaPhoto::correct(pixels,_render.prevW,_render.prevH,c)) return false;
    }
    if (direct) {
        _render.gpuNegativePhotoId.clear();
        if (cf_engine_prepare_original(_render.engine,pixels,_render.prevW,_render.prevH,_render.isRaw,_render.lastDevOpt.base_exposure_ev,devMs)) return false;
    } else {
        if (_render.gpuNegativePhotoId!=pid || pid.empty()) {
            if (_render.loadedRecipeId!=_render.activeRecipeId) {
                char err[256]{};
                if (cf_engine_load_recipe(_render.engine,_render.activeRecipeId.c_str(),err,sizeof(err))) {
                    [self.bridge callJS:@"onError" withDict:@{@"message":[NSString stringWithUTF8String:err]}];
                    return false;
                }
                _render.loadedRecipeId=_render.activeRecipeId;
            }
            if (cf_engine_develop_negative(_render.engine,pixels,_render.prevW,_render.prevH,&dev,devMs)) return false;
            _render.gpuNegativePhotoId=pid;
        }
        if (cf_engine_output_darkroom(_render.engine,&_render.lastDarkOpt,nullptr,nullptr,darkMs)) return false;
    }
    _render.gpuDarkroomPhotoId=pid;
    return true;
}

- (bool)ensureGpuDarkroomReadyForPhoto:(const std::string&)pid {
    return [self prepareGradeInput:pid developMs:nullptr darkMs:nullptr];
}

// Saving from the uncropped work surface must never store that surface as
// a thumbnail. Reuse the normal frame cache, or render the saved composition
// without publishing it to the main window or changing the comparison.
- (void)saveCompositionThumbnail:(NSDictionary*)edit photoId:(NSString*)pid {
    dispatch_async(_render.gpuQueue,^{
        if (!_render.activePreview || !_render.engine || _render.activePreview->photoId!=pid.UTF8String) return;
        CFFilmFrameOptions frame{};
        cf_parse_film_frame_options(edit,_render.currentCapturedAt,pid,&frame,_render.currentMetadata);
        frame.recipe_id=frame_stock_id(_render.activeRecipeId);
        frame.format_width_mm=_render.lastDevOpt.format_width_mm;
        KomaGradeOptions grade{};
        parse_grading_options(edit[@"grading"],&grade);
        auto key=make_frame_cache_key(pid.UTF8String,_render.activeRecipeId,_render.lastDevOpt,_render.lastDarkOpt,grade,frame,_render.renderVersion,_render.jpegDisabled,self.softProofMode,_render.prevW,_render.prevH);
        NSData* jpg=nil;
        if (!_render.lookupFrame(key, *_render.activePreview, &jpg, nullptr, nullptr)) {
            if (![self ensureGpuDarkroomReadyForPhoto:pid.UTF8String]) return;
            std::vector<float> pixels(size_t(_render.prevW)*_render.prevH*4);
            CFHistogramData hist{};
            CFFrameInset inset{};
            if (render_grade_to_display(_render.engine,_render.renderVersion,&grade,self.softProofMode,pixels.data(),&hist,nullptr)) return;
            jpg=finish_preview(*_render.activePreview,_render.renderVersion,frame,pixels.data(),hist,inset,nullptr,false);
            if (!jpg.length) return;
            _render.storeFrame(key, *_render.activePreview, jpg, histogram_to_dict(hist), inset);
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
    [self loadPhotoById:photoId fallbackEdit:fallbackEdit prefetchIds:prefetchIds selection:0];
}

- (void)loadPhotoById:(NSString*)photoId
         fallbackEdit:(NSDictionary*)fallbackEdit
          prefetchIds:(NSArray<NSString*>*)prefetchIds
            selection:(uint64_t)selection {
    uint64_t loadTicket = _render.tasks.loadPhoto();
    const double now = NSProcessInfo.processInfo.systemUptime;
    const bool scrubbing = now - _render.lastSelection.exchange(now) < 0.24;
    NSDictionary* fbCopy = [fallbackEdit isKindOfClass:[NSDictionary class]] ? [fallbackEdit copy] : nil;
    NSArray<NSString*>* pfCopy = [prefetchIds isKindOfClass:[NSArray class]] ? [prefetchIds copy] : nil;

    dispatch_async(self.catalog.queue, ^{
        if (loadTicket != _render.tasks.load.current()) return;
        NSDictionary* row = [self.catalog.library photoById:photoId];
        if (!row || ![row[@"exists"] boolValue]) {
            [self.bridge callJS:@"onLoadFailed" withDict:@{@"id":photoId, @"selection":@(selection), @"message":@"原片离线，请在图库中重新定位。"}];
            [self pushLibraryRefresh]; return;
        }
        NSString* path = row[@"path"];
        NSString* editJson = [self.catalog pendingEdit:photoId] ?: row[@"editJson"] ?: @"";

        id parsedEditObj = [NSNull null];
        NSDictionary* effectiveEdit = fbCopy.count ? fbCopy : default_film_edit(self.catalog.directForImport);
        if (editJson.length && ![editJson isEqual:@"{}"]) {
            NSData* ed = [editJson dataUsingEncoding:NSUTF8StringEncoding];
            id obj = [NSJSONSerialization JSONObjectWithData:ed options:0 error:nil];
            if (!valid_catalog_edit(obj)) {
                [self.bridge callJS:@"onLoadFailed" withDict:@{@"id":photoId, @"selection":@(selection), @"message":@"编辑记录损坏或版本不兼容，已保留原记录。"}];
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

        // Look up a compressed finished frame before paying for RAW decode.
        // Validate both the source file and the complete edit/gamut key.
        DecodedPreviewEntry stamp;
        if (_render.cachedDimensions(pidStr, stamp) && stamp.matches(path)) {
            auto key = make_frame_cache_key(pidStr, rid, dev, dark, gopt, fopt, version,
                                            jpeg_disabled(effectiveEdit), activeProof, stamp.width, stamp.height);
            NSData* quick = nil;
            if (_render.lookupFrame(key, stamp, &quick, nullptr, nullptr) && _render.tasks.load.accepts(loadTicket)) {
                [self.bridge stageSwitchFrame:quick version:loadTicket];
                [self.bridge callJS:@"onSwitchPreview" withDict:@{@"selection":@(selection), @"photoId":photoId, @"version":@(loadTicket)}];
            }
        }

        // Coalesce key repeats before decode / grain synthesis. Never render
        // a reduced-quality negative into the live engine or the frame LRU.
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, scrubbing ? 100 * NSEC_PER_MSEC : 0), _render.decodeQueue, ^{
            if (loadTicket != _render.tasks.load.current()) return;
            auto tDecode0 = std::chrono::steady_clock::now();
            bool cacheHitPreview = false;
            std::shared_ptr<DecodedPreviewEntry> entry = [self acquirePreviewAtPath:path photoId:photoId hitCache:&cacheHitPreview];
            if (loadTicket != _render.tasks.load.current()) return;
            if (!entry || !entry->matches(path)) {
                [self.bridge callJS:@"onLoadFailed" withDict:@{@"id":photoId, @"selection":@(selection), @"message": [NSString stringWithFormat:@"无法读取照片：%@", fileName]}];
                return;
            }
            double decodeMs = cacheHitPreview ? 0.0 : std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tDecode0).count();
            KomaDevelopOptions devWithEv = dev;
            devWithEv.base_exposure_ev = entry->meteredEv(version);
            std::string frameKey = make_frame_cache_key(pidStr, rid, dev, dark, gopt, fopt, version, jpeg_disabled(effectiveEdit), activeProof, entry->width, entry->height);

            // Check rendered frame LRU cache (< 10 ms instant switch for already-viewed photos!)
            NSData* cachedFrameJpg = nil;
            NSDictionary* cachedHist = nil;
            CFFrameInset cachedInset{};
            bool hitFrame = _render.lookupFrame(frameKey, *entry, &cachedFrameJpg, &cachedHist, &cachedInset);

            if (!_render.tasks.load.accepts(loadTicket)) return;
            NSArray* variantsList = [self.catalog.library variantsForPhotoId:photoId] ?: @[];
            NSString* activeCopy = [self.catalog.library activeCopyForPhoto:photoId];
            if (!_render.tasks.load.accepts(loadTicket)) return;
            // All live image publishers share this serial queue. An older edit
            // must finish or be discarded before we install the next original.
            dispatch_async(_render.gpuQueue, ^{
                if (!_render.tasks.load.accepts(loadTicket) || !_render.engine) return;
                _render.variantCompareActive = false;
#ifdef KOMA_USE_METAL_CANVAS
                _render.canvasComparePhotoId.clear();
#endif
                _render.activePreview = entry;
                _render.prevW = entry->width;
                _render.prevH = entry->height;
                _render.isRaw = entry->isRaw;
                _render.renderVersion = version;
                _render.jpegDisabled = jpeg_disabled(effectiveEdit);
                _render.activeRecipeId = rid;
                _render.lastDevOpt = devWithEv;
                _render.lastDarkOpt = dark;
                _render.lastGrading = gopt;
                _render.lastFrameOpt = fopt;
                _render.currentMetadata = metadata;
                _render.currentCapturedAt = extractedDateNS ?: @"";
                _render.gpuNegativePhotoId.clear();
                _render.gpuDarkroomPhotoId.clear();
                const auto devTicket = _render.tasks.develop.current();
                NSDictionary* geometry = fopt.corrections;
                uint64_t origVer = ++_render.frameSeq;
                [self.bridge deferOriginal:^NSData*{
                    return entry->original(version, geometry);
                } version:origVer cachedFrame:cachedFrameJpg];

                self.bridge.variant = nil;
                // Commit the identity and export source before notifying the editor.
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (loadTicket != self->_render.tasks.load.current()) return;
#ifdef KOMA_USE_METAL_CANVAS
                    _canvasDisplayPhotoId.clear();
                    self.metalCanvas.compareTexture = nil;
                    [self applyMetalCanvasPresentation];
#endif
                    self.currentPhotoId = photoId;
                    self.currentPhotoPath = path;
                    self->_currentSourceSize=CGSizeMake([row[@"width"] intValue],[row[@"height"] intValue]);
                    self->_currentSourceMetadata=metadata;
                });
                [self.bridge callJS:@"onPhotoLoaded" withDict:@{
                    @"selection": @(selection),
                    @"photoId": photoId ?: @"",
                    @"activeVariantId": activeCopy ?: NSNull.null,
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
                    uint64_t frameVer = ++_render.frameSeq;
                    [self.bridge callJS:@"onFrameRendered" withDict:@{
                        @"version": @(frameVer), @"originalVersion": @(origVer),
                        @"photoId": photoId ?: @"",
                        @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_render.engine)],
                        @"developMs": @(0.0),
                        @"darkroomMs": @(decodeMs),
                        @"gradingMs": @(0.0),
                        @"stage": @"cached",
                        @"histogram": cachedHist ?: [NSNull null],
                        @"frameInset": frame_inset_to_dict(cachedInset),
                    }];
                    [self prefetchPhotoIds:pfCopy];
#ifdef KOMA_USE_METAL_CANVAS
                    if (_snapshotMode || !self.metalCanvas) return;
                    // A cached JPEG is sufficient while navigating. Bind the
                    // full, unchanged Metal pipeline once the selection settles.
                    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), _render.gpuQueue, ^{
                        if (!_render.tasks.load.accepts(loadTicket) || !_render.engine ||
                            _render.variantCompareActive || _render.activePreview != entry ||
                            _render.gpuDarkroomPhotoId == pidStr) return;
                        if ([self prepareGradeInput:pidStr developMs:nullptr darkMs:nullptr]) {
                            if (!_render.lastGrading.enabled || cf_engine_apply_grading(_render.engine, &_render.lastGrading, nullptr, nullptr, nullptr) == 0) {
                                [self updateMetalCanvasTextureUseGraded:_render.lastGrading.enabled ? 1 : 0 photoId:pidStr];
                            }
                        }
                    });
#endif
                    return;
                }
                if (!_render.tasks.develop.accepts(devTicket)) return;
                double devMs = 0.0, darkMs = 0.0, gradeMs = 0.0;
                std::vector<float> outSrgb(static_cast<size_t>(_render.prevW) * _render.prevH * 4);
                CFHistogramData hist{};
                auto failPreview = ^{
                    if (_render.tasks.load.accepts(loadTicket) && _render.tasks.develop.accepts(devTicket))
                        [self.bridge callJS:@"onError" withDict:@{@"photoId":photoId, @"message":@"无法生成修整预览"}];
                };
                if (![self prepareGradeInput:pidStr developMs:&devMs darkMs:&darkMs]) return failPreview();
                if (!_render.tasks.load.accepts(loadTicket) || !_render.tasks.develop.accepts(devTicket)) return;
                if (render_grade_to_display(_render.engine,_render.renderVersion,&_render.lastGrading,self.softProofMode,outSrgb.data(),&hist,&gradeMs)) return failPreview();
#ifdef KOMA_USE_METAL_CANVAS
                [self updateMetalCanvasTextureUseGraded:_render.lastGrading.enabled ? 1 : 0 photoId:pidStr];
#endif

                CFFrameInset frameInset{};
                NSData* jpg=finish_preview(*_render.activePreview,_render.renderVersion,_render.lastFrameOpt,outSrgb.data(),hist,frameInset,nullptr,false);
                if (!_render.tasks.load.accepts(loadTicket) || !_render.tasks.develop.accepts(devTicket)) return;
                if (!jpg.length) return failPreview();
                NSDictionary* histDict = histogram_to_dict(hist);
                _render.storeFrame(frameKey, *entry, jpg, histDict, frameInset);

                uint64_t ver = ++_render.frameSeq;
                if (![self.bridge completeSwitch:jpg originalVersion:origVer]) return failPreview();
                uint64_t originalVersion = origVer;
                [self updateThumbnail:jpg photoId:photoId];
                [self.bridge callJS:@"onFrameRendered" withDict:@{
                    @"version": @(ver), @"originalVersion": @(originalVersion),
                    @"photoId": photoId ?: @"",
                    @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_render.engine)],
                    @"developMs": @(devMs),
                    @"darkroomMs": @(darkMs),
                    @"gradingMs": @(gradeMs),
                    @"decodeMs": @(cacheHitPreview ? 0.0 : decodeMs),
                    @"stage": @"develop",
                    @"autoEv": @(_render.lastDevOpt.base_exposure_ev),
                    @"histogram": histDict,
                    @"frameInset": frame_inset_to_dict(frameInset),
                }];
                [self prefetchPhotoIds:pfCopy];
            });
        });
    });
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
    if (!_render.engine || entry.linearRgba.empty() || !entry.width || !entry.height) {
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
        uint32_t sy0 = y * step;
        uint32_t sy1 = std::min(sy0 + step, entry.height);
        for (uint32_t x = 0; x < tw; ++x) {
            uint32_t sx0 = x * step;
            uint32_t sx1 = std::min(sx0 + step, entry.width);
            double sr = 0.0, sg = 0.0, sb = 0.0;
            uint32_t cnt = 0;
            for (uint32_t yy = sy0; yy < sy1; ++yy) {
                const float* rp = entry.linearRgba.data() + size_t(yy) * entry.width * 4;
                for (uint32_t xx = sx0; xx < sx1; ++xx) {
                    const float* sp = rp + size_t(xx) * 4;
                    sr += sp[0]; sg += sp[1]; sb += sp[2]; ++cnt;
                }
            }
            float inv = cnt ? float(1.0 / double(cnt)) : 1.0f;
            float* dp = smallLin.data() + (size_t(y) * tw + x) * 4;
            dp[0] = float(sr) * inv; dp[1] = float(sg) * inv; dp[2] = float(sb) * inv; dp[3] = 1.f;
        }
    }

    std::string cachedNegKey;
    std::vector<float> outBuf(size_t(tw) * th * 4, 0.f);
    auto renderTrial = [&](NSDictionary* edit) -> KomaReferenceMatch::ImageStats {
        if (!edit || !_render.engine) return {};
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
        if (_render.loadedRecipeId != rid) {
            if (cf_engine_load_recipe(_render.engine, rid.c_str(), err, sizeof(err)) != 0) return {};
            _render.loadedRecipeId = rid;
            cachedNegKey.clear();
        }
        std::string negKey = rid + "|" + std::to_string(int(std::lround(dev.user_exposure_ev * 100))) + "|" +
                             std::to_string(int(std::lround(dark.user_warmth * 100))) + "|" +
                             std::to_string(dark.output_mode);
        if (cachedNegKey != negKey) {
            cf_engine_set_source(_render.engine, CF_RENDER_VERSION, entry.isRaw ? 0.f : entry.jpegStrength);
            std::vector<float> work = smallLin;
            if (entry.isRaw && dev.adjustRaw(entry.highlightTrim)) {
                dev.applyRaw(work.data(), size_t(tw) * th, entry.highlightTrim);
            }
            if (cf_engine_develop_negative(_render.engine, work.data(), tw, th, &dev, nullptr) != 0) return {};
            if (cf_engine_output_darkroom(_render.engine, &dark, nullptr, nullptr, nullptr) != 0) return {};
            cachedNegKey = negKey;
        }
        if (render_grade_to_display(_render.engine, CF_RENDER_VERSION, &grade, CF_SOFT_PROOF_NONE, outBuf.data(), nullptr, nullptr) != 0) return {};
        return KomaReferenceMatch::analyze_float_rgba(outBuf.data(), tw, th, true);
    };

    NSDictionary* out = nil;
    if (forAgent) {
        out = KomaReferenceMatch::build_agent_match(refStats, srcStats, renderTrial);
    } else {
        NSDictionary* base = KomaReferenceMatch::build_proposals(refStats, srcStats, dataUrl);
        out = KomaReferenceMatch::refine_proposals_closed_loop(base, refStats, renderTrial, 3);
    }
    // Always invalidate live preview GPU cache after temporary 320px trial renders
    _render.gpuNegativePhotoId.clear();
    _render.gpuDarkroomPhotoId.clear();
    return out;
}

// GPU / Agent engine-owner thread only: unified ~320px Display P3 closed-loop auto-grade
// shared by Desktop UI, Live Editor Agent, and Headless Agent.
- (NSDictionary*)runClosedLoopAutoGradeForEntry:(const DecodedPreviewEntry&)entry
                                           path:(NSString*)path
                                         intent:(NSString*)intent
                                 explicitRecipe:(NSString*)explicitRecipe
                                 resolveProfile:(NSDictionary* (^)(NSString* rid))resolveProfile {
    if (!_render.engine || entry.linearRgba.empty() || !entry.width || !entry.height) return nil;
    NSData* baseJpg = entry.original(CF_RENDER_VERSION);
    KomaReferenceMatch::ImageStats baseStats = baseJpg.length
        ? KomaReferenceMatch::analyze_image_data(baseJpg, nullptr)
        : (path.length ? KomaReferenceMatch::analyze_image_url([NSURL fileURLWithPath:path], nullptr)
                       : KomaReferenceMatch::ImageStats{});
    if (!baseStats.valid) return nil;

    const uint32_t maxDim = std::max(entry.width, entry.height);
    const uint32_t step = std::max<uint32_t>(1, maxDim / 320);
    const uint32_t tw = std::max<uint32_t>(1, entry.width / step);
    const uint32_t th = std::max<uint32_t>(1, entry.height / step);
    std::vector<float> smallLin(size_t(tw) * th * 4, 0.f);
    for (uint32_t y = 0; y < th; ++y) {
        uint32_t sy0 = y * step;
        uint32_t sy1 = std::min(sy0 + step, entry.height);
        for (uint32_t x = 0; x < tw; ++x) {
            uint32_t sx0 = x * step;
            uint32_t sx1 = std::min(sx0 + step, entry.width);
            double sr = 0.0, sg = 0.0, sb = 0.0;
            uint32_t cnt = 0;
            for (uint32_t yy = sy0; yy < sy1; ++yy) {
                const float* rp = entry.linearRgba.data() + size_t(yy) * entry.width * 4;
                for (uint32_t xx = sx0; xx < sx1; ++xx) {
                    const float* sp = rp + size_t(xx) * 4;
                    sr += sp[0]; sg += sp[1]; sb += sp[2]; ++cnt;
                }
            }
            float inv = cnt ? float(1.0 / double(cnt)) : 1.0f;
            float* dp = smallLin.data() + (size_t(y) * tw + x) * 4;
            dp[0] = float(sr) * inv; dp[1] = float(sg) * inv; dp[2] = float(sb) * inv; dp[3] = 1.f;
        }
    }
    std::vector<float> outRgba(size_t(tw) * th * 4);
    NSDictionary* agOut = KomaAutoGrade::run_closed_loop_auto_grade(baseStats, intent, explicitRecipe,
        [self, &entry, &smallLin, &outRgba, tw, th, resolveProfile](NSDictionary* candEdit) -> KomaReferenceMatch::ImageStats {
            NSString* candRid = candEdit[@"recipeId"];
            if (![candRid isKindOfClass:NSString.class] || !candRid.length) return {};
            NSDictionary* prof = resolveProfile ? resolveProfile(candRid) : nil;
            if (resolveProfile && !prof) return {};
            NSMutableDictionary* p = [candEdit mutableCopy];
            p[@"renderVersion"] = @(CF_RENDER_VERSION);
            p[@"filmDisabled"] = @NO;
            if (prof) {
                if (prof[@"baseRecipeId"]) p[@"recipeId"] = prof[@"baseRecipeId"];
                if (prof[@"stockCalibration"]) p[@"stockCalibration"] = prof[@"stockCalibration"];
            }
            std::string rid = profile_for_edit(p);
            char err[256]{};
            if (self->_render.loadedRecipeId != rid) {
                if (cf_engine_load_recipe(self->_render.engine, rid.c_str(), err, sizeof(err)) != 0) return {};
                self->_render.loadedRecipeId = rid;
            }
            cf_engine_set_source(self->_render.engine, CF_RENDER_VERSION, entry.isRaw ? 0.f : entry.jpegStrength);
            KomaDevelopOptions dev = develop_options(p, entry.meteredEv(CF_RENDER_VERSION));
            dev.enable_grain = 0;
            std::vector<float> buf(smallLin.begin(), smallLin.end());
            if (entry.isRaw && dev.adjustRaw(entry.highlightTrim)) {
                dev.applyRaw(buf.data(), size_t(tw) * th, entry.highlightTrim, true);
            }
            if (cf_engine_develop_negative(self->_render.engine, buf.data(), tw, th, &dev, nullptr) != 0) return {};
            CFDarkroomOptions dark = darkroom_options(p);
            if (cf_engine_output_darkroom(self->_render.engine, &dark, nullptr, nullptr, nullptr) != 0) return {};
            KomaGradeOptions g{};
            parse_grading_options(p[@"grading"], &g);
            if (render_grade_to_display(self->_render.engine, CF_RENDER_VERSION, &g, CF_SOFT_PROOF_NONE, outRgba.data(), nullptr, nullptr) != 0) return {};
            return KomaReferenceMatch::analyze_float_rgba(outRgba.data(), tw, th, true);
        });
    _render.gpuNegativePhotoId.clear();
    _render.gpuDarkroomPhotoId.clear();
    return agOut;
}

@end
