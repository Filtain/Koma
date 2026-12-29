#import "KomaImageCodec.hpp"
#import "KomaPhoto.hpp"
#import "KomaExport.hpp"
#import "KomaOutput.hpp"
#import <CoreImage/CoreImage.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "koma_measurement.hpp"
#include <sys/time.h>

static NSDictionary* build_export_metadata(NSString* sourcePath, CGImageRef img, BOOL keepMetadata, BOOL stripGPS) {
    if (!keepMetadata || !sourcePath.length || !img) return nil;
    NSURL* url = [NSURL fileURLWithPath:sourcePath];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    if (!src) return nil;
    NSDictionary* rawProps = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(src, 0, nullptr));
    CFRelease(src);
    if (![rawProps isKindOfClass:[NSDictionary class]] || !rawProps.count) return nil;

    NSMutableDictionary* meta = [NSMutableDictionary dictionary];
    meta[(__bridge NSString*)kCGImagePropertyOrientation] = @1;

    NSString* ver = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ?: @"1.0.0";
    NSString* software = [NSString stringWithFormat:@"Koma %@", ver];

    NSDictionary* srcTiff = rawProps[(__bridge NSString*)kCGImagePropertyTIFFDictionary];
    NSMutableDictionary* tiff = [srcTiff isKindOfClass:[NSDictionary class]] ? [srcTiff mutableCopy] : [NSMutableDictionary dictionary];
    tiff[(__bridge NSString*)kCGImagePropertyTIFFOrientation] = @1;
    tiff[(__bridge NSString*)kCGImagePropertyTIFFSoftware] = software;
    meta[(__bridge NSString*)kCGImagePropertyTIFFDictionary] = tiff;

    NSDictionary* srcExif = rawProps[(__bridge NSString*)kCGImagePropertyExifDictionary];
    if ([srcExif isKindOfClass:[NSDictionary class]] && srcExif.count) {
        NSMutableDictionary* exif = [srcExif mutableCopy];
        exif[(__bridge NSString*)kCGImagePropertyExifPixelXDimension] = @(CGImageGetWidth(img));
        exif[(__bridge NSString*)kCGImagePropertyExifPixelYDimension] = @(CGImageGetHeight(img));
        [exif removeObjectForKey:(__bridge NSString*)kCGImagePropertyExifColorSpace];
        meta[(__bridge NSString*)kCGImagePropertyExifDictionary] = exif;
    }

    NSDictionary* srcExifAux = rawProps[(__bridge NSString*)kCGImagePropertyExifAuxDictionary];
    if ([srcExifAux isKindOfClass:[NSDictionary class]] && srcExifAux.count) {
        meta[(__bridge NSString*)kCGImagePropertyExifAuxDictionary] = [srcExifAux copy];
    }

    NSDictionary* srcIptc = rawProps[(__bridge NSString*)kCGImagePropertyIPTCDictionary];
    if ([srcIptc isKindOfClass:[NSDictionary class]] && srcIptc.count) {
        meta[(__bridge NSString*)kCGImagePropertyIPTCDictionary] = [srcIptc copy];
    }

    if (!stripGPS) {
        NSDictionary* srcGps = rawProps[(__bridge NSString*)kCGImagePropertyGPSDictionary];
        if ([srcGps isKindOfClass:[NSDictionary class]] && srcGps.count) {
            meta[(__bridge NSString*)kCGImagePropertyGPSDictionary] = [srcGps copy];
        }
    }
    return meta;
}

// Extract a compact scene-referred linear highlight headroom map directly from pre-tonemap linear float32 RGB
// (capturing true RAW/Extended-Linear >1.0 sky, cloud, and specular radiance before SDR shoulder roll-off).
KomaSceneHdrMap build_scene_hdr_headroom_map(const float* linRgba, uint32_t w, uint32_t h,
                                                    float totalEv, const KomaPhoto::Plane& plane, int version) {
    KomaSceneHdrMap out;
    if (!linRgba || !w || !h) return out;
    const uint32_t dstW = plane.identity() ? w : uint32_t(plane.width);
    const uint32_t dstH = plane.identity() ? h : uint32_t(plane.height);
    constexpr uint32_t kMaxEdge = 1024;
    double scale = std::min(1.0, double(kMaxEdge) / double(std::max(dstW, dstH)));
    const uint32_t mw = std::max<uint32_t>(1, uint32_t(std::lround(dstW * scale)));
    const uint32_t mh = std::max<uint32_t>(1, uint32_t(std::lround(dstH * scale)));
    out.width = mw;
    out.height = mh;
    out.headroom.resize(size_t(mw) * mh, 1.0f);

    const float expGain = std::pow(2.0f, std::clamp(totalEv, -6.0f, 6.0f));
    const auto weights = version >= 9 ? koma::luma_weights(koma::ColorSpace::SRGB)
                                      : koma::Vec3{.2126f, .7152f, .0722f};
    float peakHeadroom = 1.0f;
    std::mutex peakMu;
    float* hrData = out.headroom.data();
    float* peakPtr = &peakHeadroom;
    std::mutex* muPtr = &peakMu;

    dispatch_apply(mh, DISPATCH_APPLY_AUTO, ^(size_t y) {
        float localPeak = 1.0f;
        const float dy = (float(y) + 0.5f) / float(mh) * float(dstH);
        for (uint32_t x = 0; x < mw; ++x) {
            const float dx = (float(x) + 0.5f) / float(mw) * float(dstW);
            float sx = dx, sy = dy;
            if (!plane.identity()) {
                auto p = plane.sample(int(std::clamp(dx, 0.f, float(dstW - 1))),
                                      int(std::clamp(dy, 0.f, float(dstH - 1))));
                sx = p.x;
                sy = p.y;
            }
            const int ix = std::clamp(int(std::lround(sx)), 0, int(w) - 1);
            const int iy = std::clamp(int(std::lround(sy)), 0, int(h) - 1);
            const float* px = linRgba + (size_t(iy) * w + ix) * 4;
            const float lum = std::max(0.0f, koma::dot(weights, {px[0], px[1], px[2]})) * expGain;
            float hr = 1.0f;
            if (lum > 0.80f) {
                // Smooth physical shoulder mapping real scene radiance > 0.80 into [1.0 .. 3.2x] XDR headroom
                hr = 1.0f + 2.2f * (1.0f - std::exp(-(lum - 0.80f) * 0.72f));
            }
            hrData[y * mw + x] = hr;
            if (hr > localPeak) localPeak = hr;
        }
        if (localPeak > 1.0f) {
            std::lock_guard<std::mutex> lk(*muPtr);
            if (localPeak > *peakPtr) *peakPtr = localPeak;
        }
    });
    out.maxHeadroom = std::clamp(std::max(2.4f, peakHeadroom), 2.4f, 3.2f);
    return out;
}

// Synthesize an ISO 21496-1 / Apple HDR Gain Map JPEG or HEIC from an SDR CGImage
// combined with optional true scene-referred linear RAW highlight headroom (keeping gallery mats paper-white).
static NSData* encode_hdr_gain_map_data(CGImageRef sdrCG, NSString* formatTag, double quality, NSDictionary* meta, size_t* outBits, const KomaSceneHdrMap* sceneHdr = nullptr) {
    if (!sdrCG) return nil;
    const bool isHeic = [formatTag isEqualToString:@"heic"];
    const bool isJpg = [formatTag isEqualToString:@"jpg"];
    if (!isHeic && !isJpg) return nil;

    if (@available(macOS 15.0, *)) {
        const size_t w = CGImageGetWidth(sdrCG);
        const size_t h = CGImageGetHeight(sdrCG);
        if (!w || !h) return nil;

        CGColorSpaceRef extLinP3 = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearDisplayP3);
        if (!extLinP3) return nil;
        const size_t bytesPerRow = w * 4 * sizeof(float);
        NSMutableData* hdrBuf = [NSMutableData dataWithLength:bytesPerRow * h];
        if (!hdrBuf) { CGColorSpaceRelease(extLinP3); return nil; }

        CGContextRef ctx = CGBitmapContextCreate(hdrBuf.mutableBytes, w, h, 32, bytesPerRow, extLinP3,
            kCGBitmapFloatComponents | kCGBitmapByteOrder32Host | kCGImageAlphaPremultipliedLast);
        if (!ctx) { CGColorSpaceRelease(extLinP3); return nil; }
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), sdrCG);

        float* px = static_cast<float*>(hdrBuf.mutableBytes);
        const bool hasScene = (sceneHdr && sceneHdr->valid());
        const float targetHeadroom = hasScene ? sceneHdr->maxHeadroom : 2.4f;
        const CFFrameInset ins = hasScene ? sceneHdr->inset : CFFrameInset{};
        const float uMin = std::clamp(ins.left, 0.0f, 0.45f);
        const float uMax = std::clamp(1.0f - ins.right, 0.55f, 1.0f);
        const float vMin = std::clamp(ins.top, 0.0f, 0.45f);
        const float vMax = std::clamp(1.0f - ins.bottom, 0.55f, 1.0f);
        const float uSpan = std::max(1e-4f, uMax - uMin);
        const float vSpan = std::max(1e-4f, vMax - vMin);

        const auto p3Luma = koma::luma_weights(koma::ColorSpace::DisplayP3);
        dispatch_apply(h, DISPATCH_APPLY_AUTO, ^(size_t y) {
            const float v = (float(y) + 0.5f) / float(h);
            const bool insideY = (v >= vMin && v <= vMax);
            const float mv = insideY ? ((v - vMin) / vSpan) * float(hasScene ? (sceneHdr->height - 1) : 0) : 0.f;
            float* row = px + y * w * 4;
            for (size_t x = 0; x < w; ++x) {
                float r = std::max(0.0f, row[4*x + 0]);
                float g = std::max(0.0f, row[4*x + 1]);
                float b = std::max(0.0f, row[4*x + 2]);
                const float u = (float(x) + 0.5f) / float(w);
                if (insideY && u >= uMin && u <= uMax) {
                    const float lum = koma::dot(p3Luma, {r,g,b});
                    float boost = 1.0f;
                    if (lum > 0.70f) {
                        float t = std::clamp((lum - 0.70f) / 0.30f, 0.0f, 1.0f);
                        float knee = t * t * (3.0f - 2.0f * t);
                        boost = 1.0f + (2.4f - 1.0f) * std::pow(knee, 1.35f);
                    }
                    if (hasScene) {
                        const float mu = ((u - uMin) / uSpan) * float(sceneHdr->width - 1);
                        const uint32_t x0 = std::min<uint32_t>(uint32_t(mu), sceneHdr->width - 1);
                        const uint32_t y0 = std::min<uint32_t>(uint32_t(mv), sceneHdr->height - 1);
                        const uint32_t x1 = std::min<uint32_t>(x0 + 1, sceneHdr->width - 1);
                        const uint32_t y1 = std::min<uint32_t>(y0 + 1, sceneHdr->height - 1);
                        const float fx = mu - float(x0), fy = mv - float(y0);
                        const float s00 = sceneHdr->headroom[size_t(y0) * sceneHdr->width + x0];
                        const float s10 = sceneHdr->headroom[size_t(y0) * sceneHdr->width + x1];
                        const float s01 = sceneHdr->headroom[size_t(y1) * sceneHdr->width + x0];
                        const float s11 = sceneHdr->headroom[size_t(y1) * sceneHdr->width + x1];
                        const float sceneBoost = (s00 * (1.f - fx) + s10 * fx) * (1.f - fy) +
                                                 (s01 * (1.f - fx) + s11 * fx) * fy;
                        // Combine real scene-referred RAW >1.0 highlight gradient with optical specular knee,
                        // gated by final graded SDR luminance so darkened skies/masks stay properly suppressed.
                        if (sceneBoost > 1.005f) {
                            const float finalGate = std::clamp((lum - 0.12f) / 0.30f, 0.0f, 1.0f);
                            const float gatedScene = 1.0f + (sceneBoost - 1.0f) * finalGate;
                            boost = std::max(boost, gatedScene);
                        }
                    }
                    r *= boost;
                    g *= boost;
                    b *= boost;
                }
                row[4*x + 0] = r;
                row[4*x + 1] = g;
                row[4*x + 2] = b;
                row[4*x + 3] = 1.0f;
            }
        });

        CGImageRef hdrCG = CGBitmapContextCreateImage(ctx);
        CGContextRelease(ctx);
        if (!hdrCG) { CGColorSpaceRelease(extLinP3); return nil; }
        CIImage* hdrCI = [CIImage imageWithCGImage:hdrCG options:@{
            kCIImageContentHeadroom: @(targetHeadroom),
        }];
        CGImageRelease(hdrCG);
        CIImage* sdrCI = [CIImage imageWithCGImage:sdrCG];
        if (meta.count) {
            sdrCI = [sdrCI imageBySettingProperties:meta];
        }
        CIContext* ciCtx = [CIContext contextWithOptions:@{
            kCIContextWorkingFormat: @(kCIFormatRGBAh),
            kCIContextWorkingColorSpace: (__bridge id)extLinP3,
        }];
        CGColorSpaceRef outCS = CGImageGetColorSpace(sdrCG);
        bool releaseOutCS = false;
        if (!outCS) {
            outCS = CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
            releaseOutCS = true;
        }
        NSDictionary* repOpts = @{
            (__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality),
            kCIImageRepresentationHDRImage: hdrCI,
        };
        NSData* encoded = nil;
        if (isHeic) {
            // Use HEIFRepresentationOfImage with kCIFormatRGBA16 to emit true 10-bit HEIC
            // WITH an embedded ISO/Apple HDR Gain Map (HEIF10RepresentationOfImage drops Gain Maps).
            if (CGImageGetBitsPerComponent(sdrCG) == 16) {
                encoded = [ciCtx HEIFRepresentationOfImage:sdrCI format:kCIFormatRGBA16 colorSpace:outCS options:repOpts];
                if (encoded && outBits) *outBits = 10;
            }
            if (!encoded) {
                encoded = [ciCtx HEIFRepresentationOfImage:sdrCI format:kCIFormatRGBA8 colorSpace:outCS options:repOpts];
                if (encoded && outBits) *outBits = 8;
            }
        } else {
            encoded = [ciCtx JPEGRepresentationOfImage:sdrCI colorSpace:outCS options:repOpts];
            if (encoded && outBits) *outBits = 8;
        }
        if (releaseOutCS && outCS) CGColorSpaceRelease(outCS);
        CGColorSpaceRelease(extLinP3);
        return encoded;
    }
    return nil;
}

bool save_cgimage_to_url(CGImageRef img, NSURL* url, NSString* formatTag, NSURL* __strong* saved, ExportDestination* expected, double quality, NSString* sourcePath, BOOL keepMetadata, BOOL stripGPS, BOOL hdrGainMap, const KomaSceneHdrMap* sceneHdr) {
    CFStringRef uti = (__bridge CFStringRef)UTTypePNG.identifier;
    NSMutableDictionary* opts = [NSMutableDictionary dictionary];
    const bool isHeic = [formatTag isEqualToString:@"heic"];
    if ([formatTag isEqualToString:@"jpg"]) {
        uti = (__bridge CFStringRef)UTTypeJPEG.identifier;
        opts[(__bridge NSString*)kCGImageDestinationLossyCompressionQuality] = @(quality);
    } else if (isHeic) {
        uti = (__bridge CFStringRef)UTTypeHEIC.identifier;
        opts[(__bridge NSString*)kCGImageDestinationLossyCompressionQuality] = @(quality);
    } else if ([formatTag isEqualToString:@"tiff16"]) {
        uti = (__bridge CFStringRef)UTTypeTIFF.identifier;
    }
    NSDictionary* meta = build_export_metadata(sourcePath, img, keepMetadata, stripGPS);
    if (meta) {
        [opts addEntriesFromDictionary:meta];
    }
    NSURL* dir=url.URLByDeletingLastPathComponent;
    ExportDestination local(dir);
    auto& output=expected ? *expected : local;
    if (saved) *saved=nil;
    if (!output.available(dir)) return false;
    int folder=open(dir.fileSystemRepresentation,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if (folder<0) { output.error=errno; return false; }
    struct stat now{};
    if (fstat(folder,&now)!=0 || !output.matches(now)) {
        close(folder); output.error=ESTALE; return false;
    }
    auto writeRawData = [&](NSData* blob, int& outErr) -> NSString* {
        if (!blob.length) { outErr = EIO; return nil; }
        NSString* tmp=[@".koma-" stringByAppendingString:NSUUID.UUID.UUIDString];
        int fd=openat(folder,tmp.fileSystemRepresentation,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
        if (fd<0) { outErr=errno; return nil; }
        ExportWriter sink{fd};
        ExportWriter::writeBytes(&sink, blob.bytes, blob.length);
        if (!sink.error && fsync(fd)!=0) sink.error=errno;
        if (close(fd)!=0 && !sink.error) sink.error=errno;
        outErr=sink.error;
        if (outErr) {
            unlinkat(folder,tmp.fileSystemRepresentation,0);
            return nil;
        }
        return tmp;
    };
    auto writeOnce = [&](CGImageRef candidate, int& outErr) -> NSString* {
        NSString* tmp=[@".koma-" stringByAppendingString:NSUUID.UUID.UUIDString];
        int fd=openat(folder,tmp.fileSystemRepresentation,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
        if (fd<0) { outErr=errno; return nil; }
        ExportWriter sink{fd};
        CGDataConsumerCallbacks callbacks{ExportWriter::writeBytes,nullptr};
        auto consumer=CGDataConsumerCreate(&sink,&callbacks);
        auto dst=consumer ? CGImageDestinationCreateWithDataConsumer(consumer,uti,1,nullptr) : nullptr;
        bool complete=false;
        if (dst) {
            CGImageDestinationAddImage(dst,candidate,(__bridge CFDictionaryRef)opts);
            complete=CGImageDestinationFinalize(dst);
            CFRelease(dst);
        }
        if (consumer) CGDataConsumerRelease(consumer);
        if (!sink.error && fsync(fd)!=0) sink.error=errno;
        if (close(fd)!=0 && !sink.error) sink.error=errno;
        outErr=sink.error;
        if (!complete && !outErr) outErr=EIO;
        if (!complete || outErr) {
            unlinkat(folder,tmp.fileSystemRepresentation,0);
            return nil;
        }
        return tmp;
    };

    int writeErr = 0;
    size_t encodedBits = isHeic ? (CGImageGetBitsPerComponent(img) == 16 ? 10 : 8) : CGImageGetBitsPerComponent(img);
    NSString* tmp = nil;
    if (hdrGainMap && (isHeic || [formatTag isEqualToString:@"jpg"])) {
        size_t hdrBits = encodedBits;
        NSData* hdrBlob = encode_hdr_gain_map_data(img, formatTag, quality, meta, &hdrBits, sceneHdr);
        if (hdrBlob.length) {
            tmp = writeRawData(hdrBlob, writeErr);
            if (tmp) encodedBits = hdrBits;
        }
    }
    if (!tmp) {
        writeErr = 0;
        tmp = writeOnce(img, writeErr);
    }
    // Graceful fallback to 8-bit HEIC if 10-bit HEVC encoding is unavailable on a given GPU/VM.
    if (!tmp && isHeic && CGImageGetBitsPerComponent(img) == 16) {
        size_t w = CGImageGetWidth(img), h = CGImageGetHeight(img);
        CGColorSpaceRef cs = CGImageGetColorSpace(img);
        CGContextRef ctx8 = CGBitmapContextCreate(nullptr, w, h, 8, w * 4, cs,
                                                  kCGBitmapByteOrderDefault | kCGImageAlphaNoneSkipLast);
        if (ctx8) {
            CGContextDrawImage(ctx8, CGRectMake(0, 0, w, h), img);
            CGImageRef img8 = CGBitmapContextCreateImage(ctx8);
            CGContextRelease(ctx8);
            if (img8) {
                writeErr = 0;
                tmp = writeOnce(img8, writeErr);
                if (tmp) encodedBits = 8;
                CGImageRelease(img8);
            }
        }
    }
    output.error = writeErr;
    NSURL* actual = (tmp && output.available(dir)) ? publish_export(folder,tmp,url,output.error) : nil;
    if (actual) {
        output.width=CGImageGetWidth(img);
        output.height=CGImageGetHeight(img);
        output.bitsPerChannel=encodedBits;
    }
    if (!actual && tmp) unlinkat(folder,tmp.fileSystemRepresentation,0);
    close(folder);
    if (saved) *saved=actual;
    return actual!=nil;
}
