#pragma once
#import <Foundation/Foundation.h>
#include <algorithm>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>

#include <cmath>
#include <vector>

namespace KomaRawLight {
inline float luminance(const float* rgb) {
    return std::max(0.f, .2126f*rgb[0]+.7152f*rgb[1]+.0722f*rgb[2]);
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
}


// Stream bounded chunks directly into the renderer buffer. A crash or short
// read must never publish a partly decoded frame.
static int koma_raw(NSString* path, uint32_t edge, float** rgba, uint32_t* width, uint32_t* height) {
    NSURL* exe = [NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/Helpers/koma-raw"];
#ifdef KOMA_TEST_HELPERS
    exe = [NSURL fileURLWithPath:@(getenv("KOMA_TEST_HELPER"))];
#endif
    static dispatch_semaphore_t slot = dispatch_semaphore_create(1);
    dispatch_semaphore_wait(slot, DISPATCH_TIME_FOREVER);
    @try {
        NSTask* task = [NSTask new];
        task.executableURL = exe;
        task.arguments = @[path, @(edge).stringValue];
        NSPipe* pipe = [NSPipe pipe];
        task.standardOutput = pipe;
        if (![task launchAndReturnError:nil]) return -1;
        __weak NSTask* weakTask = task;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,120*NSEC_PER_SEC),dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
            NSTask* active = weakTask;
            if (active.running) [active terminate];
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
