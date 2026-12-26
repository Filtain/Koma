#pragma once
#import <Foundation/Foundation.h>
#include <algorithm>
#include <array>
#include <signal.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <cmath>
#include <vector>

namespace KomaRawLight {
inline float luminance(const float* rgb) {
    return std::max(0.f, .2126f*rgb[0]+.7152f*rgb[1]+.0722f*rgb[2]);
}

// Compute CIE 1931 xy chromaticity for correlated color temperature T in [2000, 12000]K
// using Kang/Kim/Hernandez-Andres Planckian locus polynomial, plus Duv tint offset.
inline void cct_tint_to_xy(double tempK, double tint, double& outX, double& outY) {
    double T = std::clamp(tempK, 2000.0, 12000.0);
    double invT = 1000.0 / T;
    double x = 0.0;
    if (T <= 4000.0) {
        x = -0.2661239 * invT * invT * invT - 0.2343589 * invT * invT + 0.8776956 * invT + 0.179910;
    } else {
        x = -3.0258469 * invT * invT * invT + 2.1070379 * invT * invT + 0.2226347 * invT + 0.240390;
    }
    double y = 0.0;
    if (T <= 2222.0) {
        y = -1.1063814 * x * x * x - 1.34811020 * x * x + 2.18555832 * x - 0.20219683;
    } else if (T <= 4000.0) {
        y = -0.9549476 * x * x * x - 1.37418593 * x * x + 2.09137015 * x - 0.16748867;
    } else {
        y =  3.0817580 * x * x * x - 5.87338670 * x * x + 3.75112997 * x - 0.37001483;
    }
    // Positive tint shifts toward magenta (-Duv in CIE uv -> lower y, slight +x);
    // negative tint shifts toward green (+Duv -> higher y).
    double duv = -std::clamp(tint, -100.0, 100.0) * 0.00032;
    // Approximate normal to Planckian locus in xy near daylight
    outX = std::clamp(x - duv * 0.42, 0.18, 0.58);
    outY = std::clamp(y + duv * 0.91, 0.18, 0.50);
}

// Compute 3x3 linear sRGB Bradford chromatic adaptation matrix shifting camera WB
// relative to a 5500K / 0-tint neutral anchor.
// Semantics match Lightroom/Capture One RAW WB:
//   tempK > 5500 -> warmer (amber); tempK < 5500 -> cooler (blue)
//   tint  > 0    -> magenta;        tint  < 0    -> green
inline std::array<float, 9> wb_bradford_matrix(float tempK, float tint) {
    // Anchor at 5500K neutral daylight; tempK <= 0 means "As Shot" (use 5500K anchor)
    double targetK = (tempK >= 2000.f && tempK <= 12000.f) ? double(tempK) : 5500.0;
    double targetTint = std::clamp(double(tint), -100.0, 100.0);

    // Standard RAW WB semantics: higher Kelvin (e.g. 8000K shade) assumes a cooler blue
    // source illuminant, so adapting srcW(targetK, -targetTint) -> dstW(5500K, 0) boosts
    // red/amber (warmer photo); lower Kelvin (e.g. 3200K tungsten) cools the photo.
    // Positive tint shifts srcW greener (+Duv) so adaptation shifts the image toward magenta (+a*).
    double xRef, yRef, xAssumed, yAssumed;
    cct_tint_to_xy(5500.0, 0.0, xRef, yRef);
    cct_tint_to_xy(targetK, -targetTint, xAssumed, yAssumed);

    auto xyToXYZ = [](double x, double y) -> std::array<double, 3> {
        return {x / y, 1.0, (1.0 - x - y) / y};
    };
    auto srcW = xyToXYZ(xAssumed, yAssumed);
    auto dstW = xyToXYZ(xRef, yRef);

    // Bradford cone response matrix M_B and inverse M_B^-1
    constexpr double MB[3][3] = {
        { 0.8951000,  0.2664000, -0.1614000},
        {-0.7502000,  1.7135000,  0.0367000},
        { 0.0389000, -0.0685000,  1.0296000}
    };
    constexpr double MBinv[3][3] = {
        { 0.9869929, -0.1470543,  0.1599627},
        { 0.4323053,  0.5183603,  0.0492912},
        {-0.0085287,  0.0400428,  0.9684867}
    };
    // Linear sRGB (D65) <-> XYZ
    constexpr double RGB2XYZ[3][3] = {
        {0.4124564, 0.3575761, 0.1804375},
        {0.2126729, 0.7151522, 0.0721750},
        {0.0193339, 0.1191920, 0.9503041}
    };
    constexpr double XYZ2RGB[3][3] = {
        { 3.2404542, -1.5371385, -0.4985314},
        {-0.9692660,  1.8760108,  0.0415560},
        { 0.0556434, -0.2040259,  1.0572252}
    };

    auto mul3v = [](const double M[3][3], const std::array<double, 3>& v) -> std::array<double, 3> {
        return {
            M[0][0]*v[0] + M[0][1]*v[1] + M[0][2]*v[2],
            M[1][0]*v[0] + M[1][1]*v[1] + M[1][2]*v[2],
            M[2][0]*v[0] + M[2][1]*v[1] + M[2][2]*v[2]
        };
    };
    auto mul3m = [](const double A[3][3], const double B[3][3], double out[3][3]) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                out[i][j] = A[i][0]*B[0][j] + A[i][1]*B[1][j] + A[i][2]*B[2][j];
    };

    auto srcCone = mul3v(MB, srcW);
    auto dstCone = mul3v(MB, dstW);
    double D[3][3] = {
        {dstCone[0] / std::max(srcCone[0], 1e-6), 0.0, 0.0},
        {0.0, dstCone[1] / std::max(srcCone[1], 1e-6), 0.0},
        {0.0, 0.0, dstCone[2] / std::max(srcCone[2], 1e-6)}
    };
    double tmp1[3][3], catXYZ[3][3], tmp2[3][3], catRGB[3][3];
    mul3m(D, MB, tmp1);
    mul3m(MBinv, tmp1, catXYZ);
    mul3m(catXYZ, RGB2XYZ, tmp2);
    mul3m(XYZ2RGB, tmp2, catRGB);

    // Normalize overall luminance gain so neutral gray keeps its exposure
    double lumaGain = 0.2126 * (catRGB[0][0]+catRGB[0][1]+catRGB[0][2])
                    + 0.7152 * (catRGB[1][0]+catRGB[1][1]+catRGB[1][2])
                    + 0.0722 * (catRGB[2][0]+catRGB[2][1]+catRGB[2][2]);
    double invLuma = lumaGain > 1e-4 ? (1.0 / lumaGain) : 1.0;

    std::array<float, 9> out{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            out[i * 3 + j] = static_cast<float>(catRGB[i][j] * invLuma);
    return out;
}

// Apply linear RAW Kelvin/Tint chromatic adaptation in-place before film development.
inline void apply_wb_kelvin_tint(float* rgba, size_t count, float tempK, float tint) {
    const bool hasTemp = (tempK >= 2000.f && tempK <= 12000.f && std::fabs(tempK - 5500.f) > 1.f);
    const bool hasTint = (std::fabs(tint) > 0.01f);
    if (!rgba || !count || (!hasTemp && !hasTint)) return;
    auto m = wb_bradford_matrix(tempK, tint);
    for (size_t i = 0; i < count; ++i) {
        float* p = rgba + 4 * i;
        float r = p[0], g = p[1], b = p[2];
        p[0] = m[0]*r + m[1]*g + m[2]*b;
        p[1] = m[3]*r + m[4]*g + m[5]*b;
        p[2] = m[6]*r + m[7]*g + m[8]*b;
    }
}

// A bright, sunlit background and dark foreground can call for very different
// gains. Estimate once on the original preview, then reuse it for exports.
// Leave low-key night scenes and isolated points of light to the night meter.
inline float trim(const float* rgba, size_t count, float ev) {
    if (!rgba || !count || ev<=0.f) return 0.f;
    const size_t step=std::max<size_t>(count/120000,1);
    std::vector<float> y;
    y.reserve(1+count/step);
    size_t lit=0;
    for (size_t i=0;i<count;i+=step) {
        float sample=luminance(rgba+4*i);
        y.push_back(sample);
        if (sample>.16f) ++lit;
    }
    float day=std::clamp((float(lit)/float(y.size())-.01f)/.04f,0.f,1.f);
    if (day<=0.f) return 0.f;
    auto pos=y.begin()+size_t(.99*(y.size()-1));
    std::nth_element(y.begin(),pos,y.end());
    float limit=std::max(0.f,std::log2(.90f/std::max(*pos,1.e-4f)));
    return std::clamp(ev-limit,0.f,2.25f)*day*day*(3.f-2.f*day);
}

// Only attenuate the automatic positive gain above metered middle gray.
// Common RGB scaling keeps chromaticity intact. In stops, smoothstep has a
// maximum slope of 1.5, so 1 - 1.5*t/(2 + .875*t) stays positive up to t=2.25.
inline void protect(float* rgba,size_t count,float ev,float stops) {
    if (stops<=0.f) return;
    const float span=2.f+.875f*stops;
    const float lo=.18f*std::exp2(-ev), hi=lo*std::exp2(span);
    const float inverseSpan=1.f/span;
    float maxTrim=std::exp2(-stops);
    for (size_t i=0;i<count;++i) {
        float* p=rgba+4*i;
        float y=luminance(p);
        if (y<=lo) continue;
        float gain=maxTrim;
        if (y<hi) {
            float u=std::log2(y/lo)*inverseSpan;
            gain=std::exp2(-stops*u*u*(3.f-2.f*u));
        }
        p[0]*=gain; p[1]*=gain; p[2]*=gain;
    }
}

// Multi-mode linear RAW highlight recovery:
//   mode 0 = Default physical highlight protection (existing behavior when balanceDaylight)
//   mode 1 = Soft shoulder roll-off + gentle highlight chroma desaturation
//   mode 2 = Deep recovery: partial-channel ratio reconstruction + extended highlight shoulder
//   mode 3 = Raw clip (bypass automatic highlight trim)
inline void recover_highlights(float* rgba, size_t count, float ev, float stops, bool balanceDaylight, int mode) {
    if (!rgba || !count || mode == 3) return;
    if (mode == 0) {
        if (balanceDaylight) protect(rgba, count, ev, stops);
        return;
    }
    const bool deep = (mode == 2);
    // First apply base daylight trim if requested, boosted slightly for deep recovery
    const float effectiveStops = balanceDaylight ? stops : (deep ? std::max(stops, 0.85f) : std::max(stops, 0.45f));
    if (effectiveStops > 0.f) protect(rgba, count, ev, effectiveStops);

    // Compute scene-referred highlight shoulder threshold relative to metered middle gray
    const float mid = 0.18f * std::exp2(-ev);
    const float shoulderLo = mid * (deep ? 2.2f : 3.0f);   // ~+1.1 to +1.6 EV above middle gray
    const float clipEst    = mid * (deep ? 4.2f : 5.2f);   // near sensor white
    const float rollK      = deep ? 0.68f : 0.38f;
    const float desatAmt   = deep ? 0.42f : 0.22f;

    for (size_t i = 0; i < count; ++i) {
        float* p = rgba + 4 * i;
        float r = p[0], g = p[1], b = p[2];
        float maxC = std::max({r, g, b});
        if (maxC <= shoulderLo) continue;

        float minC = std::max(0.f, std::min({r, g, b}));
        float y = luminance(p);

        // In deep mode, detect partial-channel clipping (high channel divergence near clipEst)
        // and reconstruct clipped highlights smoothly toward luminance-consistent neutral rolloff
        if (deep && maxC > clipEst * 0.85f && maxC > minC * 1.15f) {
            float clipT = std::clamp((maxC - clipEst * 0.85f) / std::max(clipEst * 0.65f, 1e-4f), 0.f, 1.f);
            float s = clipT * clipT * (3.f - 2.f * clipT);
            // Pull extreme clipped spikes down toward luminance without raising pixel brightness
            float target = std::min(y, 0.5f * (minC + maxC));
            r = r + (target - r) * (0.48f * s);
            g = g + (target - g) * (0.48f * s);
            b = b + (target - b) * (0.48f * s);
            y = std::max(0.f, 0.2126f*r + 0.7152f*g + 0.0722f*b);
        }

        // Smooth asymptotic shoulder compression above shoulderLo
        float excess = std::max(0.f, y - shoulderLo);
        if (excess > 0.f) {
            float compressedY = shoulderLo + excess / (1.f + rollK * (excess / std::max(shoulderLo, 1e-4f)));
            float scale = compressedY / std::max(y, 1e-5f);
            r *= scale; g *= scale; b *= scale;

            // Gentle film-like highlight chroma roll-off avoids artificial magenta/cyan highlight rims
            float t = std::clamp(excess / std::max(shoulderLo * 2.5f, 1e-4f), 0.f, 1.f);
            float d = desatAmt * t * t * (3.f - 2.f * t);
            r = r + (compressedY - r) * d;
            g = g + (compressedY - g) * d;
            b = b + (compressedY - b) * d;
        }
        p[0] = r; p[1] = g; p[2] = b;
    }
}
}


// Concurrency limiter for external LibRaw helper processes: scales cleanly across
// Apple Silicon cores (2..4 concurrent processes) instead of serializing to 1.
// `inline` ensures a single process-wide semaphore shared across all translation units.
inline dispatch_semaphore_t koma_raw_semaphore(void) {
    static dispatch_semaphore_t sem = nullptr;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        NSUInteger cores = NSProcessInfo.processInfo.activeProcessorCount;
        long slots = std::clamp<long>(static_cast<long>(cores / 2), 2, 4);
        sem = dispatch_semaphore_create(slots);
    });
    return sem;
}

// Stream bounded chunks directly into the renderer buffer. A crash or short
// read must never publish a partly decoded frame.
static int koma_raw_ex(NSString* path, uint32_t edge, int librawHighlight, float** rgba, uint32_t* width, uint32_t* height) {
    NSURL* exe = [NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/Helpers/koma-raw"];
#ifdef KOMA_TEST_HELPERS
    exe = [NSURL fileURLWithPath:@(getenv("KOMA_TEST_HELPER"))];
#endif
    dispatch_semaphore_t slot = koma_raw_semaphore();
    dispatch_semaphore_wait(slot, DISPATCH_TIME_FOREVER);
    @try {
        NSTask* task = [NSTask new];
        task.executableURL = exe;
        if (librawHighlight >= 0 && librawHighlight != 2) {
            task.arguments = @[path, @(edge).stringValue, @(librawHighlight).stringValue];
        } else {
            task.arguments = @[path, @(edge).stringValue];
        }
        NSPipe* pipe = [NSPipe pipe];
        task.standardOutput = pipe;
        if (![task launchAndReturnError:nil]) return -1;
        __weak NSTask* weakTask = task;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,120*NSEC_PER_SEC),dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
            NSTask* active = weakTask;
            if (active.running) {
                pid_t pid = active.processIdentifier;
                [active terminate];
                if (pid > 0) {
                    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC),
                                   dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                        NSTask* still = weakTask;
                        if (still.running) kill(pid, SIGKILL);
                    });
                }
            }
        });
        int fd = pipe.fileHandleForReading.fileDescriptor;
        auto exact = [fd](void* data,size_t bytes) {
            auto* pos = static_cast<char*>(data);
            while (bytes) {
                ssize_t n = read(fd,pos,bytes);
                if (n<0 && errno==EINTR) continue;
                if (n<=0) return false;
                bytes -= n;
                pos += n;
            }
            return true;
        };
        uint32_t head[3]{};
        const bool headerOk = exact(head,sizeof head);
        const bool isRaw5 = headerOk && head[0]==0x35574152; // "RAW5" float32 ExtendedLinearSRGB RGBA
        const bool isRaw4 = headerOk && head[0]==0x34574152; // "RAW4" legacy uint16 linear sRGB RGBA
        bool ok = (isRaw5 || isRaw4) && head[1] && head[2] &&
            size_t(head[1])*head[2] <= 150000000 && (!edge || std::max(head[1],head[2])<=edge);
        size_t count = ok ? size_t(head[1])*head[2]*4 : 0;
        float* pixels = ok ? static_cast<float*>(malloc(count*sizeof(float))) : nullptr;
        if (pixels) {
            if (isRaw5) {
                for (size_t i=0; i<count;) {
                    const size_t n = std::min(count-i,size_t(16384));
                    if (!exact(pixels+i,n*sizeof(float))) { ok=false; break; }
                    i+=n;
                }
            } else {
                uint16_t block[16384];
                for (size_t i=0; i<count;) {
                    const size_t n = std::min(count-i,size_t(16384));
                    if (!exact(block,n*sizeof(uint16_t))) { ok=false; break; }
                    for (size_t j=0; j<n; ++j) pixels[i+j]=block[j]/65535.f;
                    i+=n;
                }
            }
        }
        [pipe.fileHandleForReading closeFile];
        [task waitUntilExit];
        if (!pixels || !ok || task.terminationStatus!=0) { free(pixels); return -2; }
        *rgba=pixels; *width=head[1]; *height=head[2];
        return 0;
    } @finally {
        dispatch_semaphore_signal(slot);
    }
}

static int koma_raw(NSString* path, uint32_t edge, float** rgba, uint32_t* width, uint32_t* height) {
    return koma_raw_ex(path, edge, 2, rgba, width, height);
}
