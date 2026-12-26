#pragma once
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#include "chromafilm_metal.h"
#include <simd/simd.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <limits>
#include <type_traits>
#include <vector>

// All coordinates are top-left, normalized to pixel edges. Masks and patches
// stay in the original photo. Crop is in the straightened, oriented plane.
namespace KomaPhoto {
static bool number(id v,double lo,double hi) {
    return [v isKindOfClass:NSNumber.class] && CFGetTypeID((__bridge CFTypeRef)v)!=CFBooleanGetTypeID()
        && std::isfinite([v doubleValue]) && [v doubleValue]>=lo && [v doubleValue]<=hi;
}
static bool valid(NSDictionary* c) {
    if (!c) return true;
    if (![c isKindOfClass:NSDictionary.class]) return false;
    for (NSString* key in c) {
        id v=c[key];
        if ([key isEqual:@"crop"]) {
            if (![v isKindOfClass:NSArray.class] || [v count]!=4) return false;
            for (int i=0;i<4;i++) if (!number(v[i],i<2?0:.01,1)) return false;
            if ([v[0] doubleValue]+[v[2] doubleValue]>1.0000001 ||
                [v[1] doubleValue]+[v[3] doubleValue]>1.0000001) return false;
        } else if ([key isEqual:@"turns"]) {
            if (!number(v,0,3) || [v intValue]!=[v doubleValue]) return false;
        } else if ([key isEqual:@"angle"]) {
            if (!number(v,-45,45)) return false;
        } else if ([key isEqual:@"aspect"]) {
            if (!number(v,0,20) || ([v doubleValue]>0 && [v doubleValue]<.05)) return false;
        } else if ([key isEqual:@"horizontal"] || [key isEqual:@"vertical"] || [key isEqual:@"distortion"] || [key isEqual:@"lensVignette"]) {
            if (!number(v,-100,100)) return false;
        } else if ([key isEqual:@"caRed"] || [key isEqual:@"caBlue"]) {
            if (!number(v,-10,10)) return false;
        } else if ([key isEqual:@"spots"]) {
            if (![v isKindOfClass:NSArray.class] || [v count]>100) return false;
            for (NSDictionary* s in v) {
                if (![s isKindOfClass:NSDictionary.class] || !number(s[@"radius"],.001,.15) ||
                    !number(s[@"x"],0,1) || !number(s[@"y"],0,1) ||
                    !number(s[@"sx"],0,1) || !number(s[@"sy"],0,1) ||
                    (s[@"feather"] && !number(s[@"feather"],0,1)) ||
                    (s[@"opacity"] && !number(s[@"opacity"],0,1)) ||
                    (s[@"mode"] && ![@[@"heal",@"clone"] containsObject:s[@"mode"]])) return false;
            }
        } else return false;
    }
    return true;
}

struct Plane {
    int w,h,turns,width,height;
    double left=0,top=0,wide=1,high=1,scale=1,co,si,aspect,kx,ky,lens,wx;
    bool warp;
    Plane(int w,int h,NSDictionary* c):w(w),h(h),turns([c[@"turns"] intValue]) {
        const int rw=turns%2?h:w, rh=turns%2?w:h;
        aspect=double(rw)/rh;
        wx=double(w)*w/(double(w)*w+double(h)*h);
        double angle=[c[@"angle"] doubleValue]*(M_PI/180.);
        co=cos(angle); si=sin(angle);
        kx=.003*[c[@"horizontal"] doubleValue];
        ky=.003*[c[@"vertical"] doubleValue];
        lens=.0025*[c[@"distortion"] doubleValue];
        warp=angle || kx || ky || lens;
        // Fit once, independently of the crop, so moving crop handles never
        // changes magnification. Check the edges too for barrel distortion.
        if (warp) {
            double lo=0,hi=1;
            for (int n=0;n<24;n++) {
                const double z=n?(lo+hi)/2:1;
                bool inside=true;
                auto check=[&](double x,double y) {
                    auto p=source(x*z,y*z);
                    if (fabs(p.x)>1 || fabs(p.y)>1) inside=false;
                };
                for (int i=0;inside && i<=64;i++) {
                    double a=i/32.-1;
                    check(a,1);check(a,-1);check(1,a);check(-1,a);
                }
                if (inside) { lo=z; if (lo==1) break; } else hi=z;
            }
            scale=lo;
        }
        NSArray* crop=c[@"crop"];
        if (crop) {
            left=[crop[0] doubleValue];top=[crop[1] doubleValue];
            wide=[crop[2] doubleValue];high=[crop[3] doubleValue];
        }
        // Re-fit an aspect-locked crop against the real decoded dimensions.
        // Preview dimensions can be rounded, particularly on portrait RAWs.
        double ratio=[c[@"aspect"] doubleValue];
        if (ratio>0) {
            double nw=std::min(wide,high*ratio/aspect),nh=std::min(high,wide*aspect/ratio);
            left+=(wide-nw)*.5;top+=(high-nh)*.5;wide=nw;high=nh;
        }
        width=std::max(1,int(std::round(rw*wide)));
        height=std::max(1,int(std::round(rh*high)));
    }
    inline simd_double2 source(double x,double y) const {
        const double d=1./(1+kx*x+ky*y);
        double a=(co*x+si*y/aspect)*d,b=(co*y-si*x*aspect)*d;
        if (turns&1) {std::swap(a,b);b=-b;}
        if (turns&2) {a=-a;b=-b;}
        double rr=wx*a*a+(1-wx)*b*b;
        return simd_double2{a,b}*(1+lens*rr/(1+.5*rr));
    }
    inline simd_double2 sample(int x,int y) const {
        auto pt=source((2*(left+wide*(x+.5)/width)-1)*scale,(2*(top+high*(y+.5)/height)-1)*scale);
        return (pt+1)*simd_double2{w*.5,h*.5}-.5;
    }
    CGSize outputExtent(bool locked) const {
        if (!locked) return CGSizeMake(width,height);
        return CGSizeMake(wide*(turns%2?h:w),high*(turns%2?w:h));
    }
    bool identity() const { return !turns && !warp && width==w && height==h; }
};

// Catmull-Rom reconstruction makes one sampling pass for all transforms.
// Only whole pixels are copied for axis-aligned crops and quarter turns.
template<typename T> using Pixel=T __attribute__((ext_vector_type(4)));
template<typename T> static inline T cubic(T a,T b,T c,T d,float f) {
    return b+.5f*f*((c-a)+f*((2.f*a-5.f*b+4.f*c-d)+f*((3.f*(b-c))+d-a)));
}
template<typename T> static inline simd_float4 read(const T* p) {
    Pixel<T> px; memcpy(&px,p,sizeof(px));
    return __builtin_convertvector(px,simd_float4);
}
template<typename T> static inline void write(T* p,simd_float4 value) {
    if constexpr (std::is_same_v<T,float>) {
        auto px=simd_clamp(value,0.f,1.f);memcpy(p,&px,sizeof(px));
    } else {
        auto px=__builtin_convertvector(simd_clamp(value,0.f,float(std::numeric_limits<T>::max()))+.5f,Pixel<T>);
        memcpy(p,&px,sizeof(px));
    }
}
template<typename T> static inline simd_float4 bicubic(const T* src,int w,int h,double px,double py) {
    int x=int(floor(px)),y=int(floor(py));
    float ax=px-x,ay=py-y;
    simd_float4 rows[4];
    int a=std::clamp(x-1,0,w-1)*4,b=std::clamp(x,0,w-1)*4,c=std::clamp(x+1,0,w-1)*4,d=std::clamp(x+2,0,w-1)*4;
    for(int i=0;i<4;++i) {
        const T* row=src+size_t(std::clamp(y+i-1,0,h-1))*w*4;
        rows[i]=cubic(read(row+a),read(row+b),read(row+c),read(row+d),ax);
    }
    return cubic(rows[0],rows[1],rows[2],rows[3],ay);
}
template<typename T> static T* project(const T* src,const Plane& g) {
    T* dst=static_cast<T*>(malloc(size_t(g.width)*g.height*4*sizeof(T)));
    if (!dst) return nullptr;
    dispatch_apply(g.height,DISPATCH_APPLY_AUTO,^(size_t row){
        T* out=dst+row*g.width*4;
        if (!g.warp) {
            const int rw=g.turns%2?g.h:g.w,rh=g.turns%2?g.w:g.h;
            const int x0=std::clamp(int(lround(g.left*rw)),0,rw-g.width);
            const int y0=std::clamp(int(lround(g.top*rh)),0,rh-g.height);
            for(int i=0;i<g.width;++i) {
                int x=x0+i,y=y0+int(row);
                if(g.turns&1) {std::swap(x,y);y=g.h-1-y;}
                if(g.turns&2) {x=g.w-1-x;y=g.h-1-y;}
                memcpy(out+4*i,src+(size_t(std::clamp(y,0,g.h-1))*g.w+std::clamp(x,0,g.w-1))*4,4*sizeof(T));
            }
        } else for(int i=0;i<g.width;++i) {
            auto p=g.sample(i,int(row));
            write(out+4*i,bicubic(src,g.w,g.h,p.x,p.y));
        }
    });
    return dst;
}
// Extended-range projection for linear Display P3 Metal canvas buffers (preserves wide-gamut values).
static inline float* project_extended(const float* src,const Plane& g) {
    float* dst=static_cast<float*>(malloc(size_t(g.width)*g.height*4*sizeof(float)));
    if (!dst) return nullptr;
    dispatch_apply(g.height,DISPATCH_APPLY_AUTO,^(size_t row){
        float* out=dst+row*g.width*4;
        if (!g.warp) {
            const int rw=g.turns%2?g.h:g.w,rh=g.turns%2?g.w:g.h;
            const int x0=std::clamp(int(lround(g.left*rw)),0,rw-g.width);
            const int y0=std::clamp(int(lround(g.top*rh)),0,rh-g.height);
            for(int i=0;i<g.width;++i) {
                int x=x0+i,y=y0+int(row);
                if(g.turns&1) {std::swap(x,y);y=g.h-1-y;}
                if(g.turns&2) {x=g.w-1-x;y=g.h-1-y;}
                memcpy(out+4*i,src+(size_t(std::clamp(y,0,g.h-1))*g.w+std::clamp(x,0,g.w-1))*4,4*sizeof(float));
            }
        } else for(int i=0;i<g.width;++i) {
            auto p=g.sample(i,int(row));
            auto v=bicubic(src,g.w,g.h,p.x,p.y);
            v=simd_clamp(v,-2.f,8.f);
            v.w=1.f;
            memcpy(out+4*i,&v,sizeof(v));
        }
    });
    return dst;
}
static inline bool hasCorrections(NSDictionary* c) {
    return [c[@"caRed"] doubleValue] || [c[@"caBlue"] doubleValue] || [c[@"lensVignette"] doubleValue] || [c[@"spots"] count];
}

// Physically-based radial optical illumination correction in linear light (before film development).
// Positive values compensate optical cos^4 / mechanical corner falloff; negative values attenuate corners.
static bool vignette_linear(float* data, int w, int h, double amount) {
    if (!amount || !data || w <= 0 || h <= 0) return true;
    // Scale -100..+100 into smooth polynomial coefficients k1, k2 (up to ~+2.2 EV corner lift at +100)
    const double s = std::clamp(amount, -100.0, 100.0) / 100.0;
    const double cx = (w - 1) * 0.5;
    const double cy = (h - 1) * 0.5;
    const double invR2 = 1.0 / std::max(1.0, cx * cx + cy * cy);
    dispatch_apply(h, DISPATCH_APPLY_AUTO, ^(size_t y) {
        const double dy = double(y) - cy;
        const double dy2 = dy * dy;
        float* row = data + y * size_t(w) * 4;
        for (int x = 0; x < w; ++x) {
            const double dx = double(x) - cx;
            const double r2 = (dx * dx + dy2) * invR2; // 0 at center, 1 at corners
            const double r4 = r2 * r2;
            float gain = 1.0f;
            if (s > 0.0) {
                // Inverse PA vignetting model: 1 / (1 - k1*r^2 - k2*r^4)
                const double falloff = std::min(0.78, s * (0.48 * r2 + 0.24 * r4));
                gain = static_cast<float>(1.0 / std::max(0.22, 1.0 - falloff));
            } else {
                const double atten = std::clamp(1.0 + s * (0.58 * r2 + 0.26 * r4), 0.15, 1.0);
                gain = static_cast<float>(atten);
            }
            float* p = row + x * 4;
            p[0] *= gain;
            p[1] *= gain;
            p[2] *= gain;
        }
    });
    return true;
}

// Resize R and B about the optical center relative to green in linear light.
// Work one channel at a time, without making a second full-resolution RGBA copy.
static bool chromatic(float* data,int w,int h,int channel,double perMille) {
    if (!perMille) return true;
    std::unique_ptr<float[],decltype(&free)> tmp(static_cast<float*>(malloc(size_t(w)*h*sizeof(float))),&free);
    if (!tmp) return false;
    float* plane=tmp.get();
    const double factor=1+perMille*.001;
    dispatch_apply(h,DISPATCH_APPLY_AUTO,^(size_t y){
        auto row=data+y*w*4+channel;
        for(int x=0;x<w;++x) {
            double u=std::clamp((x+.5-.5*w)*factor+.5*w-.5,0.,w-1.);
            int i=int(u);
            plane[y*w+x]=cubic(row[std::max(0,i-1)*4],row[i*4],row[std::min(w-1,i+1)*4],row[std::min(w-1,i+2)*4],float(u-i));
        }
    });
    dispatch_apply(h,DISPATCH_APPLY_AUTO,^(size_t y){
        double v=std::clamp((y+.5-.5*h)*factor+.5*h-.5,0.,h-1.);
        int j=int(v);
        const float *a=plane+size_t(std::max(j-1,0))*w,*b=plane+size_t(j)*w,
            *c=plane+size_t(std::min(h-1,j+1))*w,*d=plane+size_t(std::min(h-1,j+2))*w;
        // Preserve negative ExtendedLinearSRGB components for out-of-sRGB wide-gamut colors (Display P3 / Rec.2020)
        // while clamping catastrophic Catmull-Rom ringing overshoot.
        for(int x=0;x<w;++x) data[(y*w+x)*4+channel]=std::clamp(cubic(a[x],b[x],c[x],d[x],float(v-j)),-2.f,65504.f);
    });
    return true;
}

// Sample each patch before modifying its destination. A heal matches the
// surrounding light and color gradient, a clone uses the source unchanged.
static bool patch(float* data,int w,int h,NSDictionary* spot) {
    double x=[spot[@"x"] doubleValue]*w-.5,y=[spot[@"y"] doubleValue]*h-.5;
    double sx=[spot[@"sx"] doubleValue]*w-.5,sy=[spot[@"sy"] doubleValue]*h-.5;
    double r=std::max(1.,[spot[@"radius"] doubleValue]*std::min(w,h));
    float feather=spot[@"feather"]?[spot[@"feather"] floatValue]:.4f;
    float opacity=spot[@"opacity"]?[spot[@"opacity"] floatValue]:1;
    int x0=std::max(0,int(floor(x-r))),y0=std::max(0,int(floor(y-r)));
    int x1=std::min(w,int(ceil(x+r))+1),y1=std::min(h,int(ceil(y+r))+1);
    std::unique_ptr<simd_float4[],decltype(&free)> buf(static_cast<simd_float4*>(
        malloc(size_t(x1-x0)*(y1-y0)*sizeof(simd_float4))),&free);
    if (!buf) return false;
    simd_float4 mean{},dx{},dy{};
    if (![spot[@"mode"] isEqual:@"clone"]) {
        constexpr int n=48;
        for(int i=0;i<n;i++) {
            double a=2*M_PI*i/n,ux=cos(a),uy=sin(a);
            auto diff=bicubic(data,w,h,x+ux*r,y+uy*r)-bicubic(data,w,h,sx+ux*r,sy+uy*r);
            mean+=diff/n;dx+=diff*float(2*ux/n);dy+=diff*float(2*uy/n);
        }
    }
    for(int j=y0;j<y1;j++) for(int i=x0;i<x1;i++) {
        float u=(i-x)/r,v=(j-y)/r,d=sqrtf(u*u+v*v);
        if (d>=1) continue;
        auto sample=bicubic(data,w,h,sx+i-x,sy+j-y)+mean+dx*u+dy*v;
        float t=feather>0?std::min(1.f,(1-d)/feather):1;
        auto src=read(data+(size_t(j)*w+i)*4);
        // Preserve wide-gamut negative ExtendedLinearSRGB coordinates (Display P3 / Rec.2020).
        auto clamped=simd_clamp(sample,simd_float4{-2.f,-2.f,-2.f,0.f},simd_float4{65504.f,65504.f,65504.f,1.f});
        auto result=src+(clamped-src)*(opacity*t*t*(3-2*t));
        result.w=src.w;
        buf[(j-y0)*(x1-x0)+i-x0]=result;
    }
    for(int j=y0;j<y1;j++) for(int i=x0;i<x1;i++) {
        float u=(i-x)/r,v=(j-y)/r;
        if (sqrtf(u*u+v*v)<1) memcpy(data+(size_t(j)*w+i)*4,&buf[(j-y0)*(x1-x0)+i-x0],sizeof(simd_float4));
    }
    return true;
}
static inline bool correct(float* pixels,int w,int h,NSDictionary* c) {
    if (!vignette_linear(pixels,w,h,[c[@"lensVignette"] doubleValue])) return false;
    if (!chromatic(pixels,w,h,0,[c[@"caRed"] doubleValue]) || !chromatic(pixels,w,h,2,[c[@"caBlue"] doubleValue])) return false;
    for (NSDictionary* s in c[@"spots"]) if (!patch(pixels,w,h,s)) return false;
    return true;
}

static inline void histogram(const float* pixels,int w,int h,CFHistogramData& out) {
    out={};out.total_pixels=w*h;
    int light=0,shadow=0;
    for(size_t i=0;i<size_t(w)*h;i++) {
        auto p=pixels+i*4;
        auto bin=[](float v) { return std::clamp(int(v*255.f+.5f),0,255); };
        int r=bin(p[0]),g=bin(p[1]),b=bin(p[2]);
        out.r[r]++;out.g[g]++;out.b[b]++;out.luma[bin(.2126f*p[0]+.7152f*p[1]+.0722f*p[2])]++;
        light+=std::max({r,g,b})==255;shadow+=std::min({r,g,b})==0;
    }
    out.highlight_clip_pct=100.f*light/out.total_pixels;out.shadow_clip_pct=100.f*shadow/out.total_pixels;
}
} // namespace KomaPhoto
