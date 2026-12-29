#pragma once
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#include "chromafilm_metal.h"
#include "../../../core/color/koma_measurement.hpp"
#include "../../../core/optics/koma_geometry.hpp"
#import "KomaLensDB.hpp"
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
static inline bool valid(NSDictionary* c) {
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
        } else if ([key isEqual:@"opticalProfile"]) {
            if ([v isKindOfClass:NSNull.class]) continue;
            if (![v isKindOfClass:NSDictionary.class]) return false;
            NSDictionary* op = (NSDictionary*)v;
            NSSet* allowed = [NSSet setWithArray:@[
                @"source", @"name", @"cropScale", @"distModel", @"distParams",
                @"vigModel", @"vigParams", @"tcaModel", @"tcaParams",
                @"enableDistortion", @"enableVignette", @"enableCa", @"strength"
            ]];
            for (NSString* ok in op) {
                if (![allowed containsObject:ok]) return false;
                id ov = op[ok];
                if ([ok isEqual:@"source"] || [ok isEqual:@"name"]) {
                    if (![ov isKindOfClass:NSString.class] || [(NSString*)ov length] > 256) return false;
                } else if ([ok isEqual:@"cropScale"]) {
                    if (!number(ov, 0.1, 10.0)) return false;
                } else if ([ok isEqual:@"strength"]) {
                    if (!number(ov, 0.0, 1.5)) return false;
                } else if ([ok isEqual:@"enableDistortion"] || [ok isEqual:@"enableVignette"] || [ok isEqual:@"enableCa"]) {
                    if (![ov isKindOfClass:NSNumber.class]) return false;
                } else if ([ok isEqual:@"distModel"]) {
                    if (![@[@"none",@"ptlens",@"poly3",@"poly5",@"dng_warp",@"lut"] containsObject:ov]) return false;
                } else if ([ok isEqual:@"vigModel"]) {
                    if (![@[@"none",@"pa",@"dng_radial",@"lut"] containsObject:ov]) return false;
                } else if ([ok isEqual:@"tcaModel"]) {
                    if (![@[@"none",@"poly3",@"linear",@"lut",@"dng_warp3"] containsObject:ov]) return false;
                } else if ([ok isEqual:@"distParams"] || [ok isEqual:@"vigParams"] || [ok isEqual:@"tcaParams"]) {
                    NSUInteger maxLen = [ok isEqual:@"tcaParams"] ? 36 : 24;
                    if (![ov isKindOfClass:NSArray.class] || [(NSArray*)ov count] > maxLen) return false;
                    for (id item in (NSArray*)ov) if (!number(item, -1e6, 1e6)) return false;
                }
            }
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

#ifdef KOMA_USE_CORE_OPTICS
inline constexpr bool coreOptics=true;
#else
inline constexpr bool coreOptics=false;
#endif

static inline koma::geometry::Corrections unpack(NSDictionary* c) {
    koma::geometry::Corrections result;
    result.turns=[c[@"turns"] intValue];
    result.angle=[c[@"angle"] doubleValue];
    result.horizontal=[c[@"horizontal"] doubleValue]; result.vertical=[c[@"vertical"] doubleValue];
    result.distortion=[c[@"distortion"] doubleValue]; result.aspect=[c[@"aspect"] doubleValue];
    result.lensVignette=[c[@"lensVignette"] doubleValue];
    result.caRed=[c[@"caRed"] doubleValue]; result.caBlue=[c[@"caBlue"] doubleValue];
    NSArray* crop=c[@"crop"];
    if (crop.count==4) for (int i=0;i<4;++i) result.crop[i]=[crop[i] doubleValue];
#ifdef KOMA_USE_CORE_OPTICS
    if ([c[@"opticalProfile"] isKindOfClass:NSDictionary.class] &&
        !KomaLensDB::deserializeOpticalProfile(c[@"opticalProfile"],result.profile)) result.profile={};
#endif
    for (NSDictionary* s in c[@"spots"]) {
        result.spots.push_back({[s[@"x"] doubleValue],[s[@"y"] doubleValue],
            [s[@"sx"] doubleValue],[s[@"sy"] doubleValue],[s[@"radius"] doubleValue],
            s[@"feather"]?[s[@"feather"] floatValue]:.4f,s[@"opacity"]?[s[@"opacity"] floatValue]:1.f,
            bool([s[@"mode"] isEqual:@"clone"])});
    }
    return result;
}

struct Plane : koma::geometry::Plane<coreOptics> {
    Plane(int w,int h,NSDictionary* c):koma::geometry::Plane<coreOptics>(w,h,unpack(c)) {}
    CGSize outputExtent(bool locked) const {
        if (!locked) return CGSizeMake(width,height);
        return CGSizeMake(wide*(turns%2?h:w),high*(turns%2?w:h));
    }
};

// Catmull-Rom reconstruction makes one sampling pass for all transforms.
// Only whole pixels are copied for axis-aligned crops and quarter turns.
template<typename T> using Pixel=T __attribute__((ext_vector_type(4)));
using koma::geometry::cubic;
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
static inline bool hasCorrections(NSDictionary* c) { return unpack(c).modifiesLight(); }
static inline bool correct(float* pixels,int w,int h,NSDictionary* c) {
    auto rows=[](int count,auto run) {
        dispatch_apply(count,DISPATCH_APPLY_AUTO,^(size_t row){run(row);});
    };
    return koma::geometry::correct<coreOptics>(pixels,w,h,unpack(c),rows);
}

static inline void histogram(const float* pixels,int w,int h,CFHistogramData& out,
                             koma::ColorSpace space = koma::ColorSpace::SRGB) {
    if (w <= 0 || h <= 0) { out = {}; return; }
    koma::compute_histogram(pixels, uint32_t(w), uint32_t(h), space, out);
}
} // namespace KomaPhoto
