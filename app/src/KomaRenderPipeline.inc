// KomaRenderPipeline.inc — MetalCanvas presentation, preview/HD 3200px decode,
// LRU frame/preview caches, GPU darkroom pipeline, photo loading, and closed-loop reference matching.

@implementation ChromaFilmAppDelegate (RenderPipeline)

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
    try {
        @autoreleasepool {
            res = [self decodePreviewSyncAtPath:path photoId:photoId];
        }
    } catch (...) {
        dispatch_semaphore_signal(_decodeSem);
        {
            std::lock_guard<std::mutex> lk(_cacheMutex);
            _inflightDecodes.erase(pidStr);
        }
        prom->set_value(nullptr);
        return nullptr;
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
        auto key=make_frame_cache_key(pid.UTF8String,_activeRecipeId,_lastDevOpt,_lastDarkOpt,grade,frame,_renderVersion,_jpegDisabled,self.softProofMode,_prevW,_prevH);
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
            std::string frameKey = make_frame_cache_key(pidStr, rid, dev, dark, gopt, fopt, version, jpeg_disabled(effectiveEdit), activeProof, entry->width, entry->height);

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
        if (render_grade_to_display(_engine, CF_RENDER_VERSION, &grade, CF_SOFT_PROOF_NONE, outBuf.data(), nullptr, nullptr) != 0) return {};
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
    _gpuNegativePhotoId.clear();
    _gpuDarkroomPhotoId.clear();
    return out;
}

// GPU / Agent engine-owner thread only: unified ~320px Display P3 closed-loop auto-grade
// shared by Desktop UI, Live Editor Agent, and Headless Agent.
- (NSDictionary*)runClosedLoopAutoGradeForEntry:(const DecodedPreviewEntry&)entry
                                           path:(NSString*)path
                                         intent:(NSString*)intent
                                 explicitRecipe:(NSString*)explicitRecipe
                                 resolveProfile:(NSDictionary* (^)(NSString* rid))resolveProfile {
    if (!_engine || entry.linearRgba.empty() || !entry.width || !entry.height) return nil;
    NSData* baseJpg = entry.wideOrigJpeg.length ? entry.wideOrigJpeg : entry.origJpeg;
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
            if (self->_loadedRecipeId != rid) {
                if (cf_engine_load_recipe(self->_engine, rid.c_str(), err, sizeof(err)) != 0) return {};
                self->_loadedRecipeId = rid;
            }
            cf_engine_set_source(self->_engine, CF_RENDER_VERSION, entry.isRaw ? 0.f : entry.jpegStrength);
            KomaDevelopOptions dev = develop_options(p, entry.meteredEv(false));
            dev.enable_grain = 0;
            std::vector<float> buf(smallLin.begin(), smallLin.end());
            if (entry.isRaw && dev.adjustRaw(entry.highlightTrim)) {
                dev.applyRaw(buf.data(), size_t(tw) * th, entry.highlightTrim, true);
            }
            if (cf_engine_develop_negative(self->_engine, buf.data(), tw, th, &dev, nullptr) != 0) return {};
            CFDarkroomOptions dark = darkroom_options(p);
            if (cf_engine_output_darkroom(self->_engine, &dark, nullptr, nullptr, nullptr) != 0) return {};
            KomaGradeOptions g{};
            parse_grading_options(p[@"grading"], &g);
            if (render_grade_to_display(self->_engine, CF_RENDER_VERSION, &g, CF_SOFT_PROOF_NONE, outRgba.data(), nullptr, nullptr) != 0) return {};
            return KomaReferenceMatch::analyze_float_rgba(outRgba.data(), tw, th, true);
        });
    _gpuNegativePhotoId.clear();
    _gpuDarkroomPhotoId.clear();
    return agOut;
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

@end
