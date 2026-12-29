#import "KomaAgentProtocol.hpp"
#import <Foundation/Foundation.h>
#include <cmath>
#include <cstdio>
#include <string>

// One process per client (stdio) or loopback-only local Streamable HTTP daemon.
namespace KomaAgent {
NSDictionary* failure(NSString* code, NSString* message) {
    return @{@"ok":@NO, @"error":@{@"code":code, @"message":message}};
}

bool number(id value) {
    return [value isKindOfClass:NSNumber.class] &&
        CFGetTypeID((__bridge CFTypeRef)value)!=CFBooleanGetTypeID() && std::isfinite([value doubleValue]);
}


static NSArray* makePrompts(bool editor) {
    NSMutableArray* list = [NSMutableArray arrayWithArray:@[
        @{
            @"name": @"darkroom_grade",
            @"title": @"物理暗房五步精修 / 5-Stage Film Darkroom Grade",
            @"description": @"Diagnose with Dual-Track telemetry + live preview, choose physical film stock & RA-4 medium, balance tones/color, sculpt lighting, and verify before committing.",
            @"arguments": @[
                @{@"name": @"style", @"description": @"Optional target look or mood (e.g. Portra 400 airy portrait, CineStill 800T night, Tri-X B&W).", @"required": @NO},
                @{@"name": @"input", @"description": @"Optional input filename when working in headless folder mode.", @"required": @NO}
            ]
        },
        @{
            @"name": @"reference_match",
            @"title": @"参考图 35 卷闭环仿色 / 35-Stock Closed-Loop Reference Match",
            @"description": @"Match a target photo to a reference image using Koma's closed-loop 35-stock physical film analyzer and verify with side-by-side visual proofs.",
            @"arguments": @[
                @{@"name": @"reference", @"description": @"Reference image filename inside the configured input folder.", @"required": @YES},
                @{@"name": @"input", @"description": @"Target image filename (required in headless mode; omit to match active editor photo).", @"required": @NO}
            ]
        },
        @{
            @"name": @"export_lut_and_hdr",
            @"title": @"3D LUT 烘焙与广色域 HDR 交付 / Bake 3D .cube LUT or Display P3 HDR",
            @"description": @"Bake the current physical darkroom look into a 33^3/65^3 Adobe .cube LUT or deliver a 10-bit Display P3 HEIC / 16-bit TIFF with optional HDR Gain Map.",
            @"arguments": @[
                @{@"name": @"mode", @"description": @"Delivery mode: 'lut' (Adobe .cube) or 'hdr' (Display P3 HEIC/JPEG with HDR Gain Map).", @"required": @NO}
            ]
        }
    ]];
    if (editor) {
        [list addObjectsFromArray:@[
            @{
                @"name": @"cull_and_pick",
                @"title": @"连拍聚类与智能挑片 / Burst Clustering & AI Culling",
                @"description": @"Group near-duplicate burst sequences offline with Apple Vision feature prints, pick the sharpest hero frames, and optionally apply star ratings.",
                @"arguments": @[
                    @{@"name": @"apply_ratings", @"description": @"Set 'true' to auto-rate best picks in the Koma catalog.", @"required": @NO}
                ]
            },
            @{
                @"name": @"batch_harmonize",
                @"title": @"同场批量统一色调与导出 / Harmonize Shoot & Batch Deliver",
                @"description": @"Sync the active hero photo's physical film & grading recipe across a shoot (preserving each photo's crop/repairs/rawGray) and batch export.",
                @"arguments": @[
                    @{@"name": @"format", @"description": @"Output format: jpg, png, heic, or tiff16 (default heic).", @"required": @NO},
                    @{@"name": @"color_space", @"description": @"Target color space: sRGB, displayP3, adobeRGB, proPhotoRGB or rec2020 (default displayP3).", @"required": @NO}
                ]
            }
        ]];
    }
    return list;
}

static NSDictionary* buildPromptResponse(NSString* name, NSDictionary* args, bool editor) {
    if (![name isKindOfClass:NSString.class]) return nil;
    NSString* style = [args[@"style"] isKindOfClass:NSString.class] ? args[@"style"] : @"natural film look";
    NSString* input = [args[@"input"] isKindOfClass:NSString.class] ? args[@"input"] : @"";
    NSString* ref = [args[@"reference"] isKindOfClass:NSString.class] ? args[@"reference"] : @"";
    NSString* mode = [args[@"mode"] isKindOfClass:NSString.class] ? args[@"mode"] : @"hdr";
    NSString* fmt = [args[@"format"] isKindOfClass:NSString.class] ? args[@"format"] : @"heic";
    NSString* cs = [args[@"color_space"] isKindOfClass:NSString.class] ? args[@"color_space"] : @"displayP3";
    NSString* applyRatings = [args[@"apply_ratings"] isKindOfClass:NSString.class] ? args[@"apply_ratings"] : @"false";

    NSString* desc = nil;
    NSString* text = nil;
    if ([name isEqual:@"darkroom_grade"]) {
        desc = @"User-driven 5-stage physical film darkroom grading with strict style fidelity";
        text = editor
            ? [NSString stringWithFormat:
                @"Grade the active photo in Koma faithfully to the user's requested style \"%@\" (put user choice first — advise and preview before committing):\n"
                @"1. Decompose the target style \"%@\" into physical darkroom dimensions (film stock/emulsion, scanner vs RA-4 paper, contrast & highlight roll-off, color palette, restrained grain/halation) and diagnose the photo via koma_editor_state + koma_editor_preview(visualMode='current', includeDelta=true, maxEdge=1024).\n"
                @"2. Choose the authentic physical film stock (recipeId) + outputMode (0=scanner, 1/2/3=RA-4 paper) to carry ~70%% of the requested look. Do NOT run koma_editor_auto_grade or add unrequested AI masks unless the user asked you to explore/experiment.\n"
                @"3. Apply restrained global grading strictly serving the user's brief (keep highlightClipPct < 0.5%% and natural skin/foliage); add local masks only when explicitly needed for the user's goal.\n"
                @"4. Present a non-destructive live proposal in Koma's native AI Proposal Review Bar via koma_editor_apply(revision=..., edit=..., mode='propose', proposalTitle=..., proposalSummary=...) — this opens live A/B split compare so the user can click Accept, Save as Copy, or Reject directly in Koma. Only use mode='commit' when the user explicitly asked for direct one-shot apply.", style, style]
            : [NSString stringWithFormat:
                @"Grade %@ in Koma faithfully to the user's requested style \"%@\":\n"
                @"1. Decompose \"%@\" into physical film stock, output medium, tonal curve, and color palette; call koma_list_photos (if needed) and koma_analyze(input=..., visualMode='current', maxEdge=1024).\n"
                @"2. Craft a restrained darkroom recipe honoring the user's brief (only call koma_auto_grade if the user asked for AI suggestions/auto-baseline), then verify via koma_preview(visualMode='compare', maxEdge=1024).\n"
                @"3. Deliver with koma_export once verified and approved.",
                input.length ? input : @"the target photo", style, style];
    } else if ([name isEqual:@"reference_match"]) {
        if (!ref.length) return failure(@"invalid_arguments", @"arguments.reference is required for reference_match.");
        desc = @"35-stock closed-loop reference photo color matching";
        text = [NSString stringWithFormat:
            @"Match %@ to reference photo \"%@\":\n"
            @"1. Call koma_analyze(input=%@, reference=\"%@\", maxEdge=1024) to inspect the side-by-side TARGET|REFERENCE visual proof, OkLab zone deltas, and 3 closed-loop 35-stock proposals.\n"
            @"2. Trial the top proposal via %@(visualMode='compare', maxEdge=1024), refine exposure/WB/zone wheels if needed, and verify skin & gamut clipping.\n"
            @"3. %@.",
            input.length ? input : @"the target photo", ref,
            input.length ? [NSString stringWithFormat:@"\"%@\"", input] : @"<target filename>", ref,
            editor ? @"koma_editor_preview" : @"koma_preview",
            editor ? @"Commit with koma_editor_apply once verified" : @"Export with koma_export once verified"];
    } else if ([name isEqual:@"export_lut_and_hdr"]) {
        desc = @"Deliver a 3D .cube LUT or wide-gamut Display P3 HDR master";
        text = [mode isEqualToString:@"lut"]
            ? [NSString stringWithFormat:
                @"Bake the current Koma physical darkroom look into a 33^3 Adobe .cube LUT:\n"
                @"1. Inspect current edit via %@.\n"
                @"2. Call %@(size=33, colorSpace='displayP3', output='koma_look.cube') and report output filename and gamut.",
                editor ? @"koma_editor_state" : @"koma_describe",
                editor ? @"koma_editor_export_lut" : @"koma_export_lut"]
            : [NSString stringWithFormat:
                @"Deliver a 10-bit Display P3 HEIC with ISO/Apple HDR Gain Map:\n"
                @"1. Verify final tones/clipping via %@(visualMode='current', maxEdge=1024).\n"
                @"2. Export with %@(output='final_hdr.heic', exportOptions={colorSpace:'displayP3', hdrGainMap:true, keepMetadata:true, stripGPS:true}).",
                editor ? @"koma_editor_preview" : @"koma_preview",
                editor ? @"koma_editor_export" : @"koma_export"];
    } else if (editor && [name isEqual:@"cull_and_pick"]) {
        desc = @"Offline Apple Vision burst clustering and technical quality culling";
        text = [NSString stringWithFormat:
            @"Cull and pick the best frames in the current Koma catalog:\n"
            @"1. Read koma_editor_state and list photos via koma_editor_photos.\n"
            @"2. Run koma_editor_cluster(photoIds=[...], applyBestPickRatings=%@) to group burst stacks and pick the sharpest hero per stack.\n"
            @"3. Optionally run koma_editor_cull for full sharpness/exposure/clipping scores and summarize top picks.", applyRatings];
    } else if (editor && [name isEqual:@"batch_harmonize"]) {
        desc = @"Harmonize an entire shoot from the hero photo and batch export";
        text = [NSString stringWithFormat:
            @"Harmonize the current Koma shoot and batch deliver (%@ / %@):\n"
            @"1. Read koma_editor_state and koma_editor_photos to identify the hero photo and target shoot IDs.\n"
            @"2. Call koma_editor_sync(photoIds=[...], includeFilm=true, includeGrading=true, includeMasks=false) so each target keeps its own crop/repairs/rawGray.\n"
            @"3. Call koma_editor_batch_export(photoIds=[...], format='%@', exportOptions={colorSpace:'%@'}) and summarize exported files.",
            fmt, cs, fmt, cs];
    } else {
        return nil;
    }
    return @{
        @"description": desc,
        @"messages": @[
            @{@"role": @"user", @"content": @{@"type": @"text", @"text": text}}
        ]
    };
}

static id stripNullValues(id value) {
    if ([value isKindOfClass:NSDictionary.class]) {
        NSMutableDictionary* out = [NSMutableDictionary dictionaryWithCapacity:[value count]];
        for (id k in (NSDictionary*)value) {
            id v = ((NSDictionary*)value)[k];
            if (!v || v == NSNull.null) continue;
            out[k] = stripNullValues(v);
        }
        return out;
    }
    if ([value isKindOfClass:NSArray.class]) {
        NSMutableArray* out = [NSMutableArray arrayWithCapacity:[value count]];
        for (id item in (NSArray*)value) {
            [out addObject:stripNullValues(item)];
        }
        return out;
    }
    return value;
}

static NSDictionary* invoke(NSDictionary* call, NSArray* tools, Handler handler, bool mcp) {
    NSString* name=call[@"name"];
    id rawArgs = call[@"arguments"];
    NSDictionary* args = (!rawArgs || (mcp && rawArgs == NSNull.null)) ? @{} : rawArgs;
    if (![name isKindOfClass:NSString.class] || ![[tools valueForKey:@"name"] containsObject:name] ||
        ![args isKindOfClass:NSDictionary.class])
        return failure(@"invalid_call", @"Expected a known tool name and an arguments object.");
    for (NSString* field in call)
        if (![field isEqual:@"name"] && ![field isEqual:@"arguments"] && !(mcp && [field isEqual:@"_meta"]))
            return failure(@"invalid_call",@"Place all tool parameters inside arguments.");
    if (mcp) args = stripNullValues(args);
    NSData* image=nil;
    NSDictionary* result=handler(name,args,&image);
    if (![result[@"ok"] boolValue]) image=nil;
    if (!mcp) {
        if (!image) return result;
        NSMutableDictionary* response=[result mutableCopy];
        response[@"jpegBase64"]=[image base64EncodedStringWithOptions:0];
        return response;
    }
    NSData* data=[NSJSONSerialization dataWithJSONObject:result options:0 error:nil];
    NSMutableArray* content=[NSMutableArray arrayWithObject:@{@"type":@"text",
        @"text":[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]}];
    if (image) [content addObject:@{@"type":@"image", @"mimeType":@"image/jpeg",
                                    @"data":[image base64EncodedStringWithOptions:0]}];
    return @{@"content":content, @"isError":@(![result[@"ok"] boolValue])};
}

static NSDictionary* rpcError(id key, int code, NSString* message) {
    return @{@"jsonrpc":@"2.0", @"id":key ?: NSNull.null, @"error":@{@"code":@(code), @"message":message}};
}


NSDictionary* route(id request, bool mcp, Phase& phase, NSArray* tools, Handler handler, bool editor, bool images) {
    if (!request) return mcp ? rpcError(nil,-32700,@"Invalid JSON or line over 1 MiB")
                             : failure(@"invalid_json",@"Invalid JSON or line over 1 MiB");
    if (![request isKindOfClass:NSDictionary.class])
        return mcp ? rpcError(nil,-32600,@"Expected object") : failure(@"invalid_call",@"Expected object");
    if (!mcp) return invoke(request,tools,handler,false);

    id key=request[@"id"];
    NSString* method=request[@"method"];
    if (![request[@"jsonrpc"] isEqual:@"2.0"] || ![method isKindOfClass:NSString.class] ||
        (key && ![key isKindOfClass:NSString.class] && !number(key)))
        return rpcError(nil,-32600,@"Invalid request");
    if (!key) {
        if ([method isEqual:@"notifications/initialized"] && phase==Phase::Initializing) phase=Phase::Ready;
        return nil;
    }
    id rawParams = request[@"params"];
    NSDictionary* params = (!rawParams || rawParams == NSNull.null) ? @{} : rawParams;
    if (![params isKindOfClass:NSDictionary.class]) return rpcError(key,-32602,@"Invalid params");
    NSDictionary* result=nil;
    if ([method isEqual:@"ping"]) result=@{};
    else if ([method isEqual:@"initialize"] && phase==Phase::New) {
        NSArray* versions=@[@"2025-11-25",@"2025-06-18",@"2025-03-26",@"2024-11-05"];
        NSString* version=params[@"protocolVersion"];
        if (![version isKindOfClass:NSString.class]) return rpcError(key,-32602,@"Missing protocolVersion");
        phase=Phase::Initializing;
        NSString* instructions = images
            ? @"You are a disciplined physical darkroom technician and advisor driving Koma (Rec.2020 optical film darkroom) in Full Dual-Track Vision Mode (Track A Quantitative Telemetry + Track B Real-Time Visual Proof — RECOMMENDED for vision-capable models). CORE PRINCIPLE — USER CHOICE FIRST: Keep creative authority with the user at all times. Your role is to advise, decompose the user's requested style accurately, and execute faithful non-destructive darkroom grading — NEVER impose unsolicited stylistic twists, heavy auto-grades, or unrequested AI masks. (1) Two Operating Lanes: When the user specifies a target style, mood, film stock, or reference photo, thoroughly decompose that exact style (film emulsion, scanner vs RA-4 paper, contrast & highlight roll-off, palette, restrained grain/halation) and grade strictly to that brief; ONLY invoke koma_auto_grade or generate exploratory variations/virtual copies when the user explicitly asks you to suggest ideas, experiment, or auto-correct. (2) Dual-Track Inspection: read koma_editor_state (and koma_editor_exif if available) and inspect BOTH Track A data (diagnostics: toneCurve p00-p100, rgbCurves, rgbHistogram16, Display P3/Rec.2020 gamut, OkLab casts, skin luma, sharpness, anomalies, deltaFromOriginal) AND Track B live visuals (current, visualMode='compare' Before|After, visualMode='crop' 1:1 ROI, visualMode='scopes' HUD) via koma_editor_preview or koma_analyze (pass maxEdge=1024 to conserve bandwidth). For reference matching, call koma_analyze(input, reference) to inspect side-by-side TARGET|REFERENCE visuals + quantitative deltas + 3 closed-loop proposals across 35 stocks. (3) Respect physical layer order: Stage 0 geometry/optics/repairs (corrections, lensVignette); Stage 1 film stock & medium (recipeId, outputMode 0=scanner or 1/2/3=RA-4 paper, grainAmount/halationAmount, userExposureEv, userWarmth, pushStops, formatMm) — let emulsion carry ~70% of the look; Stage 2 restrained global grading; Stage 3 local masks (Vision subject kind=5, Core ML sky kind=6) ONLY when requested or clearly required by the user's brief. (4) Native UI Proposal Loop (Advise & Preview Before Commit): in live window mode, prefer koma_editor_apply(..., mode='propose', proposalTitle='...', proposalSummary='...') (or koma_editor_auto_grade(..., propose=true)) so Koma opens its native AI Proposal Review Bar with live Before|After split compare and lets the user click Accept, Save as Copy, or Reject directly in the app; check koma_editor_state.pendingProposal / lastProposalDecision to see the user's decision, and only use mode='commit' when the user explicitly requested direct one-shot apply. IMPORTANT: headless koma_export is stateless — ALWAYS pass the complete 'edit' object from koma_auto_grade or koma_preview, otherwise Koma exports an ungraded original."
            : @"You are a disciplined physical darkroom technician and advisor driving Koma (Rec.2020 optical film darkroom) in Data-Only Fallback Mode (inline visual proofs are DISABLED — for text-only models without vision). CORE PRINCIPLE — USER CHOICE FIRST: Keep creative authority with the user; faithfully decompose the user's requested style without unsolicited AI flair, and only invoke koma_auto_grade when the user asks for AI suggestions/auto-baseline. IMPORTANT LIMITATION: Because you cannot visually see the photograph's subject, composition, skin appearance, or subtle aesthetic balance, you can ONLY analyze Track A quantitative telemetry (toneCurve p00-p100, rgbCurves, rgbHistogram16, Display P3/Rec.2020 gamut, OkLab casts, skin luma, sharpness, anomalies, deltaFromOriginal). Results may not match a vision-capable model; transparently inform the user that connecting a multimodal vision model with --include-images enables Koma's full visual + data Dual-Track workflow for much better results. Within Data-Only mode: keep manual slider adjustments conservative (e.g. highlightClipPct < 0.5%), use koma_analyze(input, reference) for reference matching, optionally save local preview JPEGs via output='preview.jpg' so the user can visually verify before final export, and ALWAYS pass the complete 'edit' object into stateless koma_export (never omit 'edit' or Koma will export an ungraded original).";
        result=@{@"protocolVersion":[versions containsObject:version] ? version : versions.firstObject,
                 @"instructions":instructions,
                 @"capabilities":@{@"tools":@{}, @"prompts":@{}},
                 @"serverInfo":@{@"name":@"koma",@"version":[NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ?: @"1.0.0"}};
    } else if (phase==Phase::New) return rpcError(key,-32002,@"Initialize Koma first");
    else if ([method isEqual:@"tools/list"]) result=@{@"tools":tools};
    else if ([method isEqual:@"prompts/list"]) result=@{@"prompts":makePrompts(editor)};
    else if ([method isEqual:@"prompts/get"]) {
        NSString* pname = params[@"name"];
        NSDictionary* pargs = [params[@"arguments"] isKindOfClass:NSDictionary.class] ? params[@"arguments"] : @{};
        NSDictionary* pr = buildPromptResponse(pname, pargs, editor);
        if (!pr) return rpcError(key, -32602, @"Unknown prompt name.");
        if (pr[@"error"]) return rpcError(key, -32602, pr[@"error"][@"message"]);
        result = pr;
    } else if ([method isEqual:@"resources/list"]) result=@{@"resources":@[]};
    else if ([method isEqual:@"resources/templates/list"]) result=@{@"resourceTemplates":@[]};
    else if ([method isEqual:@"tools/call"]) {
        result=invoke(params,tools,handler,true);
        if (result[@"error"]) return rpcError(key,-32602,result[@"error"][@"message"]);
    } else return rpcError(key,-32601,@"Unknown method");
    return @{@"jsonrpc":@"2.0", @"id":key, @"result":result};
}

int serve(bool mcp, NSArray* tools, Handler handler, bool editor, bool images) {
    Phase phase=Phase::New;
    bool failed=false;
    for (;;) @autoreleasepool {
        // Drain an oversized line without growing the buffer or executing its tail.
        std::string line;
        int ch;
        while ((ch=fgetc(stdin))!=EOF && ch!='\n') {
            if (line.size()<=1048576) line.push_back(char(ch));
        }
        if (line.empty() && ch==EOF) break;
        NSData* raw=[NSData dataWithBytes:line.data() length:line.size()];
        id request=line.size()<=1048576 ? [NSJSONSerialization JSONObjectWithData:raw
            options:NSJSONReadingFragmentsAllowed error:nil] : nil;
        NSDictionary* reply=route(request,mcp,phase,tools,handler,editor,images);
        if (!reply) continue;
        if (!mcp && ![reply[@"ok"] boolValue]) failed=true;
        NSData* data=[NSJSONSerialization dataWithJSONObject:reply options:NSJSONWritingWithoutEscapingSlashes error:nil];
        if (!data || fwrite(data.bytes,1,data.length,stdout)!=data.length || putchar('\n')==EOF || fflush(stdout)) return 1;
    }
    return failed || ferror(stdin) ? 1 : 0;
}
} // namespace KomaAgent
