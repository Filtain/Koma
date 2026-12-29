#import "KomaAppPrivate.hpp"
#import "KomaImageCodec.hpp"
#import "KomaCatalog.hpp"
#import "KomaExport.hpp"
#import "KomaRaw.hpp"
#import "KomaOutput.hpp"
#import "KomaOutputView.h"

// KomaExportService.mm — Full-resolution render pipeline and single/batch export workflows.

@implementation ChromaFilmAppDelegate (ExportService)

// ---------------------------------------------------------------------------
// Shared Full-Res Render Helper (Used by Single Export & Batch Export)
// ---------------------------------------------------------------------------

- (bool)renderFullPhotoAtPath:(NSString*)srcPath photoId:(NSString*)photoId
                   withParams:(NSDictionary*)params
                previewMeter:(const DecodedPreviewEntry*)preview
                    formatTag:(NSString*)fmtTag
                    targetURL:(NSURL*)targetURL savedURL:(NSURL* __strong*)saved destination:(ExportDestination*)outputDir {
    if (!KomaOutput::valid(params[@"exportOptions"])) return false;
    char initError[512]{};
    if (!_exports.session.open(self.resourceRoot, initError, sizeof(initError))) return false;
    float* fullLin = nullptr;
    uint32_t fw = 0, fh = 0;
    int isRaw = 0;
    int rc = cf_load_image_linear(srcPath.UTF8String, 0, &fullLin, &fw, &fh, &isRaw);
    if (isRaw && rc != 0) {
        rc = koma_raw(srcPath, 0, &fullLin, &fw, &fh);
    }
    if (rc != 0 || !fullLin || !fw || !fh) {
        if (rc==-5) outputDir->error=ENOMEM;
        cf_free_image(fullLin); return false;
    }
    if (_render.pressure.load() & DISPATCH_MEMORYPRESSURE_CRITICAL) {
        outputDir->error=ENOMEM;
        cf_free_image(fullLin); return false;
    }

    const int version = render_version(params);
    float baseEv = preview ? preview->meteredEv(version)
                           : cf_compute_scene_metering_ev_for_version(fullLin, fw, fh, isRaw, version);
    std::string recipeId = profile_for_edit(params);
    const bool direct=recipeId==originalProfile;
    float jpegStrength = direct ? 0.f : preview ? preview->jpegStrength :
        cf_measure_jpeg_strength(srcPath.UTF8String, fullLin, fw, fh);
    cf_engine_set_source(_exports.session.engine, version, (isRaw || jpeg_disabled(params)) ? 0.0f : jpegStrength);
    char err[256]{};
    if (!direct && _exports.session.loadedRecipeId != recipeId) {
        if (cf_engine_load_recipe(_exports.session.engine, recipeId.c_str(), err, sizeof(err)) != 0) {
            cf_free_image(fullLin);
            return false;
        }
        _exports.session.loadedRecipeId = recipeId;
    }

    KomaDevelopOptions dev = develop_options(params, baseEv);
    if (isRaw) {
        const float trim = preview ? preview->trimFor(version) : KomaRawLight::trim(fullLin, size_t(fw)*fh, baseEv, version);
        if ((!direct && dev.adjustRaw(trim)) || (direct && (dev.hasRawWb() || dev.rawHighlightMode != 0)))
            dev.applyRaw(fullLin, size_t(fw)*fh, trim, !direct);
    }
    CFDarkroomOptions dark = darkroom_options(params);

    KomaGradeOptions grade{};
    parse_grading_options([params[@"grading"] isKindOfClass:[NSDictionary class]] ? params[@"grading"] : nil, &grade);

    const bool bits16 = [fmtTag isEqualToString:@"tiff16"] || [fmtTag isEqualToString:@"heic"];
    bool withMat = [params[@"withMat"] intValue] != 0;
    NSDictionary* corrections=params[@"corrections"];
    if (!KomaPhoto::valid(corrections)) { cf_free_image(fullLin); return false; }
    if (!KomaPhoto::correct(fullLin,fw,fh,corrections)) { cf_free_image(fullLin);outputDir->error=ENOMEM;return false; }
    const size_t bytesPerPixel = bits16 ? 8 : 4;
    const size_t size = size_t(fw)*fh*bytesPerPixel;
    void* output = malloc(size);
    if (!output) { outputDir->error=ENOMEM; cf_free_image(fullLin); return false; }
    NSDictionary* exportOpts = [params[@"exportOptions"] isKindOfClass:[NSDictionary class]] ? params[@"exportOptions"] : nil;
    BOOL hdrGainMap = exportOpts[@"hdrGainMap"] ? [exportOpts[@"hdrGainMap"] boolValue] : NO;
    KomaPhoto::Plane plane(fw,fh,corrections);
    KomaSceneHdrMap sceneHdr;
    if (hdrGainMap && ([fmtTag isEqualToString:@"heic"] || [fmtTag isEqualToString:@"jpg"])) {
        float totalEv = baseEv + dev.user_exposure_ev + (grade.enabled ? grade.exposure_ev : 0.0f);
        sceneHdr = build_scene_hdr_headroom_map(fullLin, fw, fh, totalEv, plane, version);
    }
    CFColorSpace targetSpace = (version >= 8) ? KomaOutput::engineColorSpace(exportOpts[@"colorSpace"])
                                              : CF_COLOR_SPACE_SRGB;
    CFStringRef cgSpaceName = KomaOutput::cgColorSpaceName(targetSpace);
    if (version >= 8) {
        rc = direct ? cf_engine_render_original_packed_ex(_exports.session.engine,fullLin,fw,fh,1024,isRaw,baseEv,&grade,targetSpace,output,bits16?16:8,size)
                    : cf_engine_render_packed_ex(_exports.session.engine,fullLin,fw,fh,1024,&dev,&dark,&grade,targetSpace,output,bits16?16:8,size);
    } else {
        rc = direct ? cf_engine_render_original_packed(_exports.session.engine,fullLin,fw,fh,1024,isRaw,baseEv,&grade,output,bits16?16:8,size)
                    : cf_engine_render_packed(_exports.session.engine,fullLin,fw,fh,1024,&dev,&dark,&grade,output,bits16?16:8,size);
    }
    cf_free_image(fullLin);
    if (rc) { if (rc==-5) outputDir->error=ENOMEM; free(output); return false; }
    if (!plane.identity()) {
        void* mapped=bits16 ? static_cast<void*>(KomaPhoto::project(static_cast<uint16_t*>(output),plane))
                            : static_cast<void*>(KomaPhoto::project(static_cast<uint8_t*>(output),plane));
        free(output);
        if (!mapped) { outputDir->error=ENOMEM; return false; }
        output=mapped;fw=plane.width;fh=plane.height;
    }
    auto provider=CGDataProviderCreateWithData(nullptr,output,size_t(fw)*fh*bytesPerPixel,[](void*,const void* data,size_t){
        free(const_cast<void*>(data));
    });
    if (!provider) { free(output); return false; }
    auto cs=CGColorSpaceCreateWithName(cgSpaceName);
    if (!cs) { CGDataProviderRelease(provider); outputDir->error=EINVAL; return false; }
    CGBitmapInfo layout=bits16 ? kCGBitmapByteOrder16Host : kCGBitmapByteOrderDefault;
    CGImageRef cg=CGImageCreate(fw,fh,bits16?16:8,bytesPerPixel*8,fw*bytesPerPixel,cs,
        layout | kCGImageAlphaNoneSkipLast,provider,nullptr,false,kCGRenderingIntentDefault);
    CGDataProviderRelease(provider);
    CGColorSpaceRelease(cs);
    if (cg) {
        std::string dateYmd = cf_extract_photo_date_ymd(srcPath, nil);
        NSString* dateNS = [NSString stringWithUTF8String:dateYmd.c_str()];
        CFFilmFrameOptions fopt{};
        cf_parse_film_frame_options(params, dateNS, photoId ?: srcPath.lastPathComponent, &fopt, cf_photo_metadata(srcPath));
        fopt.recipe_id = frame_stock_id(recipeId);
        fopt.format_width_mm = dev.format_width_mm;
        if (fopt.mount || fopt.enable_film_border || fopt.enable_date_back) {
            CFFrameInset frameInset{};
            CGImageRef framed = cf_apply_film_frame(cg, fopt, bits16, &frameInset);
            CGImageRelease(cg);
            cg = framed;
            if (sceneHdr.valid()) sceneHdr.inset = frameInset;
        }
    }
    if (withMat && cg) {
        NSString* filmCode = params[@"filmCode"] ?: @"KOMA";
        NSString* filmMood = params[@"filmMood"] ?: @"";
        float formatMm = dev.format_width_mm;
        NSString* fmtLabel = (formatMm <= 20) ? @"HALF FRAME" : ((formatMm <= 40) ? @"35MM" : ((formatMm <= 70) ? @"120" : @"4×5"));
        NSString* capR = filmMood.length > 0 ? [NSString stringWithFormat:@"%@ · %@", filmMood, fmtLabel] : fmtLabel;
        CGImageRef matted = create_matted_cgimage(cg, direct ? @"ORIGINAL" : filmCode, direct ? @"" : capR, bits16);
        CGImageRelease(cg);
        cg = matted;
        sceneHdr.headroom.clear(); // legacy mat geometry shifts inner rect; use optical specular knee
    }
    NSDictionary* settings=params[@"exportOptions"];
    if (cg && settings.count) {
        auto crop=plane.outputExtent([corrections[@"aspect"] doubleValue]>0);
        auto result=KomaOutput::convert(cg,settings,bits16,outputDir->error,crop);
        CGImageRelease(cg);cg=result;
    }
    double quality=settings[@"jpegQuality"]?[settings[@"jpegQuality"] doubleValue]/100.:.95;
    BOOL keepMetadata = settings[@"keepMetadata"] ? [settings[@"keepMetadata"] boolValue] : YES;
    BOOL stripGPS = settings[@"stripGPS"] ? [settings[@"stripGPS"] boolValue] : YES;
    bool ok = cg && (!preview || preview->matches(srcPath)) && save_cgimage_to_url(cg, targetURL, fmtTag, saved, outputDir, quality, srcPath, keepMetadata, stripGPS, hdrGainMap, sceneHdr.valid() ? &sceneHdr : nullptr);
    if (cg) CGImageRelease(cg);
    return ok;
}

// Use exactly the same per-photo, 1600px metering input as the editor, even
// for batch photos that were evicted from the preview cache or never viewed.
- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params
          formatTag:(NSString*)fmtTag targetURL:(NSURL*)url {
    return [self exportPhoto:path photoId:pid params:params formatTag:fmtTag targetURL:url savedURL:nullptr];
}

- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params
          formatTag:(NSString*)fmtTag targetURL:(NSURL*)url savedURL:(NSURL* __strong*)saved {
    ExportDestination output(url.URLByDeletingLastPathComponent);
    return [self exportPhoto:path photoId:pid params:params formatTag:fmtTag targetURL:url savedURL:saved destination:&output];
}

- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params
          formatTag:(NSString*)fmtTag targetURL:(NSURL*)url savedURL:(NSURL* __strong*)saved destination:(ExportDestination*)output {
    if (!_exports.onQueue()) {
        // Agent/CLI is synchronous. Keep the caller-owned destination alive until completion.
        return _exports.runSync(^bool {
            return [self exportPhoto:path photoId:pid params:params formatTag:fmtTag targetURL:url savedURL:saved destination:output];
        });
    }
    @autoreleasepool {
        if (_render.pressure.load() & DISPATCH_MEMORYPRESSURE_CRITICAL) { output->error=ENOMEM; return false; }
        if (!output->available(url.URLByDeletingLastPathComponent)) return false;
        auto preview = [self acquirePreviewAtPath:path photoId:pid hitCache:nullptr];
        if (!preview || !preview->matches(path)) return false;
        if (_render.pressure.load() & DISPATCH_MEMORYPRESSURE_CRITICAL) { output->error=ENOMEM; return false; }
        return [self renderFullPhotoAtPath:path photoId:pid withParams:params previewMeter:preview.get()
                                 formatTag:fmtTag targetURL:url savedURL:saved destination:output];
    }
}

- (void)presentExportDialogWithParams:(NSDictionary*)params {
    if (_exports.singleActive || _exports.batchActive || self.catalog.switching || self.catalog.migrating) {
        [self.bridge callJS:@"onToast" withDict:@{@"message":@"请等待当前任务完成。"}]; return;
    }
    NSString* srcPath = [self.currentPhotoPath copy];
    NSString* sourceId = [self.currentPhotoId copy];
    NSSavePanel* panel = [NSSavePanel savePanel];
    panel.title = @"导出成片";
    panel.message = @"重名时自动编号，保留已有文件。";
    panel.nameFieldStringValue = export_name(srcPath,params,@"jpg");

    KomaOutputView* options=[[KomaOutputView alloc] initWithPanel:panel];
    if (_currentSourceSize.width>0 && _currentSourceSize.height>0) {
        CFFilmFrameOptions frame{};
        cf_parse_film_frame_options(params,nil,sourceId,&frame,_currentSourceMetadata);
        frame.recipe_id=frame_stock_id(profile_for_edit(params));
        KomaPhoto::Plane plane(_currentSourceSize.width,_currentSourceSize.height,frame.corrections);
        auto extent=cf_frame_extent(plane.outputExtent(false),frame);
        if ([params[@"withMat"] boolValue]) {
            auto [side,bottom]=legacy_mat_padding(std::min(extent.width,extent.height));
            extent.width+=2*side;extent.height+=side+bottom;
        }
        if (extent.width==plane.width && extent.height==plane.height)
            extent=plane.outputExtent([frame.corrections[@"aspect"] doubleValue]>0);
        options.extent=extent;
    }
    panel.accessoryView=options;

    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSModalResponseOK || !panel.URL) return;
        NSDictionary* settings=options.settings;
        if (!settings) {
            [self.bridge callJS:@"onToast" withDict:@{@"message":@"输出尺寸无效，未导出。请检查像素值或百分比。"}];return;
        }
        NSString* fmtTag=options.tagName;
        NSURL* targetURL = panel.URL;
        NSString* wantedExt=options.fileExtension;
        if (![targetURL.pathExtension.lowercaseString isEqualToString:wantedExt]) {
            targetURL = [[targetURL URLByDeletingPathExtension] URLByAppendingPathExtension:wantedExt];
        }

        [self.bridge callJS:@"onExportState" withDict:@{@"state": @"working"}];
        self->_exports.singleActive=true;
        NSMutableDictionary* pCopy = [params mutableCopy];
        pCopy[@"exportOptions"]=settings;
        ExportDestination selected(targetURL.URLByDeletingLastPathComponent);

        _exports.submit(^{
            NSURL* saved=nil;
            auto output=selected;
            bool ok = [self exportPhoto:srcPath photoId:sourceId params:pCopy formatTag:fmtTag targetURL:targetURL savedURL:&saved destination:&output];
            dispatch_async(dispatch_get_main_queue(), ^{ self->_exports.singleActive=false; });
            if (ok) {
                [self.bridge callJS:@"onExportState" withDict:@{@"state": @"done", @"fileName": saved.lastPathComponent}];
            } else {
                [self.bridge callJS:@"onExportState" withDict:@{@"state": @"idle", @"error": output.message()}];
            }
        });
    }];
}

- (void)presentBatchExportDialogForPhotoIds:(NSArray<NSString*>*)photoIds fallbackParams:(NSDictionary*)fallbackParams {
    if (_exports.batchActive || _exports.singleActive || self.catalog.switching || self.catalog.migrating) {
        [self.bridge callJS:@"onToast" withDict:@{@"message":@"已有一批照片正在导出"}];
        return;
    }
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.message = @"重名时自动编号，保留已有文件。";
    panel.canChooseFiles = NO;
    panel.canChooseDirectories = YES;
    panel.canCreateDirectories = YES;
    panel.allowsMultipleSelection = NO;
    panel.title = [NSString stringWithFormat:@"选择批量导出目标文件夹（共 %lu 张）", (unsigned long)photoIds.count];
    panel.prompt = @"批量导出到此处";

    KomaOutputView* options=[[KomaOutputView alloc] initWithPanel:panel];
    panel.accessoryView=options;
    panel.accessoryViewDisclosed=YES;

    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSModalResponseOK || !panel.URL) return;
        NSURL* outDir = panel.URL;
        NSDictionary* settings=options.settings;
        if (!settings) {
            [self.bridge callJS:@"onToast" withDict:@{@"message":@"输出尺寸无效，未导出。请检查像素值或百分比。"}];return;
        }
        NSString* fmtTag=options.tagName;
        NSString* ext=options.fileExtension;
        NSMutableDictionary* params=[fallbackParams mutableCopy];
        params[@"exportOptions"]=settings;
        [self startBatch:[photoIds copy] fallback:[params copy] folder:outDir format:fmtTag ext:ext];
    }];
}

// Retry reads the selected rows again, so a recovered drive or corrected edit
// takes effect. Successful rows are never resubmitted.
- (void)startBatch:(NSArray*)ids fallback:(NSDictionary*)fallback folder:(NSURL*)folder
            format:(NSString*)fmt ext:(NSString*)ext {
    if (_exports.batchActive || _exports.singleActive || self.catalog.switching || !ids.count) return;
    ExportDestination selected(folder);
    _exports.batchActive=true;
    _exports.batchCancelRequested.store(false);
    [self.bridge callJS:@"onBatchExportProgress" withDict:@{@"state":@"working",@"done":@0,@"total":@(ids.count)}];
    dispatch_async(self.catalog.queue, ^{
        NSMutableArray* rows=[NSMutableArray arrayWithCapacity:ids.count];
        for (NSString* pid in ids)
        {
            NSMutableDictionary* record=[[self.catalog.library photoById:pid] mutableCopy];
            if ([self.catalog pendingEdit:pid]) record[@"editJson"]=[self.catalog pendingEdit:pid];
            [rows addObject:record ?: @{@"id":pid}];
        }
        _exports.submit(^{
            NSMutableArray* failed=[NSMutableArray array];
            NSMutableArray* messages=[NSMutableArray array];
            auto output=selected;
            NSUInteger processed=0, numbered=0;
            for (NSDictionary* row in rows) {
                if (_exports.batchCancelRequested.load()) break;
                @autoreleasepool {
                    NSString* path=row[@"path"];
                    NSString* name=path.lastPathComponent ?: row[@"id"];
                    [self.bridge callJS:@"onBatchExportProgress" withDict:@{@"state":@"working",@"done":@(processed),
                        @"total":@(ids.count),@"fileName":name}];
                    NSString* issue=nil;
                    NSDictionary* edit=fallback;
                    if (!path.length) issue=@"图库记录已移除";
                    else if (![NSFileManager.defaultManager isReadableFileAtPath:path]) issue=@"原片不存在或无法读取";
                    NSString* json=row[@"editJson"];
                    if (!issue && json.length && ![json isEqual:@"{}"]) {
                        id parsed=[NSJSONSerialization JSONObjectWithData:[json dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
                        if (valid_catalog_edit(parsed)) edit=parsed;
                        else issue=@"编辑记录损坏";
                    }
                    if (!issue) {
                        if (fallback[@"exportOptions"]) {
                            NSMutableDictionary* batchEdit=[edit mutableCopy];
                            batchEdit[@"exportOptions"]=fallback[@"exportOptions"];
                            edit=batchEdit;
                        }
                        NSString* filename=export_name(name,edit,ext);
                        NSURL* target=[folder URLByAppendingPathComponent:filename isDirectory:NO];
                        NSURL* actual=nil;
                        if (![self exportPhoto:path photoId:row[@"id"] params:edit formatTag:fmt targetURL:target savedURL:&actual destination:&output])
                            issue=output.message();
                        else if (![actual.lastPathComponent isEqual:filename]) ++numbered;
                    }
                    if (issue) {
                        [failed addObject:row[@"id"]];
                        [messages addObject:[NSString stringWithFormat:@"%@　%@",path ?: name,issue]];
                    }
                    ++processed;
                    // Only pause the whole batch on destination folder/disk errors; per-photo
                    // memory/dimension errors (ENOMEM/EFBIG) should record the failure and continue.
                    if (output.error && output.error != ENOMEM && output.error != EFBIG) break;
                    output.error = 0;
                }
            }
            const bool fatalDestError = (output.error && output.error != ENOMEM && output.error != EFBIG);
            NSDictionary* info=@{@"state":fatalDestError ? @"paused" : (processed<ids.count ? @"cancelled":@"done"),
                @"done":@(processed-failed.count),@"total":@(ids.count),@"numbered":@(numbered),
                @"failed":@(failed.count),@"remaining":@(ids.count-processed),@"folderName":folder.lastPathComponent ?: @""};
            dispatch_async(dispatch_get_main_queue(), ^{
                self->_exports.batchActive=false;
                [self.bridge callJS:@"onBatchExportProgress" withDict:info];
                if (!failed.count) return;
                if (fatalDestError) {
                    if (processed<ids.count) [failed addObjectsFromArray:[ids subarrayWithRange:NSMakeRange(processed,ids.count-processed)]];
                    [self presentInterrupted:messages remaining:ids.count-processed resume:^(NSURL* newFolder) {
                        [self startBatch:failed fallback:fallback folder:newFolder format:fmt ext:ext];
                    }];
                    return;
                }
                [self presentFailures:messages retry:^{
                    [self startBatch:failed fallback:fallback folder:folder format:fmt ext:ext];
                }];
            });
        });
    });
}

- (void)presentInterrupted:(NSArray*)messages remaining:(NSUInteger)remaining resume:(void (^)(NSURL*))resume {
    NSAlert* alert=[NSAlert new];
    alert.messageText=@"已暂停批量导出";
    alert.informativeText=[NSString stringWithFormat:@"%@\n%lu 张失败，%lu 张未处理。选择目标文件夹后只重试这些照片。已成功的文件保留在原目录。",
        messages.lastObject,(unsigned long)messages.count,(unsigned long)remaining];
    [alert addButtonWithTitle:@"选择文件夹并继续…"];
    [alert addButtonWithTitle:@"结束任务"];
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse response){
        if (response!=NSAlertFirstButtonReturn) return;
        NSOpenPanel* panel=NSOpenPanel.openPanel;
        panel.canChooseFiles=NO;
        panel.canChooseDirectories=YES;
        panel.canCreateDirectories=YES;
        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
            if (r==NSModalResponseOK) resume(panel.URL);
            else [self presentInterrupted:messages remaining:remaining resume:resume];
        }];
    }];
}

- (void)presentFailures:(NSArray*)messages retry:(dispatch_block_t)retry {
    NSAlert* alert=[NSAlert new];
    alert.messageText=[NSString stringWithFormat:@"%lu 张照片未能导出",(unsigned long)messages.count];
    alert.informativeText=@"请检查原片、目标文件夹权限和可用空间。重试只处理失败的照片。";
    NSScrollView* scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(0,0,430,160)];
    scroll.hasVerticalScroller=YES;
    NSTextView* text=[[NSTextView alloc] initWithFrame:scroll.contentView.bounds];
    text.editable=NO;
    text.verticallyResizable=YES;
    text.textContainer.widthTracksTextView=YES;
    text.string=[messages componentsJoinedByString:@"\n\n"];
    scroll.documentView=text;
    alert.accessoryView=scroll;
    [alert addButtonWithTitle:@"重试失败项"];
    [alert addButtonWithTitle:@"关闭"];
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse result){
        if (result==NSAlertFirstButtonReturn) retry();
    }];
}


@end
