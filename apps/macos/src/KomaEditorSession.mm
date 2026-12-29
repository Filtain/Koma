#import "KomaAgentSession.hpp"
#import "KomaImageCodec.hpp"
#import "KomaAgent.hpp"
#import "KomaExport.hpp"
#import "KomaOutput.hpp"
#import "KomaPhoto.hpp"
#import "KomaCatalog.hpp"
#import "KomaEditorIPC.hpp"
#import "KomaBurstCluster.hpp"
#import "KomaLutExport.hpp"
#import "KomaReferenceMatch.hpp"

@implementation ChromaFilmAppDelegate (EditorSession)

// Called only on the main queue after native validation and optional selection.
// Arguments are passed as data, never interpolated into executable JavaScript.
- (void)performEditorCall:(NSDictionary*)command session:(NSUUID*)session reply:(KomaEditor::Reply)reply {
    using namespace KomaAgent;
    if (!self.webView || self.catalog.switching || self.catalog.migrating || self.catalog.backingUp || self.agent.editorSession!=session ||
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
            if (error || ![value isKindOfClass:NSString.class] || self.agent.editorSession!=session) {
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
                NSArray* old=read_grade_presets(self.catalog.catalogRoot);
                BOOL ok=NO;
                if (old && valid_grade_presets(list)) {
                    NSData* jdata=[NSJSONSerialization dataWithJSONObject:list options:0 error:nil];
                    ok=[jdata writeToFile:[self.catalog.catalogRoot stringByAppendingPathComponent:@"grade-presets.json"]
                                  options:NSDataWritingAtomic error:nil];
                }
                [self.bridge callJS:@"onGradePresets" withDict:@{@"ok":@(ok),@"list":ok ? list : (old ?: NSNull.null)}];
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
                dispatch_async(self.catalog.queue,^{
                    NSMutableDictionary* edits=[NSMutableDictionary dictionary];
                    NSMutableArray* syncedIds=[NSMutableArray array];
                    NSArray* filmKeys=@[@"recipeId",@"stockCalibration",@"renderVersion",@"filmDisabled",
                        @"userExposureEv",@"pushStops",@"formatMm",@"enableGrain",@"grainAmount",@"halationAmount",@"jpegDisabled",
                        @"userWarmth",@"printExposureEv",@"outputMode",@"scannerHead",@"filmCode",@"filmMood",
                        @"rawTemp",@"rawTint",@"rawHighlightMode"];
                    for (NSString* pid in pids) @autoreleasepool {
                        NSDictionary* row=[self.catalog.library photoById:pid];
                        if (!row) continue;
                        NSString* json=[self.catalog pendingEdit:pid] ?: row[@"editJson"];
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
                    if (edits.count!=pids.count || ![self.catalog.library saveEditBatch:edits]) {
                        reply(failure(@"sync_failed",@"Could not save synced edits to library."));
                        return;
                    }
                    NSDictionary* snap=[self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                    dispatch_async(dispatch_get_main_queue(),^{
                        [self.bridge callJS:@"onLibraryData" withDict:snap];
                    });
                    result[@"syncedCount"]=@(syncedIds.count);
                    result[@"photoIds"]=syncedIds;
                    if (self.catalog.saveFailed) result[@"savePending"]=@YES;
                    reply(result);
                });
                return;
            }
            if (result[@"metaPayload"]) {
                NSDictionary* mp=result[@"metaPayload"];
                [result removeObjectForKey:@"metaPayload"];
                NSString* act=mp[@"action"];
                dispatch_async(self.catalog.queue,^{
                    if ([act isEqual:@"listAlbums"]) {
                        NSDictionary* snap=[self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                        result[@"albums"]=snap[@"albums"] ?: @[];
                        reply(result);
                        return;
                    }
                    if ([act isEqual:@"createAlbum"]) {
                        NSString* name=[mp[@"albumName"] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
                        if (!name.length) { reply(failure(@"invalid_arguments",@"albumName is required.")); return; }
                        NSDictionary* alb=[self.catalog.library createAlbumWithName:name];
                        if (!alb) { reply(failure(@"album_failed",@"Could not create album.")); return; }
                        NSDictionary* snap=[self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                        dispatch_async(dispatch_get_main_queue(),^{ [self.bridge callJS:@"onLibraryData" withDict:snap]; });
                        result[@"album"]=alb;
                        reply(result);
                        return;
                    }
                    if ([act isEqual:@"addToAlbum"] || [act isEqual:@"removeFromAlbum"]) {
                        NSArray* pids=mp[@"photoIds"];
                        NSString* aid=mp[@"albumId"];
                        if (!pids.count || !aid.length) { reply(failure(@"invalid_arguments",@"photoIds and albumId are required.")); return; }
                        BOOL ok=[act isEqual:@"addToAlbum"]
                            ? [self.catalog.library addPhotoIds:pids toAlbum:aid]
                            : [self.catalog.library removePhotoIds:pids fromAlbum:aid];
                        if (!ok) { reply(failure(@"album_failed",@"Album update failed.")); return; }
                        NSDictionary* snap=[self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                        dispatch_async(dispatch_get_main_queue(),^{ [self.bridge callJS:@"onLibraryData" withDict:snap]; });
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
                    BOOL ok=[self.catalog.library updateMetaForPhotoIds:pids rating:rating colorTag:colorTag favorite:favorite];
                    if (!ok) { reply(failure(@"meta_failed",@"Could not update photo metadata.")); return; }
                    NSDictionary* snap=[self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                    dispatch_async(dispatch_get_main_queue(),^{ [self.bridge callJS:@"onLibraryData" withDict:snap]; });
                    result[@"updatedCount"]=@(pids.count);
                    result[@"photoIds"]=pids;
                    reply(result);
                });
                return;
            }
            if (result[@"exifPayload"]) {
                NSString* pid=result[@"exifPayload"][@"photoId"];
                [result removeObjectForKey:@"exifPayload"];
                dispatch_async(self.catalog.queue,^{
                    NSDictionary* row=[self.catalog.library photoById:pid];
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
                dispatch_async(self.catalog.queue,^{
                    if ([act isEqual:@"create"]) {
                        NSDictionary* created=[self.catalog.library createVariantForPhotoId:pid
                            name:vp[@"name"] edit:vp[@"edit"] currentEdit:vp[@"currentEdit"] primaryName:vp[@"primaryName"]];
                        if (!created) { reply(failure(@"variant_failed",@"Could not save the virtual copy.")); return; }
                        NSArray* list=[self.catalog.library variantsForPhotoId:pid] ?: @[];
                        result[@"variant"]=@{@"variantId":created[@"id"] ?: @"",@"name":created[@"name"] ?: @""};
                        result[@"variantCount"]=@(list.count);
                        syncVariantsAndReply(@{@"photoId":pid,@"variants":list,@"activeVariantId":created[@"id"] ?: @""}, result);
                        return;
                    }
                    if ([act isEqual:@"rename"]) {
                        BOOL ok=[self.catalog.library renameVariantId:vp[@"variantId"] photoId:pid toName:vp[@"name"]];
                        if (!ok) { reply(failure(@"variant_failed",@"Could not rename variant.")); return; }
                        NSArray* list=[self.catalog.library variantsForPhotoId:pid] ?: @[];
                        result[@"variantId"]=vp[@"variantId"];
                        result[@"name"]=vp[@"name"];
                        syncVariantsAndReply(@{@"photoId":pid,@"variants":list}, result);
                        return;
                    }
                    if ([act isEqual:@"delete"]) {
                        BOOL ok=[self.catalog.library deleteVariantId:vp[@"variantId"] photoId:pid];
                        if (!ok) { reply(failure(@"variant_failed",@"Could not delete variant.")); return; }
                        NSArray* list=[self.catalog.library variantsForPhotoId:pid] ?: @[];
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
                dispatch_async(self.catalog.queue,^{
                    NSMutableArray* items=[NSMutableArray arrayWithCapacity:pids.count];
                    for (NSString* pid in pids) @autoreleasepool {
                        NSDictionary* row=[self.catalog.library photoById:pid];
                        if (!row || ![row[@"path"] isKindOfClass:NSString.class]) continue;
                        NSString* fname=row[@"filename"] ?: [row[@"path"] lastPathComponent];
                        if (incAllVars || wantVarIds) {
                            NSArray* vars=[self.catalog.library variantsForPhotoId:pid];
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
                        NSString* json=[self.catalog pendingEdit:pid] ?: row[@"editJson"];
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
                dispatch_async(self.catalog.queue,^{
                    NSMutableArray* rows=[NSMutableArray arrayWithCapacity:pids.count];
                    for (NSString* pid in pids) {
                        NSDictionary* row=[self.catalog.library photoById:pid];
                        if (row && [row[@"path"] isKindOfClass:NSString.class]) [rows addObject:row];
                    }
                    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
                        NSMutableArray* scored=[NSMutableArray arrayWithCapacity:rows.count];
                        for (NSDictionary* row in rows) @autoreleasepool {
                            NSString* pPath=row[@"path"];
                            KomaReferenceMatch::ImageStats st=KomaReferenceMatch::analyze_image_url([NSURL fileURLWithPath:pPath],nullptr);
                            if (!st.valid) {
                                auto entry=[self acquirePreviewAtPath:pPath photoId:row[@"id"] hitCache:nullptr];
                                if (entry && entry->analysisJpeg().length)
                                    st=KomaReferenceMatch::analyze_image_data(entry->analysisJpeg(),nullptr);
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
                            dispatch_async(self.catalog.queue,^{
                                for (NSDictionary* item in scored) {
                                    NSNumber* r=item[@"recommendedRating"];
                                    NSNumber* fav=(minFav>0) ? @([r integerValue]>=minFav) : nil;
                                    [self.catalog.library updateMetaForPhotoIds:@[item[@"photoId"]] rating:r colorTag:nil favorite:fav];
                                }
                                NSDictionary* snap=[self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                                dispatch_async(dispatch_get_main_queue(),^{ [self.bridge callJS:@"onLibraryData" withDict:snap]; });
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
                dispatch_async(self.catalog.queue,^{
                    std::vector<KomaBurstCluster::CandidatePhoto> cands;
                    cands.reserve(pids.count);
                    for (NSString* pid in pids) {
                        NSDictionary* row=[self.catalog.library photoById:pid];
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
                                return entry ? entry->analysisJpeg() : nil;
                            });
                        [result addEntriesFromDictionary:clustered ?: @{}];
                        if (applyBest && [clustered[@"bestPicks"] count]) {
                            NSMutableArray* bestIds=[NSMutableArray array];
                            for (NSDictionary* bp in clustered[@"bestPicks"]) {
                                if (bp[@"photoId"]) [bestIds addObject:bp[@"photoId"]];
                            }
                            dispatch_async(self.catalog.queue,^{
                                if (bestIds.count) {
                                    [self.catalog.library updateMetaForPhotoIds:bestIds
                                                                 rating:@(bestRating)
                                                               colorTag:nil
                                                               favorite:(favBest ? @YES : nil)];
                                    NSDictionary* snap=[self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                                    dispatch_async(dispatch_get_main_queue(),^{ [self.bridge callJS:@"onLibraryData" withDict:snap]; });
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
                dispatch_async(self->_render.gpuQueue,^{
                    std::shared_ptr<DecodedPreviewEntry> entry=self->_render.activePreview;
                    if (!entry || entry->photoId!=pid.UTF8String) {
                        entry=[self acquirePreviewAtPath:path photoId:pid hitCache:nullptr];
                    }
                    if (!entry || !self->_render.engine) {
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
                    BOOL shouldPropose = [agp[@"propose"] boolValue] || (shouldApply && [self editorApprovalRequired]);
                    if (!shouldApply && !shouldPropose) {
                        finalRes[@"applied"]=@NO;
                        reply(finalRes);
                        return;
                    }
                    NSDictionary* bestEdit=agOut[@"edit"];
                    NSDictionary* bestProf=agentProfileForId(profiles,bestEdit[@"recipeId"]);
                    NSMutableDictionary* applyArgs = [@{@"revision":revBefore,@"edit":bestEdit} mutableCopy];
                    if (shouldPropose) {
                        applyArgs[@"mode"] = @"propose";
                        applyArgs[@"proposalTitle"] = [NSString stringWithFormat:@"AI 基线 · %@", agOut[@"stockName"] ?: bestEdit[@"recipeId"] ?: @""];
                        applyArgs[@"proposalSummary"] = [NSString stringWithFormat:@"%@ · %@ 轮 GPU 闭环收敛", agOut[@"intentLabel"] ?: intent, agOut[@"iterations"] ?: @1];
                    }
                    NSMutableDictionary* applyCmd=[@{
                        @"name":@"koma_editor_apply",
                        @"arguments":applyArgs,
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
                            if (shouldPropose) {
                                finalRes[@"applied"]=@NO;
                                finalRes[@"proposed"]=@YES;
                                if (applyResp[@"pendingProposal"]) finalRes[@"pendingProposal"]=applyResp[@"pendingProposal"];
                            } else {
                                finalRes[@"applied"]=@YES;
                            }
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
            dispatch_async(self.catalog.queue,^{
                if (self.catalog.saveFailed) result[@"savePending"]=@YES;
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
    NSMutableDictionary* effectiveArgs = [args mutableCopy];
    if ([name isEqual:@"koma_editor_apply"] && [self editorApprovalRequired]) {
        effectiveArgs[@"mode"] = @"propose";
    }
    NSMutableDictionary* command=[@{@"name":name,@"arguments":effectiveArgs,@"photoId":self.currentPhotoId ?: @""} mutableCopy];
    if (profile) command[@"profile"]=profile;
    NSArray* masks=args[@"mask"] ? @[args[@"mask"]] : edit[@"grading"][@"masks"];
    if (!masks.count) { [self performEditorCall:command session:session reply:reply]; return; }

    dispatch_async(_render.gpuQueue,^{
        auto preview=self->_render.activePreview;
        NSData* original=preview && preview->photoId==[command[@"photoId"] UTF8String] ? preview->analysisJpeg() : nil;
        dispatch_async(self->_render.selectionQueue,^{ @autoreleasepool {
            NSString* reason=nil;
            NSArray* ready=expandMasks(masks,^NSData*{ return original; },self.resourceRoot,&reason);
            if (!ready) { reply(failure(@"mask_failed",reason)); return; }
            NSMutableDictionary* patched=[effectiveArgs mutableCopy];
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
    if (enabled && !self.agent.editorListener) {
        NSUUID* session=NSUUID.UUID;
        NSArray* tools=makeTools(false,true);
        NSDictionary* profiles=[self agentProfiles];
        self.agent.editorListener=KomaEditor::listenForEditor(^(NSDictionary* call,KomaEditor::Reply reply){
            dispatch_async(dispatch_get_main_queue(),^{
                ChromaFilmAppDelegate* owner=activeController;
                if (!owner || owner.agent.editorSession!=session) {
                    reply(failure(@"editor_offline",@"Editor control disabled.")); return;
                }
                [owner handleEditorCall:call session:session profiles:profiles tools:tools reply:reply];
            });
        });
        if (self.agent.editorListener) self.agent.editorSession=session;
        else [self.bridge callJS:@"onToast" withDict:@{@"message":@"无法开启窗口控制，请检查是否已打开同一应用的其他实例。"}];
    } else if (!enabled && self.agent.editorListener) {
        [self.agent disconnectEditor];
    }
    self.agent.editorMenu.state=self.agent.editorListener ? NSControlStateValueOn :
        ([self editorControlGranted] ? NSControlStateValueMixed : NSControlStateValueOff);
}

// This preference belongs to the local Koma installation, outside catalog
// databases and backups. Only an explicit menu choice changes it.
- (NSString*)editorApprovalPath {
    return [self.catalog.catalogRoot stringByAppendingPathComponent:@"AgentControl.plist"];
}

- (BOOL)editorControlGranted {
    NSDictionary* prefs=[NSDictionary dictionaryWithContentsOfFile:[self editorApprovalPath]];
    return prefs[@"allowEditor"] == (__bridge id)kCFBooleanTrue;
}

- (BOOL)editorApprovalRequired {
    NSDictionary* prefs=[NSDictionary dictionaryWithContentsOfFile:[self editorApprovalPath]];
    return prefs[@"requireApproval"] == (__bridge id)kCFBooleanTrue;
}

- (BOOL)writeAgentControlPrefsAllowEditor:(BOOL)allowEditor requireApproval:(BOOL)requireApproval {
    return [@{@"allowEditor": @(allowEditor), @"requireApproval": @(requireApproval)}
        writeToFile:[self editorApprovalPath] atomically:YES];
}

- (BOOL)rememberEditorControl:(BOOL)enabled {
    const BOOL reqApproval = [self editorApprovalRequired];
    if (enabled != [self editorControlGranted] &&
        ![self writeAgentControlPrefsAllowEditor:enabled requireApproval:reqApproval]) {
        if (!enabled) [self setEditorControl:NO];
        NSAlert* alert=[NSAlert new];
        alert.messageText=@"无法保存 Agent 授权设置";
        alert.informativeText=enabled ? @"请检查磁盘空间和写入权限，然后重试。" :
            @"本次连接已关闭，但下次启动仍可能自动开启。请检查磁盘空间和写入权限，然后再次撤销授权。";
        [alert runModal];
        return NO;
    }
    [self setEditorControl:enabled];
    return !enabled || self.agent.editorListener!=nil;
}

- (void)menuAgentApproval:(id)sender {
    const BOOL next = ![self editorApprovalRequired];
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    if (![self writeAgentControlPrefsAllowEditor:[self editorControlGranted] requireApproval:next]) {
        [self.bridge callJS:@"onToast" withDict:@{@"message": en ? @"Failed to save Agent approval preference" : @"无法保存 Agent 提案审阅设置"}];
        return;
    }
    if (self.agent.approvalMenu) self.agent.approvalMenu.state = next ? NSControlStateValueOn : NSControlStateValueOff;
    [self.bridge callJS:@"onToast" withDict:@{@"message": next
        ? (en ? @"Agent edits will now open the Proposal Bar for your approval" : @"已开启：Agent 调色将先弹出提案审阅条由你拍板")
        : (en ? @"Agent direct commit mode restored (propose mode still supported)" : @"已关闭强制拦截（仍支持 Agent 主动发起提案审阅）")}];
}

- (void)menuEditorControl:(id)sender {
    if (self.agent.editorListener || [self editorControlGranted]) { [self rememberEditorControl:NO]; return; }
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

@end
