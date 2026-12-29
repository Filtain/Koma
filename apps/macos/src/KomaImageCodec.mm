#import "KomaImageCodec.hpp"
#import "KomaPhoto.hpp"
#import "KomaOutput.hpp"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "koma_preview_color.hpp"
#include <mutex>

NSDictionary* histogram_to_dict(const CFHistogramData& h) {
    // Normalize using 99.2th percentile interior peak (ignore extreme bin 0/255 spikes so midtones stay legible!)
    uint32_t peak = 1;
    for (int i = 2; i < 254; ++i) {
        peak = std::max(peak, std::max(std::max(h.r[i], h.g[i]), std::max(h.b[i], h.luma[i])));
    }
    if (peak < 8) {
        for (int i = 0; i < 256; ++i) {
            peak = std::max(peak, std::max(std::max(h.r[i], h.g[i]), std::max(h.b[i], h.luma[i])));
        }
    }
    double invPeak = 255.0 / static_cast<double>(std::max<uint32_t>(peak, 1));

    NSMutableArray* ar = [NSMutableArray arrayWithCapacity:256];
    NSMutableArray* ag = [NSMutableArray arrayWithCapacity:256];
    NSMutableArray* ab = [NSMutableArray arrayWithCapacity:256];
    NSMutableArray* al = [NSMutableArray arrayWithCapacity:256];
    for (int i = 0; i < 256; ++i) {
        [ar addObject:@(std::min<int>(255, static_cast<int>(std::lround(h.r[i] * invPeak))))];
        [ag addObject:@(std::min<int>(255, static_cast<int>(std::lround(h.g[i] * invPeak))))];
        [ab addObject:@(std::min<int>(255, static_cast<int>(std::lround(h.b[i] * invPeak))))];
        [al addObject:@(std::min<int>(255, static_cast<int>(std::lround(h.luma[i] * invPeak))))];
    }
    return @{
        @"r": ar,
        @"g": ag,
        @"b": ab,
        @"luma": al,
        @"shadowClipPct": @(h.shadow_clip_pct),
        @"highlightClipPct": @(h.highlight_clip_pct),
    };
}

// ---------------------------------------------------------------------------
// Utility: Fast Hardware JPEG/PNG Encoding & Optional Archival Museum Mat
// ---------------------------------------------------------------------------

NSData* encode_float_srgb_to_jpeg(const float* rgba, uint32_t w, uint32_t h,
                                         float quality, CFStringRef colorSpaceName) {
    size_t n = static_cast<size_t>(w) * h;
    std::vector<uint8_t> bytes(n * 4);
    for (size_t i = 0; i < n; ++i) {
        bytes[i * 4 + 0] = static_cast<uint8_t>(std::lround(koma::unit_sample(rgba[i * 4 + 0]) * 255.0f));
        bytes[i * 4 + 1] = static_cast<uint8_t>(std::lround(koma::unit_sample(rgba[i * 4 + 1]) * 255.0f));
        bytes[i * 4 + 2] = static_cast<uint8_t>(std::lround(koma::unit_sample(rgba[i * 4 + 2]) * 255.0f));
        bytes[i * 4 + 3] = 255;
    }
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(colorSpaceName ?: kCGColorSpaceSRGB);
    CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, bytes.data(), bytes.size(), nullptr);
    CGImageRef cg = CGImageCreate(w, h, 8, 32, w * 4, cs,
                                  kCGBitmapByteOrderDefault | kCGImageAlphaNoneSkipLast,
                                  prov, nullptr, false, kCGRenderingIntentDefault);
    NSMutableData* out = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out,
                                                                 (__bridge CFStringRef)UTTypeJPEG.identifier,
                                                                 1, nullptr);
    if (dst && cg) {
        NSDictionary* opts = @{(__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality)};
        CGImageDestinationAddImage(dst, cg, (__bridge CFDictionaryRef)opts);
        CGImageDestinationFinalize(dst);
    }
    if (dst) CFRelease(dst);
    if (cg) CGImageRelease(cg);
    CGDataProviderRelease(prov);
    CGColorSpaceRelease(cs);
    return out;
}

NSData* encode_original_jpeg(
    const float* lin_rgba,
    uint32_t w,
    uint32_t h,
    int is_raw,
    float auto_ev,
    int version,
    float quality,
    const KomaPhoto::Plane* projection,
    bool wideGamut
) {
    static std::once_flag s_once;
    static uint8_t s_lut[4097];
    std::call_once(s_once, []() {
        for (int i = 0; i <= 4096; ++i) {
            float x = static_cast<float>(i) / 4096.0f;
            float s = koma::oetf_channel(koma::ColorSpace::SRGB, x);
            s_lut[i] = static_cast<uint8_t>(std::lround(std::clamp(s, 0.0f, 1.0f) * 255.0f));
        }
    });

    size_t n = static_cast<size_t>(w) * h;
    std::vector<uint8_t> bytes(n * 4);
    const koma::OriginalPreview preview(is_raw, auto_ev, version);
    for (size_t i = 0; i < n; ++i) {
        const float* p = lin_rgba + i * 4;
        const auto v = wideGamut ? preview.p3_linear({p[0],p[1],p[2]})
                                 : koma::Vec3{preview.srgb_linear(p[0]),preview.srgb_linear(p[1]),preview.srgb_linear(p[2])};
        for (int c = 0; c < 3; ++c)
            bytes[i * 4 + c] = s_lut[static_cast<int>(v[c] * 4096.0f + .5f)];
        bytes[i * 4 + 3] = 255;
    }
    std::unique_ptr<uint8_t,decltype(&free)> mapped(nullptr,&free);
    if (projection && !projection->identity()) {
        mapped.reset(KomaPhoto::project(bytes.data(),*projection));
        if (!mapped) return nil;
        w=projection->width;h=projection->height;
    }
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(wideGamut ? kCGColorSpaceDisplayP3 : kCGColorSpaceSRGB);
    CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, mapped?mapped.get():bytes.data(), size_t(w)*h*4, nullptr);
    CGImageRef cg = CGImageCreate(w, h, 8, 32, w * 4, cs,
                                  kCGBitmapByteOrderDefault | kCGImageAlphaNoneSkipLast,
                                  prov, nullptr, false, kCGRenderingIntentDefault);
    NSMutableData* out = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out,
                                                                 (__bridge CFStringRef)UTTypeJPEG.identifier,
                                                                 1, nullptr);
    if (dst && cg) {
        NSDictionary* opts = @{(__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality)};
        CGImageDestinationAddImage(dst, cg, (__bridge CFDictionaryRef)opts);
        CGImageDestinationFinalize(dst);
    }
    if (dst) CFRelease(dst);
    if (cg) CGImageRelease(cg);
    CGDataProviderRelease(prov);
    CGColorSpaceRelease(cs);
    return out;
}

NSData* encode_cgimage_to_jpeg(CGImageRef cg, float quality) {
    if (!cg) return nil;
    NSMutableData* out = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out,
                                                                 (__bridge CFStringRef)UTTypeJPEG.identifier,
                                                                 1, nullptr);
    bool complete=false;
    if (dst) {
        NSDictionary* opts = @{(__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality)};
        CGImageDestinationAddImage(dst, cg, (__bridge CFDictionaryRef)opts);
        complete=CGImageDestinationFinalize(dst);
        CFRelease(dst);
    }
    return complete ? out : nil;
}

NSDictionary* frame_inset_to_dict(const CFFrameInset& ins) {
    return @{
        @"top": @(ins.top),
        @"right": @(ins.right),
        @"bottom": @(ins.bottom),
        @"left": @(ins.left),
    };
}

CGImageRef create_cgimage_from_srgb_float(const float* rgba, uint32_t w, uint32_t h, bool bits16,
                                                 CFStringRef colorSpaceName) {
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(colorSpaceName ?: kCGColorSpaceSRGB);
    size_t n = static_cast<size_t>(w) * h;
    CGImageRef cg = nullptr;
    if (bits16) {
        uint16_t* raw = static_cast<uint16_t*>(std::malloc(n * 4 * sizeof(uint16_t)));
        if (!raw) { CGColorSpaceRelease(cs); return nullptr; }
        for (size_t i = 0; i < n; ++i) {
            raw[i * 4 + 0] = static_cast<uint16_t>(std::lround(koma::unit_sample(rgba[i * 4 + 0]) * 65535.0f));
            raw[i * 4 + 1] = static_cast<uint16_t>(std::lround(koma::unit_sample(rgba[i * 4 + 1]) * 65535.0f));
            raw[i * 4 + 2] = static_cast<uint16_t>(std::lround(koma::unit_sample(rgba[i * 4 + 2]) * 65535.0f));
            raw[i * 4 + 3] = 65535;
        }
        CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, raw, n * 8, [](void*, const void* d, size_t){ std::free(const_cast<void*>(d)); });
        if (!prov) { std::free(raw); CGColorSpaceRelease(cs); return nullptr; }
        cg = CGImageCreate(w, h, 16, 64, w * 8, cs,
                           kCGBitmapByteOrder16Host | kCGImageAlphaNoneSkipLast,
                           prov, nullptr, false, kCGRenderingIntentDefault);
        CGDataProviderRelease(prov);
    } else {
        uint8_t* raw = static_cast<uint8_t*>(std::malloc(n * 4));
        if (!raw) { CGColorSpaceRelease(cs); return nullptr; }
        for (size_t i = 0; i < n; ++i) {
            raw[i * 4 + 0] = static_cast<uint8_t>(std::lround(koma::unit_sample(rgba[i * 4 + 0]) * 255.0f));
            raw[i * 4 + 1] = static_cast<uint8_t>(std::lround(koma::unit_sample(rgba[i * 4 + 1]) * 255.0f));
            raw[i * 4 + 2] = static_cast<uint8_t>(std::lround(koma::unit_sample(rgba[i * 4 + 2]) * 255.0f));
            raw[i * 4 + 3] = 255;
        }
        CGDataProviderRef prov = CGDataProviderCreateWithData(nullptr, raw, n * 4, [](void*, const void* d, size_t){ std::free(const_cast<void*>(d)); });
        if (!prov) { std::free(raw); CGColorSpaceRelease(cs); return nullptr; }
        cg = CGImageCreate(w, h, 8, 32, w * 4, cs,
                           kCGBitmapByteOrderDefault | kCGImageAlphaNoneSkipLast,
                           prov, nullptr, false, kCGRenderingIntentDefault);
        CGDataProviderRelease(prov);
    }
    CGColorSpaceRelease(cs);
    return cg;
}

NSData* encode_float_srgb_framed_to_jpeg(const float* rgba,
                                                uint32_t w,
                                                uint32_t h,
                                                const CFFilmFrameOptions& fopt,
                                                float quality,
                                                CFFrameInset* outInset,
                                                CFStringRef colorSpaceName) {
    if (outInset) *outInset = CFFrameInset{};
    if (!fopt.mount && !fopt.enable_film_border && !fopt.enable_date_back) {
        return encode_float_srgb_to_jpeg(rgba, w, h, quality, colorSpaceName);
    }
    CGImageRef base = create_cgimage_from_srgb_float(rgba, w, h, false, colorSpaceName);
    if (!base) return encode_float_srgb_to_jpeg(rgba, w, h, quality, colorSpaceName);
    CGImageRef framed = cf_apply_film_frame(base, fopt, false, outInset);
    CGImageRelease(base);
    NSData* jpg = framed ? encode_cgimage_to_jpeg(framed, quality) : nil;
    if (framed) CGImageRelease(framed);
    return jpg ?: encode_float_srgb_to_jpeg(rgba, w, h, quality, colorSpaceName);
}

std::pair<size_t,size_t> legacy_mat_padding(size_t shortEdge) {
    size_t side=std::max<size_t>(std::lround(shortEdge*.065),32);
    return {side,side+std::max<size_t>(std::lround(shortEdge*.055),38)};
}

CGImageRef create_matted_cgimage(
    CGImageRef photo,
    NSString* filmCode,
    NSString* rightCaption,
    bool bits16
) {
    size_t W = CGImageGetWidth(photo);
    size_t H = CGImageGetHeight(photo);
    size_t shortEdge = std::min(W, H);
    auto [padSide,padBottom]=legacy_mat_padding(shortEdge);
    size_t padTop=padSide;
    size_t cw = W + 2 * padSide;
    size_t ch = H + padTop + padBottom;

    CGContextRef ctx = cf_create_canvas_context(cw, ch, bits16, photo);
    if (!ctx) return CGImageRetain(photo);

    cf_set_srgb_fill(ctx, 248.0 / 255.0, 247.0 / 255.0, 244.0 / 255.0, 1.0);
    CGContextFillRect(ctx, CGRectMake(0, 0, cw, ch));

    CGRect photoRect = CGRectMake(padSide, padBottom, W, H);
    cf_set_srgb_stroke(ctx, 222.0 / 255.0, 219.0 / 255.0, 213.0 / 255.0, 1.0);
    CGContextSetLineWidth(ctx, std::max<CGFloat>(1.0, shortEdge * 0.0012));
    CGContextStrokeRect(ctx, CGRectInset(photoRect, -1.0, -1.0));
    CGContextDrawImage(ctx, photoRect, photo);

    NSGraphicsContext* nsCtx = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:nsCtx];

    CGFloat fontSize = std::max<CGFloat>(shortEdge * 0.020, 14.0);
    NSDictionary* attrL = @{
        NSFontAttributeName: [NSFont systemFontOfSize:fontSize weight:NSFontWeightBold],
        NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:52/255.0 green:50/255.0 blue:47/255.0 alpha:1.0],
        NSKernAttributeName: @(fontSize * 0.12),
    };
    NSDictionary* attrR = @{
        NSFontAttributeName: [NSFont systemFontOfSize:fontSize * 0.90 weight:NSFontWeightRegular],
        NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:134/255.0 green:130/255.0 blue:123/255.0 alpha:1.0],
        NSKernAttributeName: @(fontSize * 0.06),
    };
    NSSize szL = [filmCode sizeWithAttributes:attrL];
    NSSize szR = [rightCaption sizeWithAttributes:attrR];
    CGFloat textY = (padBottom - szL.height) * 0.50;
    [filmCode drawAtPoint:NSMakePoint(padSide, textY) withAttributes:attrL];
    [rightCaption drawAtPoint:NSMakePoint(padSide + W - szR.width, textY) withAttributes:attrR];

    [NSGraphicsContext restoreGraphicsState];
    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out;
}
