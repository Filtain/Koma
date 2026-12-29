#import "KomaAgentSession.hpp"
#import "KomaImageCodec.hpp"
#import "KomaPhoto.hpp"
#import "KomaReferenceMatch.hpp"
#import "KomaVisualProof.hpp"
#import "KomaAgentProtocol.hpp"
#import "KomaExport.hpp"
#import "koma_preview_color.hpp"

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
                for (int c=0;c<3;++c) ++bins[c][koma::sample_bin(p[c])];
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

@implementation ChromaFilmAppDelegate (AgentPreview)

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
    if (_render.activePreview!=entry || ![base isEqual:*lastBase]) {
        _render.gpuNegativePhotoId.clear();
        _render.gpuDarkroomPhotoId.clear();
    }
    *lastBase=base;
    _render.activePreview=entry;
    _render.prevW=entry->width;
    _render.prevH=entry->height;
    _render.isRaw=entry->isRaw;
    _render.renderVersion=render_version(params);
    _render.jpegDisabled=jpeg_disabled(params);
    _render.activeRecipeId=profile_for_edit(params);
    _render.lastDevOpt=develop_options(params,entry->meteredEv(_render.renderVersion));
    _render.lastDarkOpt=darkroom_options(params);
    _render.lastFrameOpt.corrections=params[@"corrections"];
    parse_grading_options(params[@"grading"],&_render.lastGrading);
    CFHistogramData hist{};
    KomaPhoto::Plane plane(_render.prevW,_render.prevH,params[@"corrections"]);
    std::vector<float> pixels(size_t(_render.prevW)*_render.prevH*4);
    if (![self prepareGradeInput:entry->photoId developMs:nullptr darkMs:nullptr] ||
        render_grade_to_srgb(_render.engine,_render.renderVersion,&_render.lastGrading,pixels.data(),&hist,nullptr) || !entry->matches(path))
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
    if (_render.renderVersion>=8 && stats.valid) {
        std::vector<float> wideP3(size_t(_render.prevW)*_render.prevH*4);
        int useGraded = _render.lastGrading.enabled ? 1 : 0;
        if (cf_engine_output_transform_hist(_render.engine, useGraded, CF_COLOR_SPACE_EXTENDED_LINEAR_P3,
                                            CF_SOFT_PROOF_NONE, wideP3.data(), nullptr, nullptr)==0) {
            if (!plane.identity()) {
                std::unique_ptr<float,decltype(&free)> wideProj(KomaPhoto::project_extended(wideP3.data(), plane), &free);
                if (wideProj) {
                    KomaReferenceMatch::enrich_wide_gamut_from_ext_p3(wideProj.get(), plane.width, plane.height, stats);
                } else {
                    KomaReferenceMatch::enrich_wide_gamut_from_ext_p3(wideP3.data(), _render.prevW, _render.prevH, stats);
                }
            } else {
                KomaReferenceMatch::enrich_wide_gamut_from_ext_p3(wideP3.data(), _render.prevW, _render.prevH, stats);
            }
        }
    }
    if (outStats) *outStats=stats;
    if (stats.valid) result[@"diagnostics"]=KomaReferenceMatch::diagnostics_dict(stats,hist.luma,hist.total_pixels);
    if (samples.count) result[@"samples"]=agentSamples(samples,outputPixels,plane);

    NSString* visualMode=[visualOpts[@"visualMode"] isKindOfClass:NSString.class] ? visualOpts[@"visualMode"] : @"current";
    BOOL includeDelta=[visualOpts[@"includeDelta"] boolValue] || [visualMode isEqual:@"compare"];
    NSData* originalJpeg = includeDelta ? entry->analysisJpeg(_render.renderVersion) : nil;
    if (includeDelta && stats.valid && originalJpeg.length) {
        KomaReferenceMatch::ImageStats origStats=KomaReferenceMatch::analyze_image_data(originalJpeg,nullptr);
        if (origStats.valid) result[@"deltaFromOriginal"]=KomaReferenceMatch::delta_dict(stats,origStats);
    }

    size_t proofW=plane.width, proofH=plane.height;
    // Track B: Real-time visual proof rendering (current / compare / crop / scopes)
    if (jpeg || target) {
        CGImageRef baseImg=create_cgimage_from_srgb_float(outputPixels,plane.width,plane.height,false);
        if (!baseImg) return failure(@"preview_failed",@"Cannot create preview image.");
        size_t reqMaxEdge=[visualOpts[@"maxEdge"] unsignedIntegerValue];
        CGImageRef image=nil;
        if ([visualMode isEqual:@"compare"] && originalJpeg.length) {
            CGImageRef origCg=nullptr;
            if (!plane.identity() && !entry->linearRgba.empty()) {
                // Project original linear preview through the exact same crop/rotation plane so L/R align 1:1
                // Match k_original's RAW metering gain & soft highlight shoulder identically to the main viewport.
                std::vector<float> origSrgb(size_t(_render.prevW)*_render.prevH*4);
                const koma::OriginalPreview preview(_render.isRaw, entry->meteredEv(_render.renderVersion), _render.renderVersion);
                auto toSrgb = [&preview](float v) {
                    return koma::oetf_channel(koma::ColorSpace::SRGB, preview.srgb_linear(v));
                };
                const size_t nPix = size_t(_render.prevW) * _render.prevH;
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
                CGImageSourceRef osrc=CGImageSourceCreateWithData((__bridge CFDataRef)originalJpeg,nullptr);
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

@end
