#pragma once

#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(uint32_t, KomaCanvasInputColorSpace) {
// BEGIN GENERATED INPUT SPACES
// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.
    KomaCanvasInputSRGB = 0,
    KomaCanvasInputDisplayP3 = 1,
    KomaCanvasInputAdobeRGB = 2,
    KomaCanvasInputProPhotoRGB = 3,
    KomaCanvasInputRec2020 = 4,
    KomaCanvasInputExtendedLinearP3 = 5,
// END GENERATED INPUT SPACES
};

/// Production macOS Wide-Gamut Metal Viewport backed by CAMetalLayer.
///
/// Renders into `MTLPixelFormatRGBA16Float` tagged with
/// `kCGColorSpaceExtendedLinearDisplayP3` and `wantsExtendedDynamicRangeContent = NO`
/// for colorimetrically accurate SDR paper-white Display P3 across XDR, P3, and sRGB
/// monitors (delegating per-monitor display calibration to macOS ColorSync).
@interface KomaMetalCanvasView : NSView

/// Metal device used by this canvas (may be shared with Koma's Metal engine).
@property (nonatomic, readonly, nullable) id<MTLDevice> metalDevice;

/// Backing CAMetalLayer configured for Extended Linear Display P3.
@property (nonatomic, readonly) CAMetalLayer *metalLayer;

/// Primary display texture (zero-copy GPU texture from Koma's engine or uploaded buffer).
@property (nonatomic, strong, nullable) id<MTLTexture> displayTexture;

/// Optional original/reference texture for split-compare wipe.
@property (nonatomic, strong, nullable) id<MTLTexture> compareTexture;

/// Color space of `displayTexture` (and `compareTexture` when matching). Default: ExtendedLinearP3.
@property (nonatomic, assign) KomaCanvasInputColorSpace inputColorSpace;

/// Whether `displayTexture` holds linear light values (YES) or OETF-encoded values (NO).
@property (nonatomic, assign) BOOL inputIsLinear;

/// Enable split-compare wipe between `compareTexture` (left) and `displayTexture` (right).
@property (nonatomic, assign) BOOL compareEnabled;

/// Split divider position in normalized viewport X coordinates [0.0 .. 1.0]. Default: 0.5.
@property (nonatomic, assign) float splitRatio;

/// Viewport zoom factor (> 0.05, 1.0 = aspect-fit).
@property (nonatomic, assign) float zoomScale;

/// Normalized image-space pan offset ({0, 0} = centered).
@property (nonatomic, assign) CGPoint panOffset;

/// Enable Apple XDR / Extended Dynamic Range highlight headroom (> 1.0 linear P3). Default: NO (accurate SDR paper-white).
@property (nonatomic, assign) BOOL edrEnabled;

/// Surround clear color (linear Display P3). Default: neutral darkroom charcoal.
@property (nonatomic, assign) MTLClearColor surroundColor;

/// Initialize with default Metal device.
- (instancetype)initWithFrame:(NSRect)frameRect;
/// Initialize with an optional shared Metal device (creates system default device if nil).
- (instancetype)initWithFrame:(NSRect)frameRect device:(nullable id<MTLDevice>)device NS_DESIGNATED_INITIALIZER;
- (nullable instancetype)initWithCoder:(NSCoder *)coder NS_DESIGNATED_INITIALIZER;

/// Creates an immutable upload without touching an NSView, safe on the render queue.
+ (nullable id<MTLTexture>)textureWithDevice:(id<MTLDevice>)device rgba:(const float*)rgba
                                       width:(uint32_t)width height:(uint32_t)height;

/// Upload a CPU float32 RGBA image buffer into an internal GPU texture (`RGBA32Float` if
/// float32 filtering is supported by the GPU, otherwise `RGBA16Float`).
/// Pass `isCompare = YES` to update `compareTexture`, or `NO` to update `displayTexture`.
- (BOOL)uploadRGBAFloat32Buffer:(const float *)rgba
                          width:(uint32_t)width
                         height:(uint32_t)height
                      isCompare:(BOOL)isCompare;

/// Force an immediate Metal render pass to the next drawable.
- (void)renderNow;

/// Diagnostic description of the active monitor's color space, EDR headroom, and backing scale.
- (NSString *)currentDisplaySummary;

@end

NS_ASSUME_NONNULL_END
