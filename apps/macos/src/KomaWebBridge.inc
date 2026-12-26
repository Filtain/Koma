// KomaWebBridge.inc — WKScriptMessageHandler bridge between Koma web UI and native engine/catalog.

@implementation ChromaFilmAppDelegate (WebBridge)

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
        // Silently backfill structured EXIF columns (lens/focal/aperture/ISO/shutter) for legacy catalogs
        // in low-priority non-blocking slices so startup photo load & saves never stall on _libQueue.
        __block void (^runBackfillSlice)(int, NSInteger) = nil;
        __block __weak void (^weakBackfill)(int, NSInteger) = nil;
        runBackfillSlice = ^(int round, NSInteger totalUpdated) {
            if (self->_sessionStopped.load()) {
                runBackfillSlice = nil;
                return;
            }
            if (round >= 32) {
                if (totalUpdated > 0 && !self->_sessionStopped.load()) {
                    dispatch_async(self->_libQueue, ^{
                        if (self->_sessionStopped.load()) return;
                        NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                        dispatch_async(dispatch_get_main_queue(), ^{
                            if (!self->_sessionStopped.load()) [self callJS:@"onLibraryData" withDict:snap];
                        });
                    });
                }
                runBackfillSlice = nil;
                return;
            }
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                if (self->_sessionStopped.load()) {
                    runBackfillSlice = nil;
                    return;
                }
                NSInteger n = [self.library backfillMissingExifBatch:64];
                if (n < 0 || self->_sessionStopped.load()) {
                    if (totalUpdated > 0 && !self->_sessionStopped.load()) {
                        dispatch_async(self->_libQueue, ^{
                            if (self->_sessionStopped.load()) return;
                            NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                            dispatch_async(dispatch_get_main_queue(), ^{
                                if (!self->_sessionStopped.load()) [self callJS:@"onLibraryData" withDict:snap];
                            });
                        });
                    }
                    runBackfillSlice = nil;
                    return;
                }
                void (^next)(int, NSInteger) = weakBackfill;
                if (next) next(round + 1, totalUpdated + n);
            });
        };
        weakBackfill = runBackfillSlice;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(300 * NSEC_PER_MSEC)),
                       dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            if (runBackfillSlice) runBackfillSlice(0, 0);
        });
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
#ifdef KOMA_USE_METAL_CANVAS
                _canvasComparePhotoId.clear();
                _canvasCompareGeomKey.clear();
#endif
                NSData* alignedOrig = hdEntry->original(_renderVersion == 1, _lastFrameOpt.corrections, _renderVersion >= 8);
                uint64_t origVer = ++_frameSeq;
                {
                    std::lock_guard<std::mutex> lk(_imgMutex);
                    _origJpeg = alignedOrig;
                    _originalVersion = origVer;
                }
                [self callJS:@"onPreviewHDReady" withDict:@{
                    @"photoId": pid,
                    @"width": @(hdEntry->width),
                    @"height": @(hdEntry->height),
                    @"originalVersion": @(origVer),
                }];
            });
        });
        return;
    }

    if ([action isEqualToString:@"exportAllVariants"]) {
        NSString* pid = [body[@"photoId"] isKindOfClass:[NSString class]] ? body[@"photoId"] : self.currentPhotoId;
        NSString* path = self.currentPhotoPath;
        if (!pid.length || !path.length || _batchActive || _singleActive || _switching || _migrating) return;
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
                [self callJS:@"onToast" withDict:@{@"message": en
                    ? @"Invalid output dimensions. Check pixel/percent values."
                    : @"输出尺寸无效，未导出。请检查像素值或百分比。"}];
                return;
            }
            NSURL* dirURL = panel.URL;
            NSString* fmt = [accessory tagName];
            NSString* ext = [accessory fileExtension];
            self->_batchActive = true;
            self->_batchCancelRequested.store(false);
            dispatch_async(self->_libQueue, ^{
                NSArray* variants = [self.library variantsForPhotoId:pid];
                if (!variants.count) {
                    dispatch_async(dispatch_get_main_queue(), ^{ self->_batchActive = false; });
                    return;
                }
                NSString* stem = path.lastPathComponent.stringByDeletingPathExtension;
                int total = (int)variants.count;
                [self callJS:@"onBatchExportProgress" withDict:@{@"state": @"working", @"done": @0, @"total": @(total)}];
                // Serialize on _gpuQueue so CFMetalEngine & GPU texture state never race with live UI renders!
                dispatch_async(self->_gpuQueue, ^{
                    int okCnt = 0;
                    int processed = 0;
                    for (int idx = 0; idx < total; ++idx) @autoreleasepool {
                        if (self->_batchCancelRequested.load()) break;
                        NSDictionary* v = variants[idx];
                        NSString* vname = [v[@"name"] isKindOfClass:NSString.class] ? v[@"name"] : [NSString stringWithFormat:@"v%d", idx + 1];
                        [self callJS:@"onBatchExportProgress" withDict:@{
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
                    const bool cancelled = self->_batchCancelRequested.load();
                    NSDictionary* doneInfo = @{
                        @"state": cancelled ? @"cancelled" : @"done",
                        @"done": @(okCnt),
                        @"total": @(total),
                        @"failed": @(processed - okCnt),
                        @"remaining": @(total - processed),
                        @"folderName": dirURL.lastPathComponent ?: @"",
                    };
                    dispatch_async(dispatch_get_main_queue(), ^{
                        self->_batchActive = false;
                        [self callJS:@"onBatchExportProgress" withDict:doneInfo];
                    });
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
            const bool useInput = _isRaw && ((!vDirect && vdev.adjustRaw(_activePreview->highlightTrim)) ||
                                             (vDirect && (vdev.hasRawWb() || vdev.rawHighlightMode != 0)));
            if (useInput || KomaPhoto::hasCorrections(vframe.corrections)) {
                const size_t bytes = size_t(_prevW) * _prevH * 4 * sizeof(float);
                corrected.reset(static_cast<float*>(malloc(bytes)));
                if (!corrected) return;
                memcpy(corrected.get(), pixels, bytes);
                pixels = corrected.get();
                if (useInput) vdev.applyRaw(pixels, size_t(_prevW) * _prevH, _activePreview->highlightTrim, !vDirect);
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
        NSArray* uniqueIds = [[NSOrderedSet orderedSetWithArray:ids] array];
        dispatch_async(_libQueue, ^{
            NSMutableDictionary* edits=[NSMutableDictionary dictionary];
            for (NSString* pid in uniqueIds) {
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
            if (edits.count!=uniqueIds.count || ![self.library saveEditBatch:edits]) { [self catalogWriteFailed]; return; }
            {
                std::lock_guard<std::mutex> lk(_cacheMutex);
                _frameLRU.clear();
            }
            NSInteger count=edits.count;
            [self callJS:@"onLibraryData" withDict:[self.library queryLibrary:self.lastLibraryFilter]];
            [_pendingWrites removeObjectsForKeys:uniqueIds]; _saveFailed=(_pendingWrites.count!=0);
            [self callJS:@"onToast" withDict:@{@"message":[NSString stringWithFormat:@"已为 %ld 张照片应用装裱",(long)count]}];
        });
        return;
    }

    if ([action isEqualToString:@"pasteEdit"]) {
        NSArray* pids = body[@"photoIds"];
        NSDictionary* editObj = body[@"edit"];
        if ([pids isKindOfClass:[NSArray class]] && pids.count > 0 && [editObj isKindOfClass:[NSDictionary class]]) {
            NSArray* uniquePids = [[NSOrderedSet orderedSetWithArray:pids] array];
            dispatch_async(_libQueue, ^{
                // Composition, repairs and RAW calibration belong to the target, even
                // when replacing all portable color and darkroom settings.
                NSMutableDictionary* edits=[NSMutableDictionary dictionary];
                for (NSString* pid in uniquePids) @autoreleasepool {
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
                if (edits.count!=uniquePids.count || ![self.library saveEditBatch:edits]) { [self catalogWriteFailed]; return; }
                {
                    std::lock_guard<std::mutex> lk(_cacheMutex);
                    _frameLRU.clear();
                }
                [_pendingWrites removeObjectsForKeys:uniquePids]; _saveFailed=(_pendingWrites.count!=0);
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
                if ([self.lastLibraryFilter[@"scope"] isEqualToString:@"album"] &&
                    [self.lastLibraryFilter[@"albumId"] isEqualToString:aid]) {
                    NSMutableDictionary* remaining = [self.lastLibraryFilter mutableCopy];
                    remaining[@"scope"] = @"all";
                    [remaining removeObjectForKey:@"albumId"];
                    self.lastLibraryFilter = remaining;
                }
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
                for (NSString* pid in pids) {
                    NSString* rp = [self rawPreviewCachePathForPhotoId:pid];
                    if (rp.length) [NSFileManager.defaultManager removeItemAtPath:rp error:nil];
                }
                {
                    std::lock_guard<std::mutex> lk(_cacheMutex);
                    _frameLRU.clear();
                }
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
        NSNumber* grainAmtNum = [body[@"grainAmount"] isKindOfClass:[NSNumber class]] ? body[@"grainAmount"] : nil;
        NSNumber* halationAmtNum = [body[@"halationAmount"] isKindOfClass:[NSNumber class]] ? body[@"halationAmount"] : nil;
        CFDarkroomOptions dark = darkroom_options(body);
        NSDictionary* gradingDict = [body[@"grading"] isKindOfClass:[NSDictionary class]] ? body[@"grading"] : nil;
        NSDictionary* editDict = [body[@"edit"] isKindOfClass:[NSDictionary class]] ? body[@"edit"] : body;
        NSString* activePid = [self.currentPhotoId copy];

        KomaGradeOptions gopt{};
        parse_grading_options(gradingDict, &gopt);

        uint64_t ticket = ++_latestDevTicket;
        dispatch_async(_gpuQueue, ^{
            if (ticket != _latestDevTicket.load() || !_activePreview || !_engine) return;
            std::string pidStr = activePid ? activePid.UTF8String : "";
            if (!pidStr.empty() && _activePreview->photoId != pidStr) return;

            KomaDevelopOptions dev=develop_options(editDict,0.f);
            _renderVersion = render_version(editDict);
            _jpegDisabled = jpeg_disabled(editDict);
            dev.base_exposure_ev = _activePreview->meteredEv(_renderVersion == 1);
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
            cf_parse_film_frame_options(editDict, _currentCapturedAt, activePid, &fopt, _currentMetadata);
            fopt.recipe_id = frame_stock_id(rid);
            fopt.format_width_mm = dev.format_width_mm;

            _activeRecipeId = rid;
            _lastDevOpt = dev;
            _lastDarkOpt = dark;
            _lastGrading = gopt;
            _lastFrameOpt = fopt;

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
            if (!pidStr.empty()) {
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, self.softProofMode, _prevW, _prevH);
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
            if (!pidStr.empty() && _activePreview->photoId != pidStr) return;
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
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, self.softProofMode, _prevW, _prevH);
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
            if (!pidStr.empty() && _activePreview->photoId != pidStr) return;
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
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, self.softProofMode, _prevW, _prevH);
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
            if (!pidStr.empty() && _activePreview->photoId != pidStr) return;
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
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, self.softProofMode, _prevW, _prevH);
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
            if (!pidStr.empty() && _activePreview->photoId != pidStr) return;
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
                std::string fkey = make_frame_cache_key(pidStr, _activeRecipeId, _lastDevOpt, _lastDarkOpt, _lastGrading, _lastFrameOpt, _renderVersion, _jpegDisabled, nextMode, _prevW, _prevH);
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

    if ([action isEqualToString:@"setEdrDisplay"]) {
#ifdef KOMA_USE_METAL_CANVAS
        BOOL enabled = [body[@"enabled"] boolValue];
        if (self.metalCanvas) {
            self.metalCanvas.edrEnabled = enabled;
        }
#endif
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
            NSURL* refURL = panel.URL;
            NSString* refName = refURL.lastPathComponent ?: @"参考图";
            dispatch_async(_gpuQueue, ^{
                NSData* refData = [NSData dataWithContentsOfURL:refURL];
                if (!refData.length) {
                    [self callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"无法读取参考图文件"}];
                    return;
                }
                auto entry = _activePreview;
                NSData* srcData = entry ? (entry->wideOrigJpeg.length ? entry->wideOrigJpeg : entry->origJpeg) : nil;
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
        NSString* refName = [body[@"name"] isKindOfClass:[NSString class]] ? body[@"name"] : (refPath.length ? refPath.lastPathComponent : @"参考图");
        dispatch_async(_gpuQueue, ^{
            NSData* refData = nil;
            if (b64.length > 0) {
                NSRange comma = [b64 rangeOfString:@","];
                NSString* rawB64 = comma.location != NSNotFound ? [b64 substringFromIndex:comma.location + 1] : b64;
                refData = [[NSData alloc] initWithBase64EncodedString:rawB64 options:NSDataBase64DecodingIgnoreUnknownCharacters];
            } else if (refPath.length > 0) {
                refData = [NSData dataWithContentsOfFile:refPath];
            }
            if (!refData.length) {
                [self callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"未读取到有效的参考图数据"}];
                return;
            }
            auto entry = _activePreview;
            NSData* srcData = entry ? (entry->wideOrigJpeg.length ? entry->wideOrigJpeg : entry->origJpeg) : nil;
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
        if (_singleActive || _batchActive || _switching || _migrating) {
            [self callJS:@"onToast" withDict:@{@"message": @"请等待当前导出任务完成"}];
            return;
        }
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
            self->_singleActive = true;
            [self callJS:@"onToast" withDict:@{@"message": @"正在高分辨率冲印半格双联…"}];
            dispatch_async(_gpuQueue, ^{
                std::string ridL, codeL;
                CGImageRef imgL = [self renderPhotoImageForId:leftId fullRes:YES bits16:bits16 outFormatMm:nullptr outRecipeId:&ridL outFilmCode:&codeL];
                CGImageRef imgR = [self renderPhotoImageForId:rightId fullRes:YES bits16:bits16 outFormatMm:nullptr outRecipeId:nullptr outFilmCode:nullptr];
                if (!imgL || !imgR) {
                    if (imgL) CGImageRelease(imgL);
                    if (imgR) CGImageRelease(imgR);
                    dispatch_async(dispatch_get_main_queue(), ^{ self->_singleActive = false; });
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
                dispatch_async(dispatch_get_main_queue(), ^{ self->_singleActive = false; });
                [self callJS:@"onToast" withDict:@{@"message": ok
                    ? [NSString stringWithFormat:@"已导出半格双联：%@", saved.lastPathComponent]
                    : dest.message()}];
            });
        }];
        return;
    }

    if ([action isEqualToString:@"exportContactSheet"]) {
        if (_singleActive || _batchActive || _switching || _migrating) {
            [self callJS:@"onToast" withDict:@{@"message": @"请等待当前导出任务完成"}];
            return;
        }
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
            self->_singleActive = true;
            self->_batchCancelRequested.store(false);
            [self callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:@"正在冲印 %lu 张接触印相表…", (unsigned long)capped.count]}];
            dispatch_async(_gpuQueue, ^{
                NSMutableArray* items = [NSMutableArray arrayWithCapacity:capped.count];
                std::vector<CGImageRef> owned;
                owned.reserve(capped.count);
                for (NSUInteger i = 0; i < capped.count; ++i) @autoreleasepool {
                    if (self->_batchCancelRequested.load()) break;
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
                CGImageRef sheet = (!self->_batchCancelRequested.load() && items.count)
                    ? cf_render_contact_sheet(items, title, theme, bits16) : nullptr;
                for (CGImageRef r : owned) CGImageRelease(r);
                NSURL* saved = nil;
                ExportDestination dest(targetURL.URLByDeletingLastPathComponent);
                bool ok = sheet && save_cgimage_to_url(sheet, targetURL, fmtTag, &saved, &dest, 0.95);
                if (sheet) CGImageRelease(sheet);
                dispatch_async(dispatch_get_main_queue(), ^{ self->_singleActive = false; });
                [self callJS:@"onToast" withDict:@{@"message": ok
                    ? [NSString stringWithFormat:@"已导出灯箱接触印相表：%@", saved.lastPathComponent]
                    : (self->_batchCancelRequested.load() ? @"已取消接触印相表导出" : dest.message())}];
            });
        }];
        return;
    }

    if ([action isEqualToString:@"autoGradeDesktop"]) {
        NSString* intent = [body[@"intent"] isKindOfClass:NSString.class] ? body[@"intent"] : @"editorial_film";
        NSString* explicitRecipe = [body[@"recipeId"] isKindOfClass:NSString.class] ? body[@"recipeId"] : @"";
        NSString* activePid = [self.currentPhotoId copy];
        NSString* activePath = [self.currentPhotoPath copy];
        if (!activePid.length || !activePath.length) {
            [self callJS:@"onToast" withDict:@{@"message": @"请先打开一张照片"}];
            return;
        }
        auto defaultCalibFor = [](NSString* r) -> NSString* {
            if ([r isEqualToString:@"portra400_documentary"] || [r isEqualToString:@"gold200_vintage"] ||
                [r isEqualToString:@"ektar100_vivid"]) return @"statusM1";
            if ([r isEqualToString:@"pro400h_airy"]) return @"rms2";
            if ([r isEqualToString:@"acros100ii_bw"]) return @"rms2";
            if ([r isEqualToString:@"cinestill800t_cinema"]) return @"night1";
            return @"original";
        };
        dispatch_async(_gpuQueue, ^{
            std::shared_ptr<DecodedPreviewEntry> entry = self->_activePreview;
            if (!entry || entry->photoId != activePid.UTF8String) {
                entry = [self acquirePreviewAtPath:activePath photoId:activePid hitCache:nullptr];
            }
            if (!entry || !self->_engine) {
                [self callJS:@"onAutoGradeResult" withDict:@{@"ok": @NO, @"message": @"预览未就绪"}];
                return;
            }
            NSDictionary* agOut = [self runClosedLoopAutoGradeForEntry:*entry
                                                                  path:activePath
                                                                intent:intent
                                                        explicitRecipe:explicitRecipe
                                                        resolveProfile:^NSDictionary*(NSString* candRid) {
                return @{@"baseRecipeId": candRid, @"stockCalibration": defaultCalibFor(candRid)};
            }];
            if (!agOut) {
                [self callJS:@"onAutoGradeResult" withDict:@{@"ok": @NO, @"message": @"闭环自动调色未收敛"}];
                return;
            }
            NSMutableDictionary* resp = [agOut mutableCopy];
            resp[@"ok"] = @YES;
            resp[@"photoId"] = activePid;
            [self callJS:@"onAutoGradeResult" withDict:resp];
        });
        return;
    }

    if ([action isEqualToString:@"clusterBurstPhotos"]) {
        NSArray* pids = [body[@"photoIds"] isKindOfClass:NSArray.class] ? body[@"photoIds"] : nil;
        double threshold = body[@"distanceThreshold"] ? [body[@"distanceThreshold"] doubleValue] : 0.55;
        BOOL applyRatings = [body[@"applyBestPickRatings"] boolValue];
        NSInteger bestRating = body[@"bestPickRating"] ? [body[@"bestPickRating"] integerValue] : 4;
        BOOL favBest = [body[@"favoriteBestPicks"] boolValue];
        if (!pids.count) {
            [self callJS:@"onBurstClusterResult" withDict:@{@"ok": @NO, @"message": @"图库中没有可聚类的照片"}];
            return;
        }
        NSArray* capped = pids.count > 60 ? [pids subarrayWithRange:NSMakeRange(0, 60)] : pids;
        dispatch_async(_libQueue, ^{
            std::vector<KomaBurstCluster::CandidatePhoto> cands;
            cands.reserve(capped.count);
            for (NSString* pid in capped) {
                NSDictionary* row = [self.library photoById:pid];
                if (!row || ![row[@"path"] isKindOfClass:NSString.class]) continue;
                KomaBurstCluster::CandidatePhoto c;
                c.identifier = pid;
                c.filename = row[@"filename"] ?: [row[@"path"] lastPathComponent];
                c.path = row[@"path"];
                c.isRaw = [row[@"isRaw"] boolValue];
                cands.push_back(std::move(c));
            }
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
                NSDictionary* clustered = KomaBurstCluster::cluster_and_pick(cands, threshold, true,
                    [self](const KomaBurstCluster::CandidatePhoto& item) -> NSData* {
                        auto entry = [self acquirePreviewAtPath:item.path photoId:item.identifier hitCache:nullptr];
                        return entry ? entry->origJpeg : nil;
                    });
                NSMutableDictionary* resp = [clustered mutableCopy] ?: [NSMutableDictionary dictionary];
                if (applyRatings && [clustered[@"bestPicks"] count]) {
                    NSMutableArray* bestIds = [NSMutableArray array];
                    for (NSDictionary* bp in clustered[@"bestPicks"]) {
                        if (bp[@"photoId"]) [bestIds addObject:bp[@"photoId"]];
                    }
                    dispatch_async(self->_libQueue, ^{
                        if (bestIds.count) {
                            [self.library updateMetaForPhotoIds:bestIds rating:@(bestRating) colorTag:nil favorite:(favBest ? @YES : nil)];
                            NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter];
                            dispatch_async(dispatch_get_main_queue(), ^{ [self callJS:@"onLibraryData" withDict:snap]; });
                        }
                        resp[@"appliedBestPickRatings"] = @YES;
                        resp[@"ratedBestPickCount"] = @(bestIds.count);
                        [self callJS:@"onBurstClusterResult" withDict:resp];
                    });
                    return;
                }
                [self callJS:@"onBurstClusterResult" withDict:resp];
            });
        });
        return;
    }

    if ([action isEqualToString:@"exportCubeLut"]) {
        NSDictionary* editDict = [body[@"edit"] isKindOfClass:NSDictionary.class] ? body[@"edit"] : nil;
        if (!editDict || !self->_engine) return;
        const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
        NSString* filmCode = [editDict[@"filmCode"] isKindOfClass:NSString.class] ? editDict[@"filmCode"] : @"Koma_Look";
        NSMutableCharacterSet* bad = [NSMutableCharacterSet characterSetWithCharactersInString:@"/\\:*?\"<>| "];
        NSString* stem = [[filmCode componentsSeparatedByCharactersInSet:bad] componentsJoinedByString:@"_"];
        if (!stem.length) stem = @"Koma_Look";

        NSSavePanel* panel = [NSSavePanel savePanel];
        panel.title = en ? @"Export 3D LUT (.cube)" : @"导出 3D LUT (.cube)";
        panel.nameFieldStringValue = [NSString stringWithFormat:@"%@.cube", stem];
        panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"cube"] ?: UTTypePlainText];

        NSView* acc = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 360, 68)];
        NSTextField* l1 = [NSTextField labelWithString:(en ? @"Grid Size" : @"网格精度")];
        l1.frame = NSMakeRect(12, 38, 80, 20);
        [acc addSubview:l1];
        NSPopUpButton* sizePop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(96, 33, 248, 28) pullsDown:NO];
        [sizePop addItemsWithTitles:(en ? @[@"33³ Standard (Camera / DaVinci)", @"65³ High Precision (Cinema)"]
                                        : @[@"33³ 标准（相机机身 / 达芬奇通用）", @"65³ 高精度（电影后期）"])];
        [acc addSubview:sizePop];

        NSTextField* l2 = [NSTextField labelWithString:(en ? @"Color Space" : @"色彩空间")];
        l2.frame = NSMakeRect(12, 8, 80, 20);
        [acc addSubview:l2];
        NSPopUpButton* csPop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(96, 3, 248, 28) pullsDown:NO];
        [csPop addItemsWithTitles:@[@"sRGB / Rec.709", @"Display P3"]];
        [acc addSubview:csPop];
        panel.accessoryView = acc;

        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
            if (resp != NSModalResponseOK || !panel.URL) return;
            NSURL* targetURL = panel.URL;
            int lutSize = (sizePop.indexOfSelectedItem == 1) ? 65 : 33;
            NSString* csName = (csPop.indexOfSelectedItem == 1) ? @"displayP3" : @"sRGB";
            dispatch_async(_gpuQueue, ^{
                NSString* errMsg = nil;
                NSData* cubeData = KomaLutExport::bake_cube_lut(self->_engine, self->_loadedRecipeId, editDict, lutSize, csName, filmCode, &errMsg);
                self->_gpuNegativePhotoId.clear();
                self->_gpuDarkroomPhotoId.clear();
                BOOL ok = cubeData.length > 0 && [cubeData writeToURL:targetURL atomically:YES];
                [self callJS:@"onToast" withDict:@{@"message": ok
                    ? [NSString stringWithFormat:(en ? @"Exported %d³ 3D LUT: %@" : @"已导出 %d³ 3D LUT：%@"), lutSize, targetURL.lastPathComponent]
                    : (errMsg ?: (en ? @"Failed to export .cube LUT" : @"导出 .cube LUT 失败"))}];
            });
        }];
        return;
    }

    if ([action isEqualToString:@"writeXmpSidecars"]) {
        NSArray* pids = [body[@"photoIds"] isKindOfClass:NSArray.class] ? body[@"photoIds"] : nil;
        if (!pids.count && self.currentPhotoId.length) pids = @[self.currentPhotoId];
        if (!pids.count) {
            [self callJS:@"onToast" withDict:@{@"message": @"没有可写入 XMP 的照片"}];
            return;
        }
        const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
        dispatch_async(_libQueue, ^{
            NSInteger written = 0;
            for (NSString* pid in pids) @autoreleasepool {
                NSDictionary* row = [self.library photoById:pid];
                NSString* pPath = row[@"path"];
                if (!pPath.length || ![NSFileManager.defaultManager fileExistsAtPath:pPath]) continue;
                NSString* editJson = self->_pendingWrites[pid] ?: row[@"editJson"];
                NSDictionary* edit = editJson.length
                    ? [NSJSONSerialization JSONObjectWithData:[editJson dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil]
                    : @{};
                if (![edit isKindOfClass:NSDictionary.class]) edit = @{};
                if (KomaXmpSidecar::write_sidecar(pPath, [row[@"rating"] intValue], [row[@"colorTag"] intValue], [row[@"favorite"] boolValue], edit)) {
                    written++;
                }
            }
            [self callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:
                (en ? @"Wrote %ld Adobe XMP sidecar file(s)" : @"已写入 %ld 个标准 XMP Sidecar 文件"), (long)written]}];
        });
        return;
    }
}


@end
