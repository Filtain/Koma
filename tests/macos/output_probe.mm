// Exercise the production output shader on synthetic working pixels, including
// non-finite inputs that the photographic pipeline normally filters upstream.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "koma_gpu_params.hpp"
#include "koma_measurement.hpp"
#include <array>
#include <cstdio>
#include <cstring>

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc != 2) return 2;
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) return 77;
        NSError* error = nil;
        NSString* source = [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:&error];
        id<MTLLibrary> library = source ? [device newLibraryWithSource:source options:nil error:&error] : nil;
        auto pipeline = [&](NSString* name) -> id<MTLComputePipelineState> {
            id<MTLFunction> fn = [library newFunctionWithName:name];
            NSError* err = nil;
            id<MTLComputePipelineState> p = fn ? [device newComputePipelineStateWithFunction:fn error:&err] : nil;
            if (!p) std::fprintf(stderr, "%s\n", (err ?: error).localizedDescription.UTF8String ?: "Missing Metal kernel");
            return p;
        };
        auto transform = pipeline(@"k_output_transform");
        auto histogram = pipeline(@"k_histogram_256");
        if (!transform || !histogram) return 3;
        auto queue = [device newCommandQueue];
        auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
                                                                       width:16 height:16 mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        auto src = [device newTextureWithDescriptor:desc];
        auto dst = [device newTextureWithDescriptor:desc];
        auto bins = [device newBufferWithLength:1026 * sizeof(uint32_t) options:MTLResourceStorageModeShared];
        std::array<float, 256 * 4> pixels{};
        if (!queue || !src || !dst || !bins || std::fread(pixels.data(), sizeof(float), pixels.size(), stdin) != pixels.size())
            return 4;
        const auto region = MTLRegionMake2D(0, 0, 16, 16);
        const size_t stride = 16 * 4 * sizeof(float);
        [src replaceRegion:region mipmapLevel:0 withBytes:pixels.data() bytesPerRow:stride];

        for (uint32_t target = 0; target < 7; ++target) for (uint32_t proof = 0; proof < 6; ++proof) {
            @autoreleasepool {
                const uint32_t cs = target == 6 ? 5 : target;
                const koma::MetalOutputParams params{16, 16, 1, cs, proof, 9, target == 6, 0};
                auto cb = [queue commandBuffer];
                auto enc = [cb computeCommandEncoder];
                [enc setComputePipelineState:transform];
                [enc setTexture:src atIndex:0];
                [enc setTexture:dst atIndex:1];
                [enc setBytes:&params length:sizeof(params) atIndex:0];
                [enc dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
                [enc endEncoding];

                const auto space = static_cast<koma::ColorSpace>(cs);
                const auto y = koma::luma_weights(space);
                const koma::HistogramParams hp{16, 16, y.x, y.y, y.z, space == koma::ColorSpace::ExtendedLinearP3};
                std::memset(bins.contents, 0, bins.length);
                enc = [cb computeCommandEncoder];
                [enc setComputePipelineState:histogram];
                [enc setTexture:dst atIndex:0];
                [enc setBuffer:bins offset:0 atIndex:0];
                [enc setBytes:&hp length:sizeof(hp) atIndex:1];
                [enc dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
                [enc endEncoding];
                [cb commit];
                [cb waitUntilCompleted];
                if (cb.status != MTLCommandBufferStatusCompleted) return 5;
                [dst getBytes:pixels.data() bytesPerRow:stride fromRegion:region mipmapLevel:0];

                koma::Histogram cpu;
                koma::compute_histogram(pixels.data(), 16, 16, space, cpu);
                const auto* gpu = static_cast<const uint32_t*>(bins.contents);
                int offset = 0;
                for (const auto* channel : {cpu.r, cpu.g, cpu.b, cpu.luma}) {
                    // Near a half-bin boundary FMA versus scalar math may round
                    // differently. Each cumulative count may move at most one bin.
                    uint32_t a = 0, b = 0;
                    for (int i = 0; i < 256; ++i) {
                        a += channel[i];
                        b += gpu[offset + i];
                        if (a > b + (i < 255 ? gpu[offset+i+1] : 0) ||
                            b > a + (i < 255 ? channel[i+1] : 0)) return 6;
                    }
                    if (a != 256 || b != 256) return 7;
                    offset += 256;
                }
                if (std::fwrite(pixels.data(), sizeof(float), pixels.size(), stdout) != pixels.size()) return 8;
            }
        }
        return std::fflush(stdout) ? 9 : 0;
    }
}
