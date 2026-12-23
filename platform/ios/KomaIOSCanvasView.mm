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

static NSString *const kKomaIOSCanvasShaderSource = @R"(
#include <metal_stdlib>
using namespace metal;

struct IOSViewportUniforms {
    uint inputColorSpace;
    uint inputIsLinear;
    uint outputIsSrgbFallback;
    uint compareEnabled;
    float splitRatio;
    float zoomScale;
    float aspectRatio;
    float panX;
    float panY;
    float viewWidth;
    float _pad0;
    float _pad1;
};

struct VSOut {
    float4 position [[position]];
    float2 uv;
};

vertex VSOut koma_ios_canvas_vs(uint vid [[vertex_id]]) {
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
    if (cs == 5u) return y;
    float v = clamp(y, 0.0f, 1.0f);
    if (cs == 2u) return pow(v, 563.0f / 256.0f);
    if (cs == 3u) return (v < (1.0f / 32.0f)) ? (v / 16.0f) : pow(v, 1.8f);
    if (cs == 4u) {
        constexpr float alpha = 1.09929682680944f;
        constexpr float beta  = 0.018053968510807f;
        return (v < 4.5f * beta) ? (v / 4.5f) : pow((v + (alpha - 1.0f)) / alpha, 1.0f / 0.45f);
    }
    return (v <= 0.04045f) ? (v / 12.92f) : pow((v + 0.055f) / 1.055f, 2.4f);
}

static inline float srgb_oetf_1(float x) {
    float v = clamp(x, 0.0f, 1.0f);
    return (v <= 0.0031308f) ? (12.92f * v) : (1.055f * pow(v, 1.0f / 2.4f) - 0.055f);
}

static inline float3 to_xyz_d65(uint cs, float3 c) {
    if (cs == 1u || cs == 5u) {
        return float3(
            dot(c, float3(+0.4865709486f, +0.2656676932f, +0.1982172852f)),
            dot(c, float3(+0.2289745641f, +0.6917385218f, +0.0792869141f)),
            dot(c, float3(+0.0000000000f, +0.0451133819f, +1.0439443689f))
        );
    }
    if (cs == 2u) {
        return float3(
            dot(c, float3(+0.5766690429f, +0.1855582379f, +0.1882286462f)),
            dot(c, float3(+0.2973449753f, +0.6273635663f, +0.0752914585f)),
            dot(c, float3(+0.0270313614f, +0.0706888525f, +0.9913375368f))
        );
    }
    if (cs == 3u) {
        return float3(
            dot(c, float3(+0.7555849466f, +0.1127239959f, +0.0821469845f)),
            dot(c, float3(+0.2683182806f, +0.7151231912f, +0.0165585281f)),
            dot(c, float3(+0.0039159729f, -0.0129335507f, +1.0980753286f))
        );
    }
    if (cs == 4u) {
        return float3(
            dot(c, float3(+0.6369580483f, +0.1446169036f, +0.1688809752f)),
            dot(c, float3(+0.2627002120f, +0.6779980715f, +0.0593017165f)),
            dot(c, float3(+0.0000000000f, +0.0280726930f, +1.0609850577f))
        );
    }
    return float3(
        dot(c, float3(+0.4123907993f, +0.3575843394f, +0.1804807884f)),
        dot(c, float3(+0.2126390059f, +0.7151686788f, +0.0721923154f)),
        dot(c, float3(+0.0193308187f, +0.1191947798f, +0.9505321522f))
    );
}

static inline float3 xyz_to_lin_p3(float3 xyz) {
    return float3(
        dot(xyz, float3(+2.4934969119f, -0.9313836179f, -0.4027107845f)),
        dot(xyz, float3(-0.8294889696f, +1.7626640603f, +0.0236246858f)),
        dot(xyz, float3(+0.0358458302f, -0.0761723893f, +0.9568845240f))
    );
}

static inline float3 xyz_to_lin_srgb(float3 xyz) {
    return float3(
        dot(xyz, float3(+3.2409699419f, -1.5373831776f, -0.4986107603f)),
        dot(xyz, float3(-0.9692436363f, +1.8759675015f, +0.0415550574f)),
        dot(xyz, float3(+0.0556300797f, -0.2039769589f, +1.0569715142f))
    );
}

static inline float3 xyz_to_oklab(float3 xyz) {
    float3 lms = float3(
        dot(xyz, float3(+0.8190224426f, +0.3619062605f, -0.1288737860f)),
        dot(xyz, float3(+0.0329836559f, +0.9292868603f, +0.0361446659f)),
        dot(xyz, float3(+0.0481771938f, +0.2642395277f, +0.6335478283f))
    );
    float3 c = sign(lms) * pow(abs(lms), float3(1.0f / 3.0f));
    return float3(
        dot(c, float3(+0.2104542553f, +0.7936177850f, -0.0040720468f)),
        dot(c, float3(+1.9779984951f, -2.4285922050f, +0.4505937099f)),
        dot(c, float3(+0.0259040371f, +0.7827717662f, -0.8086757660f))
    );
}

static inline float3 oklab_to_xyz(float3 lab) {
    float3 c = float3(
        dot(lab, float3(+0.9999999985f, +0.3963377922f, +0.2158037581f)),
        dot(lab, float3(+1.0000000089f, -0.1055613423f, -0.0638541748f)),
        dot(lab, float3(+1.0000000547f, -0.0894841821f, -1.2914855379f))
    );
    float3 lms = c * c * c;
    return float3(
        dot(lms, float3(+1.2268798682f, -0.5578149935f, +0.2813910523f)),
        dot(lms, float3(-0.0405757473f, +1.1122868054f, -0.0717110581f)),
        dot(lms, float3(-0.0763729441f, -0.4214933224f, +1.5869240172f))
    );
}

static inline float3 fit_srgb_oklab(float3 xyz) {
    float3 direct = xyz_to_lin_srgb(xyz);
    if (all(direct >= 0.0f) && all(direct <= 1.0f)) return direct;
    float3 lab = xyz_to_oklab(xyz);
    if (lab.x <= 0.0f) return float3(0.0f);
    if (lab.x >= 1.0f) return float3(1.0f);
    float lo = 0.0f, hi = 1.0f;
    for (int i = 0; i < 12; ++i) {
        float t = 0.5f * (lo + hi);
        float3 v = xyz_to_lin_srgb(oklab_to_xyz(float3(lab.x, lab.yz * t)));
        if (all(v >= 0.0f) && all(v <= 1.0f)) lo = t; else hi = t;
    }
    return clamp(xyz_to_lin_srgb(oklab_to_xyz(float3(lab.x, lab.yz * lo))), 0.0f, 1.0f);
}

fragment float4 koma_ios_canvas_fs(
    VSOut in [[stage_in]],
    constant IOSViewportUniforms& U [[buffer(0)]],
    texture2d<float, access::sample> primaryTex [[texture(0)]],
    texture2d<float, access::sample> compareTex [[texture(1)]],
    sampler samp [[sampler(0)]]
) {
    float2 centered = in.uv - float2(0.5f, 0.5f);
    if (U.aspectRatio > 1.0f) centered.y *= U.aspectRatio;
    else if (U.aspectRatio > 0.0f) centered.x /= U.aspectRatio;
    float2 imgUV = centered / max(U.zoomScale, 0.05f) + float2(0.5f, 0.5f) - float2(U.panX, U.panY);
    if (any(imgUV < float2(0.0f)) || any(imgUV > float2(1.0f))) discard_fragment();

    bool useCompare = (U.compareEnabled != 0u) && (in.uv.x < U.splitRatio);
    float4 rgba = useCompare ? compareTex.sample(samp, imgUV) : primaryTex.sample(samp, imgUV);

    float3 lin = (U.inputIsLinear != 0u || U.inputColorSpace == 5u)
        ? rgba.rgb
        : float3(eotf_1(U.inputColorSpace, rgba.r),
                 eotf_1(U.inputColorSpace, rgba.g),
                 eotf_1(U.inputColorSpace, rgba.b));
    float3 xyz = to_xyz_d65(U.inputColorSpace, lin);

    float3 outRGB;
    if (U.outputIsSrgbFallback != 0u) {
        float3 srgbLin = fit_srgb_oklab(xyz);
        outRGB = float3(srgb_oetf_1(srgbLin.r), srgb_oetf_1(srgbLin.g), srgb_oetf_1(srgbLin.b));
    } else {
        outRGB = xyz_to_lin_p3(xyz);
    }

    if (U.compareEnabled != 0u) {
        float pxDist = fabs(in.uv.x - U.splitRatio) * max(U.viewWidth, 1.0f);
        if (pxDist < 1.5f) outRGB = mix(outRGB, float3(0.8f), 0.8f);
    }
    return float4(outRGB, rgba.a);
}
)";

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
        _shaderLibrary = [_metalDevice newLibraryWithSource:kKomaIOSCanvasShaderSource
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
