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

static NSString *const kKomaMetalCanvasShaderSource = @R"(
#include <metal_stdlib>
using namespace metal;

struct ViewportUniforms {
    uint inputColorSpace;
    uint inputIsLinear;
    uint compareEnabled;
    float splitRatio;
    float zoomScale;
    float aspectRatio;
    float panX;
    float panY;
    float viewWidth;
    float viewHeight;
    float edrHeadroom;
    float _pad1;
};

struct VSOut {
    float4 position [[position]];
    float2 uv;
};

vertex VSOut koma_canvas_vs(uint vid [[vertex_id]]) {
    constexpr float2 pos[3] = {
        float2(-1.0f, -1.0f),
        float2( 3.0f, -1.0f),
        float2(-1.0f,  3.0f),
    };
    VSOut out;
    out.position = float4(pos[vid], 0.0f, 1.0f);
    out.uv = float2(pos[vid].x * 0.5f + 0.5f, 0.5f - pos[vid].y * 0.5f);
    return out;
}

static inline float eotf_1(uint cs, float y) {
    if (cs == 5u) return y; // ExtendedLinearP3
    float v = clamp(y, 0.0f, 1.0f);
    if (cs == 2u) return pow(v, 563.0f / 256.0f); // AdobeRGB
    if (cs == 3u) return (v < (1.0f / 32.0f)) ? (v / 16.0f) : pow(v, 1.8f); // ProPhoto
    if (cs == 4u) { // Rec.2020
        constexpr float alpha = 1.09929682680944f;
        constexpr float beta  = 0.018053968510807f;
        return (v < 4.5f * beta) ? (v / 4.5f) : pow((v + (alpha - 1.0f)) / alpha, 1.0f / 0.45f);
    }
    // sRGB / Display P3
    return (v <= 0.04045f) ? (v / 12.92f) : pow((v + 0.055f) / 1.055f, 2.4f);
}

static inline float3 to_xyz_d65(uint cs, float3 c) {
    if (cs == 1u || cs == 5u) { // Display P3 / ExtendedLinearP3
        return float3(
            dot(c, float3(+0.4865709486f, +0.2656676932f, +0.1982172852f)),
            dot(c, float3(+0.2289745641f, +0.6917385218f, +0.0792869141f)),
            dot(c, float3(+0.0000000000f, +0.0451133819f, +1.0439443689f))
        );
    }
    if (cs == 2u) { // Adobe RGB
        return float3(
            dot(c, float3(+0.5766690429f, +0.1855582379f, +0.1882286462f)),
            dot(c, float3(+0.2973449753f, +0.6273635663f, +0.0752914585f)),
            dot(c, float3(+0.0270313614f, +0.0706888525f, +0.9913375368f))
        );
    }
    if (cs == 3u) { // ProPhoto (Bradford adapted D50 -> D65)
        return float3(
            dot(c, float3(+0.7555849466f, +0.1127239959f, +0.0821469845f)),
            dot(c, float3(+0.2683182806f, +0.7151231912f, +0.0165585281f)),
            dot(c, float3(+0.0039159729f, -0.0129335507f, +1.0980753286f))
        );
    }
    if (cs == 4u) { // Rec.2020
        return float3(
            dot(c, float3(+0.6369580483f, +0.1446169036f, +0.1688809752f)),
            dot(c, float3(+0.2627002120f, +0.6779980715f, +0.0593017165f)),
            dot(c, float3(+0.0000000000f, +0.0280726930f, +1.0609850577f))
        );
    }
    // sRGB
    return float3(
        dot(c, float3(+0.4123907993f, +0.3575843394f, +0.1804807884f)),
        dot(c, float3(+0.2126390059f, +0.7151686788f, +0.0721923154f)),
        dot(c, float3(+0.0193308187f, +0.1191947798f, +0.9505321522f))
    );
}

static inline float3 xyz_d65_to_lin_p3(float3 xyz) {
    return float3(
        dot(xyz, float3(+2.4934969119f, -0.9313836179f, -0.4027107845f)),
        dot(xyz, float3(-0.8294889696f, +1.7626640603f, +0.0236246858f)),
        dot(xyz, float3(+0.0358458302f, -0.0761723893f, +0.9568845240f))
    );
}

fragment float4 koma_canvas_fs(
    VSOut in [[stage_in]],
    constant ViewportUniforms& U [[buffer(0)]],
    texture2d<float, access::sample> primaryTex [[texture(0)]],
    texture2d<float, access::sample> compareTex [[texture(1)]],
    sampler samp [[sampler(0)]]
) {
    float2 centered = in.uv - float2(0.5f, 0.5f);
    if (U.aspectRatio > 1.0f) {
        centered.y *= U.aspectRatio;
    } else if (U.aspectRatio > 0.0f) {
        centered.x /= U.aspectRatio;
    }
    float zoom = max(U.zoomScale, 0.05f);
    float2 imgUV = centered / zoom + float2(0.5f, 0.5f) - float2(U.panX, U.panY);

    if (any(imgUV < float2(0.0f)) || any(imgUV > float2(1.0f))) {
        discard_fragment();
    }

    bool useCompare = (U.compareEnabled != 0u) && (in.uv.x < U.splitRatio);
    float4 rgba = useCompare ? compareTex.sample(samp, imgUV) : primaryTex.sample(samp, imgUV);

    float3 lin = (U.inputIsLinear != 0u || U.inputColorSpace == 5u)
        ? rgba.rgb
        : float3(eotf_1(U.inputColorSpace, rgba.r),
                 eotf_1(U.inputColorSpace, rgba.g),
                 eotf_1(U.inputColorSpace, rgba.b));

    float3 linP3 = (U.inputColorSpace == 1u || U.inputColorSpace == 5u)
        ? lin
        : xyz_d65_to_lin_p3(to_xyz_d65(U.inputColorSpace, lin));

    if (U.edrHeadroom > 1.01f) {
        // Optical projector / slide lightbox XDR highlight expansion:
        // keep skin and midtones anchored strictly at SDR paper-white (Y <= 0.70),
        // smoothly expanding specular highlights and optical halation into XDR headroom.
        float lum = dot(max(linP3, float3(0.0f)), float3(0.2289745641f, 0.6917385218f, 0.0792869141f));
        float t = clamp((lum - 0.70f) / 0.30f, 0.0f, 1.0f);
        float knee = t * t * (3.0f - 2.0f * t);
        float boost = 1.0f + (U.edrHeadroom - 1.0f) * 0.80f * pow(knee, 1.4f);
        linP3 *= boost;
    }

    if (U.compareEnabled != 0u) {
        float pxDist = fabs(in.uv.x - U.splitRatio) * max(U.viewWidth, 1.0f);
        if (pxDist < 1.0f) {
            linP3 = mix(linP3, float3(0.75f), 0.8f);
        }
    }
    return float4(linP3, rgba.a);
}
)";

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
            id<MTLLibrary> lib = [_metalDevice newLibraryWithSource:kKomaMetalCanvasShaderSource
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

- (BOOL)uploadRGBAFloat32Buffer:(const float *)rgba
                          width:(uint32_t)width
                         height:(uint32_t)height
                      isCompare:(BOOL)isCompare {
    if (!_metalDevice || !rgba || width == 0 || height == 0) return NO;

    const BOOL canFilterFP32 = [_metalDevice supports32BitFloatFiltering];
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

    id<MTLTexture> tex = [_metalDevice newTextureWithDescriptor:td];
    if (!tex) return NO;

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
