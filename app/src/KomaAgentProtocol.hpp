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
                 @"instructions":@"You are a master physical darkroom printer and colorist driving Koma (v8 Rec.2020 optical film darkroom). Follow a systematic workflow: (1) Diagnose first: read koma_editor_state and inspect quantitative scopes (diagnostics: tones p02-p98, OkLab shadow/midtone/highlight casts, skin luminance, histogram16, clipping) via koma_editor_preview or koma_analyze before editing. For reference matching, call koma_analyze with reference to get quantitative deltas and 3 editable starting proposals. (2) Respect physical layer order and avoid double-stacking conflicting sliders: Stage 0 geometry/repairs (corrections); Stage 1 physical film stock & output medium (recipeId, outputMode 0=scanner or 1/2/3=Endura RA-4 paper, userExposureEv, userWarmth dichroic head, pushStops, formatMm) — let the film emulsion carry 70% of the look; Stage 2 restrained global grading (exposureEv, highlights/shadows, contrast, temp/tint, curves, 8-color OkLCH HSL, 3-way wheels, optical mist/flash); Stage 3 local sculpting (koma_editor_mask: Vision subject kind=5, Core ML sky kind=6, radial/linear/luma/color) keeping portrait skin luminance ~0.52-0.68. (3) Trial non-destructively with koma_editor_preview (passing edit and optional samples), verify diagnostics & clipping, then commit ONCE with koma_editor_apply at the same revision. Use koma_editor_view(compare=true) for user inspection, koma_editor_presets to save/apply reusable looks, koma_editor_sync to harmonize a batch of shoot photos while preserving each photo's crop/repairs/RAW gray card, and omit sizing in export for full resolution.",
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
