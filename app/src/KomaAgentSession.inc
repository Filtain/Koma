// Included after ChromaFilmAppDelegate so headless sessions use the same
// preview state, metering, recipe routing and full export path as the editor.
#import "KomaAgent.hpp"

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
                        @"userExposureEv",@"pushStops",@"formatMm",@"enableGrain",@"jpegDisabled",
                        @"userWarmth",@"printExposureEv",@"outputMode",@"scannerHead",@"filmCode",@"filmMood"];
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
    NSAlert* alert=[NSAlert new];
    alert.messageText=@"允许 Agent 控制编辑窗口并记住授权？";
    alert.informativeText=@"本机同一账户下的程序可读取当前列表、切换照片、调色并导出，包括输入目录以外的图库照片。编辑会保存到图库。切换图库和下次启动时自动开启。再次点击此菜单即可撤销授权。";
    [alert addButtonWithTitle:@"允许并记住"];
    [alert addButtonWithTitle:@"取消"];
    if ([alert runModal]==NSAlertFirstButtonReturn) [self rememberEditorControl:YES];
}

- (NSDictionary*)agentPreview:(NSString*)path params:(NSDictionary*)params lastBase:(NSDictionary* __strong*)lastBase
                     samples:(NSArray*)samples
                      target:(NSURL*)target
                 destination:(ExportDestination*)dest jpeg:(NSData* __autoreleasing*)jpeg
                    outStats:(KomaReferenceMatch::ImageStats*)outStats {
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
    KomaReferenceMatch::ImageStats stats=KomaReferenceMatch::analyze_float_rgba(outputPixels,plane.width,plane.height,false);
    if (outStats) *outStats=stats;
    if (stats.valid) result[@"diagnostics"]=KomaReferenceMatch::diagnostics_dict(stats,hist.luma,hist.total_pixels);
    if (samples.count) result[@"samples"]=agentSamples(samples,outputPixels,plane);
    if (jpeg || target) {
        CGImageRef image=create_cgimage_from_srgb_float(outputPixels,plane.width,plane.height,false);
        if (!image) return failure(@"preview_failed",@"Cannot create preview image.");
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
    return result;
}

- (int)runAgent:(NSArray<NSString*>*)args {
    using namespace KomaAgent;
    NSArray* flags=args.count>4 ? [args subarrayWithRange:NSMakeRange(4,args.count-4)] : @[];
    bool images=[flags containsObject:@"--include-images"],editor=[flags containsObject:@"--editor"];
    if (args.count!=4u+images+editor) {
        fprintf(stderr,"Usage: Koma --mcp|--agent|--mcp-config INPUT_DIR OUTPUT_DIR [--include-images] [--editor]\n");
        return 2;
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
    if ([args[1] isEqual:@"--mcp-config"]) {
        NSData* config=agentConfig(input,output,images,editor);
        return config && fwrite(config.bytes,1,config.length,stdout)==config.length && putchar('\n')!=EOF ? 0 : 1;
    }
    [self resolvePaths];
    NSDictionary* profiles=[self agentProfiles];
    if (!profiles.count) { fprintf(stderr,"Koma recipe manifest unavailable.\n"); return 2; }
    NSArray* tools=makeTools(images,editor);
    bool mcp=[args[1] isEqual:@"--mcp"];
    __block NSDictionary* lastBase=nil;
    return serve(mcp,tools,^NSDictionary*(NSString* name, NSDictionary* args, NSData* __autoreleasing* jpeg) {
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
                @"previewEdit":@(editor),@"maxColorSamples":@(images ? maxColorSamples : 0),
                @"capabilities":@{@"diagnostics":@YES,@"referenceMatch":@YES,@"presets":@(editor),@"batchSync":@(editor)}} mutableCopy];
            NSDictionary* bundle=NSBundle.mainBundle.infoDictionary;
            info[@"appName"]=bundle[@"CFBundleDisplayName"] ?: @"Koma";
            info[@"appVersion"]=bundle[@"CFBundleShortVersionString"] ?: @"";
            info[@"build"]=bundle[@"CFBundleVersion"] ?: @"";
            if (!mcp) info[@"tools"]=tools;
            return info;
        }
        if (!KomaOutput::valid(args[@"exportOptions"]))
            return failure(@"invalid_arguments",@"Use only one sizing mode, or width and height together for a bounding box.");
        bool live=[name hasPrefix:@"koma_editor_"];
        bool analyze=[name isEqual:@"koma_analyze"];
        bool preview=[name isEqual:@"koma_preview"] || [name isEqual:@"koma_editor_preview"];
        NSDictionary* snapshot=nil;
        if (live) {
            // Samples belong to this client, not the window or the saved edit.
            NSMutableDictionary* command=[args mutableCopy];
            [command removeObjectForKey:@"samples"];
            snapshot=KomaEditor::request(name,command);
            if (![snapshot[@"ok"] boolValue] || (!preview && ![name isEqual:@"koma_editor_export"])) return snapshot;
            if (!valid_catalog_edit(snapshot[@"snapshot"]) || ![snapshot[@"path"] isKindOfClass:NSString.class])
                return failure(@"editor_error",@"Invalid render snapshot.");
        } else {
            auto src=sourceIdentity;
            if (!src.available(input)) return failure(@"input_unavailable",@"Input folder unavailable or replaced.");
            if ([name isEqual:@"koma_list_photos"]) return photos(input,[args[@"offset"] unsignedIntegerValue]);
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
        NSString* format=@{@"jpg":@"jpg",@"jpeg":@"jpg",@"png":@"png",@"tif":@"tiff16",@"tiff":@"tiff16"}[out.pathExtension.lowercaseString ?: @""];
        if (out && (!filename(out) || !format || (preview && ![format isEqual:@"jpg"])))
            return failure(@"invalid_output",preview ? @"Expected a JPEG filename." : @"Expected a JPEG, PNG or TIFF filename.");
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
        if (analyze) {
            KomaReferenceMatch::ImageStats srcStats{};
            NSDictionary* srcResp=[self agentPreview:path params:params lastBase:&lastBase samples:nil
                target:nil destination:&dest jpeg:nullptr outStats:&srcStats];
            if (![srcResp[@"ok"] boolValue]) return srcResp;
            NSMutableDictionary* outDict=[srcResp mutableCopy];
            outDict[@"input"]=file;
            NSString* refFile=args[@"reference"];
            if (refFile.length) {
                if (!photo(input,refFile))
                    return failure(@"invalid_input",@"Expected a regular reference image file directly in the input folder.");
                NSURL* refUrl=[input URLByAppendingPathComponent:refFile isDirectory:NO];
                NSData* refData=[NSData dataWithContentsOfURL:refUrl];
                KomaReferenceMatch::ImageStats refStats=KomaReferenceMatch::analyze_image_data(refData,nullptr);
                if (!refStats.valid) {
                    // Fallback through the native RAW/image preview decoder for RAW references
                    NSDictionary* refResp=[self agentPreview:refUrl.path params:@{@"renderVersion":@(CF_RENDER_VERSION),@"filmDisabled":@YES}
                        lastBase:&lastBase samples:nil target:nil destination:&dest jpeg:nullptr outStats:&refStats];
                    if (![refResp[@"ok"] boolValue] || !refStats.valid)
                        return failure(@"decode_failed",@"Cannot decode the reference image.");
                }
                outDict[@"reference"]=refFile;
                outDict[@"referenceDiagnostics"]=KomaReferenceMatch::diagnostics_dict(refStats);
                NSDictionary* matched=KomaReferenceMatch::build_agent_match(refStats,srcStats);
                if (matched) {
                    outDict[@"summary"]=matched[@"summary"];
                    outDict[@"delta"]=matched[@"delta"];
                    outDict[@"proposals"]=matched[@"proposals"];
                }
            }
            return outDict;
        }
        if (preview) {
            NSDictionary* response=[self agentPreview:path params:params lastBase:&lastBase samples:args[@"samples"]
                target:target destination:&dest jpeg:images ? jpeg : nullptr outStats:nullptr];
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
        return @{@"ok":@YES,@"output":saved.lastPathComponent,@"format":format,
            @"width":@(dest.width),@"height":@(dest.height),@"bitsPerChannel":@(dest.bitsPerChannel),
            @"colorSpace":params[@"exportOptions"][@"colorSpace"] ?: @"sRGB"};
    });
}
@end
