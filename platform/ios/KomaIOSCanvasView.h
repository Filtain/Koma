#pragma once

#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(uint32_t, KomaIOSInputColorSpace) {
// BEGIN GENERATED INPUT SPACES
// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.
    KomaIOSInputSRGB = 0,
    KomaIOSInputDisplayP3 = 1,
    KomaIOSInputAdobeRGB = 2,
    KomaIOSInputProPhotoRGB = 3,
    KomaIOSInputRec2020 = 4,
    KomaIOSInputExtendedLinearP3 = 5,
// END GENERATED INPUT SPACES
};

/// iOS Wide-Gamut Metal Viewport backed by CAMetalLayer.
///
/// On P3-capable displays (`UIDisplayGamutP3`), configures `MTLPixelFormatBGR10_XR`
/// on A12+ GPUs (`MTLGPUFamilyApple5`) or `MTLPixelFormatRGBA16Float` fallback with
/// `kCGColorSpaceExtendedLinearDisplayP3`. Gracefully falls back to sRGB with
/// constant-L/h gamut compression on older sRGB-only displays.
@interface KomaIOSCanvasView : UIView

@property (nonatomic, readonly, nullable) id<MTLDevice> metalDevice;
@property (nonatomic, readonly) CAMetalLayer *metalLayer;
@property (nonatomic, readonly) BOOL isWideGamutP3Active;
@property (nonatomic, readonly) MTLPixelFormat activePixelFormat;

@property (nonatomic, strong, nullable) id<MTLTexture> displayTexture;
@property (nonatomic, strong, nullable) id<MTLTexture> compareTexture;

@property (nonatomic, assign) KomaIOSInputColorSpace inputColorSpace;
@property (nonatomic, assign) BOOL inputIsLinear;
@property (nonatomic, assign) BOOL compareEnabled;
@property (nonatomic, assign) float splitRatio;
@property (nonatomic, assign) float zoomScale;
@property (nonatomic, assign) CGPoint panOffset;

- (instancetype)initWithFrame:(CGRect)frame;
- (instancetype)initWithFrame:(CGRect)frame device:(nullable id<MTLDevice>)device NS_DESIGNATED_INITIALIZER;
- (nullable instancetype)initWithCoder:(NSCoder *)coder NS_DESIGNATED_INITIALIZER;

- (void)renderNow;

@end

NS_ASSUME_NONNULL_END
#endif // TARGET_OS_IPHONE
