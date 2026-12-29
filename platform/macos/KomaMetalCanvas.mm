#import "KomaMetalCanvasShader.hpp"
#import "KomaMetalCanvas.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace {

struct ViewportUniforms {
    uint32_t inputColorSpace;
    uint32_t inputIsLinear;
    uint32_t compareEnabled;
    float splitRatio;
    float zoomScale;
    float aspectRatio; // (imgW / imgH) / (viewW / viewH)
    float panX;
    float panY;
    float viewWidth;
    float viewHeight;
    float edrHeadroom;
    float _pad1;
};

// IEEE-754 float32 -> IEEE-754 binary16 conversion (portable across ARM64 & x86_64)
static inline uint16_t float32_to_fp16(float value) {
    uint32_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value), "float must be 32-bit");
    memcpy(&bits, &value, sizeof(bits));

    const uint32_t sign = (bits >> 16) & 0x8000u;
    int32_t exp = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127 + 15;
    uint32_t mant = bits & 0x007FFFFFu;

    if (exp <= 0) {
        if (exp < -10) return static_cast<uint16_t>(sign);
        mant = (mant | 0x00800000u) >> static_cast<uint32_t>(1 - exp);
        return static_cast<uint16_t>(sign | ((mant + 0x00001000u) >> 13));
    }
    if (exp >= 31) {
        if (exp == 143 && mant != 0) {
            return static_cast<uint16_t>(sign | 0x7E00u | (mant >> 13)); // NaN
        }
        return static_cast<uint16_t>(sign | 0x7C00u); // Inf
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10) | ((mant + 0x00001000u) >> 13));
}


} // namespace

@interface KomaMetalCanvasView () {
    id<MTLDevice> _metalDevice;
    id<MTLCommandQueue> _commandQueue;
    id<MTLRenderPipelineState> _pipelineState;
    id<MTLSamplerState> _linearSampler;
    id<MTLTexture> _fallbackWhiteTex;
    CGColorSpaceRef _extendedLinearP3;
    BOOL _observingWindow;
}
@end

@implementation KomaMetalCanvasView

- (instancetype)initWithFrame:(NSRect)frameRect {
    return [self initWithFrame:frameRect device:nil];
}

- (instancetype)initWithFrame:(NSRect)frameRect device:(nullable id<MTLDevice>)device {
    self = [super initWithFrame:frameRect];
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
    [self unregisterWindowNotifications];
    if (_extendedLinearP3) {
        CGColorSpaceRelease(_extendedLinearP3);
        _extendedLinearP3 = nullptr;
    }
}

- (void)commonInitWithDevice:(nullable id<MTLDevice>)device {
    _metalDevice = device ? device : MTLCreateSystemDefaultDevice();
    _inputColorSpace = KomaCanvasInputExtendedLinearP3;
    _inputIsLinear = YES;
    _compareEnabled = NO;
    _splitRatio = 0.5f;
    _zoomScale = 1.0f;
    _panOffset = CGPointZero;
    _surroundColor = MTLClearColorMake(0.018, 0.018, 0.018, 1.0);

    self.wantsLayer = YES;
    self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;

    _extendedLinearP3 = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearDisplayP3);
    [self configureMetalLayer];
    [self buildMetalPipeline];
}

- (CALayer *)makeBackingLayer {
    return [CAMetalLayer layer];
}

- (CAMetalLayer *)metalLayer {
    return (CAMetalLayer *)self.layer;
}

- (id<MTLDevice>)metalDevice {
    return _metalDevice;
}

- (void)configureMetalLayer {
    CAMetalLayer *ml = self.metalLayer;
    if (![ml isKindOfClass:[CAMetalLayer class]]) return;

    ml.device = _metalDevice;
    ml.pixelFormat = MTLPixelFormatRGBA16Float;
    ml.colorspace = _extendedLinearP3;
    // Accurate SDR paper-white P3 by default; when edrEnabled=YES unlock XDR highlight headroom.
    ml.wantsExtendedDynamicRangeContent = _edrEnabled;
    ml.framebufferOnly = YES;
    ml.displaySyncEnabled = YES;
    ml.opaque = YES;
    [self updateDrawableMetrics];
}

- (void)buildMetalPipeline {
    if (!_metalDevice) return;

    _commandQueue = [_metalDevice newCommandQueue];

    // Cache compiled render pipeline per Metal device so catalog switches never recompile shader source
    static id<MTLDevice> cachedDev = nil;
    static id<MTLRenderPipelineState> cachedPSO = nil;
    @synchronized([KomaMetalCanvasView class]) {
        if (cachedDev == _metalDevice && cachedPSO) {
            _pipelineState = cachedPSO;
        } else {
            NSError *err = nil;
            id<MTLLibrary> lib = [_metalDevice newLibraryWithSource:[@(kCanvasColorMSL) stringByAppendingString:kKomaMetalCanvasShaderSource]
                                                            options:nil
                                                              error:&err];
            if (!lib) {
                NSLog(@"[KomaMetalCanvasView] Failed to compile Metal viewport shader: %@", err);
                return;
            }
            MTLRenderPipelineDescriptor *desc = [[MTLRenderPipelineDescriptor alloc] init];
            desc.vertexFunction = [lib newFunctionWithName:@"koma_canvas_vs"];
            desc.fragmentFunction = [lib newFunctionWithName:@"koma_canvas_fs"];
            desc.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;

            _pipelineState = [_metalDevice newRenderPipelineStateWithDescriptor:desc error:&err];
            if (!_pipelineState) {
                NSLog(@"[KomaMetalCanvasView] Failed to create pipeline state: %@", err);
            } else {
                cachedDev = _metalDevice;
                cachedPSO = _pipelineState;
            }
        }
    }

    MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
    sd.minFilter = MTLSamplerMinMagFilterLinear;
    sd.magFilter = MTLSamplerMinMagFilterLinear;
    sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
    sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
    _linearSampler = [_metalDevice newSamplerStateWithDescriptor:sd];

    // 1x1 dummy texture so fragment shader slot 1 is always bound cleanly
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                  width:1
                                                                                 height:1
                                                                              mipmapped:NO];
    td.usage = MTLTextureUsageShaderRead;
    _fallbackWhiteTex = [_metalDevice newTextureWithDescriptor:td];
    const uint16_t zeroPx[4] = {0, 0, 0, 0x3C00};
    [_fallbackWhiteTex replaceRegion:MTLRegionMake2D(0, 0, 1, 1)
                         mipmapLevel:0
                           withBytes:zeroPx
                         bytesPerRow:sizeof(zeroPx)];
}

- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    [self unregisterWindowNotifications];
    if (self.window) {
        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        [nc addObserver:self
               selector:@selector(handleScreenOrBackingChange:)
                   name:NSWindowDidChangeScreenNotification
                 object:self.window];
        [nc addObserver:self
               selector:@selector(handleScreenOrBackingChange:)
                   name:NSWindowDidChangeBackingPropertiesNotification
                 object:self.window];
        _observingWindow = YES;
        [self updateDrawableMetrics];
        [self renderNow];
    }
}

- (void)unregisterWindowNotifications {
    if (_observingWindow) {
        [[NSNotificationCenter defaultCenter] removeObserver:self];
        _observingWindow = NO;
    }
}

- (void)handleScreenOrBackingChange:(NSNotification *)notification {
    (void)notification;
    [self updateDrawableMetrics];
    [self renderNow];
}

- (void)setEdrEnabled:(BOOL)edrEnabled {
    if (_edrEnabled == edrEnabled) return;
    _edrEnabled = edrEnabled;
    CAMetalLayer *ml = self.metalLayer;
    if ([ml isKindOfClass:[CAMetalLayer class]]) {
        ml.wantsExtendedDynamicRangeContent = edrEnabled;
    }
    [self renderNow];
}

- (void)setFrameSize:(NSSize)newSize {
    [super setFrameSize:newSize];
    [self updateDrawableMetrics];
    [self renderNow];
}

- (void)updateDrawableMetrics {
    CAMetalLayer *ml = self.metalLayer;
    if (![ml isKindOfClass:[CAMetalLayer class]]) return;

    CGFloat scale = self.window ? self.window.backingScaleFactor : 2.0;
    if (scale <= 0.0) scale = 1.0;
    ml.contentsScale = scale;

    CGSize boundsSize = self.bounds.size;
    CGSize drawableSize = CGSizeMake(std::max<CGFloat>(1.0, std::round(boundsSize.width * scale)),
                                     std::max<CGFloat>(1.0, std::round(boundsSize.height * scale)));
    if (!CGSizeEqualToSize(ml.drawableSize, drawableSize)) {
        ml.drawableSize = drawableSize;
    }
}

+ (id<MTLTexture>)textureWithDevice:(id<MTLDevice>)device rgba:(const float*)rgba
                              width:(uint32_t)width height:(uint32_t)height {
    if (!device || !rgba || width == 0 || height == 0) return nil;

    const BOOL canFilterFP32 = [device supports32BitFloatFiltering];
    const MTLPixelFormat fmt = canFilterFP32 ? MTLPixelFormatRGBA32Float : MTLPixelFormatRGBA16Float;

    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt
                                                                                  width:width
                                                                                 height:height
                                                                              mipmapped:NO];
    td.usage = MTLTextureUsageShaderRead;
#if TARGET_OS_OSX
    td.storageMode = MTLStorageModeManaged;
#else
    td.storageMode = MTLStorageModeShared;
#endif

    id<MTLTexture> tex = [device newTextureWithDescriptor:td];
    if (!tex) return nil;

    if (canFilterFP32) {
        [tex replaceRegion:MTLRegionMake2D(0, 0, width, height)
               mipmapLevel:0
                 withBytes:rgba
               bytesPerRow:static_cast<NSUInteger>(width) * 4u * sizeof(float)];
    } else {
        const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
        std::vector<uint16_t> halfBuf(count);
        for (size_t i = 0; i < count; ++i) {
            halfBuf[i] = float32_to_fp16(rgba[i]);
        }
        [tex replaceRegion:MTLRegionMake2D(0, 0, width, height)
               mipmapLevel:0
                 withBytes:halfBuf.data()
               bytesPerRow:static_cast<NSUInteger>(width) * 4u * sizeof(uint16_t)];
    }

    return tex;
}

- (BOOL)uploadRGBAFloat32Buffer:(const float *)rgba
                          width:(uint32_t)width
                         height:(uint32_t)height
                      isCompare:(BOOL)isCompare {
    id<MTLTexture> tex = [KomaMetalCanvasView textureWithDevice:_metalDevice rgba:rgba width:width height:height];
    if (!tex) return NO;
    if (isCompare) {
        _compareTexture = tex;
    } else {
        _displayTexture = tex;
    }
    [self renderNow];
    return YES;
}

- (void)renderNow {
    if (!_metalDevice || !_commandQueue || !_pipelineState) return;
    CAMetalLayer *ml = self.metalLayer;
    if (![ml isKindOfClass:[CAMetalLayer class]]) return;

    @autoreleasepool {
        id<CAMetalDrawable> drawable = [ml nextDrawable];
        if (!drawable) return;

        MTLRenderPassDescriptor *rpd = [MTLRenderPassDescriptor renderPassDescriptor];
        rpd.colorAttachments[0].texture = drawable.texture;
        rpd.colorAttachments[0].loadAction = MTLLoadActionClear;
        rpd.colorAttachments[0].storeAction = MTLStoreActionStore;
        rpd.colorAttachments[0].clearColor = _surroundColor;

        id<MTLCommandBuffer> cmd = [_commandQueue commandBuffer];
        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:rpd];

        if (_displayTexture) {
            const float vw = static_cast<float>(drawable.texture.width);
            const float vh = static_cast<float>(drawable.texture.height);
            const float iw = static_cast<float>(_displayTexture.width);
            const float ih = static_cast<float>(_displayTexture.height);
            const float viewAspect = vw / std::max(vh, 1.0f);
            const float imgAspect  = iw / std::max(ih, 1.0f);

            ViewportUniforms u{};
            u.inputColorSpace = static_cast<uint32_t>(_inputColorSpace);
            u.inputIsLinear = _inputIsLinear ? 1u : 0u;
            u.compareEnabled = (_compareEnabled && _compareTexture != nil) ? 1u : 0u;
            u.splitRatio = std::min(std::max(_splitRatio, 0.0f), 1.0f);
            u.zoomScale = std::max(_zoomScale, 0.05f);
            u.aspectRatio = imgAspect / std::max(viewAspect, 1e-4f);
            u.panX = static_cast<float>(_panOffset.x);
            u.panY = static_cast<float>(_panOffset.y);
            u.viewWidth = vw;
            u.viewHeight = vh;
            float headroom = 1.0f;
            if (_edrEnabled) {
                NSScreen *scr = self.window.screen ?: [NSScreen mainScreen];
                CGFloat maxCur = scr ? scr.maximumExtendedDynamicRangeColorComponentValue : 1.0;
                headroom = std::clamp(static_cast<float>(maxCur), 1.0f, 3.0f);
            }
            u.edrHeadroom = headroom;

            [enc setRenderPipelineState:_pipelineState];
            [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
            [enc setFragmentTexture:_displayTexture atIndex:0];
            [enc setFragmentTexture:(_compareTexture ? _compareTexture : _fallbackWhiteTex) atIndex:1];
            [enc setFragmentSamplerState:_linearSampler atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        }

        [enc endEncoding];
        [cmd presentDrawable:drawable];
        [cmd commit];
    }
}

- (NSString *)currentDisplaySummary {
    NSScreen *screen = self.window.screen ?: [NSScreen mainScreen];
    if (!screen) {
        return @"macOS Display: unavailable (offscreen)";
    }
    NSString *csName = screen.colorSpace.localizedName ?: @"Unknown";
    CGFloat maxEdr = screen.maximumPotentialExtendedDynamicRangeColorComponentValue;
    CGFloat scale = screen.backingScaleFactor;
    return [NSString stringWithFormat:@"macOS ColorSync Canvas | Screen='%@' Scale=%.1fx MaxEDR=%.2f | Layer=RGBA16Float ExtendedLinearP3 (%@)",
            csName, scale, maxEdr, _edrEnabled ? @"XDR EDR Active" : @"SDR paper-white"];
}

@end
