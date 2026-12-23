#pragma once

#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <Foundation/Foundation.h>
#import <Photos/Photos.h>
#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

/// Decoded linear floating-point RGBA buffer in `kCGColorSpaceExtendedLinearSRGB`.
/// Preserves negative wide-gamut coordinates (Display P3 / ProRAW / Rec.2020) and > 1.0 highlight headroom.
@interface KomaIOSDecodedPhoto : NSObject
@property (nonatomic, readonly) uint32_t width;
@property (nonatomic, readonly) uint32_t height;
@property (nonatomic, readonly) BOOL isRawSource;
@property (nonatomic, readonly) BOOL hasWideGamutCoordinates; // YES if any pixel has channel < 0 or > 1
@property (nonatomic, readonly) NSData *rgbaFloat32Data;        // width * height * 4 * sizeof(float)
@end

/// Display capability & user color-accuracy advisory for iOS devices.
typedef struct KomaIOSDisplayAdvisory {
    BOOL hasP3DisplayGamut;
    BOOL trueToneWarningApplicable;
    BOOL nightShiftWarningApplicable;
    const char *preferredPixelFormatName;
    const char *advisoryMessage;
} KomaIOSDisplayAdvisory;

#ifdef __cplusplus
extern "C" {
#endif

/// Inspect the current iOS display gamut and return color-accuracy guidance
/// (noting True Tone and Night Shift ambient white-point shifts).
KomaIOSDisplayAdvisory koma_ios_display_advisory(UITraitCollection * _Nullable traits);

#ifdef __cplusplus
}
#endif

/// Native iOS Photo Ingest pipeline supporting Display P3 HEIC, JPEG, and Apple ProRAW DNG.
/// Decodes via CIRAWFilter / CIImage directly into `kCGColorSpaceExtendedLinearSRGB` RGBAf
/// with zero 8-bit sRGB clipping.
@interface KomaIOSPhotoIngest : NSObject

/// Synchronously decode a local file URL (HEIC, JPEG, TIFF, PNG, DNG / Apple ProRAW).
/// `maxLongEdge == 0` decodes at native full resolution.
+ (nullable KomaIOSDecodedPhoto *)decodeFileURL:(NSURL *)fileURL
                                    maxLongEdge:(uint32_t)maxLongEdge
                                          error:(NSError * _Nullable * _Nullable)outError;

/// Asynchronously decode a Photos library `PHAsset`, preferring the unedited original
/// RAW/ProRAW or wide-gamut HEIC resource without SDR/sRGB transcoding.
+ (void)decodePHAsset:(PHAsset *)asset
          maxLongEdge:(uint32_t)maxLongEdge
           completion:(void (^)(KomaIOSDecodedPhoto * _Nullable photo, NSError * _Nullable error))completion;

@end

NS_ASSUME_NONNULL_END
#endif // TARGET_OS_IPHONE
