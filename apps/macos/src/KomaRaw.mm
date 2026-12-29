#import "KomaRaw.hpp"
#import <Foundation/Foundation.h>
#include <algorithm>
#include <array>
#include <signal.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <cmath>
#include <vector>

// Concurrency limiter for external LibRaw helper processes: scales cleanly across
// Apple Silicon cores (2..4 concurrent processes) instead of serializing to 1.
// `inline` ensures a single process-wide semaphore shared across all translation units.
static dispatch_semaphore_t koma_raw_semaphore(void) {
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
int koma_raw_ex(NSString* path, uint32_t edge, int librawHighlight, float** rgba, uint32_t* width, uint32_t* height) {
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

int koma_raw(NSString* path, uint32_t edge, float** rgba, uint32_t* width, uint32_t* height) {
    return koma_raw_ex(path, edge, 2, rgba, width, height);
}
