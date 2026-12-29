#import "KomaIOSCanvasShader.hpp"
#import "KomaIOSCanvasView.h"

#if TARGET_OS_IPHONE

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

struct IOSViewportUniforms {
    uint32_t inputColorSpace;
    uint32_t inputIsLinear;
    uint32_t outputIsSrgbFallback; // 1 = compress to sRGB & encode sRGB OETF; 0 = Extended Linear P3
    uint32_t compareEnabled;
    float splitRatio;
    float zoomScale;
    float aspectRatio;
    float panX;
    float panY;
    float viewWidth;
    float _pad0;
    float _pad1;
};


} // namespace

@interface KomaIOSCanvasView () {
    id<MTLDevice> _metalDevice;
    id<MTLCommandQueue> _commandQueue;
    id<MTLLibrary> _shaderLibrary;
    id<MTLRenderPipelineState> _pipelineState;
    id<MTLSamplerState> _linearSampler;
    id<MTLTexture> _fallbackTex;
    CGColorSpaceRef _p3ColorSpace;
    CGColorSpaceRef _srgbColorSpace;
    BOOL _isWideGamutP3Active;
    MTLPixelFormat _activePixelFormat;
}
@end

@implementation KomaIOSCanvasView

+ (Class)layerClass {
    return [CAMetalLayer class];
}

- (instancetype)initWithFrame:(CGRect)frame {
    return [self initWithFrame:frame device:nil];
}

- (instancetype)initWithFrame:(CGRect)frame device:(nullable id<MTLDevice>)device {
    self = [super initWithFrame:frame];
    if (self) {
        [self commonInitWithDevice:device];
    }
    return self;
}

- (nullable instancetype)initWithCoder:(NSCoder *)coder {
    self = [super initWithCoder:coder];
    if (self) {
        [self commonInitWithDevice:nil];
    }
    return self;
}

- (void)dealloc {
    if (_p3ColorSpace) CGColorSpaceRelease(_p3ColorSpace);
    if (_srgbColorSpace) CGColorSpaceRelease(_srgbColorSpace);
}

- (CAMetalLayer *)metalLayer {
    return (CAMetalLayer *)self.layer;
}

- (id<MTLDevice>)metalDevice {
    return _metalDevice;
}

- (BOOL)isWideGamutP3Active {
    return _isWideGamutP3Active;
}

- (MTLPixelFormat)activePixelFormat {
    return _activePixelFormat;
}

- (void)commonInitWithDevice:(nullable id<MTLDevice>)device {
    _metalDevice = device ? device : MTLCreateSystemDefaultDevice();
    _inputColorSpace = KomaIOSInputExtendedLinearP3;
    _inputIsLinear = YES;
    _compareEnabled = NO;
    _splitRatio = 0.5f;
    _zoomScale = 1.0f;
    _panOffset = CGPointZero;

    _p3ColorSpace = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearDisplayP3);
    _srgbColorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);

    self.opaque = YES;
    self.contentScaleFactor = UIScreen.mainScreen.nativeScale;

    if (_metalDevice) {
        _commandQueue = [_metalDevice newCommandQueue];
        NSError *err = nil;
        _shaderLibrary = [_metalDevice newLibraryWithSource:[@(kCanvasColorMSL) stringByAppendingString:kKomaIOSCanvasShaderSource]
                                                    options:nil
                                                      error:&err];
        MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
        sd.minFilter = MTLSamplerMinMagFilterLinear;
        sd.magFilter = MTLSamplerMinMagFilterLinear;
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        _linearSampler = [_metalDevice newSamplerStateWithDescriptor:sd];

        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                      width:1
                                                                                     height:1
                                                                                  mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead;
        _fallbackTex = [_metalDevice newTextureWithDescriptor:td];
    }

    [self configureForCurrentDisplayGamut];
}

- (void)configureForCurrentDisplayGamut {
    if (!_metalDevice) return;

    const BOOL hasP3 = (self.traitCollection.displayGamut == UIDisplayGamutP3);
    _isWideGamutP3Active = hasP3;

    CAMetalLayer *ml = self.metalLayer;
    ml.device = _metalDevice;
    ml.framebufferOnly = YES;

    if (hasP3) {
        // Prefer 10-bit extended-range BGR10_XR on A12+ (Apple GPU Family 5+) for half the
        // memory bandwidth of RGBA16Float while preserving extended P3 precision; fall back
        // to RGBA16Float on A10/A11 P3 devices.
        const BOOL supportsBGR10XR = [_metalDevice supportsFamily:MTLGPUFamilyApple5];
        _activePixelFormat = supportsBGR10XR ? MTLPixelFormatBGR10_XR : MTLPixelFormatRGBA16Float;
        ml.pixelFormat = _activePixelFormat;
        ml.colorspace = _p3ColorSpace;
        if (@available(iOS 16.0, *)) {
            ml.wantsExtendedDynamicRangeContent = NO;
        }
    } else {
        // Graceful fallback for older sRGB-only displays
        _activePixelFormat = MTLPixelFormatBGRA8Unorm;
        ml.pixelFormat = _activePixelFormat;
        ml.colorspace = _srgbColorSpace;
    }

    [self rebuildPipelineForActivePixelFormat];
    [self updateDrawableSize];
}

- (void)rebuildPipelineForActivePixelFormat {
    if (!_metalDevice || !_shaderLibrary) return;
    MTLRenderPipelineDescriptor *desc = [[MTLRenderPipelineDescriptor alloc] init];
    desc.vertexFunction = [_shaderLibrary newFunctionWithName:@"koma_ios_canvas_vs"];
    desc.fragmentFunction = [_shaderLibrary newFunctionWithName:@"koma_ios_canvas_fs"];
    desc.colorAttachments[0].pixelFormat = _activePixelFormat;

    NSError *err = nil;
    _pipelineState = [_metalDevice newRenderPipelineStateWithDescriptor:desc error:&err];
    if (!_pipelineState) {
        NSLog(@"[KomaIOSCanvasView] Failed to build pipeline for format %lu: %@",
              (unsigned long)_activePixelFormat, err);
    }
}

- (void)traitCollectionDidChange:(nullable UITraitCollection *)previousTraitCollection {
    [super traitCollectionDidChange:previousTraitCollection];
    if (!previousTraitCollection ||
        previousTraitCollection.displayGamut != self.traitCollection.displayGamut ||
        previousTraitCollection.displayScale != self.traitCollection.displayScale) {
        [self configureForCurrentDisplayGamut];
        [self renderNow];
    }
}

- (void)layoutSubviews {
    [super layoutSubviews];
    [self updateDrawableSize];
    [self renderNow];
}

- (void)updateDrawableSize {
    CGFloat scale = self.window.screen.nativeScale > 0 ? self.window.screen.nativeScale : self.contentScaleFactor;
    if (scale <= 0.0) scale = 2.0;
    self.metalLayer.contentsScale = scale;
    CGSize sz = CGSizeMake(std::max<CGFloat>(1.0, std::round(self.bounds.size.width * scale)),
                           std::max<CGFloat>(1.0, std::round(self.bounds.size.height * scale)));
    if (!CGSizeEqualToSize(self.metalLayer.drawableSize, sz)) {
        self.metalLayer.drawableSize = sz;
    }
}

- (void)renderNow {
    if (!_metalDevice || !_commandQueue || !_pipelineState) return;

    @autoreleasepool {
        id<CAMetalDrawable> drawable = [self.metalLayer nextDrawable];
        if (!drawable) return;

        MTLRenderPassDescriptor *rpd = [MTLRenderPassDescriptor renderPassDescriptor];
        rpd.colorAttachments[0].texture = drawable.texture;
        rpd.colorAttachments[0].loadAction = MTLLoadActionClear;
        rpd.colorAttachments[0].storeAction = MTLStoreActionStore;
        rpd.colorAttachments[0].clearColor = MTLClearColorMake(0.018, 0.018, 0.018, 1.0);

        id<MTLCommandBuffer> cmd = [_commandQueue commandBuffer];
        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:rpd];

        if (_displayTexture) {
            const float vw = static_cast<float>(drawable.texture.width);
            const float vh = static_cast<float>(drawable.texture.height);
            const float iw = static_cast<float>(_displayTexture.width);
            const float ih = static_cast<float>(_displayTexture.height);

            IOSViewportUniforms u{};
            u.inputColorSpace = static_cast<uint32_t>(_inputColorSpace);
            u.inputIsLinear = _inputIsLinear ? 1u : 0u;
            u.outputIsSrgbFallback = _isWideGamutP3Active ? 0u : 1u;
            u.compareEnabled = (_compareEnabled && _compareTexture != nil) ? 1u : 0u;
            u.splitRatio = std::min(std::max(_splitRatio, 0.0f), 1.0f);
            u.zoomScale = std::max(_zoomScale, 0.05f);
            u.aspectRatio = (iw / std::max(ih, 1.0f)) / std::max(vw / std::max(vh, 1.0f), 1e-4f);
            u.panX = static_cast<float>(_panOffset.x);
            u.panY = static_cast<float>(_panOffset.y);
            u.viewWidth = vw;

            [enc setRenderPipelineState:_pipelineState];
            [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
            [enc setFragmentTexture:_displayTexture atIndex:0];
            [enc setFragmentTexture:(_compareTexture ? _compareTexture : _fallbackTex) atIndex:1];
            [enc setFragmentSamplerState:_linearSampler atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        }

        [enc endEncoding];
        [cmd presentDrawable:drawable];
        [cmd commit];
    }
}

@end

#endif // TARGET_OS_IPHONE
