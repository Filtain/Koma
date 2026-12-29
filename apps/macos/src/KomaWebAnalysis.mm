#import "KomaWebCommands.hpp"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "KomaCatalog.hpp"
#import "KomaImageCodec.hpp"
#import "KomaReferenceMatch.hpp"
#import "KomaBurstCluster.hpp"

@implementation ChromaFilmAppDelegate (WebAnalysis)

- (BOOL)dispatchAnalysisAction:(NSString*)action body:(NSDictionary*)body {
    if ([action isEqualToString:@"pickReferencePhoto"]) { [self web_pickReferencePhoto:body]; return YES; }
    if ([action isEqualToString:@"analyzeReferencePhoto"]) { [self web_analyzeReferencePhoto:body]; return YES; }
    if ([action isEqualToString:@"autoGradeDesktop"]) { [self web_autoGradeDesktop:body]; return YES; }
    if ([action isEqualToString:@"clusterBurstPhotos"]) { [self web_clusterBurstPhotos:body]; return YES; }
    return NO;
}

- (void)web_pickReferencePhoto:(NSDictionary*)body {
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
        dispatch_async(_render.gpuQueue, ^{
            NSData* refData = [NSData dataWithContentsOfURL:refURL];
            if (!refData.length) {
                [self.bridge callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"无法读取参考图文件"}];
                return;
            }
            auto entry = _render.activePreview;
            NSData* srcData = entry ? entry->original(CF_RENDER_VERSION) : nil;
            if (!srcData.length) {
                [self.bridge callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"请先打开一张要调色的照片"}];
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
                [self.bridge callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"参考图解码失败，请换一张常见图片格式"}];
                return;
            }
            NSMutableDictionary* out = [res mutableCopy];
            out[@"name"] = refName;
            [self.bridge callJS:@"onReferenceAnalyzed" withDict:out];
        });
    }];
}

- (void)web_analyzeReferencePhoto:(NSDictionary*)body {
    NSString* b64 = [body[@"base64"] isKindOfClass:[NSString class]] ? body[@"base64"] : nil;
    NSString* refPath = [body[@"path"] isKindOfClass:[NSString class]] ? body[@"path"] : nil;
    NSString* refName = [body[@"name"] isKindOfClass:[NSString class]] ? body[@"name"] : (refPath.length ? refPath.lastPathComponent : @"参考图");
    dispatch_async(_render.gpuQueue, ^{
        NSData* refData = nil;
        if (b64.length > 0) {
            NSRange comma = [b64 rangeOfString:@","];
            NSString* rawB64 = comma.location != NSNotFound ? [b64 substringFromIndex:comma.location + 1] : b64;
            refData = [[NSData alloc] initWithBase64EncodedString:rawB64 options:NSDataBase64DecodingIgnoreUnknownCharacters];
        } else if (refPath.length > 0) {
            refData = [NSData dataWithContentsOfFile:refPath];
        }
        if (!refData.length) {
            [self.bridge callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"未读取到有效的参考图数据"}];
            return;
        }
        auto entry = _render.activePreview;
        NSData* srcData = entry ? entry->original(CF_RENDER_VERSION) : nil;
        if (!srcData.length) {
            [self.bridge callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"请先打开一张要调色的照片"}];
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
            [self.bridge callJS:@"onReferenceAnalyzed" withDict:@{@"ok":@NO, @"message":@"参考图解码失败，请尝试 JPG / PNG / HEIC 格式"}];
            return;
        }
        NSMutableDictionary* out = [res mutableCopy];
        out[@"name"] = refName;
        [self.bridge callJS:@"onReferenceAnalyzed" withDict:out];
    });
}

- (void)web_autoGradeDesktop:(NSDictionary*)body {
    NSString* intent = [body[@"intent"] isKindOfClass:NSString.class] ? body[@"intent"] : @"editorial_film";
    NSString* explicitRecipe = [body[@"recipeId"] isKindOfClass:NSString.class] ? body[@"recipeId"] : @"";
    NSString* activePid = [self.currentPhotoId copy];
    NSString* activePath = [self.currentPhotoPath copy];
    if (!activePid.length || !activePath.length) {
        [self.bridge callJS:@"onToast" withDict:@{@"message": @"请先打开一张照片"}];
        return;
    }
    dispatch_async(_render.gpuQueue, ^{
        std::shared_ptr<DecodedPreviewEntry> entry = self->_render.activePreview;
        if (!entry || entry->photoId != activePid.UTF8String) {
            entry = [self acquirePreviewAtPath:activePath photoId:activePid hitCache:nullptr];
        }
        if (!entry || !self->_render.engine) {
            [self.bridge callJS:@"onAutoGradeResult" withDict:@{@"ok": @NO, @"message": @"预览未就绪"}];
            return;
        }
        NSDictionary* agOut = [self runClosedLoopAutoGradeForEntry:*entry
                                                              path:activePath
                                                            intent:intent
                                                    explicitRecipe:explicitRecipe
                                                    resolveProfile:^NSDictionary*(NSString* candRid) {
            return @{@"baseRecipeId": candRid, @"stockCalibration": stock_calibration(candRid, true)};
        }];
        if (!agOut) {
            [self.bridge callJS:@"onAutoGradeResult" withDict:@{@"ok": @NO, @"message": @"闭环自动调色未收敛"}];
            return;
        }
        NSMutableDictionary* resp = [agOut mutableCopy];
        resp[@"ok"] = @YES;
        resp[@"photoId"] = activePid;
        [self.bridge callJS:@"onAutoGradeResult" withDict:resp];
    });
}

- (void)web_clusterBurstPhotos:(NSDictionary*)body {
    NSArray* pids = [body[@"photoIds"] isKindOfClass:NSArray.class] ? body[@"photoIds"] : nil;
    double threshold = body[@"distanceThreshold"] ? [body[@"distanceThreshold"] doubleValue] : 0.55;
    BOOL applyRatings = [body[@"applyBestPickRatings"] boolValue];
    NSInteger bestRating = body[@"bestPickRating"] ? [body[@"bestPickRating"] integerValue] : 4;
    BOOL favBest = [body[@"favoriteBestPicks"] boolValue];
    if (!pids.count) {
        [self.bridge callJS:@"onBurstClusterResult" withDict:@{@"ok": @NO, @"message": @"图库中没有可聚类的照片"}];
        return;
    }
    NSArray* capped = pids.count > 60 ? [pids subarrayWithRange:NSMakeRange(0, 60)] : pids;
    dispatch_async(self.catalog.queue, ^{
        std::vector<KomaBurstCluster::CandidatePhoto> cands;
        cands.reserve(capped.count);
        for (NSString* pid in capped) {
            NSDictionary* row = [self.catalog.library photoById:pid];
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
                    return entry ? entry->analysisJpeg() : nil;
                });
            NSMutableDictionary* resp = [clustered mutableCopy] ?: [NSMutableDictionary dictionary];
            if (applyRatings && [clustered[@"bestPicks"] count]) {
                NSMutableArray* bestIds = [NSMutableArray array];
                for (NSDictionary* bp in clustered[@"bestPicks"]) {
                    if (bp[@"photoId"]) [bestIds addObject:bp[@"photoId"]];
                }
                dispatch_async(self.catalog.queue, ^{
                    if (bestIds.count) {
                        [self.catalog.library updateMetaForPhotoIds:bestIds rating:@(bestRating) colorTag:nil favorite:(favBest ? @YES : nil)];
                        NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                        dispatch_async(dispatch_get_main_queue(), ^{ [self.bridge callJS:@"onLibraryData" withDict:snap]; });
                    }
                    resp[@"appliedBestPickRatings"] = @YES;
                    resp[@"ratedBestPickCount"] = @(bestIds.count);
                    [self.bridge callJS:@"onBurstClusterResult" withDict:resp];
                });
                return;
            }
            [self.bridge callJS:@"onBurstClusterResult" withDict:resp];
        });
    });
}

@end
