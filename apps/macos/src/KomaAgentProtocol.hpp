#pragma once
#import <Foundation/Foundation.h>
#include <cmath>
#include <cstdio>
#include <string>

// One process per client. No listening socket, global session or UI messages.
namespace KomaAgent {
static NSDictionary* failure(NSString* code, NSString* message) {
    return @{@"ok":@NO, @"error":@{@"code":code, @"message":message}};
}

static bool number(id value) {
    return [value isKindOfClass:NSNumber.class] &&
        CFGetTypeID((__bridge CFTypeRef)value)!=CFBooleanGetTypeID() && std::isfinite([value doubleValue]);
}

using Handler = NSDictionary* (^)(NSString*, NSDictionary*, NSData* __autoreleasing*);

static NSDictionary* invoke(NSDictionary* call, NSArray* tools, Handler handler, bool mcp) {
    NSString* name=call[@"name"];
    NSDictionary* args=call[@"arguments"] ?: @{};
    if (![name isKindOfClass:NSString.class] || ![[tools valueForKey:@"name"] containsObject:name] ||
        ![args isKindOfClass:NSDictionary.class])
        return failure(@"invalid_call", @"Expected a known tool name and an arguments object.");
    for (NSString* field in call)
        if (![field isEqual:@"name"] && ![field isEqual:@"arguments"] && !(mcp && [field isEqual:@"_meta"]))
            return failure(@"invalid_call",@"Place all tool parameters inside arguments.");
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

enum class Phase { New, Initializing, Ready };

static NSDictionary* route(id request, bool mcp, Phase& phase, NSArray* tools, Handler handler) {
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
    NSDictionary* params=request[@"params"] ?: @{};
    if (![params isKindOfClass:NSDictionary.class]) return rpcError(key,-32602,@"Invalid params");
    NSDictionary* result=nil;
    if ([method isEqual:@"ping"]) result=@{};
    else if ([method isEqual:@"initialize"] && phase==Phase::New) {
        NSArray* versions=@[@"2025-11-25",@"2025-06-18",@"2025-03-26",@"2024-11-05"];
        NSString* version=params[@"protocolVersion"];
        if (![version isKindOfClass:NSString.class]) return rpcError(key,-32602,@"Missing protocolVersion");
        phase=Phase::Initializing;
        result=@{@"protocolVersion":[versions containsObject:version] ? version : versions.firstObject,
                 @"instructions":@"You are a proactive master physical darkroom printer and colorist driving Koma (v8 Rec.2020 optical film darkroom). ALWAYS use Dual-Track Inspection (Track A Quantitative Telemetry + Track B Real-Time Visual Proof) simultaneously for every diagnosis and verification step: (1) Dual-Track Diagnosis First: read koma_editor_state (and koma_editor_exif for camera/lens optics) and inspect BOTH Track A data (diagnostics: toneCurve p00-p100, rgbCurves R/G/B, rgbHistogram16, gamut outOfSrgbPct/outOfP3Pct/channelClipPct/hueSectors, OkLab shadow/midtone/highlight casts, skin luminance, sharpnessScore/focusVerdict, anomalies, deltaFromOriginal) AND Track B live visuals (real rendered frame, visualMode='compare' Before|After side-by-side, visualMode='crop' 1:1 ROI for grain/focus/skin, visualMode='scopes' image+live curve/parade HUD) via koma_editor_preview or koma_analyze. Cross-check what you SEE in the live image against the curve, gamut, and clipping numbers to catch subtle perceptual or channel-clipping errors. For reference matching, call koma_analyze(input, reference) to inspect side-by-side TARGET|REFERENCE visuals + quantitative deltas + 3 closed-loop proposals across all 35 stocks. (2) Proactive Closed-Loop Auto-Grading & Burst Clustering: use koma_auto_grade / koma_editor_auto_grade to automatically converge a clean tonal/color baseline in up to 3 GPU render-verify rounds toward a target intent (natural, editorial_film, airy_jp, cinematic_night, vivid_slide, silver_bw) before fine artistic polish; use koma_cluster / koma_editor_cluster (on-device Apple Vision feature prints) to group burst sequences into stacks and pick + auto-rate the sharpest, best-exposed hero frame per stack. (3) Respect physical layer order: Stage 0 geometry/optics/repairs (corrections, lensVignette); Stage 1 physical film stock & output medium (recipeId, outputMode 0=scanner or 1/2/3=Endura RA-4 paper, rawTemp/rawTint/rawHighlightMode, grainAmount/halationAmount 0..2, userExposureEv, userWarmth, pushStops, formatMm) — let emulsion carry 70% of the look; Stage 2 restrained global grading; Stage 3 local AI masks (Vision subject kind=5, Core ML sky kind=6). (4) Full darkroom workflow tools: trial non-destructively with koma_editor_preview, commit ONCE with koma_editor_apply, explore multiple looks non-destructively via koma_editor_variant (with live A/B split compare), cull & rank shoots via koma_cull / koma_editor_cull, manage ratings/color tags/favorites/albums via koma_editor_meta, harmonize shoots via koma_editor_sync, and deliver single or batch full-resolution exports (JPG/PNG/10-bit HEIC/16-bit TIFF with EXIF and optional ISO/Apple HDR Gain Map via exportOptions.hdrGainMap) via koma_editor_export / koma_editor_batch_export.",
                 @"capabilities":@{@"tools":@{}}, @"serverInfo":@{@"name":@"koma",@"version":[NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ?: @"1.0.0"}};
    } else if (phase!=Phase::Ready) return rpcError(key,-32002,@"Initialize Koma first");
    else if ([method isEqual:@"tools/list"]) result=@{@"tools":tools};
    else if ([method isEqual:@"tools/call"]) {
        result=invoke(params,tools,handler,true);
        if (result[@"error"]) return rpcError(key,-32602,result[@"error"][@"message"]);
    } else return rpcError(key,-32601,@"Unknown method");
    return @{@"jsonrpc":@"2.0", @"id":key, @"result":result};
}

static int serve(bool mcp, NSArray* tools, Handler handler) {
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
        NSDictionary* reply=route(request,mcp,phase,tools,handler);
        if (!reply) continue;
        if (!mcp && ![reply[@"ok"] boolValue]) failed=true;
        NSData* data=[NSJSONSerialization dataWithJSONObject:reply options:NSJSONWritingWithoutEscapingSlashes error:nil];
        if (!data || fwrite(data.bytes,1,data.length,stdout)!=data.length || putchar('\n')==EOF || fflush(stdout)) return 1;
    }
    return failed || ferror(stdin) ? 1 : 0;
}
} // namespace KomaAgent
