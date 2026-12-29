// Compile the actual macOS and iOS canvas pipelines on a Metal host. UIKit
// layout, EDR headroom and ColorSync still require device-level verification.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import "../../platform/ios/KomaIOSCanvasShader.hpp"
#import "../../platform/macos/KomaMetalCanvasShader.hpp"
#include <cstdio>

static bool compile(id<MTLDevice> device, NSString* source, NSString* prefix, MTLPixelFormat format) {
    NSError* error = nil;
    auto library = [device newLibraryWithSource:[@(kCanvasColorMSL) stringByAppendingString:source]
                                       options:nil error:&error];
    auto desc = [[MTLRenderPipelineDescriptor alloc] init];
    desc.vertexFunction = [library newFunctionWithName:[prefix stringByAppendingString:@"_vs"]];
    desc.fragmentFunction = [library newFunctionWithName:[prefix stringByAppendingString:@"_fs"]];
    desc.colorAttachments[0].pixelFormat = format;
    if (desc.vertexFunction && desc.fragmentFunction &&
        [device newRenderPipelineStateWithDescriptor:desc error:&error]) return true;
    std::fprintf(stderr, "%s: %s\n", prefix.UTF8String, error.localizedDescription.UTF8String ?: "missing function");
    return false;
}

int main() {
    @autoreleasepool {
        auto device = MTLCreateSystemDefaultDevice();
        if (!device) return 77;
        if (!compile(device, kKomaMetalCanvasShaderSource, @"koma_canvas", MTLPixelFormatRGBA16Float)) return 1;
        if (!compile(device, kKomaIOSCanvasShaderSource, @"koma_ios_canvas", MTLPixelFormatRGBA16Float)) return 2;
        if (!compile(device, kKomaIOSCanvasShaderSource, @"koma_ios_canvas", MTLPixelFormatBGRA8Unorm)) return 3;
        return 0;
    }
}
