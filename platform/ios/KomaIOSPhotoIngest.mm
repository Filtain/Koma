#import "KomaIOSPhotoIngest.h"

#if TARGET_OS_IPHONE

#import <CoreGraphics/CoreGraphics.h>
#import <CoreImage/CoreImage.h>
#import <ImageIO/ImageIO.h>
#import <Metal/Metal.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <algorithm>
#include <cmath>
#include <cstring>

@interface KomaIOSDecodedPhoto ()
@property (nonatomic, readwrite) uint32_t width;
@property (nonatomic, readwrite) uint32_t height;
@property (nonatomic, readwrite) BOOL isRawSource;
@property (nonatomic, readwrite) BOOL hasWideGamutCoordinates;
@property (nonatomic, readwrite, strong) NSData *rgbaFloat32Data;
@end

@implementation KomaIOSDecodedPhoto
@end

KomaIOSDisplayAdvisory koma_ios_display_advisory(UITraitCollection * _Nullable traits) {
    UITraitCollection *tc = traits ?: UIScreen.mainScreen.traitCollection;
    const BOOL isP3 = (tc.displayGamut == UIDisplayGamutP3);
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    const BOOL supportsXR10 = (dev != nil) && [dev supportsFamily:MTLGPUFamilyApple5];

    KomaIOSDisplayAdvisory adv{};
    adv.hasP3DisplayGamut = isP3;
    adv.trueToneWarningApplicable = YES;
    adv.nightShiftWarningApplicable = YES;

    if (isP3) {
        adv.preferredPixelFormatName = supportsXR10 ? "MTLPixelFormatBGR10_XR" : "MTLPixelFormatRGBA16Float";
        adv.advisoryMessage =
            "Display P3 wide-gamut canvas active. For critical film color grading, "
            "disable True Tone and Night Shift in Control Center / Display Settings to prevent ambient white-point shifts.";
    } else {
        adv.preferredPixelFormatName = "MTLPixelFormatBGRA8Unorm";
        adv.advisoryMessage =
            "sRGB display detected; Koma is applying constant-hue OkLab sRGB gamut compression. "
            "Disable Night Shift for neutral white balance.";
    }
    return adv;
}

@implementation KomaIOSPhotoIngest

+ (BOOL)isRawFileURL:(NSURL *)url {
    NSString *ext = url.pathExtension.lowercaseString;
    static NSSet<NSString *> *rawExts = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        rawExts = [NSSet setWithObjects:
            @"dng", @"cr2", @"cr3", @"nef", @"nrw", @"arw", @"raf", @"orf",
            @"rw2", @"pef", @"srw", @"3fr", @"iiq", @"rwl", nil];
    });
    return [rawExts containsObject:ext];
}

+ (nullable KomaIOSDecodedPhoto *)decodeFileURL:(NSURL *)fileURL
                                    maxLongEdge:(uint32_t)maxLongEdge
                                          error:(NSError * _Nullable * _Nullable)outError {
    if (!fileURL) {
        if (outError) {
            *outError = [NSError errorWithDomain:@"KomaIOSPhotoIngest"
                                            code:-1
                                        userInfo:@{NSLocalizedDescriptionKey: @"Nil file URL"}];
        }
        return nil;
    }

    @autoreleasepool {
        CGColorSpaceRef extLinSrgb = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);
        if (!extLinSrgb) {
            if (outError) {
                *outError = [NSError errorWithDomain:@"KomaIOSPhotoIngest"
                                                code:-2
                                            userInfo:@{NSLocalizedDescriptionKey: @"Failed to create ExtendedLinearSRGB CGColorSpace"}];
            }
            return nil;
        }

        const BOOL isRaw = [self isRawFileURL:fileURL];
        CIImage *ciImage = nil;

        if (isRaw) {
            CIRAWFilter *rawFilter = [CIRAWFilter filterWithImageURL:fileURL];
            if (rawFilter) {
                // Scene-referred linear decode: match macOS cf_load_image_linear identically
                // so Koma's physical film pipeline receives clean linear exposure headroom.
                rawFilter.boostAmount = 0.0f;
                rawFilter.boostShadowAmount = 0.0f;
                rawFilter.gamutMappingEnabled = NO;
                rawFilter.luminanceNoiseReductionAmount = 0.0f;
                rawFilter.colorNoiseReductionAmount = 0.0f;
                rawFilter.sharpnessAmount = 0.0f;
                rawFilter.contrastAmount = 0.0f;
                if (@available(iOS 16.0, *)) {
                    rawFilter.localToneMapAmount = 0.0f;
                }
                rawFilter.extendedDynamicRangeAmount = 1.0f;
                if (maxLongEdge > 0 && rawFilter.nativeSize.width > 0 && rawFilter.nativeSize.height > 0) {
                    const CGFloat nativeLong = std::max(rawFilter.nativeSize.width, rawFilter.nativeSize.height);
                    if (nativeLong > static_cast<CGFloat>(maxLongEdge)) {
                        rawFilter.scaleFactor = static_cast<float>(static_cast<CGFloat>(maxLongEdge) / nativeLong);
                    }
                }
                ciImage = rawFilter.outputImage;
            }
        }

        if (!ciImage) {
            // Standard Display P3 HEIC / JPEG / TIFF / PNG ingest preserving full ICC/CICP gamut
            NSDictionary *opts = @{
                kCIImageApplyOrientationProperty: @YES,
                kCIImageToneMapHDRtoSDR: @NO,
            };
            ciImage = [CIImage imageWithContentsOfURL:fileURL options:opts];
            if (ciImage && maxLongEdge > 0) {
                CGRect ext = ciImage.extent;
                const CGFloat longEdge = std::max(ext.size.width, ext.size.height);
                if (longEdge > static_cast<CGFloat>(maxLongEdge)) {
                    const CGFloat scale = static_cast<CGFloat>(maxLongEdge) / longEdge;
                    ciImage = [ciImage imageByApplyingTransform:CGAffineTransformMakeScale(scale, scale)];
                }
            }
        }

        if (!ciImage || CGRectIsEmpty(ciImage.extent)) {
            CGColorSpaceRelease(extLinSrgb);
            if (outError) {
                *outError = [NSError errorWithDomain:@"KomaIOSPhotoIngest"
                                                code:-3
                                            userInfo:@{NSLocalizedDescriptionKey: @"CoreImage failed to decode image"}];
            }
            return nil;
        }

        CGRect extent = CGRectIntegral(ciImage.extent);
        const uint32_t w = static_cast<uint32_t>(extent.size.width);
        const uint32_t h = static_cast<uint32_t>(extent.size.height);
        if (w == 0 || h == 0) {
            CGColorSpaceRelease(extLinSrgb);
            return nil;
        }

        // Render into unclamped RGBAf in kCGColorSpaceExtendedLinearSRGB
        // (Display P3 / ProRAW wide-gamut colors appear as negative coordinates < 0.0 and > 1.0).
        NSDictionary *ctxOpts = @{
            kCIContextWorkingColorSpace: (__bridge id)extLinSrgb,
            kCIContextWorkingFormat: @(kCIFormatRGBAf),
            kCIContextCacheIntermediates: @NO,
        };
        CIContext *ctx = [CIContext contextWithOptions:ctxOpts];

        const size_t rowBytes = static_cast<size_t>(w) * 4u * sizeof(float);
        const size_t totalBytes = rowBytes * static_cast<size_t>(h);
        NSMutableData *buf = [NSMutableData dataWithLength:totalBytes];
        if (!buf) {
            CGColorSpaceRelease(extLinSrgb);
            return nil;
        }

        [ctx render:ciImage
           toBitmap:buf.mutableBytes
           rowBytes:static_cast<ptrdiff_t>(rowBytes)
             bounds:extent
             format:kCIFormatRGBAf
         colorSpace:extLinSrgb];

        CGColorSpaceRelease(extLinSrgb);

        // Scan a strided subset to flag whether wide-gamut / extended coordinates are present
        const float *px = static_cast<const float *>(buf.bytes);
        const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
        const size_t step = std::max<size_t>(1, pixelCount / 4096);
        BOOL hasWide = NO;
        for (size_t i = 0; i < pixelCount; i += step) {
            const float r = px[i * 4 + 0];
            const float g = px[i * 4 + 1];
            const float b = px[i * 4 + 2];
            if (r < -1e-4f || g < -1e-4f || b < -1e-4f || r > 1.001f || g > 1.001f || b > 1.001f) {
                hasWide = YES;
                break;
            }
        }

        KomaIOSDecodedPhoto *result = [[KomaIOSDecodedPhoto alloc] init];
        result.width = w;
        result.height = h;
        result.isRawSource = isRaw;
        result.hasWideGamutCoordinates = hasWide;
        result.rgbaFloat32Data = buf;
        return result;
    }
}

+ (void)decodePHAsset:(PHAsset *)asset
          maxLongEdge:(uint32_t)maxLongEdge
           completion:(void (^)(KomaIOSDecodedPhoto * _Nullable photo, NSError * _Nullable error))completion {
    if (!asset) {
        completion(nil, [NSError errorWithDomain:@"KomaIOSPhotoIngest"
                                            code:-1
                                        userInfo:@{NSLocalizedDescriptionKey: @"Nil PHAsset"}]);
        return;
    }

    // Prefer original RAW/ProRAW or original wide-gamut HEIC resource directly via PHAssetResourceManager
    NSArray<PHAssetResource *> *resources = [PHAssetResource assetResourcesForAsset:asset];
    PHAssetResource *chosen = nil;
    for (PHAssetResource *res in resources) {
        if (res.type == PHAssetResourceTypeAlternatePhoto) {
            // ProRAW / RAW sidecar resource
            chosen = res;
            break;
        }
    }
    if (!chosen) {
        for (PHAssetResource *res in resources) {
            if (res.type == PHAssetResourceTypePhoto) {
                chosen = res;
                break;
            }
        }
    }

    if (!chosen) {
        completion(nil, [NSError errorWithDomain:@"KomaIOSPhotoIngest"
                                            code:-4
                                        userInfo:@{NSLocalizedDescriptionKey: @"No photo resource found on PHAsset"}]);
        return;
    }

    NSString *ext = chosen.originalFilename.pathExtension.length > 0 ? chosen.originalFilename.pathExtension : @"heic";
    NSURL *tmpURL = [NSURL fileURLWithPath:[NSTemporaryDirectory()
        stringByAppendingPathComponent:[NSString stringWithFormat:@"koma_ingest_%@.%@",
                                        NSUUID.UUID.UUIDString, ext]]];

    PHAssetResourceRequestOptions *reqOpts = [[PHAssetResourceRequestOptions alloc] init];
    reqOpts.networkAccessAllowed = YES;

    [[PHAssetResourceManager defaultManager] writeDataForAssetResource:chosen
                                                                toFile:tmpURL
                                                               options:reqOpts
                                                     completionHandler:^(NSError * _Nullable writeErr) {
        if (writeErr) {
            [[NSFileManager defaultManager] removeItemAtURL:tmpURL error:nil];
            completion(nil, writeErr);
            return;
        }
        NSError *decodeErr = nil;
        KomaIOSDecodedPhoto *photo = [self decodeFileURL:tmpURL maxLongEdge:maxLongEdge error:&decodeErr];
        [[NSFileManager defaultManager] removeItemAtURL:tmpURL error:nil];
        completion(photo, decodeErr);
    }];
}

@end

#endif // TARGET_OS_IPHONE
