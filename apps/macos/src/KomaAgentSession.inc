// Included after ChromaFilmAppDelegate so headless sessions use the same
// preview state, metering, recipe routing and full export path as the editor.
#import "KomaAgent.hpp"
#import "KomaAgentHttp.hpp"
#import "KomaVisualProof.hpp"

// Measure only requested regions of the graded, projected sRGB preview.
// Use the same 8-bit bins as the clipping histogram, before JPEG artifacts.
static NSArray* agentSamples(NSArray* requests,const float* pixels,const KomaPhoto::Plane& plane) {
    NSMutableArray* results=[NSMutableArray arrayWithCapacity:requests.count];
    const int w=plane.width,h=plane.height;
    for (NSDictionary* region in requests) {
        double x=[region[@"x"] doubleValue],y=[region[@"y"] doubleValue];
        double r=std::max(1.,std::min(w,h)*[(region[@"radius"] ?: @.02) doubleValue]);
        double cx=x*w-.5,cy=y*h-.5;
        int bins[3][256]{},count=0;
        for (int j=std::max(0,int(ceil(cy-r)));j<=std::min(h-1,int(floor(cy+r)));++j)
            for (int i=std::max(0,int(ceil(cx-r)));i<=std::min(w-1,int(floor(cx+r)));++i) {
                if ((i-cx)*(i-cx)+(j-cy)*(j-cy)>r*r) continue;
                const float* p=pixels+4*(size_t(j)*w+i);
                for (int c=0;c<3;++c) ++bins[c][int(std::clamp(p[c],0.f,1.f)*255.f+.5f)];
                ++count;
            }
        // The minimum radius covers at least one pixel even at a corner.
        auto rank=[&](int c,int k) {
            for (int v=0;v<256;++v) if ((k-=bins[c][v])<0) return v;
            return 255;
        };
        auto median=[&](int c) { return .5*(rank(c,(count-1)/2)+rank(c,count/2)); };
        auto src=plane.source((2*(plane.left+plane.wide*x)-1)*plane.scale,
                              (2*(plane.top+plane.high*y)-1)*plane.scale);
        [results addObject:@{@"pixels":@(count),@"medianSRGB":@[@(median(0)),@(median(1)),@(median(2))],
            @"sourceXY":@[@(std::clamp((src.x+1)*.5,0.,1.)),@(std::clamp((src.y+1)*.5,0.,1.))]}];
    }
    return results;
}

// Accept old explicit IDs only when they render exactly the selected look.
static NSDictionary* agentProfileForId(NSDictionary* profiles, NSString* rid) {
    if (!rid) return nil;
    if (profiles[rid]) return profiles[rid];
    NSDictionary* profile=profiles[@(frame_stock_id(rid.UTF8String).c_str())];
    if (!profile) return nil;
    NSDictionary* edit=@{@"recipeId":profile[@"baseRecipeId"], @"stockCalibration":profile[@"stockCalibration"],
                         @"renderVersion":@(CF_RENDER_VERSION)};
    return [rid isEqual:@(profile_for_edit(edit).c_str())] ? profile : nil;
}

@implementation ChromaFilmAppDelegate (Agent)

- (NSDictionary*)agentProfiles {
    NSString* path=[self.resourceRoot stringByAppendingPathComponent:@"recipes/v1/manifest.json"];
    NSData* data=[NSData dataWithContentsOfFile:path];
    NSDictionary* manifest=data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
    NSMutableDictionary* profiles=[NSMutableDictionary dictionary];
    for (NSDictionary* row in manifest[@"recipes"]) {
        NSString* rid=row[@"recipe_id"];
        profiles[rid]=@{@"name":row[@"display_name_en"], @"mood":row[@"short_mood_zh"],
            @"colorScan":@(![row[@"is_positive"] boolValue] && ![row[@"is_bw"] boolValue] && ![row[@"cinema_print"] boolValue]),
            @"baseRecipeId":rid, @"stockCalibration":row[@"default_calibration"] ?: @"original"};
    }
    return profiles;
}

// Called only on the main queue after native validation and optional selection.
// Arguments are passed as data, never interpolated into executable JavaScript.
- (void)performEditorCall:(NSDictionary*)command session:(NSUUID*)session reply:(KomaEditor::Reply)reply {
    using namespace KomaAgent;
    if (!self.webView || _switching || _migrating || _backingUp || self.editorSession!=session ||
        ![command[@"photoId"] isEqual:self.currentPhotoId ?: @""]) {
        reply(failure(@"editor_busy",@"Window changed or busy. Read editor state again."));
        return;
    }
    NSString* path=self.currentPhotoPath;
    NSData* data=[NSJSONSerialization dataWithJSONObject:command options:NSJSONWritingWithoutEscapingSlashes error:nil];
    NSString* payload=[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (!payload) { reply(failure(@"invalid_call",@"Cannot encode editor request.")); return; }
    [self.webView callAsyncJavaScript:@"return JSON.stringify(window.ChromaUI.agent(JSON.parse(payload)))"
        arguments:@{@"payload":payload} inFrame:nil inContentWorld:WKContentWorld.pageWorld
        completionHandler:^(id value,NSError* error){
            if (error || ![value isKindOfClass:NSString.class] || self.editorSession!=session) {
                reply(failure(@"editor_busy",@"Editor not ready. Read state before retrying."));
                return;
            }
            NSMutableDictionary* result=[NSJSONSerialization JSONObjectWithData:[value dataUsingEncoding:NSUTF8StringEncoding]
                options:NSJSONReadingMutableContainers error:nil];
            if (![result isKindOfClass:NSDictionary.class]) {
                reply(failure(@"editor_error",@"No editor response.")); return;
            }
            if (result[@"edit"]) {
                NSMutableDictionary* edit=result[@"edit"];
                result[@"renderVersion"]=edit[@"renderVersion"];
                edit[@"enableGrain"]=@([edit[@"enableGrain"] boolValue]);
                edit[@"dateBack"]=@([edit[@"dateBack"] boolValue]);
                [edit removeObjectsForKeys:@[@"filmCode",@"filmMood",@"stockCalibration",@"renderVersion",@"withMat",@"filmBorder"]];
            }
            if (result[@"savePresetsList"]) {
                NSArray* list=result[@"savePresetsList"];
                [result removeObjectForKey:@"savePresetsList"];
                NSArray* old=read_grade_presets(self.catalogRoot);
                BOOL ok=NO;
                if (old && valid_grade_presets(list)) {
                    NSData* jdata=[NSJSONSerialization dataWithJSONObject:list options:0 error:nil];
                    ok=[jdata writeToFile:[self.catalogRoot stringByAppendingPathComponent:@"grade-presets.json"]
                                  options:NSDataWritingAtomic error:nil];
                }
                [self callJS:@"onGradePresets" withDict:@{@"ok":@(ok),@"list":ok ? list : (old ?: NSNull.null)}];
                if (!ok) { reply(failure(@"preset_save_failed",@"Could not write grade-presets.json.")); return; }
            }
            if (result[@"syncPayload"]) {
                NSDictionary* sync=result[@"syncPayload"];
                [result removeObjectForKey:@"syncPayload"];
                NSArray* pids=sync[@"photoIds"];
                NSDictionary* srcEdit=sync[@"edit"];
                BOOL incFilm=[sync[@"includeFilm"] boolValue];
                BOOL incGrading=[sync[@"includeGrading"] boolValue];
                BOOL incMasks=[sync[@"includeMasks"] boolValue];
                BOOL incMount=[sync[@"includeMount"] boolValue];
                dispatch_async(self->_libQueue,^{
                    NSMutableDictionary* edits=[NSMutableDictionary dictionary];
                    NSMutableArray* syncedIds=[NSMutableArray array];
                    NSArray* filmKeys=@[@"recipeId",@"stockCalibration",@"renderVersion",@"filmDisabled",
                        @"userExposureEv",@"pushStops",@"formatMm",@"enableGrain",@"grainAmount",@"halationAmount",@"jpegDisabled",
                        @"userWarmth",@"printExposureEv",@"outputMode",@"scannerHead",@"filmCode",@"filmMood",
                        @"rawTemp",@"rawTint",@"rawHighlightMode"];
                    for (NSString* pid in pids) @autoreleasepool {
                        NSDictionary* row=[self.library photoById:pid];
                        if (!row) continue;
                        NSString* json=self->_pendingWrites[pid] ?: row[@"editJson"];
                        NSDictionary* saved=json.length ? [NSJSONSerialization JSONObjectWithData:
                            [json dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil] : @{};
                        if (!valid_catalog_edit(saved)) continue;
                        NSMutableDictionary* next=[saved mutableCopy];
                        if (incFilm) {
                            for (NSString* k in filmKeys) {
                                if (srcEdit[k]) next[k]=srcEdit[k];
                                else [next removeObjectForKey:k];
                            }
                            if ([row[@"isRaw"] boolValue] && render_version(next)>=7 && render_version(saved)>=7 && saved[@"rawGray"])
                                next[@"rawGray"]=saved[@"rawGray"];
                            else [next removeObjectForKey:@"rawGray"];
                        }
                        if (incGrading && [srcEdit[@"grading"] isKindOfClass:NSDictionary.class]) {
                            NSMutableDictionary* g=[srcEdit[@"grading"] mutableCopy];
                            if (!incMasks) {
                                if ([saved[@"grading"][@"masks"] isKindOfClass:NSArray.class])
                                    g[@"masks"]=saved[@"grading"][@"masks"];
                                else g[@"masks"]=@[];
                            }
                            next[@"grading"]=g;
                        }
                        if (incMount) {
                            if (srcEdit[@"mount"]) next[@"mount"]=srcEdit[@"mount"];
                            if (srcEdit[@"dateBack"]!=nil) next[@"dateBack"]=srcEdit[@"dateBack"];
                            if (srcEdit[@"dateStyle"]!=nil) next[@"dateStyle"]=srcEdit[@"dateStyle"];
                            if (srcEdit[@"dateText"]!=nil) next[@"dateText"]=srcEdit[@"dateText"];
                            if (srcEdit[@"withMat"]!=nil) next[@"withMat"]=srcEdit[@"withMat"];
                            if (srcEdit[@"filmBorder"]!=nil) next[@"filmBorder"]=srcEdit[@"filmBorder"];
                        }
                        // Always preserve each target photo's geometry/repairs.
                        if (saved[@"corrections"]) next[@"corrections"]=saved[@"corrections"];
                        else [next removeObjectForKey:@"corrections"];
                        NSData* edata=[NSJSONSerialization dataWithJSONObject:next options:0 error:nil];
                        if (edata) {
                            edits[pid]=[[NSString alloc] initWithData:edata encoding:NSUTF8StringEncoding];
                            [syncedIds addObject:pid];
                        }
                    }
                    if (edits.count!=pids.count || ![self.library saveEditBatch:edits]) {
                        reply(failure(@"sync_failed",@"Could not save synced edits to library."));
                        return;
                    }
                    [self->_pendingWrites removeObjectsForKeys:pids];
                    self->_saveFailed=(self->_pendingWrites.count!=0);
                    NSDictionary* snap=[self.library queryLibrary:self.lastLibraryFilter];
                    dispatch_async(dispatch_get_main_queue(),^{
                        [self callJS:@"onLibraryData" withDict:snap];
                    });
                    result[@"syncedCount"]=@(syncedIds.count);
                    result[@"photoIds"]=syncedIds;
                    if (self->_saveFailed) result[@"savePending"]=@YES;
                    reply(result);
                });
                return;
            }
            if (result[@"metaPayload"]) {
                NSDictionary* mp=result[@"metaPayload"];
                [result removeObjectForKey:@"metaPayload"];
                NSString* act=mp[@"action"];
                dispatch_async(self->_libQueue,^{
                    if ([act isEqual:@"listAlbums"]) {
                        NSDictionary* snap=[self.library queryLibrary:self.lastLibraryFilter];
                        result[@"albums"]=snap[@"albums"] ?: @[];
                        reply(result);
                        return;
                    }
                    if ([act isEqual:@"createAlbum"]) {
                        NSString* name=[mp[@"albumName"] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
                        if (!name.length) { reply(failure(@"invalid_arguments",@"albumName is required.")); return; }
                        NSDictionary* alb=[self.library createAlbumWithName:name];
                        if (!alb) { reply(failure(@"album_failed",@"Could not create album.")); return; }
                        NSDictionary* snap=[self.library queryLibrary:self.lastLibraryFilter];
                        dispatch_async(dispatch_get_main_queue(),^{ [self callJS:@"onLibraryData" withDict:snap]; });
                        result[@"album"]=alb;
                        reply(result);
                        return;
                    }
                    if ([act isEqual:@"addToAlbum"] || [act isEqual:@"removeFromAlbum"]) {
                        NSArray* pids=mp[@"photoIds"];
                        NSString* aid=mp[@"albumId"];
                        if (!pids.count || !aid.length) { reply(failure(@"invalid_arguments",@"photoIds and albumId are required.")); return; }
                        BOOL ok=[act isEqual:@"addToAlbum"]
                            ? [self.library addPhotoIds:pids toAlbum:aid]
                            : [self.library removePhotoIds:pids fromAlbum:aid];
                        if (!ok) { reply(failure(@"album_failed",@"Album update failed.")); return; }
                        NSDictionary* snap=[self.library queryLibrary:self.lastLibraryFilter];
                        dispatch_async(dispatch_get_main_queue(),^{ [self callJS:@"onLibraryData" withDict:snap]; });
                        result[@"albumId"]=aid;
                        result[@"count"]=@(pids.count);
                        reply(result);
                        return;
                    }
                    // action == "update"
                    NSArray* pids=mp[@"photoIds"];
                    if (!pids.count) { reply(failure(@"invalid_arguments",@"photoIds is required for update.")); return; }
                    NSNumber* rating=mp[@"rating"];
                    NSNumber* colorTag=mp[@"colorTag"];
                    NSNumber* favorite=mp[@"favorite"];
                    if (!rating && !colorTag && !favorite) {
                        reply(failure(@"invalid_arguments",@"Provide at least one of rating, colorTag, or favorite.")); return;
                    }
                    BOOL ok=[self.library updateMetaForPhotoIds:pids rating:rating colorTag:colorTag favorite:favorite];
                    if (!ok) { reply(failure(@"meta_failed",@"Could not update photo metadata.")); return; }
                    NSDictionary* snap=[self.library queryLibrary:self.lastLibraryFilter];
                    dispatch_async(dispatch_get_main_queue(),^{ [self callJS:@"onLibraryData" withDict:snap]; });
                    result[@"updatedCount"]=@(pids.count);
                    result[@"photoIds"]=pids;
                    reply(result);
                });
                return;
            }
            if (result[@"exifPayload"]) {
                NSString* pid=result[@"exifPayload"][@"photoId"];
                [result removeObjectForKey:@"exifPayload"];
                dispatch_async(self->_libQueue,^{
                    NSDictionary* row=[self.library photoById:pid];
                    NSString* pPath=row[@"path"];
                    if (!pPath.length) { reply(failure(@"photo_unavailable",@"Photo path not found.")); return; }
                    NSDictionary* meta=cf_photo_metadata(pPath) ?: @{};
                    NSNumber* w=@0, *h=@0;
                    NSString* profileName=@"";
                    CGImageSourceRef src=CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:pPath],nullptr);
                    if (src) {
                        NSDictionary* props=CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(src,0,nullptr));
                        CFRelease(src);
                        if ([props isKindOfClass:NSDictionary.class]) {
                            w=props[(__bridge NSString*)kCGImagePropertyPixelWidth] ?: @0;
                            h=props[(__bridge NSString*)kCGImagePropertyPixelHeight] ?: @0;
                            if ([props[(__bridge NSString*)kCGImagePropertyProfileName] isKindOfClass:NSString.class])
                                profileName=props[(__bridge NSString*)kCGImagePropertyProfileName];
                        }
                    }
                    NSMutableDictionary* exif=[meta mutableCopy];
                    NSDictionary* lensProfile=exif[@"lensProfile"];
                    [exif removeObjectForKey:@"lensProfile"];
                    result[@"targetPhotoId"]=pid;
                    result[@"targetFilename"]=row[@"filename"] ?: pPath.lastPathComponent;
                    result[@"isRaw"]=row[@"isRaw"] ?: @NO;
                    result[@"width"]=w;
                    result[@"height"]=h;
                    result[@"colorProfile"]=profileName;
                    result[@"exif"]=exif;
                    if (lensProfile) result[@"lensProfile"]=lensProfile;
                    reply(result);
                });
                return;
            }
            if (result[@"variantPayload"]) {
                NSDictionary* vp=result[@"variantPayload"];
                [result removeObjectForKey:@"variantPayload"];
                NSString* act=vp[@"action"];
                NSString* pid=vp[@"photoId"];
                // Synchronously notify WebView on main queue before returning IPC reply (eliminates async race)
                auto syncVariantsAndReply = ^(NSDictionary* updateMsg, NSDictionary* finalResult) {
                    dispatch_async(dispatch_get_main_queue(),^{
                        NSData* udata=[NSJSONSerialization dataWithJSONObject:updateMsg options:0 error:nil];
                        NSString* ujson=udata ? [[NSString alloc] initWithData:udata encoding:NSUTF8StringEncoding] : @"{}";
                        if (self.webView) {
                            [self.webView callAsyncJavaScript:@"window.ChromaNative?.onVariantsUpdated(JSON.parse(u)); return 'ok';"
                                arguments:@{@"u":ujson} inFrame:nil inContentWorld:WKContentWorld.pageWorld
                                completionHandler:^(id _v, NSError* _e){ reply(finalResult); }];
                        } else {
                            reply(finalResult);
                        }
                    });
                };
                dispatch_async(self->_libQueue,^{
                    if ([act isEqual:@"create"]) {
                        // Preserve original edit as Primary variant when creating the first virtual copy
                        NSArray* existing=[self.library variantsForPhotoId:pid];
                        NSDictionary* curEdit=vp[@"currentEdit"];
                        if (existing.count == 0 && [curEdit isKindOfClass:NSDictionary.class] && valid_catalog_edit(curEdit)) {
                            NSData* cd=[NSJSONSerialization dataWithJSONObject:curEdit options:0 error:nil];
                            NSString* cj=cd ? [[NSString alloc] initWithData:cd encoding:NSUTF8StringEncoding] : @"{}";
                            NSString* primaryName=[vp[@"primaryName"] isKindOfClass:NSString.class] && [vp[@"primaryName"] length]
                                ? vp[@"primaryName"] : @"主方案";
                            [self.library createVariantForPhotoId:pid name:primaryName editJSON:cj];
                        }
                        NSString* name=vp[@"name"];
                        NSDictionary* editObj=vp[@"edit"] ?: @{};
                        NSData* ed=[NSJSONSerialization dataWithJSONObject:editObj options:0 error:nil];
                        NSString* ej=ed ? [[NSString alloc] initWithData:ed encoding:NSUTF8StringEncoding] : @"{}";
                        NSDictionary* created=[self.library createVariantForPhotoId:pid name:name editJSON:ej];
                        if (created) [self.library saveEditJSON:ej forPhotoId:pid];
                        NSArray* list=[self.library variantsForPhotoId:pid] ?: @[];
                        result[@"variant"]=@{@"variantId":created[@"id"] ?: @"",@"name":created[@"name"] ?: @""};
                        result[@"variantCount"]=@(list.count);
                        syncVariantsAndReply(@{@"photoId":pid,@"variants":list,@"activeVariantId":created[@"id"] ?: @""}, result);
                        return;
                    }
                    if ([act isEqual:@"rename"]) {
                        BOOL ok=[self.library renameVariantId:vp[@"variantId"] toName:vp[@"name"]];
                        if (!ok) { reply(failure(@"variant_failed",@"Could not rename variant.")); return; }
                        NSArray* list=[self.library variantsForPhotoId:pid] ?: @[];
                        result[@"variantId"]=vp[@"variantId"];
                        result[@"name"]=vp[@"name"];
                        syncVariantsAndReply(@{@"photoId":pid,@"variants":list}, result);
                        return;
                    }
                    if ([act isEqual:@"delete"]) {
                        BOOL ok=[self.library deleteVariantId:vp[@"variantId"]];
                        if (!ok) { reply(failure(@"variant_failed",@"Could not delete variant.")); return; }
                        NSArray* list=[self.library variantsForPhotoId:pid] ?: @[];
                        result[@"deletedVariantId"]=vp[@"variantId"];
                        result[@"variantCount"]=@(list.count);
                        syncVariantsAndReply(@{@"photoId":pid,@"variants":list,@"deletedId":vp[@"variantId"]}, result);
                        return;
                    }
                    reply(failure(@"invalid_arguments",@"Unknown variant operation."));
                });
                return;
            }
            if (result[@"batchExportPayload"]) {
                NSDictionary* bp=result[@"batchExportPayload"];
                [result removeObjectForKey:@"batchExportPayload"];
                NSArray* pids=bp[@"photoIds"];
                BOOL incAllVars=[bp[@"includeAllVariants"] boolValue];
                NSSet* wantVarIds=[bp[@"variantIds"] isKindOfClass:NSArray.class] && [bp[@"variantIds"] count]
                    ? [NSSet setWithArray:bp[@"variantIds"]] : nil;
                dispatch_async(self->_libQueue,^{
                    NSMutableArray* items=[NSMutableArray arrayWithCapacity:pids.count];
                    for (NSString* pid in pids) @autoreleasepool {
                        NSDictionary* row=[self.library photoById:pid];
                        if (!row || ![row[@"path"] isKindOfClass:NSString.class]) continue;
                        NSString* fname=row[@"filename"] ?: [row[@"path"] lastPathComponent];
                        if (incAllVars || wantVarIds) {
                            NSArray* vars=[self.library variantsForPhotoId:pid];
                            BOOL addedVar=NO;
                            for (NSDictionary* v in vars) {
                                NSString* vid=v[@"id"] ?: @"";
                                if (wantVarIds && ![wantVarIds containsObject:vid]) continue;
                                NSDictionary* ve=[v[@"edit"] isKindOfClass:NSDictionary.class] ? v[@"edit"] : @{};
                                if (!valid_catalog_edit(ve)) ve=@{};
                                [items addObject:@{
                                    @"photoId":pid,
                                    @"filename":fname,
                                    @"path":row[@"path"],
                                    @"variantId":vid,
                                    @"variantName":v[@"name"] ?: @"variant",
                                    @"edit":ve
                                }];
                                addedVar=YES;
                            }
                            if (addedVar || wantVarIds) continue;
                        }
                        NSString* json=self->_pendingWrites[pid] ?: row[@"editJson"];
                        NSDictionary* saved=json.length ? [NSJSONSerialization JSONObjectWithData:
                            [json dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil] : @{};
                        if (!valid_catalog_edit(saved)) saved=@{};
                        [items addObject:@{
                            @"photoId":pid,
                            @"filename":fname,
                            @"path":row[@"path"],
                            @"edit":saved
                        }];
                    }
                    result[@"batchExportItems"]=items;
                    result[@"batchExportConfig"]=@{
                        @"format":bp[@"format"] ?: @"jpg",
                        @"prefix":bp[@"prefix"] ?: @"",
                        @"suffix":bp[@"suffix"] ?: @"",
                        @"exportOptions":bp[@"exportOptions"] ?: @{}
                    };
                    reply(result);
                });
                return;
            }
            if (result[@"cullPayload"]) {
                NSDictionary* cp=result[@"cullPayload"];
                [result removeObjectForKey:@"cullPayload"];
                NSArray* pids=cp[@"photoIds"];
                BOOL applyRatings=[cp[@"applyRatings"] boolValue];
                NSInteger minFav=[cp[@"minStarToFavorite"] integerValue];
                dispatch_async(self->_libQueue,^{
                    NSMutableArray* rows=[NSMutableArray arrayWithCapacity:pids.count];
                    for (NSString* pid in pids) {
                        NSDictionary* row=[self.library photoById:pid];
                        if (row && [row[@"path"] isKindOfClass:NSString.class]) [rows addObject:row];
                    }
                    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
                        NSMutableArray* scored=[NSMutableArray arrayWithCapacity:rows.count];
                        for (NSDictionary* row in rows) @autoreleasepool {
                            NSString* pPath=row[@"path"];
                            KomaReferenceMatch::ImageStats st=KomaReferenceMatch::analyze_image_url([NSURL fileURLWithPath:pPath],nullptr);
                            if (!st.valid) {
                                auto entry=[self acquirePreviewAtPath:pPath photoId:row[@"id"] hitCache:nullptr];
                                if (entry && entry->origJpeg.length)
                                    st=KomaReferenceMatch::analyze_image_data(entry->origJpeg,nullptr);
                            }
                            if (!st.valid) continue;
                            double shClip=(st.chClipLow[0]+st.chClipLow[1]+st.chClipLow[2])/3.0;
                            double hiClip=(st.chClipHigh[0]+st.chClipHigh[1]+st.chClipHigh[2])/3.0;
                            NSMutableDictionary* item=[KomaReferenceMatch::cull_score_dict(st,shClip,hiClip) mutableCopy];
                            item[@"photoId"]=row[@"id"];
                            item[@"filename"]=row[@"filename"] ?: pPath.lastPathComponent;
                            item[@"isRaw"]=row[@"isRaw"] ?: @NO;
                            item[@"p50"]=@(KomaReferenceMatch::rd3(st.p50));
                            item[@"contrast"]=@(KomaReferenceMatch::rd3(st.contrast));
                            [scored addObject:item];
                        }
                        [scored sortUsingComparator:^NSComparisonResult(NSDictionary* a, NSDictionary* b) {
                            return [b[@"overallScore"] compare:a[@"overallScore"]];
                        }];
                        if (applyRatings && scored.count) {
                            dispatch_async(self->_libQueue,^{
                                for (NSDictionary* item in scored) {
                                    NSNumber* r=item[@"recommendedRating"];
                                    NSNumber* fav=(minFav>0) ? @([r integerValue]>=minFav) : nil;
                                    [self.library updateMetaForPhotoIds:@[item[@"photoId"]] rating:r colorTag:nil favorite:fav];
                                }
                                NSDictionary* snap=[self.library queryLibrary:self.lastLibraryFilter];
                                dispatch_async(dispatch_get_main_queue(),^{ [self callJS:@"onLibraryData" withDict:snap]; });
                                result[@"ranked"]=scored;
                                result[@"evaluatedCount"]=@(scored.count);
                                result[@"appliedRatings"]=@YES;
                                reply(result);
                            });
                            return;
                        }
                        result[@"ranked"]=scored;
                        result[@"evaluatedCount"]=@(scored.count);
                        result[@"appliedRatings"]=@NO;
                        reply(result);
                    });
                });
                return;
            }
            if (result[@"clusterPayload"]) {
                NSDictionary* clp=result[@"clusterPayload"];
                [result removeObjectForKey:@"clusterPayload"];
                NSArray* pids=clp[@"photoIds"];
                double threshold=clp[@"distanceThreshold"] ? [clp[@"distanceThreshold"] doubleValue] : 0.55;
                BOOL applyBest=[clp[@"applyBestPickRatings"] boolValue];
                NSInteger bestRating=clp[@"bestPickRating"] ? [clp[@"bestPickRating"] integerValue] : 4;
                BOOL favBest=[clp[@"favoriteBestPicks"] boolValue];
                dispatch_async(self->_libQueue,^{
                    std::vector<KomaBurstCluster::CandidatePhoto> cands;
                    cands.reserve(pids.count);
                    for (NSString* pid in pids) {
                        NSDictionary* row=[self.library photoById:pid];
                        if (!row || ![row[@"path"] isKindOfClass:NSString.class]) continue;
                        KomaBurstCluster::CandidatePhoto c;
                        c.identifier=pid;
                        c.filename=row[@"filename"] ?: [row[@"path"] lastPathComponent];
                        c.path=row[@"path"];
                        c.isRaw=[row[@"isRaw"] boolValue];
                        cands.push_back(std::move(c));
                    }
                    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
                        NSDictionary* clustered=KomaBurstCluster::cluster_and_pick(cands,threshold,true,
                            [self](const KomaBurstCluster::CandidatePhoto& item) -> NSData* {
                                auto entry=[self acquirePreviewAtPath:item.path photoId:item.identifier hitCache:nullptr];
                                return entry ? entry->origJpeg : nil;
                            });
                        [result addEntriesFromDictionary:clustered ?: @{}];
                        if (applyBest && [clustered[@"bestPicks"] count]) {
                            NSMutableArray* bestIds=[NSMutableArray array];
                            for (NSDictionary* bp in clustered[@"bestPicks"]) {
                                if (bp[@"photoId"]) [bestIds addObject:bp[@"photoId"]];
                            }
                            dispatch_async(self->_libQueue,^{
                                if (bestIds.count) {
                                    [self.library updateMetaForPhotoIds:bestIds
                                                                 rating:@(bestRating)
                                                               colorTag:nil
                                                               favorite:(favBest ? @YES : nil)];
                                    NSDictionary* snap=[self.library queryLibrary:self.lastLibraryFilter];
                                    dispatch_async(dispatch_get_main_queue(),^{ [self callJS:@"onLibraryData" withDict:snap]; });
                                }
                                result[@"appliedBestPickRatings"]=@YES;
                                result[@"ratedBestPickCount"]=@(bestIds.count);
                                reply(result);
                            });
                            return;
                        }
                        result[@"appliedBestPickRatings"]=@NO;
                        reply(result);
                    });
                });
                return;
            }
            if (result[@"autoGradePayload"]) {
                NSDictionary* agp=result[@"autoGradePayload"];
                [result removeObjectForKey:@"autoGradePayload"];
                NSString* pid=agp[@"photoId"] ?: @"";
                NSString* intent=agp[@"intent"] ?: @"editorial_film";
                NSString* explicitRecipe=[agp[@"recipeId"] isKindOfClass:NSString.class] ? agp[@"recipeId"] : @"";
                BOOL shouldApply=[agp[@"apply"] boolValue];
                NSString* revBefore=result[@"revision"] ?: @"";
                if (!path.length || ![pid isEqual:command[@"photoId"]]) {
                    reply(failure(@"stale_revision",@"Photo changed.")); return;
                }
                NSDictionary* profiles=self.agentProfiles;
                if (explicitRecipe.length && !agentProfileForId(profiles,explicitRecipe)) {
                    reply(failure(@"invalid_edit",@"Unknown recipeId. See koma_describe.")); return;
                }
                dispatch_async(self->_gpuQueue,^{
                    std::shared_ptr<DecodedPreviewEntry> entry=self->_activePreview;
                    if (!entry || entry->photoId!=pid.UTF8String) {
                        entry=[self acquirePreviewAtPath:path photoId:pid hitCache:nullptr];
                    }
                    if (!entry || !self->_engine) {
                        reply(failure(@"decode_failed",@"Photo preview is unavailable.")); return;
                    }
                    NSDictionary* agOut = [self runClosedLoopAutoGradeForEntry:*entry
                                                                          path:path
                                                                        intent:intent
                                                                explicitRecipe:explicitRecipe
                                                                resolveProfile:^NSDictionary*(NSString* candRid) {
                        return agentProfileForId(profiles, candRid);
                    }];
                    if (!agOut) {
                        reply(failure(@"auto_grade_failed",@"Auto-grade failed to converge.")); return;
                    }
                    NSMutableDictionary* finalRes=[result mutableCopy];
                    [finalRes addEntriesFromDictionary:agOut];
                    finalRes[@"path"]=path;
                    finalRes[@"beforeSnapshot"]=agp[@"snapshot"] ?: @{};
                    if (!shouldApply) {
                        finalRes[@"applied"]=@NO;
                        reply(finalRes);
                        return;
                    }
                    NSDictionary* bestEdit=agOut[@"edit"];
                    NSDictionary* bestProf=agentProfileForId(profiles,bestEdit[@"recipeId"]);
                    NSMutableDictionary* applyCmd=[@{
                        @"name":@"koma_editor_apply",
                        @"arguments":@{@"revision":revBefore,@"edit":bestEdit},
                        @"photoId":pid
                    } mutableCopy];
                    if (bestProf) applyCmd[@"profile"]=bestProf;
                    dispatch_async(dispatch_get_main_queue(),^{
                        [self performEditorCall:applyCmd session:session reply:^(NSDictionary* applyResp){
                            if (![applyResp[@"ok"] boolValue]) {
                                reply(applyResp); return;
                            }
                            finalRes[@"revision"]=applyResp[@"revision"] ?: finalRes[@"revision"];
                            finalRes[@"canUndo"]=applyResp[@"canUndo"] ?: @YES;
                            finalRes[@"canRedo"]=applyResp[@"canRedo"] ?: @NO;
                            finalRes[@"applied"]=@YES;
                            reply(finalRes);
                        }];
                    });
                });
                return;
            }
            if (result[@"snapshot"]) {
                if (!path.length || ![result[@"photoId"] isEqual:command[@"photoId"]]) {
                    reply(failure(@"stale_revision",@"Photo changed.")); return;
                }
                // The private IPC snapshot is consumed only by the renderer, never returned to tools.
                result[@"path"]=path;
            }
            dispatch_async(self->_libQueue,^{
                if (self->_saveFailed) result[@"savePending"]=@YES;
                reply(result);
            });
        }];
}

- (void)handleEditorCall:(NSDictionary*)call session:(NSUUID*)session profiles:(NSDictionary*)profiles
                   tools:(NSArray*)tools reply:(KomaEditor::Reply)reply {
    using namespace KomaAgent;
    NSString* name=call[@"name"];
    NSDictionary* args=call[@"arguments"];
    if (![name isKindOfClass:NSString.class] || ![name hasPrefix:@"koma_editor_"]) {
        reply(failure(@"invalid_call",@"Expected an editor tool.")); return;
    }
    NSUInteger index=[[tools valueForKey:@"name"] indexOfObject:name];
    if (index==NSNotFound) { reply(failure(@"invalid_call",@"Unknown tool.")); return; }
    NSString* error=validate(args,tools[index][@"inputSchema"],@"arguments");
    if (error) { reply(failure(@"invalid_arguments",error)); return; }

    NSDictionary* edit=args[@"edit"];
    NSDictionary* profile=agentProfileForId(profiles,edit[@"recipeId"]);
    error=validateEdit(edit,profile,true);
    if (error) { reply(failure(@"invalid_edit",error)); return; }
    if ([name isEqual:@"koma_editor_mask"]) {
        NSDictionary* required=@{@"add":@[@"mask"],@"update":@[@"index",@"changes"],
                                 @"remove":@[@"index"],@"move":@[@"index",@"to"]};
        NSArray* fields=required[args[@"action"]];
        if (args.count!=fields.count+2 || ![[NSSet setWithArray:fields] isSubsetOfSet:[NSSet setWithArray:args.allKeys]]) {
            reply(failure(@"invalid_arguments",@"Wrong fields for this mask operation.")); return;
        }
    }
    NSMutableDictionary* command=[@{@"name":name,@"arguments":args,@"photoId":self.currentPhotoId ?: @""} mutableCopy];
    if (profile) command[@"profile"]=profile;
    NSArray* masks=args[@"mask"] ? @[args[@"mask"]] : edit[@"grading"][@"masks"];
    if (!masks.count) { [self performEditorCall:command session:session reply:reply]; return; }

    dispatch_async(_gpuQueue,^{
        auto preview=self->_activePreview;
        NSData* original=preview && preview->photoId==[command[@"photoId"] UTF8String] ? preview->origJpeg : nil;
        dispatch_async(self->_selectionQueue,^{ @autoreleasepool {
            NSString* reason=nil;
            NSArray* ready=expandMasks(masks,^NSData*{ return original; },self.resourceRoot,&reason);
            if (!ready) { reply(failure(@"mask_failed",reason)); return; }
            NSMutableDictionary* patched=[args mutableCopy];
            if (args[@"mask"]) patched[@"mask"]=ready.firstObject;
            else {
                NSMutableDictionary* grade=[edit[@"grading"] mutableCopy];
                grade[@"masks"]=ready;
                NSMutableDictionary* next=[edit mutableCopy];
                next[@"grading"]=grade;
                patched[@"edit"]=next;
            }
            command[@"arguments"]=patched;
            dispatch_async(dispatch_get_main_queue(),^{
                [self performEditorCall:command session:session reply:reply];
            });
        }});
    });
}

- (void)setEditorControl:(BOOL)enabled {
    using namespace KomaAgent;
    if (enabled && !self.editorListener) {
        NSUUID* session=NSUUID.UUID;
        NSArray* tools=makeTools(false,true);
        NSDictionary* profiles=[self agentProfiles];
        self.editorListener=KomaEditor::listenForEditor(^(NSDictionary* call,KomaEditor::Reply reply){
            dispatch_async(dispatch_get_main_queue(),^{
                ChromaFilmAppDelegate* owner=activeController;
                if (!owner || owner.editorSession!=session) {
                    reply(failure(@"editor_offline",@"Editor control disabled.")); return;
                }
                [owner handleEditorCall:call session:session profiles:profiles tools:tools reply:reply];
            });
        });
        if (self.editorListener) self.editorSession=session;
        else [self callJS:@"onToast" withDict:@{@"message":@"无法开启窗口控制，请检查是否已打开同一应用的其他实例。"}];
    } else if (!enabled && self.editorListener) {
        self.editorSession=nil;
        dispatch_source_cancel(self.editorListener);
        self.editorListener=nil;
    }
    self.editorMenu.state=self.editorListener ? NSControlStateValueOn :
        ([self editorControlGranted] ? NSControlStateValueMixed : NSControlStateValueOff);
}

// This preference belongs to the local Koma installation, outside catalog
// databases and backups. Only an explicit menu choice changes it.
- (NSString*)editorApprovalPath {
    return [self.catalogRoot stringByAppendingPathComponent:@"AgentControl.plist"];
}

- (BOOL)editorControlGranted {
    NSDictionary* prefs=[NSDictionary dictionaryWithContentsOfFile:[self editorApprovalPath]];
    return prefs[@"allowEditor"] == (__bridge id)kCFBooleanTrue;
}

- (BOOL)rememberEditorControl:(BOOL)enabled {
    if (enabled != [self editorControlGranted] &&
        ![@{@"allowEditor":@(enabled)} writeToFile:[self editorApprovalPath] atomically:YES]) {
        if (!enabled) [self setEditorControl:NO];
        NSAlert* alert=[NSAlert new];
        alert.messageText=@"无法保存 Agent 授权设置";
        alert.informativeText=enabled ? @"请检查磁盘空间和写入权限，然后重试。" :
            @"本次连接已关闭，但下次启动仍可能自动开启。请检查磁盘空间和写入权限，然后再次撤销授权。";
        [alert runModal];
        return NO;
    }
    [self setEditorControl:enabled];
    return !enabled || self.editorListener!=nil;
}

- (void)menuEditorControl:(id)sender {
    if (self.editorListener || [self editorControlGranted]) { [self rememberEditorControl:NO]; return; }
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    NSAlert* alert=[NSAlert new];
    alert.messageText=en ? @"Allow Agent to Control Editor Window & Remember?" : @"允许 Agent 控制编辑窗口并记住授权？";
    alert.informativeText=en
        ? @"Local programs under your macOS account can read the current catalog list, switch photos, edit, manage variants/metadata, cull, and export. Changes are saved to your catalog. Click this menu item again anytime to revoke."
        : @"本机同一账户下的程序可读取当前列表、切换照片、调色、选片管理副本并导出，包括输入目录以外的图库照片。编辑会保存到图库。切换图库和下次启动时自动开启。再次点击此菜单即可撤销授权。";
    [alert addButtonWithTitle:(en ? @"Allow & Remember" : @"允许并记住")];
    [alert addButtonWithTitle:(en ? @"Cancel" : @"取消")];
    if ([alert runModal]==NSAlertFirstButtonReturn) [self rememberEditorControl:YES];
}

- (NSDictionary*)agentPreview:(NSString*)path params:(NSDictionary*)params lastBase:(NSDictionary* __strong*)lastBase
                     samples:(NSArray*)samples
                      target:(NSURL*)target
                 destination:(ExportDestination*)dest jpeg:(NSData* __autoreleasing*)jpeg
                    outStats:(KomaReferenceMatch::ImageStats*)outStats
                  visualOpts:(NSDictionary*)visualOpts {
    using namespace KomaAgent;
    auto entry=[self acquirePreviewAtPath:path photoId:path hitCache:nullptr];
    if (!entry || !entry->matches(path)) return failure(@"decode_failed",@"Cannot decode the input photo.");
    // Keep the editor's darkroom textures for grading-only iterations.
    NSMutableDictionary* base=[params mutableCopy];
    [base removeObjectForKey:@"grading"];
    if (_activePreview!=entry || ![base isEqual:*lastBase]) {
        _gpuNegativePhotoId.clear();
        _gpuDarkroomPhotoId.clear();
    }
    *lastBase=base;
    _activePreview=entry;
    _prevW=entry->width;
    _prevH=entry->height;
    _isRaw=entry->isRaw;
    _renderVersion=render_version(params);
    _jpegDisabled=jpeg_disabled(params);
    _activeRecipeId=profile_for_edit(params);
    _lastDevOpt=develop_options(params,entry->meteredEv(_renderVersion==1));
    _lastDarkOpt=darkroom_options(params);
    _lastFrameOpt.corrections=params[@"corrections"];
    parse_grading_options(params[@"grading"],&_lastGrading);
    CFHistogramData hist{};
    KomaPhoto::Plane plane(_prevW,_prevH,params[@"corrections"]);
    std::vector<float> pixels(size_t(_prevW)*_prevH*4);
    if (![self prepareGradeInput:entry->photoId developMs:nullptr darkMs:nullptr] ||
        render_grade_to_srgb(_engine,_renderVersion,&_lastGrading,pixels.data(),&hist,nullptr) || !entry->matches(path))
        return failure(@"preview_failed",@"Input changed or rendering failed.");
    std::unique_ptr<float,decltype(&free)> mapped(nullptr,&free);
    const float* outputPixels=pixels.data();
    if (!plane.identity()) {
        mapped.reset(KomaPhoto::project(outputPixels,plane));
        if (!mapped) return failure(@"memory_pressure",@"Not enough memory for preview.");
        outputPixels=mapped.get();
        KomaPhoto::histogram(outputPixels,plane.width,plane.height,hist);
    }
    NSMutableDictionary* result=[@{@"ok":@YES, @"width":@(plane.width), @"height":@(plane.height),
        @"shadowClipPct":@(hist.shadow_clip_pct), @"highlightClipPct":@(hist.highlight_clip_pct)} mutableCopy];
    uint64_t sum=0;
    for (int i=0;i<256;i++) sum+=uint64_t(hist.luma[i])*i;
    result[@"meanLuma"]=@(double(sum)/(255.*hist.total_pixels));

    // Track A: Full quantitative diagnostics (curves, RGB histograms, OkLab casts, sharpness, anomalies)
    KomaReferenceMatch::ImageStats stats=KomaReferenceMatch::analyze_float_rgba(outputPixels,plane.width,plane.height,false);
    // Enrich with TRUE wide-gamut (Display P3 / Rec.2020) measurement from v8 engine GPU output
    // Project through active crop/rotation plane when geometry corrections are present.
    if (_renderVersion>=8 && stats.valid) {
        std::vector<float> wideP3(size_t(_prevW)*_prevH*4);
        int useGraded = _lastGrading.enabled ? 1 : 0;
        if (cf_engine_output_transform_hist(_engine, useGraded, CF_COLOR_SPACE_EXTENDED_LINEAR_P3,
                                            CF_SOFT_PROOF_NONE, wideP3.data(), nullptr, nullptr)==0) {
            if (!plane.identity()) {
                std::unique_ptr<float,decltype(&free)> wideProj(KomaPhoto::project_extended(wideP3.data(), plane), &free);
                if (wideProj) {
                    KomaReferenceMatch::enrich_wide_gamut_from_ext_p3(wideProj.get(), plane.width, plane.height, stats);
                } else {
                    KomaReferenceMatch::enrich_wide_gamut_from_ext_p3(wideP3.data(), _prevW, _prevH, stats);
                }
            } else {
                KomaReferenceMatch::enrich_wide_gamut_from_ext_p3(wideP3.data(), _prevW, _prevH, stats);
            }
        }
    }
    if (outStats) *outStats=stats;
    if (stats.valid) result[@"diagnostics"]=KomaReferenceMatch::diagnostics_dict(stats,hist.luma,hist.total_pixels);
    if (samples.count) result[@"samples"]=agentSamples(samples,outputPixels,plane);

    NSString* visualMode=[visualOpts[@"visualMode"] isKindOfClass:NSString.class] ? visualOpts[@"visualMode"] : @"current";
    BOOL includeDelta=[visualOpts[@"includeDelta"] boolValue] || [visualMode isEqual:@"compare"];
    if (includeDelta && stats.valid && entry->origJpeg.length) {
        KomaReferenceMatch::ImageStats origStats=KomaReferenceMatch::analyze_image_data(entry->origJpeg,nullptr);
        if (origStats.valid) result[@"deltaFromOriginal"]=KomaReferenceMatch::delta_dict(stats,origStats);
    }

    size_t proofW=plane.width, proofH=plane.height;
    // Track B: Real-time visual proof rendering (current / compare / crop / scopes)
    if (jpeg || target) {
        CGImageRef baseImg=create_cgimage_from_srgb_float(outputPixels,plane.width,plane.height,false);
        if (!baseImg) return failure(@"preview_failed",@"Cannot create preview image.");
        size_t reqMaxEdge=[visualOpts[@"maxEdge"] unsignedIntegerValue];
        CGImageRef image=nil;
        if ([visualMode isEqual:@"compare"] && entry->origJpeg.length) {
            CGImageRef origCg=nullptr;
            if (!plane.identity() && !entry->linearRgba.empty()) {
                // Project original linear preview through the exact same crop/rotation plane so L/R align 1:1
                // Match k_original's RAW metering gain & soft highlight shoulder identically to the main viewport.
                std::vector<float> origSrgb(size_t(_prevW)*_prevH*4);
                const float gain = _isRaw ? std::exp2(std::clamp(entry->meteredEv(_renderVersion == 1) * 0.65f, 0.f, 1.6f)) : 1.0f;
                auto toSrgb = [gain, raw=_isRaw](float v) {
                    v = std::max(0.f, v);
                    if (raw) {
                        v *= gain;
                        float d = std::max(v - 0.75f, 0.f);
                        v = std::min(v, 0.75f) + 0.25f * d / (d + 0.35f);
                    }
                    v = std::clamp(v, 0.f, 1.f);
                    return v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f;
                };
                const size_t nPix = size_t(_prevW) * _prevH;
                for (size_t i = 0; i < nPix; ++i) {
                    const float* s = entry->linearRgba.data() + 4 * i;
                    float* d = origSrgb.data() + 4 * i;
                    d[0] = toSrgb(s[0]);
                    d[1] = toSrgb(s[1]);
                    d[2] = toSrgb(s[2]);
                    d[3] = 1.f;
                }
                std::unique_ptr<float,decltype(&free)> origProj(KomaPhoto::project(origSrgb.data(), plane), &free);
                if (origProj) origCg = create_cgimage_from_srgb_float(origProj.get(), plane.width, plane.height, false);
            }
            if (!origCg) {
                CGImageSourceRef osrc=CGImageSourceCreateWithData((__bridge CFDataRef)entry->origJpeg,nullptr);
                origCg=osrc ? CGImageSourceCreateImageAtIndex(osrc,0,nullptr) : nullptr;
                if (osrc) CFRelease(osrc);
            }
            if (origCg) {
                image=KomaVisualProof::render_side_by_side(origCg,baseImg,@"ORIGINAL",@"GRADED",reqMaxEdge ?: 1600);
                CGImageRelease(origCg);
            }
        } else if ([visualMode isEqual:@"crop"]) {
            image=KomaVisualProof::render_crop(baseImg,visualOpts[@"roi"],reqMaxEdge ?: 1600);
        } else if ([visualMode isEqual:@"scopes"] && stats.valid) {
            image=KomaVisualProof::render_with_scopes_hud(baseImg,stats,hist.shadow_clip_pct,hist.highlight_clip_pct,reqMaxEdge ?: 1600);
        }
        if (!image) {
            image=reqMaxEdge ? KomaVisualProof::resize_if_needed(baseImg,reqMaxEdge) : CGImageRetain(baseImg);
        }
        CGImageRelease(baseImg);
        proofW=CGImageGetWidth(image);
        proofH=CGImageGetHeight(image);
        // Keep the inline proof and the local JPEG at the same quality.
        if (jpeg) *jpeg=encode_cgimage_to_jpeg(image,.95f);
        if (jpeg && ![*jpeg length]) {
            CGImageRelease(image);
            return failure(@"preview_failed",@"JPEG encoding failed.");
        }
        NSURL* saved=nil;
        bool ok=!target || save_cgimage_to_url(image,target,@"jpg",&saved,dest);
        CGImageRelease(image);
        if (!ok) return failure(@"write_failed",dest->message());
        if (target) result[@"output"]=saved.lastPathComponent;
    }
    result[@"dualTrack"]=@{
        @"dataTrack":@(stats.valid),
        @"visualTrack":@(jpeg != nullptr || target != nil),
        @"visualMode":visualMode,
        @"previewWidth":@(proofW),
        @"previewHeight":@(proofH)
    };
    return result;
}

- (int)runAgent:(NSArray<NSString*>*)args {
    using namespace KomaAgent;
    if (args.count < 4) {
        fprintf(stderr,"Usage: Koma --mcp|--mcp-http|--agent|--mcp-config INPUT_DIR OUTPUT_DIR [--include-images] [--editor] [--toolset all|essential|catalog] [--client generic|claude|cursor|codex|workbuddy|doubao|deepseek|dsh|all] [--port N] [--token SECRET]\n");
        return 2;
    }
    NSString* mode = args[1];
    bool images = false, editor = false;
    NSString* toolset = @"all";
    NSString* client = @"generic";
    uint16_t httpPort = 0;
    bool portExplicit = false;
    NSString* httpToken = nil;

    for (NSUInteger i = 4; i < args.count; ++i) {
        NSString* flag = args[i];
        if ([flag isEqualToString:@"--include-images"]) {
            images = true;
        } else if ([flag isEqualToString:@"--editor"]) {
            editor = true;
        } else if ([flag isEqualToString:@"--toolset"] && i + 1 < args.count) {
            toolset = args[++i].lowercaseString;
            if ([toolset isEqualToString:@"core"]) toolset = @"essential";
            if (![@[@"all", @"essential", @"catalog"] containsObject:toolset]) {
                fprintf(stderr, "Invalid --toolset: expected all, essential, or catalog.\n");
                return 2;
            }
        } else if ([flag isEqualToString:@"--client"] && i + 1 < args.count) {
            client = args[++i].lowercaseString;
            if ([client isEqualToString:@"claude"] || [client isEqualToString:@"cursor"]) client = @"generic";
            if ([client isEqualToString:@"dsh"] || [client isEqualToString:@"deepseek-harness"]) client = @"deepseek";
            if (![@[@"generic", @"codex", @"workbuddy", @"doubao", @"deepseek", @"all"] containsObject:client]) {
                fprintf(stderr, "Invalid --client: expected generic, claude, cursor, codex, workbuddy, doubao, deepseek, dsh, or all.\n");
                return 2;
            }
        } else if ([flag isEqualToString:@"--port"] && i + 1 < args.count) {
            NSString* pv = args[++i];
            long long p = [pv longLongValue];
            if (p < 0 || p > 65535) {
                fprintf(stderr, "Invalid --port: expected 0..65535.\n");
                return 2;
            }
            httpPort = static_cast<uint16_t>(p);
            portExplicit = true;
        } else if ([flag isEqualToString:@"--token"] && i + 1 < args.count) {
            httpToken = args[++i];
        } else {
            fprintf(stderr,"Usage: Koma --mcp|--mcp-http|--agent|--mcp-config INPUT_DIR OUTPUT_DIR [--include-images] [--editor] [--toolset all|essential|catalog] [--client generic|claude|cursor|codex|workbuddy|doubao|deepseek|dsh|all] [--port N] [--token SECRET]\n");
            return 2;
        }
    }

    auto folder=[](NSString* path) {
        return [NSURL fileURLWithPath:path isDirectory:YES].URLByResolvingSymlinksInPath;
    };
    NSURL* input=folder(args[2]);
    NSURL* output=folder(args[3]);
    ExportDestination sourceIdentity(input), outputIdentity(output);
    if (!args[2].length || !args[3].length || sourceIdentity.error || outputIdentity.error) {
        fprintf(stderr,"Koma requires existing input and output directories.\n");
        return 2;
    }
    if ([mode isEqual:@"--mcp-config"]) {
        NSData* config=agentConfig(input, output, images, editor, client, toolset, portExplicit ? httpPort : 47219, httpToken);
        return config && fwrite(config.bytes,1,config.length,stdout)==config.length && putchar('\n')!=EOF ? 0 : 1;
    }
    [self resolvePaths];
    NSDictionary* profiles=[self agentProfiles];
    if (!profiles.count) { fprintf(stderr,"Koma recipe manifest unavailable.\n"); return 2; }
    NSArray* tools=makeTools(images, editor, toolset);
    bool mcp=[mode isEqual:@"--mcp"];
    bool mcpHttp=[mode isEqual:@"--mcp-http"];
    __block NSDictionary* lastBase=nil;
    Handler dispatchBlock = ^NSDictionary*(NSString* name, NSDictionary* args, NSData* __autoreleasing* jpeg) {
        NSUInteger index=[[tools valueForKey:@"name"] indexOfObject:name];
        NSString* error=validate(args,tools[index][@"inputSchema"],@"arguments");
        if (error) return failure(@"invalid_arguments",error);
        if ([name isEqual:@"koma_describe"]) {
            NSMutableDictionary* catalog=[NSMutableDictionary dictionary];
            for (NSString* rid in profiles) {
                NSMutableDictionary* entry=[profiles[rid] mutableCopy];
                [entry removeObjectForKey:@"stockCalibration"];
                catalog[rid]=entry;
            }
            NSMutableDictionary* info=[@{@"ok":@YES,@"apiVersion":@1,@"renderVersion":@(CF_RENDER_VERSION),
                @"profiles":catalog,@"includeImages":@(images),@"editor":@(editor),
                @"inputDir":input.path ?: @"",@"outputDir":output.path ?: @"",
                @"agentMode":images ? @"dual_track_vision" : @"data_only_degraded",
                @"visionGuidance":images
                    ? @"Dual-Track Vision Mode (recommended): model receives BOTH Track A numerical telemetry (curves/histograms/gamut/OkLab casts) AND Track B rendered visuals (current/compare/crop/scopes) for highest aesthetic accuracy."
                    : @"Data-Only Fallback Mode (limited): inline visuals are disabled, so text-only models can only analyze numerical curves/histograms/color metrics without seeing the image itself. Connect a vision-capable model with --include-images for ideal visual grading results.",
                @"toolset":toolset,@"transport":mcpHttp ? @"streamable-http" : (mcp ? @"stdio" : @"cli"),
                @"previewEdit":@(editor),@"maxColorSamples":@(images ? maxColorSamples : 0),
                @"capabilities":@{
                    @"diagnostics":@YES,@"dualTrack":@YES,@"dataTrack":@YES,@"visualTrack":@(images),
                    @"referenceMatch":@YES,@"culling":@YES,
                    @"prompts":@YES,@"toolAnnotations":@YES,@"httpTransport":@YES,
                    @"visualModes":@[@"current",@"compare",@"crop",@"scopes"],
                    @"presets":@(editor),@"batchSync":@(editor),@"metadata":@(editor),
                    @"exif":@(editor),@"variants":@(editor),@"batchExport":@(editor)
                }} mutableCopy];
            NSDictionary* bundle=NSBundle.mainBundle.infoDictionary;
            info[@"appName"]=bundle[@"CFBundleDisplayName"] ?: @"Koma";
            info[@"appVersion"]=bundle[@"CFBundleShortVersionString"] ?: @"";
            info[@"build"]=bundle[@"CFBundleVersion"] ?: @"";
            if (!mcp && !mcpHttp) info[@"tools"]=tools;
            return info;
        }
        if (!KomaOutput::valid(args[@"exportOptions"]))
            return failure(@"invalid_arguments",@"Use only one sizing mode, or width and height together for a bounding box.");
        bool live=[name hasPrefix:@"koma_editor_"];
        bool analyze=[name isEqual:@"koma_analyze"];
        bool autoGrade=[name isEqual:@"koma_auto_grade"] || [name isEqual:@"koma_editor_auto_grade"];
        bool exportLut=[name isEqual:@"koma_export_lut"] || [name isEqual:@"koma_editor_export_lut"];
        bool preview=[name isEqual:@"koma_preview"] || [name isEqual:@"koma_editor_preview"];
        bool batchExport=[name isEqual:@"koma_editor_batch_export"];
        NSDictionary* snapshot=nil;
        if (live) {
            // Samples and visual-only options belong to this client, not the window or saved edit.
            NSMutableDictionary* command=[args mutableCopy];
            [command removeObjectsForKeys:@[@"samples",@"visualMode",@"roi",@"maxEdge",@"includeDelta"]];
            if ([name isEqual:@"koma_editor_auto_grade"]) [command removeObjectForKey:@"output"];
            snapshot=KomaEditor::request(name,command);
            if (![snapshot[@"ok"] boolValue] || (!preview && ![name isEqual:@"koma_editor_export"] && !batchExport && ![name isEqual:@"koma_editor_auto_grade"] && !exportLut)) return snapshot;
            if ([name isEqual:@"koma_editor_auto_grade"]) {
                NSMutableDictionary* outDict=[snapshot mutableCopy];
                NSString* livePath=[snapshot[@"path"] isKindOfClass:NSString.class] ? snapshot[@"path"] : nil;
                NSDictionary* convergedEdit=[snapshot[@"edit"] isKindOfClass:NSDictionary.class] ? snapshot[@"edit"] : nil;
                [outDict removeObjectsForKeys:@[@"path",@"beforeSnapshot"]];
                NSString* outFile=args[@"output"];
                if (outFile && (!filename(outFile) || ![@[@"jpg",@"jpeg"] containsObject:outFile.pathExtension.lowercaseString]))
                    return failure(@"invalid_output",@"Expected a JPEG filename.");
                auto dest=outputIdentity;
                if (outFile && !dest.available(output)) return failure(@"output_unavailable",dest.message());
                NSURL* target=outFile ? [output URLByAppendingPathComponent:outFile isDirectory:NO] : nil;
                if ((images || target != nil) && livePath.length && convergedEdit) {
                    if (!self->_engine) {
                        char err[512]{};
                        [self initializeEngine:err capacity:sizeof(err)];
                    }
                    if (self->_engine) {
                        NSDictionary* prof=agentProfileForId(profiles,convergedEdit[@"recipeId"]);
                        NSMutableDictionary* p=[convergedEdit mutableCopy];
                        p[@"renderVersion"]=@(CF_RENDER_VERSION);
                        p[@"filmDisabled"]=@(!prof);
                        if (prof) { p[@"recipeId"]=prof[@"baseRecipeId"]; p[@"stockCalibration"]=prof[@"stockCalibration"]; }
                        NSMutableDictionary* vopts=[NSMutableDictionary dictionaryWithDictionary:@{@"visualMode":args[@"visualMode"] ?: @"compare"}];
                        if (args[@"maxEdge"]) vopts[@"maxEdge"]=args[@"maxEdge"];
                        NSData* proofJpeg=nil;
                        NSDictionary* pr=[self agentPreview:livePath params:p lastBase:&lastBase samples:nil
                            target:target destination:&dest jpeg:(images ? &proofJpeg : nullptr) outStats:nullptr visualOpts:vopts];
                        if ([pr[@"ok"] boolValue]) {
                            if (jpeg && images && proofJpeg.length) *jpeg=proofJpeg;
                            if (pr[@"output"]) outDict[@"output"]=pr[@"output"];
                            if (pr[@"dualTrack"]) outDict[@"dualTrack"]=pr[@"dualTrack"];
                        }
                    }
                }
                return outDict;
            }
            if (batchExport) {
                NSArray* items=snapshot[@"batchExportItems"];
                NSDictionary* cfg=snapshot[@"batchExportConfig"] ?: @{};
                if (![items isKindOfClass:NSArray.class]) return failure(@"editor_error",@"Invalid batch export snapshot.");
                auto dest=outputIdentity;
                if (!dest.available(output)) return failure(@"output_unavailable",dest.message());
                if (!self->_engine) {
                    char err[512]{};
                    [self initializeEngine:err capacity:sizeof(err)];
                    if (!self->_engine) return failure(@"engine_unavailable",@(err));
                }
                NSString* fmt=cfg[@"format"] ?: @"jpg";
                NSString* ext=@{@"jpg":@"jpg",@"png":@"png",@"tiff16":@"tif",@"heic":@"heic"}[fmt] ?: @"jpg";
                NSString* prefix=cfg[@"prefix"] ?: @"";
                NSString* suffix=cfg[@"suffix"] ?: @"";
                NSDictionary* expOpts=cfg[@"exportOptions"] ?: @{};
                NSMutableArray* exported=[NSMutableArray array];
                NSMutableArray* failed=[NSMutableArray array];
                self->_activePreview.reset();
                for (NSDictionary* item in items) @autoreleasepool {
                    NSString* pPath=item[@"path"];
                    NSString* fname=item[@"filename"] ?: pPath.lastPathComponent;
                    NSString* stem=fname.stringByDeletingPathExtension;
                    NSString* vname=[item[@"variantName"] isKindOfClass:NSString.class] ? item[@"variantName"] : nil;
                    NSString* vtag=@"";
                    if (vname.length) {
                        NSMutableCharacterSet* bad=[NSMutableCharacterSet characterSetWithCharactersInString:@"/\\:*?\"<>|"];
                        [bad formUnionWithCharacterSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
                        NSString* safe=[[vname componentsSeparatedByCharactersInSet:bad] componentsJoinedByString:@"_"];
                        if (safe.length) vtag=[@"_" stringByAppendingString:safe];
                    }
                    NSString* outName=[NSString stringWithFormat:@"%@%@%@%@.%@",prefix,stem,vtag,suffix,ext];
                    if (!filename(outName)) outName=[NSString stringWithFormat:@"%@%@.%@",item[@"photoId"],vtag,ext];
                    NSURL* dstUrl=[output URLByAppendingPathComponent:outName isDirectory:NO];
                    NSMutableDictionary* p=[item[@"edit"] isKindOfClass:NSDictionary.class] ? [item[@"edit"] mutableCopy] : [NSMutableDictionary dictionary];
                    if (expOpts.count) p[@"exportOptions"]=expOpts;
                    ExportDestination itemDest=outputIdentity;
                    NSURL* saved=nil;
                    if ([self exportPhoto:pPath photoId:item[@"photoId"] params:p formatTag:fmt targetURL:dstUrl savedURL:&saved destination:&itemDest]) {
                        NSMutableDictionary* rec=[@{
                            @"photoId":item[@"photoId"],@"filename":fname,@"output":saved.lastPathComponent,
                            @"outputPath":saved.path ?: @"",
                            @"format":fmt,@"width":@(itemDest.width),@"height":@(itemDest.height),
                            @"bitsPerChannel":@(itemDest.bitsPerChannel),
                            @"colorSpace":expOpts[@"colorSpace"] ?: @"sRGB"
                        } mutableCopy];
                        if (item[@"variantId"]) rec[@"variantId"]=item[@"variantId"];
                        if (vname.length) rec[@"variantName"]=vname;
                        [exported addObject:rec];
                    } else {
                        [failed addObject:@{@"photoId":item[@"photoId"],@"filename":fname,@"error":itemDest.message()}];
                    }
                }
                return @{@"ok":@YES,@"revision":snapshot[@"revision"] ?: @"",
                         @"exportedCount":@(exported.count),@"failedCount":@(failed.count),
                         @"items":exported,@"failed":failed};
            }
            if (!valid_catalog_edit(snapshot[@"snapshot"]) || ![snapshot[@"path"] isKindOfClass:NSString.class])
                return failure(@"editor_error",@"Invalid render snapshot.");
        } else {
            auto src=sourceIdentity;
            if (!src.available(input)) return failure(@"input_unavailable",@"Input folder unavailable or replaced.");
            if ([name isEqual:@"koma_list_photos"]) return photos(input,[args[@"offset"] unsignedIntegerValue]);
            if ([name isEqual:@"koma_cull"]) {
                NSArray* requested=args[@"inputs"];
                if (!requested.count) {
                    NSDictionary* listed=photos(input,0);
                    if (![listed[@"ok"] boolValue]) return listed;
                    NSArray* all=listed[@"photos"] ?: @[];
                    requested=all.count>50 ? [all subarrayWithRange:NSMakeRange(0,50)] : all;
                }
                NSMutableArray* scored=[NSMutableArray arrayWithCapacity:requested.count];
                for (NSString* fname in requested) @autoreleasepool {
                    if (!photo(input,fname)) return failure(@"invalid_input",@"All inputs must be regular image files in the input folder.");
                    NSURL* url=[input URLByAppendingPathComponent:fname isDirectory:NO];
                    KomaReferenceMatch::ImageStats st=KomaReferenceMatch::analyze_image_url(url,nullptr);
                    if (!st.valid) {
                        auto entry=[self acquirePreviewAtPath:url.path photoId:url.path hitCache:nullptr];
                        if (entry && entry->origJpeg.length)
                            st=KomaReferenceMatch::analyze_image_data(entry->origJpeg,nullptr);
                    }
                    if (!st.valid) continue;
                    double shClip=(st.chClipLow[0]+st.chClipLow[1]+st.chClipLow[2])/3.0;
                    double hiClip=(st.chClipHigh[0]+st.chClipHigh[1]+st.chClipHigh[2])/3.0;
                    NSMutableDictionary* item=[KomaReferenceMatch::cull_score_dict(st,shClip,hiClip) mutableCopy];
                    item[@"input"]=fname;
                    item[@"p50"]=@(KomaReferenceMatch::rd3(st.p50));
                    item[@"contrast"]=@(KomaReferenceMatch::rd3(st.contrast));
                    [scored addObject:item];
                }
                [scored sortUsingComparator:^NSComparisonResult(NSDictionary* a, NSDictionary* b) {
                    return [b[@"overallScore"] compare:a[@"overallScore"]];
                }];
                return @{@"ok":@YES,@"evaluatedCount":@(scored.count),@"ranked":scored};
            }
            if ([name isEqual:@"koma_cluster"]) {
                NSArray* requested=args[@"inputs"];
                if (!requested.count) {
                    NSDictionary* listed=photos(input,0);
                    if (![listed[@"ok"] boolValue]) return listed;
                    NSArray* all=listed[@"photos"] ?: @[];
                    requested=all.count>60 ? [all subarrayWithRange:NSMakeRange(0,60)] : all;
                }
                std::vector<KomaBurstCluster::CandidatePhoto> cands;
                cands.reserve(requested.count);
                for (NSString* fname in requested) {
                    if (!photo(input,fname)) return failure(@"invalid_input",@"All inputs must be regular image files in the input folder.");
                    NSURL* url=[input URLByAppendingPathComponent:fname isDirectory:NO];
                    KomaBurstCluster::CandidatePhoto c;
                    c.identifier=fname;
                    c.filename=fname;
                    c.path=url.path;
                    c.isRaw=[cf_raw_extensions() containsObject:fname.pathExtension.lowercaseString];
                    cands.push_back(std::move(c));
                }
                double threshold=args[@"distanceThreshold"] ? [args[@"distanceThreshold"] doubleValue] : 0.55;
                return KomaBurstCluster::cluster_and_pick(cands,threshold,false,
                    [self](const KomaBurstCluster::CandidatePhoto& item) -> NSData* {
                        auto entry=[self acquirePreviewAtPath:item.path photoId:item.path hitCache:nullptr];
                        return entry ? entry->origJpeg : nil;
                    });
            }
        }
        if (exportLut) {
            NSString* outFile=args[@"output"];
            if (!outFile || !filename(outFile) || ![outFile.pathExtension.lowercaseString isEqualToString:@"cube"])
                return failure(@"invalid_output",@"Expected a .cube filename.");
            auto dest=outputIdentity;
            if (!dest.available(output)) return failure(@"output_unavailable",dest.message());
            NSMutableDictionary* lutParams=nil;
            if (live) {
                lutParams=[snapshot[@"snapshot"] mutableCopy];
            } else {
                NSDictionary* e=args[@"edit"] ?: @{};
                NSDictionary* prof=agentProfileForId(profiles,e[@"recipeId"]);
                NSString* vErr=validateEdit(e,prof);
                if (vErr) return failure(@"invalid_edit",vErr);
                lutParams=[e mutableCopy];
                lutParams[@"renderVersion"]=@(CF_RENDER_VERSION);
                lutParams[@"filmDisabled"]=@(!prof);
                if (prof) {
                    lutParams[@"recipeId"]=prof[@"baseRecipeId"];
                    lutParams[@"stockCalibration"]=prof[@"stockCalibration"];
                }
            }
            if (!self->_engine) {
                char err[512]{};
                [self initializeEngine:err capacity:sizeof(err)];
                if (!self->_engine) return failure(@"engine_unavailable",@(err));
            }
            int lutSize=args[@"size"] ? [args[@"size"] intValue] : 33;
            NSString* csName=args[@"colorSpace"] ?: @"sRGB";
            NSString* title=args[@"title"] ?: lutParams[@"filmCode"] ?: lutParams[@"recipeId"] ?: @"Koma Look";
            NSString* bakeErr=nil;
            NSData* cube=KomaLutExport::bake_cube_lut(self->_engine,self->_loadedRecipeId,lutParams,lutSize,csName,title,&bakeErr);
            // Baking a 33x1089 / 65x4225 lattice overwrites internal GPU textures; invalidate cached photo state.
            self->_gpuNegativePhotoId.clear();
            self->_gpuDarkroomPhotoId.clear();
            lastBase=nil;
            if (!cube.length) return failure(@"lut_failed",bakeErr ?: @"Failed to bake .cube LUT.");
            NSURL* targetUrl=[output URLByAppendingPathComponent:outFile isDirectory:NO];
            int folder=open(output.fileSystemRepresentation,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
            if (folder<0) return failure(@"write_failed",@"Cannot open output folder.");
            NSString* tmp=[@".koma-" stringByAppendingString:NSUUID.UUID.UUIDString];
            int fd=openat(folder,tmp.fileSystemRepresentation,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
            if (fd<0) { close(folder); return failure(@"write_failed",@"Cannot create temporary LUT file."); }
            ExportWriter sink{fd};
            ExportWriter::writeBytes(&sink,cube.bytes,cube.length);
            if (!sink.error && fsync(fd)!=0) sink.error=errno;
            if (close(fd)!=0 && !sink.error) sink.error=errno;
            NSURL* saved=nil;
            if (!sink.error && dest.available(output)) saved=publish_export(folder,tmp,targetUrl,dest.error);
            if (!saved) unlinkat(folder,tmp.fileSystemRepresentation,0);
            close(folder);
            if (!saved) return failure(@"write_failed",dest.message());
            NSMutableDictionary* lutRes = [@{@"ok":@YES,@"output":saved.lastPathComponent,@"outputPath":saved.path ?: @"",
                                             @"size":@(lutSize),@"colorSpace":csName,
                                             @"title":title,@"bytes":@(cube.length)} mutableCopy];
            NSArray* srcMasks = [lutParams[@"grading"] isKindOfClass:[NSDictionary class]] &&
                                [lutParams[@"grading"][@"masks"] isKindOfClass:[NSArray class]]
                                ? lutParams[@"grading"][@"masks"] : nil;
            if (srcMasks.count > 0) {
                lutRes[@"warnings"] = @[[NSString stringWithFormat:
                    @"Omitted %lu local mask(s): 3D .cube LUTs can only bake global film and color transforms.",
                    (unsigned long)srcMasks.count]];
            }
            return lutRes;
        }
        NSString* file=args[@"input"];
        NSString* out=args[@"output"];
        // Window patches were validated and merged in the editor. Only the
        // file path should interpret edit as a standalone recipe.
        NSDictionary* edit=live ? @{} : (args[@"edit"] ?: @{});
        NSDictionary* profile=agentProfileForId(profiles,edit[@"recipeId"]);
        error=validateEdit(edit,profile);
        if (error) return failure(@"invalid_edit",error);
        if (!live && !photo(input,file)) return failure(@"invalid_input",@"Expected a regular image file directly in the input folder.");
        if (!live && [edit[@"rawGray"] count] && ![cf_raw_extensions() containsObject:file.pathExtension.lowercaseString])
            return failure(@"invalid_edit",@"A gray card sample requires a RAW source.");
        NSString* format=@{@"jpg":@"jpg",@"jpeg":@"jpg",@"png":@"png",@"tif":@"tiff16",@"tiff":@"tiff16",@"heic":@"heic",@"heif":@"heic"}[out.pathExtension.lowercaseString ?: @""];
        if (out && (!filename(out) || !format || ((preview || analyze || autoGrade) && ![format isEqual:@"jpg"])))
            return failure(@"invalid_output",(preview || analyze || autoGrade) ? @"Expected a JPEG filename." : @"Expected a JPEG, PNG, TIFF or HEIC filename.");
        auto dest=outputIdentity;
        if (out && !dest.available(output)) return failure(@"output_unavailable",dest.message());
        NSURL* target=out ? [output URLByAppendingPathComponent:out isDirectory:NO] : nil;
        NSString* path=live ? snapshot[@"path"] : [input URLByAppendingPathComponent:file isDirectory:NO].path;
        NSMutableDictionary* params=[edit mutableCopy];
        params[@"renderVersion"]=@(CF_RENDER_VERSION);
        params[@"filmDisabled"]=@(!profile);
        if (profile) {
            params[@"recipeId"]=profile[@"baseRecipeId"];
            params[@"stockCalibration"]=profile[@"stockCalibration"];
        }
        if (live) params=[snapshot[@"snapshot"] mutableCopy];
        else if (edit[@"grading"][@"masks"]) {
            NSString* reason=nil;
            NSArray* ready=expandMasks(edit[@"grading"][@"masks"],^NSData*{
                auto entry=[self acquirePreviewAtPath:path photoId:path hitCache:nullptr];
                return entry ? entry->origJpeg : nil;
            },self.resourceRoot,&reason);
            if (!ready) return failure(@"mask_failed",reason);
            NSMutableDictionary* grade=[edit[@"grading"] mutableCopy];
            grade[@"masks"]=ready;
            params[@"grading"]=grade;
        }
        if (args[@"exportOptions"]) params[@"exportOptions"]=args[@"exportOptions"];
        if (!self->_engine) {
            char err[512]{};
            [self initializeEngine:err capacity:sizeof(err)];
            if (!self->_engine) return failure(@"engine_unavailable",@(err));
        }
        if (self->_pressure.load() & DISPATCH_MEMORYPRESSURE_CRITICAL)
            return failure(@"memory_pressure",@"Free memory and retry.");
        NSMutableDictionary* visualOpts=[NSMutableDictionary dictionary];
        if (args[@"visualMode"]) visualOpts[@"visualMode"]=args[@"visualMode"];
        if (args[@"roi"]) visualOpts[@"roi"]=args[@"roi"];
        if (args[@"maxEdge"]) visualOpts[@"maxEdge"]=args[@"maxEdge"];
        if (args[@"includeDelta"]) visualOpts[@"includeDelta"]=args[@"includeDelta"];

        if (autoGrade) {
            NSString* intent=args[@"intent"] ?: @"editorial_film";
            NSString* explicitRecipe=[args[@"recipeId"] isKindOfClass:NSString.class] ? args[@"recipeId"] : @"";
            if (explicitRecipe.length && !agentProfileForId(profiles,explicitRecipe))
                return failure(@"invalid_edit",@"Unknown recipeId. See koma_describe.");
            auto entry=[self acquirePreviewAtPath:path photoId:path hitCache:nullptr];
            if (!entry) return failure(@"decode_failed",@"Cannot decode input image.");
            NSDictionary* agOut=[self runClosedLoopAutoGradeForEntry:*entry
                                                                path:path
                                                              intent:intent
                                                      explicitRecipe:explicitRecipe
                                                      resolveProfile:^NSDictionary*(NSString* candRid) {
                return agentProfileForId(profiles, candRid);
            }];
            lastBase=nil;
            if (!agOut) return failure(@"auto_grade_failed",@"Auto-grade failed to converge.");
            NSMutableDictionary* outDict=[agOut mutableCopy];
            outDict[@"ok"]=@YES;
            outDict[@"input"]=file;
            if ((images || target != nil) && [agOut[@"edit"] isKindOfClass:NSDictionary.class]) {
                NSDictionary* bestEdit=agOut[@"edit"];
                NSDictionary* prof=agentProfileForId(profiles,bestEdit[@"recipeId"]);
                NSMutableDictionary* p=[bestEdit mutableCopy];
                p[@"renderVersion"]=@(CF_RENDER_VERSION);
                p[@"filmDisabled"]=@(!prof);
                if (prof) { p[@"recipeId"]=prof[@"baseRecipeId"]; p[@"stockCalibration"]=prof[@"stockCalibration"]; }
                NSMutableDictionary* vopts=[visualOpts mutableCopy];
                if (!vopts[@"visualMode"]) vopts[@"visualMode"]=@"compare";
                NSData* proofJpeg=nil;
                NSDictionary* pr=[self agentPreview:path params:p lastBase:&lastBase samples:nil
                    target:target destination:&dest jpeg:(images ? &proofJpeg : nullptr) outStats:nullptr visualOpts:vopts];
                if ([pr[@"ok"] boolValue]) {
                    if (jpeg && images && proofJpeg.length) *jpeg=proofJpeg;
                    if (pr[@"output"]) outDict[@"output"]=pr[@"output"];
                    if (pr[@"dualTrack"]) outDict[@"dualTrack"]=pr[@"dualTrack"];
                    if (pr[@"meanLuma"]) outDict[@"meanLuma"]=pr[@"meanLuma"];
                    if (pr[@"highlightClipPct"]) outDict[@"highlightClipPct"]=pr[@"highlightClipPct"];
                    if (pr[@"shadowClipPct"]) outDict[@"shadowClipPct"]=pr[@"shadowClipPct"];
                }
            } else if ([agOut[@"afterDiagnostics"] isKindOfClass:[NSDictionary class]]) {
                NSDictionary* ad = agOut[@"afterDiagnostics"];
                NSDictionary* tones = [ad[@"tones"] isKindOfClass:[NSDictionary class]] ? ad[@"tones"] : nil;
                NSDictionary* clip = [ad[@"gamut"][@"channelClipPct"] isKindOfClass:[NSDictionary class]] ? ad[@"gamut"][@"channelClipPct"] : nil;
                if (tones[@"p50"]) outDict[@"meanLuma"] = tones[@"p50"];
                if (clip) {
                    double hi = std::max({[clip[@"rHigh"] doubleValue], [clip[@"gHigh"] doubleValue], [clip[@"bHigh"] doubleValue]});
                    double lo = ([clip[@"rLow"] doubleValue] + [clip[@"gLow"] doubleValue] + [clip[@"bLow"] doubleValue]) / 3.0;
                    outDict[@"highlightClipPct"] = @(std::round(hi * 1000.0) / 1000.0);
                    outDict[@"shadowClipPct"] = @(std::round(lo * 1000.0) / 1000.0);
                }
            }
            return outDict;
        }
        if (analyze) {
            KomaReferenceMatch::ImageStats srcStats{};
            NSString* refFile=args[@"reference"];
            BOOL wantVisual=(images || target != nil);
            NSData* targetJpeg=nil;
            NSDictionary* srcResp=[self agentPreview:path params:params lastBase:&lastBase samples:nil
                target:(refFile.length ? nil : target) destination:&dest
                jpeg:wantVisual ? &targetJpeg : nullptr outStats:&srcStats visualOpts:visualOpts];
            if (![srcResp[@"ok"] boolValue]) return srcResp;
            NSMutableDictionary* outDict=[srcResp mutableCopy];
            outDict[@"input"]=file;
            if (refFile.length) {
                if (!photo(input,refFile))
                    return failure(@"invalid_input",@"Expected a regular reference image file directly in the input folder.");
                NSURL* refUrl=[input URLByAppendingPathComponent:refFile isDirectory:NO];
                KomaReferenceMatch::ImageStats refStats=KomaReferenceMatch::analyze_image_url(refUrl,nullptr);
                if (!refStats.valid) {
                    // Fallback through the native RAW/image preview decoder for RAW references
                    NSDictionary* refResp=[self agentPreview:refUrl.path params:@{@"renderVersion":@(CF_RENDER_VERSION),@"filmDisabled":@YES}
                        lastBase:&lastBase samples:nil target:nil destination:&dest jpeg:nullptr outStats:&refStats visualOpts:nil];
                    if (![refResp[@"ok"] boolValue] || !refStats.valid)
                        return failure(@"decode_failed",@"Cannot decode the reference image.");
                }
                outDict[@"reference"]=refFile;
                outDict[@"referenceDiagnostics"]=KomaReferenceMatch::diagnostics_dict(refStats);
                NSDictionary* matched = self->_activePreview
                    ? [self runClosedLoopReferenceMatch:refStats srcStats:srcStats
                                                  entry:*self->_activePreview thumbDataUrl:nil forAgent:YES]
                    : KomaReferenceMatch::build_agent_match(refStats,srcStats);
                if (matched) {
                    outDict[@"summary"]=matched[@"summary"];
                    outDict[@"delta"]=matched[@"delta"];
                    outDict[@"proposals"]=matched[@"proposals"];
                }
                // Dual-Track Reference Visual: side-by-side TARGET | REFERENCE image
                if (wantVisual && targetJpeg.length) {
                    CGImageSourceRef tSrc=CGImageSourceCreateWithData((__bridge CFDataRef)targetJpeg,nullptr);
                    CGImageRef tCg=tSrc ? CGImageSourceCreateImageAtIndex(tSrc,0,nullptr) : nullptr;
                    if (tSrc) CFRelease(tSrc);
                    CGImageSourceRef rSrc=CGImageSourceCreateWithURL((__bridge CFURLRef)refUrl,nullptr);
                    CGImageRef rCg=rSrc ? CGImageSourceCreateThumbnailAtIndex(rSrc,0,(__bridge CFDictionaryRef)@{
                        (id)kCGImageSourceCreateThumbnailFromImageAlways:@YES,
                        (id)kCGImageSourceCreateThumbnailWithTransform:@YES,
                        (id)kCGImageSourceThumbnailMaxPixelSize:@1600
                    }) : nullptr;
                    if (rSrc) CFRelease(rSrc);
                    if (tCg && rCg) {
                        size_t maxW=[visualOpts[@"maxEdge"] unsignedIntegerValue] ?: 1600;
                        CGImageRef side=KomaVisualProof::render_side_by_side(tCg,rCg,@"TARGET",@"REFERENCE",maxW);
                        if (side) {
                            if (jpeg && images) *jpeg=encode_cgimage_to_jpeg(side,.92f);
                            if (target) {
                                NSURL* saved=nil;
                                if (!save_cgimage_to_url(side,target,@"jpg",&saved,&dest)) {
                                    CGImageRelease(side); CGImageRelease(tCg); CGImageRelease(rCg);
                                    return failure(@"write_failed",dest.message());
                                }
                                outDict[@"output"]=saved.lastPathComponent;
                            }
                            outDict[@"dualTrack"]=@{
                                @"dataTrack":@YES,@"visualTrack":@YES,@"visualMode":@"reference_compare",
                                @"previewWidth":@(CGImageGetWidth(side)),@"previewHeight":@(CGImageGetHeight(side))
                            };
                            CGImageRelease(side);
                        }
                    } else if (jpeg && images) {
                        *jpeg=targetJpeg;
                    }
                    if (tCg) CGImageRelease(tCg);
                    if (rCg) CGImageRelease(rCg);
                }
            } else if (jpeg && images && targetJpeg.length) {
                *jpeg=targetJpeg;
            }
            return outDict;
        }
        if (preview) {
            NSDictionary* response=[self agentPreview:path params:params lastBase:&lastBase samples:args[@"samples"]
                target:target destination:&dest jpeg:images ? jpeg : nullptr outStats:nullptr visualOpts:visualOpts];
            if (live && [response[@"ok"] boolValue] && (args[@"edit"] || [args[@"resetGrading"] boolValue])) {
                NSMutableDictionary* trial=[response mutableCopy];
                trial[@"previewOnly"]=@YES;
                trial[@"revision"]=snapshot[@"revision"];
                return trial;
            }
            return response;
        }
        self->_activePreview.reset();
        NSURL* saved=nil;
        if (![self exportPhoto:path photoId:snapshot[@"photoId"] ?: path params:params formatTag:format targetURL:target savedURL:&saved destination:&dest])
            return failure(@"export_failed",dest.message());
        BOOL usedDefaultEdit = (!live && (![args[@"edit"] isKindOfClass:NSDictionary.class] || [args[@"edit"] count] == 0));
        NSString* appliedRecipe = live
            ? ([params[@"filmDisabled"] boolValue] ? @"none" : (params[@"recipeId"] ?: @"none"))
            : (edit[@"recipeId"] ?: @"none");
        NSMutableDictionary* exportRes = [@{
            @"ok":@YES,@"output":saved.lastPathComponent,@"outputPath":saved.path ?: @"",
            @"format":format,@"width":@(dest.width),@"height":@(dest.height),
            @"bitsPerChannel":@(dest.bitsPerChannel),
            @"colorSpace":params[@"exportOptions"][@"colorSpace"] ?: @"sRGB",
            @"appliedRecipe":appliedRecipe,
            @"usedDefaultEdit":@(usedDefaultEdit)
        } mutableCopy];
        if (usedDefaultEdit) {
            exportRes[@"warning"] = @"No 'edit' object was passed to stateless koma_export, so this file was exported as an UNGRADED original (no film stock or color grading applied). To export a graded look from koma_auto_grade or koma_preview, call koma_export again and pass that complete 'edit' object.";
        }
        return exportRes;
    };
    if (mcpHttp) {
        std::string tok = httpToken.length ? std::string(httpToken.UTF8String) : KomaAgentHttp::randomHexToken(24);
        return KomaAgentHttp::serveStreamableHttp(portExplicit ? httpPort : 47219, tok, toolset, images, editor, tools, dispatchBlock);
    }
    return serve(mcp, tools, dispatchBlock, editor, images);
}
@end
