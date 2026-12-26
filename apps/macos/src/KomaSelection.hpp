#pragma once
#import <Vision/Vision.h>
#import <CoreML/CoreML.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include "KomaRaster.hpp"

namespace KomaSelection {
using Plane=std::vector<float>;

// Supply Vision with the oriented, unframed source preview. Its refined mask has soft edges.
static Plane foreground(CGImageRef image,int w,int h,NSString** reason) {
    auto handler=[[VNImageRequestHandler alloc] initWithCGImage:image options:@{}];
    auto request=[VNGenerateForegroundInstanceMaskRequest new];
    NSError* error=nil;
    if (![handler performRequests:@[request] error:&error]) {
        *reason=@"主体识别暂不可用，请检查系统视觉服务或改用画笔。";
        return {};
    }
    VNInstanceMaskObservation* obs=request.results.firstObject;
    if (!obs.allInstances.count) return {};
    CVPixelBufferRef mask=[obs generateScaledMaskForImageForInstances:obs.allInstances fromRequestHandler:handler error:&error];
    if (!mask) return {};
    Plane out;
    if (CVPixelBufferGetWidth(mask)==size_t(w) && CVPixelBufferGetHeight(mask)==size_t(h) &&
        CVPixelBufferGetPixelFormatType(mask)==kCVPixelFormatType_OneComponent32Float &&
        CVPixelBufferLockBaseAddress(mask,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess) {
        out.resize(w*h);
        auto src=static_cast<const uint8_t*>(CVPixelBufferGetBaseAddress(mask));
        for(int y=0;y<h;y++) memcpy(out.data()+y*w,src+y*CVPixelBufferGetBytesPerRow(mask),w*sizeof(float));
        CVPixelBufferUnlockBaseAddress(mask,kCVPixelBufferLock_ReadOnly);
    }
    CVPixelBufferRelease(mask);
    return out;
}

static std::vector<uint8_t> rgb(CGImageRef image,int w,int h) {
    std::vector<uint8_t> data(w*h*4);
    auto color=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto ctx=CGBitmapContextCreate(data.data(),w,h,8,w*4,color,kCGImageAlphaNoneSkipLast|kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(color);
    if (!ctx) return {};
    CGContextSetInterpolationQuality(ctx,kCGInterpolationMedium);
    CGContextDrawImage(ctx,CGRectMake(0,0,w,h),image);
    CGContextRelease(ctx);
    return data;
}

// Constant-time box averages, then a guided filter using source luminance.
// This anchors the low resolution sky boundary to roofs and branches.
static Plane mean(const Plane& input,int w,int h,int r) {
    Plane temp(w*h),output(w*h);
    auto pass=[&](const Plane& in,Plane& out,int lines,int n,int row,int step) {
        for(int i=0;i<lines;i++) {
            double sum=0;
            int lo=0,hi=0;
            for(int j=0;j<n;j++) {
                while(hi<n && hi<=j+r)sum+=in[i*row+hi++*step];
                while(lo<j-r)sum-=in[i*row+lo++*step];
                out[i*row+j*step]=sum/(hi-lo);
            }
        }
    };
    pass(input,temp,h,w,w,1);pass(temp,output,w,h,1,w);
    return output;
}

static void refine(Plane& p,CGImageRef image,int w,int h) {
    auto data=rgb(image,w,h);
    if (data.empty()) return;
    int n=w*h, r=std::max(2,std::max(w,h)/100);
    Plane l(n),ll(n),lp(n);
    for(int i=0;i<n;i++) {
        l[i]=(.213f*data[4*i]+.715f*data[4*i+1]+.072f*data[4*i+2])/255.f;
        ll[i]=l[i]*l[i];lp[i]=l[i]*p[i];
    }
    auto u=mean(l,w,h,r),v=mean(p,w,h,r),a=mean(lp,w,h,r),b=mean(ll,w,h,r);
    for(int i=0;i<n;i++) {
        a[i]=(a[i]-u[i]*v[i])/(std::max(0.f,b[i]-u[i]*u[i])+.0015f);
        b[i]=v[i]-a[i]*u[i];
    }
    a=mean(a,w,h,r);b=mean(b,w,h,r);
    for(int i=0;i<n;i++)p[i]=std::clamp((a[i]*l[i]+b[i]-.08f)/.84f,0.f,1.f);
}

static Plane sky(CGImageRef image,int w,int h,NSString* root,NSString** reason) {
    static MLModel* model=nil; // Accessed only by the serial selection queue.
    NSError* error=nil;
    if (!model) {
        NSURL* url=[NSURL fileURLWithPath:[root stringByAppendingPathComponent:@"SkySegmentation.mlmodelc"]];
        model=[MLModel modelWithContentsOfURL:url error:&error];
    }
    if (!model) {
        *reason=@"天空模型未能载入，请使用含天空模型的版本和 macOS 15 或更高版本。";
        return {};
    }
    constexpr int N=320;
    auto data=rgb(image,N,N);
    auto array=[[MLMultiArray alloc] initWithShape:@[@1,@3,@320,@320] dataType:MLMultiArrayDataTypeFloat32 error:&error];
    if (!array||data.empty())return {};
    float avg[]={.485,.456,.406},sd[]={.229,.224,.225};
    float* dst=(float*)array.dataPointer;
    if (array.strides.count == 4) {
        const NSInteger sC = [array.strides[1] integerValue];
        const NSInteger sY = [array.strides[2] integerValue];
        const NSInteger sX = [array.strides[3] integerValue];
        for (int c = 0; c < 3; ++c)
            for (int y = 0; y < N; ++y)
                for (int x = 0; x < N; ++x)
                    dst[c * sC + y * sY + x * sX] = (data[(y * N + x) * 4 + c] / 255.f - avg[c]) / sd[c];
    } else {
        for(int c=0;c<3;c++)for(int i=0;i<N*N;i++)dst[c*N*N+i]=(data[i*4+c]/255.f-avg[c])/sd[c];
    }
    auto input=[[MLDictionaryFeatureProvider alloc] initWithDictionary:@{@"image":array} error:&error];
    id<MLFeatureProvider> result=input?[model predictionFromFeatures:input error:&error]:nil;
    MLMultiArray* scores=[result featureValueForName:@"score"].multiArrayValue;
    if (!scores || scores.count!=N*N) {
        *reason=@"天空识别失败，请重试。";return {};
    }
    Plane map(N*N);
    // Verify full C-order contiguity across ALL dimensions (ANE may pad row strides to 64B).
    BOOL contiguous = (scores.shape.count > 0 && scores.shape.count == scores.strides.count);
    NSInteger expectedStride = 1;
    for (NSInteger d = (NSInteger)scores.shape.count - 1; contiguous && d >= 0; --d) {
        NSInteger dim = [scores.shape[d] integerValue];
        NSInteger st = [scores.strides[d] integerValue];
        if (dim > 1 && st != expectedStride) contiguous = NO;
        expectedStride *= std::max<NSInteger>(dim, 1);
    }
    const BOOL rowStrided2D = !contiguous && scores.shape.count >= 2 &&
        scores.shape.count == scores.strides.count &&
        [scores.shape[scores.shape.count - 2] integerValue] == N &&
        [scores.shape[scores.shape.count - 1] integerValue] == N &&
        [scores.strides.lastObject integerValue] == 1;
    if (contiguous && scores.dataType == MLMultiArrayDataTypeFloat32) {
        const float* ptr = static_cast<const float*>(scores.dataPointer);
        std::memcpy(map.data(), ptr, size_t(N * N) * sizeof(float));
    } else if (rowStrided2D && scores.dataType == MLMultiArrayDataTypeFloat32) {
        const float* ptr = static_cast<const float*>(scores.dataPointer);
        const NSInteger rowStride = [scores.strides[scores.strides.count - 2] integerValue];
        for (int y = 0; y < N; ++y) {
            std::memcpy(map.data() + size_t(y) * N, ptr + size_t(y) * rowStride, size_t(N) * sizeof(float));
        }
    } else if (contiguous && scores.dataType == MLMultiArrayDataTypeDouble) {
        const double* ptr = static_cast<const double*>(scores.dataPointer);
        for (int i = 0; i < N * N; ++i) map[i] = static_cast<float>(ptr[i]);
    } else {
        for (int i = 0; i < N * N; ++i) map[i] = [scores[i] floatValue];
    }
    float hi=*std::max_element(map.begin(),map.end());
    // Avoid per-image stretching on weak predictions in photos without sky.
    if (hi<.40f)return {};
    for(float& f:map)f=std::clamp((f-.06f)/.75f,0.f,1.f);
    Plane p(w*h);
    for(int y=0;y<h;y++)for(int x=0;x<w;x++) {
        float px=std::clamp((x+.5f)*N/w-.5f,0.f,float(N-1));
        float py=std::clamp((y+.5f)*N/h-.5f,0.f,float(N-1));
        int i=int(px),j=int(py);
        auto row=[&](int k){return map[k*N+i]*(1-(px-i))+map[k*N+std::min(i+1,N-1)]*(px-i);};
        p[y*w+x]=row(j)*(1-(py-j))+row(std::min(j+1,N-1))*(py-j);
    }
    refine(p,image,w,h);
    return p;
}

static NSString* generate(NSData* jpeg,int kind,NSString* root,NSString** reason) {
    *reason=nil;
    auto source=jpeg?CGImageSourceCreateWithData((__bridge CFDataRef)jpeg,nullptr):nullptr;
    if (!source) { *reason=@"请等照片载入完成后重试。";return nil; }
    NSDictionary* options=@{(id)kCGImageSourceCreateThumbnailFromImageAlways:@YES,
        (id)kCGImageSourceCreateThumbnailWithTransform:@YES,(id)kCGImageSourceThumbnailMaxPixelSize:@1600};
    auto image=CGImageSourceCreateThumbnailAtIndex(source,0,(__bridge CFDictionaryRef)options);
    CFRelease(source);
    if (!image) { *reason=@"无法读取当前照片。";return nil; }
    int w=CGImageGetWidth(image),h=CGImageGetHeight(image);
    auto p=kind==5?foreground(image,w,h,reason):sky(image,w,h,root,reason);
    CGImageRelease(image);
    std::vector<uint8_t> bytes(p.size());
    size_t solid=0;
    for(size_t i=0;i<p.size();i++){
        float v=std::isfinite(p[i])?std::clamp(p[i],0.f,1.f):0;
        bytes[i]=uint8_t(std::round(v*255));solid+=bytes[i]>=128;
    }
    if (solid<size_t(std::max(1,w*h/2000))) {
        if (!*reason)*reason=kind==5?@"没有识别到清晰主体，可用画笔手动选择。":@"没有识别到明显天空，可用颜色范围或画笔选择。";
        return nil;
    }
    return pack_selection(bytes.data(),w,h);
}
}
