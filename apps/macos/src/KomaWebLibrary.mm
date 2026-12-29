#import "KomaWebCommands.hpp"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "KomaCatalog.hpp"
#import "KomaImageCodec.hpp"
#import "KomaXmpSidecar.hpp"

@implementation ChromaFilmAppDelegate (WebLibrary)

- (BOOL)dispatchLibraryAction:(NSString*)action body:(NSDictionary*)body {
    if ([action isEqualToString:@"debugLog"]) { [self web_debugLog:body]; return YES; }
    if ([action isEqualToString:@"ready"]) { [self web_ready:body]; return YES; }
    if ([action isEqualToString:@"setLanguage"]) { [self web_setLanguage:body]; return YES; }
    if ([action isEqualToString:@"openFile"] || [action isEqualToString:@"importFiles"]) { [self web_openFile:body]; return YES; }
    if ([action isEqualToString:@"migrateCatalog"]) { [self web_migrateCatalog:body]; return YES; }
    if ([action isEqualToString:@"switchCatalog"]) { [self web_switchCatalog:body]; return YES; }
    if ([action isEqualToString:@"relinkPhoto"]) { [self web_relinkPhoto:body]; return YES; }
    if ([action isEqualToString:@"queryLibrary"]) { [self web_queryLibrary:body]; return YES; }
    if ([action isEqualToString:@"selectPhoto"]) { [self web_selectPhoto:body]; return YES; }
    if ([action isEqualToString:@"saveGradePresets"]) { [self web_saveGradePresets:body]; return YES; }
    if ([action isEqualToString:@"saveMountPresets"]) { [self web_saveMountPresets:body]; return YES; }
    if ([action isEqualToString:@"retrySaves"]) {
        dispatch_async(self.catalog.queue, ^{ [self.catalog retryPendingWrites]; });
        return YES;
    }
    if ([action isEqualToString:@"saveEdit"]) { [self web_saveEdit:body]; return YES; }
    if ([action isEqualToString:@"pasteMount"]) { [self web_pasteMount:body]; return YES; }
    if ([action isEqualToString:@"pasteEdit"]) { [self web_pasteEdit:body]; return YES; }
    if ([action isEqualToString:@"updateMeta"]) { [self web_updateMeta:body]; return YES; }
    if ([action isEqualToString:@"createAlbum"]) { [self web_createAlbum:body]; return YES; }
    if ([action isEqualToString:@"deleteAlbum"]) { [self web_deleteAlbum:body]; return YES; }
    if ([action isEqualToString:@"addToAlbum"]) { [self web_addToAlbum:body]; return YES; }
    if ([action isEqualToString:@"removeFromLibrary"]) { [self web_removeFromLibrary:body]; return YES; }
    if ([action isEqualToString:@"setImportSource"]) { [self web_setImportSource:body]; return YES; }
    if ([action isEqualToString:@"mountExternalCatalog"]) { [self web_mountExternalCatalog:body]; return YES; }
    if ([action isEqualToString:@"writeXmpSidecars"]) { [self web_writeXmpSidecars:body]; return YES; }
    return NO;
}

- (void)web_debugLog:(NSDictionary*)body {
    fprintf(stderr, "JS_%s: %s\n",
            [(body[@"level"] ?: @"log") UTF8String],
            [(body[@"msg"] ?: @"") UTF8String]);
}

- (void)web_ready:(NSDictionary*)body {
    if (self.pendingSnapshotCommand) {
        NSString* command = self.pendingSnapshotCommand;
        self.pendingSnapshotCommand = nil;
        WKWebView* target = self.webView;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.8 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            if (target == self.webView) [self.bridge evalJS:command];
        });
    }
    NSMutableDictionary* info = [NSMutableDictionary dictionaryWithDictionary:@{
        @"gpu": [NSString stringWithUTF8String:cf_engine_gpu_name(_render.engine)],
    }];
    NSString* mpath = [self.resourceRoot stringByAppendingPathComponent:@"recipes/v1/manifest.json"];
    NSData* mdata = [NSData dataWithContentsOfFile:mpath];
    if (mdata) {
        id mobj = [NSJSONSerialization JSONObjectWithData:mdata options:0 error:nil];
        if ([mobj isKindOfClass:[NSDictionary class]]) info[@"manifest"] = mobj;
    }
    info[@"catalogTitle"]=[self catalogTitle:self.catalog.catalogKey];
    info[@"lang"]=[self activeLanguage];
    info[@"openColor"]=@([[NSBundle.mainBundle objectForInfoDictionaryKey:@"KomaLibraryName"] hasPrefix:@"Koma Color"]);
    info[@"gradePresets"]=read_grade_presets(self.catalog.catalogRoot) ?: NSNull.null;
    info[@"mountPresets"] = [NSUserDefaults.standardUserDefaults arrayForKey:@"mountPresets"] ?: @[];
#ifdef KOMA_USE_METAL_CANVAS
    info[@"metalCanvas"] = @(!_snapshotMode && self.metalCanvas != nil);
#else
    info[@"metalCanvas"] = @NO;
#endif
    [self.bridge callJS:@"onEngineReady" withDict:info];
    dispatch_async(self.catalog.queue, ^{ [self.catalog resumeRecovery]; });

    if (self.pendingOpenURLs.count > 0) {
        NSArray<NSURL*>* pending = self.pendingOpenURLs;
        self.pendingOpenURLs = nil;
        [self importURLsAndRefresh:pending openFirst:YES];
    } else {
        [self pushLibraryRefresh];
    }
    // Silently backfill structured EXIF columns (lens/focal/aperture/ISO/shutter) for legacy catalogs
    // in low-priority non-blocking slices so startup photo load & saves never stall on self.catalog.queue.
    __block void (^runBackfillSlice)(int, NSInteger) = nil;
    __block __weak void (^weakBackfill)(int, NSInteger) = nil;
    runBackfillSlice = ^(int round, NSInteger totalUpdated) {
        if (self->_sessionStopped.load()) {
            runBackfillSlice = nil;
            return;
        }
        if (round >= 32) {
            if (totalUpdated > 0 && !self->_sessionStopped.load()) {
                dispatch_async(self.catalog.queue, ^{
                    if (self->_sessionStopped.load()) return;
                    NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                    dispatch_async(dispatch_get_main_queue(), ^{
                        if (!self->_sessionStopped.load()) [self.bridge callJS:@"onLibraryData" withDict:snap];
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
            NSInteger n = [self.catalog.library backfillMissingExifBatch:64];
            if (n < 0 || self->_sessionStopped.load()) {
                if (totalUpdated > 0 && !self->_sessionStopped.load()) {
                    dispatch_async(self.catalog.queue, ^{
                        if (self->_sessionStopped.load()) return;
                        NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                        dispatch_async(dispatch_get_main_queue(), ^{
                            if (!self->_sessionStopped.load()) [self.bridge callJS:@"onLibraryData" withDict:snap];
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
}

- (void)web_setLanguage:(NSDictionary*)body {
    NSString* lang = [body[@"lang"] isKindOfClass:NSString.class] ? body[@"lang"] : @"zh";
    [self applyLanguage:lang notifyWeb:NO];
}

- (void)web_openFile:(NSDictionary*)body {
    [self presentImportDialog];
}

- (void)web_migrateCatalog:(NSDictionary*)body {
    [self menuMigrate:nil];
}

- (void)web_switchCatalog:(NSDictionary*)body {
    [self menuCatalogs:nil];
}

- (void)web_relinkPhoto:(NSDictionary*)body {
    if ([body[@"photoId"] isKindOfClass:NSString.class]) [self locatePhoto:body[@"photoId"]];
}

- (void)web_queryLibrary:(NSDictionary*)body {
    NSDictionary* filt = [body[@"filter"] isKindOfClass:[NSDictionary class]] ? body[@"filter"] : @{@"scope": @"all"};
    self.catalog.lastLibraryFilter = filt;
    [self pushLibraryRefresh];
}

- (void)web_selectPhoto:(NSDictionary*)body {
    NSString* pid = body[@"photoId"];
    NSDictionary* fbEdit = [body[@"fallbackEdit"] isKindOfClass:[NSDictionary class]] ? body[@"fallbackEdit"] : nil;
    NSArray* pfIds = [body[@"prefetchIds"] isKindOfClass:[NSArray class]] ? body[@"prefetchIds"] : nil;
    NSNumber* selection = [body[@"selection"] isKindOfClass:NSNumber.class] ? body[@"selection"] : nil;
    if (pid.length > 0) [self loadPhotoById:pid fallbackEdit:fbEdit prefetchIds:pfIds selection:selection.unsignedLongLongValue];
}

- (void)web_saveGradePresets:(NSDictionary*)body {
    NSArray* list=body[@"presets"];
    NSArray* old=read_grade_presets(self.catalog.catalogRoot);
    BOOL ok=NO;
    if (old && valid_grade_presets(list)) {
        NSData* data=[NSJSONSerialization dataWithJSONObject:list options:0 error:nil];
        ok=[data writeToFile:[self.catalog.catalogRoot stringByAppendingPathComponent:@"grade-presets.json"]
                    options:NSDataWritingAtomic error:nil];
    }
    [self.bridge callJS:@"onGradePresets" withDict:@{@"ok":@(ok),@"list":ok ? list : (old ?: NSNull.null)}];
}

- (void)web_saveMountPresets:(NSDictionary*)body {
    NSArray* presets = body[@"presets"];
    if ([presets isKindOfClass:NSArray.class] && [NSPropertyListSerialization propertyList:presets
            isValidForFormat:NSPropertyListBinaryFormat_v1_0]) {
        [NSUserDefaults.standardUserDefaults setObject:presets forKey:@"mountPresets"];
    }
}

- (void)web_saveEdit:(NSDictionary*)body {
    NSString* pid = body[@"photoId"] ?: self.currentPhotoId;
    if (![pid isKindOfClass:NSString.class] || !pid.length) return;
    NSMutableDictionary* payload=[body mutableCopy];
    payload[@"photoId"]=pid;
    dispatch_async(self.catalog.queue, ^{
        if ([self.catalog persistEdit:payload]) {
            if ([payload[@"refreshThumbnail"] boolValue]) dispatch_async(dispatch_get_main_queue(), ^{
                [self saveCompositionThumbnail:payload[@"edit"] photoId:pid];
            });
        } else {
            [self.bridge callJS:@"onError" withDict:@{@"message":@"编辑尚未保存，请检查图库和磁盘空间。"}];
        }
    });
}

- (void)web_pasteMount:(NSDictionary*)body {
    NSArray* ids = body[@"photoIds"];
    NSDictionary* mount = body[@"mount"];
    NSDictionary* fallback = body[@"fallbackEdit"];
    if (![ids isKindOfClass:NSArray.class] || ![mount isKindOfClass:NSDictionary.class] ||
        ![fallback isKindOfClass:NSDictionary.class]) return;
    NSArray* uniqueIds = [[NSOrderedSet orderedSetWithArray:ids] array];
    dispatch_async(self.catalog.queue, ^{
        NSMutableDictionary* edits=[NSMutableDictionary dictionary];
        for (NSString* pid in uniqueIds) {
            @autoreleasepool {
                NSDictionary* row = [self.catalog.library photoById:pid];
                if (!row) continue;
                NSString* json = [self.catalog pendingEdit:pid] ?: row[@"editJson"];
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
        if (edits.count!=uniqueIds.count || ![self.catalog.library saveEditBatch:edits]) { [self catalogWriteFailed]; return; }
        _render.invalidateFrames();
        NSInteger count=edits.count;
        [self.bridge callJS:@"onLibraryData" withDict:[self.catalog.library queryLibrary:self.catalog.lastLibraryFilter]];
        [self.bridge callJS:@"onToast" withDict:@{@"message":[NSString stringWithFormat:@"已为 %ld 张照片应用装裱",(long)count]}];
    });
}

- (void)web_pasteEdit:(NSDictionary*)body {
    NSArray* pids = body[@"photoIds"];
    NSDictionary* editObj = body[@"edit"];
    if ([pids isKindOfClass:[NSArray class]] && pids.count > 0 && [editObj isKindOfClass:[NSDictionary class]]) {
        NSArray* uniquePids = [[NSOrderedSet orderedSetWithArray:pids] array];
        dispatch_async(self.catalog.queue, ^{
            // Composition, repairs and RAW calibration belong to the target, even
            // when replacing all portable color and darkroom settings.
            NSMutableDictionary* edits=[NSMutableDictionary dictionary];
            for (NSString* pid in uniquePids) @autoreleasepool {
                NSDictionary* row=[self.catalog.library photoById:pid];
                if (!row) continue;
                NSString* json=[self.catalog pendingEdit:pid] ?: row[@"editJson"];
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
            if (edits.count!=uniquePids.count || ![self.catalog.library saveEditBatch:edits]) { [self catalogWriteFailed]; return; }
            _render.invalidateFrames();
            NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
            [self.bridge callJS:@"onLibraryData" withDict:snap];
            [self.bridge callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:@"已将胶卷与色彩配方应用到 %ld 张照片", (long)cnt]}];
        });
    }
}

- (void)web_updateMeta:(NSDictionary*)body {
    NSArray* pids = body[@"photoIds"];
    NSNumber* rating = body[@"rating"];
    NSNumber* colorTag = body[@"colorTag"];
    NSNumber* fav = body[@"favorite"];
    if ([pids isKindOfClass:[NSArray class]] && pids.count > 0) {
        dispatch_async(self.catalog.queue, ^{
            if (![self.catalog.library updateMetaForPhotoIds:pids rating:rating colorTag:colorTag favorite:fav]) { [self catalogWriteFailed]; return; }
            NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
            [self.bridge callJS:@"onLibraryData" withDict:snap];
        });
    }
}

- (void)web_createAlbum:(NSDictionary*)body {
    NSString* name = body[@"name"];
    if (name.length > 0) {
        dispatch_async(self.catalog.queue, ^{
            if (![self.catalog.library createAlbumWithName:name]) { [self catalogWriteFailed]; return; }
            NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
            [self.bridge callJS:@"onLibraryData" withDict:snap];
        });
    }
}

- (void)web_deleteAlbum:(NSDictionary*)body {
    NSString* aid = body[@"albumId"];
    if (aid.length > 0) {
        dispatch_async(self.catalog.queue, ^{
            if (![self.catalog.library deleteAlbum:aid]) { [self catalogWriteFailed]; return; }
            if ([self.catalog.lastLibraryFilter[@"scope"] isEqualToString:@"album"] &&
                [self.catalog.lastLibraryFilter[@"albumId"] isEqualToString:aid]) {
                NSMutableDictionary* remaining = [self.catalog.lastLibraryFilter mutableCopy];
                remaining[@"scope"] = @"all";
                [remaining removeObjectForKey:@"albumId"];
                self.catalog.lastLibraryFilter = remaining;
            }
            NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
            [self.bridge callJS:@"onLibraryData" withDict:snap];
        });
    }
}

- (void)web_addToAlbum:(NSDictionary*)body {
    NSString* aid = body[@"albumId"];
    NSArray* pids = body[@"photoIds"];
    if (aid.length > 0 && [pids isKindOfClass:[NSArray class]] && pids.count > 0) {
        dispatch_async(self.catalog.queue, ^{
            if (![self.catalog.library addPhotoIds:pids toAlbum:aid]) { [self catalogWriteFailed]; return; }
            NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
            [self.bridge callJS:@"onLibraryData" withDict:snap];
            [self.bridge callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:@"已将 %lu 张照片加入相册", (unsigned long)pids.count]}];
        });
    }
}

- (void)web_removeFromLibrary:(NSDictionary*)body {
    NSArray* pids = body[@"photoIds"];
    if ([pids isKindOfClass:[NSArray class]] && pids.count > 0) {
        dispatch_async(self.catalog.queue, ^{
            if (![self.catalog.library removePhotoIdsFromLibrary:pids]) { [self catalogWriteFailed]; return; }
            for (NSString* pid in pids) {
                NSString* rp = [self rawPreviewCachePathForPhotoId:pid];
                if (rp.length) [NSFileManager.defaultManager removeItemAtPath:rp error:nil];
            }
            _render.invalidateFrames();
            NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
            [self.bridge callJS:@"onLibraryData" withDict:snap];
            [self.bridge callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:@"已从目录移出 %lu 张记录（原片未删除）", (unsigned long)pids.count]}];
        });
    }
}

- (void)web_setImportSource:(NSDictionary*)body {
    // Finder and drag imports do not carry the JS fallback edit. Match the current
    // source for unedited photos only. Stored edits always win.
    self.catalog.directForImport = [body[@"filmDisabled"] boolValue];
}

- (void)web_mountExternalCatalog:(NSDictionary*)body {
    [self presentExternalCatalogDialog];
}

- (void)web_writeXmpSidecars:(NSDictionary*)body {
    NSArray* pids = [body[@"photoIds"] isKindOfClass:NSArray.class] ? body[@"photoIds"] : nil;
    if (!pids.count && self.currentPhotoId.length) pids = @[self.currentPhotoId];
    if (!pids.count) {
        [self.bridge callJS:@"onToast" withDict:@{@"message": @"没有可写入 XMP 的照片"}];
        return;
    }
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    auto library=self.catalog.library;
    dispatch_async(self.catalog.queue, ^{
        if (library!=self.catalog.library) return;
        NSInteger written = 0;
        NSMutableDictionary<NSString*,NSDictionary*>* rows=[NSMutableDictionary dictionary];
        NSCountedSet* targets=[NSCountedSet set];
        for (NSString* pid in pids) @autoreleasepool {
            if (![pid isKindOfClass:NSString.class] || rows[pid]) continue;
            NSDictionary* row=[library photoById:pid];
            NSString* pPath=row[@"path"];
            if (!pPath.isAbsolutePath) continue;
            rows[pid]=row;
            [targets addObject:pPath.stringByDeletingPathExtension.lowercaseString];
        }
        for (NSString* pid in rows) @autoreleasepool {
            NSDictionary* row=rows[pid];
            NSString* pPath=row[@"path"];
            // A selected RAW and JPEG can share a single sidecar. Never let
            // selection order decide whose metadata overwrites the other.
            if ([targets countForObject:pPath.stringByDeletingPathExtension.lowercaseString]!=1) continue;
            NSString* editJson = [self.catalog pendingEdit:pid] ?: row[@"editJson"];
            NSDictionary* edit = editJson.length
                ? [NSJSONSerialization JSONObjectWithData:[editJson dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil]
                : @{};
            if (![edit isKindOfClass:NSDictionary.class]) edit = @{};
            if (KomaXmpSidecar::write_sidecar(pPath, [row[@"rating"] intValue], [row[@"colorTag"] intValue], [row[@"favorite"] boolValue], edit)) {
                written++;
            }
        }
        [self.bridge callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:
            (en ? @"XMP files written %ld, skipped %ld" : @"已写入 %ld 个 XMP 文件，跳过 %ld 个"),
            (long)written, (long)pids.count-written]}];
    });
}

@end
