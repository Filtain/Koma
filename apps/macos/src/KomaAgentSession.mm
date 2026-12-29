#import "KomaAgentSession.hpp"
#import "KomaImageCodec.hpp"
#import "KomaAgent.hpp"
#import "KomaExport.hpp"
#import "KomaOutput.hpp"
#import "KomaPhoto.hpp"
#import "KomaAgentConfig.hpp"
#import "KomaAgentHttp.hpp"
#import "KomaCatalog.hpp"
#import "KomaEditorIPC.hpp"
#import "KomaBurstCluster.hpp"
#import "KomaLutExport.hpp"
#import "KomaReferenceMatch.hpp"
#import "KomaVisualProof.hpp"

@implementation ChromaFilmAppDelegate (Agent)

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
                    if (!self->_render.engine) {
                        char err[512]{};
                        [self initializeEngine:err capacity:sizeof(err)];
                    }
                    if (self->_render.engine) {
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
                if (!self->_render.engine) {
                    char err[512]{};
                    [self initializeEngine:err capacity:sizeof(err)];
                    if (!self->_render.engine) return failure(@"engine_unavailable",@(err));
                }
                NSString* fmt=cfg[@"format"] ?: @"jpg";
                NSString* ext=@{@"jpg":@"jpg",@"png":@"png",@"tiff16":@"tif",@"heic":@"heic"}[fmt] ?: @"jpg";
                NSString* prefix=cfg[@"prefix"] ?: @"";
                NSString* suffix=cfg[@"suffix"] ?: @"";
                NSDictionary* expOpts=cfg[@"exportOptions"] ?: @{};
                NSMutableArray* exported=[NSMutableArray array];
                NSMutableArray* failed=[NSMutableArray array];
                self->_render.activePreview.reset();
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
                        if (entry && entry->analysisJpeg().length)
                            st=KomaReferenceMatch::analyze_image_data(entry->analysisJpeg(),nullptr);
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
                        return entry ? entry->analysisJpeg() : nil;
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
            if (!self->_render.engine) {
                char err[512]{};
                [self initializeEngine:err capacity:sizeof(err)];
                if (!self->_render.engine) return failure(@"engine_unavailable",@(err));
            }
            int lutSize=args[@"size"] ? [args[@"size"] intValue] : 33;
            NSString* csName=args[@"colorSpace"] ?: @"sRGB";
            NSString* title=args[@"title"] ?: lutParams[@"filmCode"] ?: lutParams[@"recipeId"] ?: @"Koma Look";
            NSString* bakeErr=nil;
            NSData* cube=KomaLutExport::bake_cube_lut(self->_render.engine,self->_render.loadedRecipeId,lutParams,lutSize,csName,title,&bakeErr);
            // Baking a 33x1089 / 65x4225 lattice overwrites internal GPU textures; invalidate cached photo state.
            self->_render.gpuNegativePhotoId.clear();
            self->_render.gpuDarkroomPhotoId.clear();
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
                return entry ? entry->analysisJpeg() : nil;
            },self.resourceRoot,&reason);
            if (!ready) return failure(@"mask_failed",reason);
            NSMutableDictionary* grade=[edit[@"grading"] mutableCopy];
            grade[@"masks"]=ready;
            params[@"grading"]=grade;
        }
        if (args[@"exportOptions"]) params[@"exportOptions"]=args[@"exportOptions"];
        if (!self->_render.engine) {
            char err[512]{};
            [self initializeEngine:err capacity:sizeof(err)];
            if (!self->_render.engine) return failure(@"engine_unavailable",@(err));
        }
        if (self->_render.pressure.load() & DISPATCH_MEMORYPRESSURE_CRITICAL)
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
                NSDictionary* matched = self->_render.activePreview
                    ? [self runClosedLoopReferenceMatch:refStats srcStats:srcStats
                                                  entry:*self->_render.activePreview thumbDataUrl:nil forAgent:YES]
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
        self->_render.activePreview.reset();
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
