#pragma once
#include "koma_optics.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <limits>
#include <type_traits>
#include <vector>

namespace koma::geometry {
// Photo coordinates start at the top left, normalized to pixel edges.
// Spots stay in the sensor plane. Crops live in the oriented output plane.
struct Point { double x,y; };
struct Spot {
    double x,y,sx,sy,radius;
    float feather=.4f,opacity=1;
    bool clone=false;
};
struct Corrections {
    int turns=0;
    double angle=0,horizontal=0,vertical=0,distortion=0,aspect=0;
    double lensVignette=0,caRed=0,caBlue=0;
    std::array<double,4> crop{0,0,1,1};
    optics::OpticalProfile profile;
    std::vector<Spot> spots;
    bool modifiesLight() const {
        return lensVignette || caRed || caBlue || !spots.empty() ||
            (profile.strength>0 && ((profile.enableVignette && profile.vignette.active()) ||
                                    (profile.enableCa && profile.tca.active())));
    }
};

template<bool Optics=true> struct Plane {
    int w,h,turns,width,height;
    double left=0,top=0,wide=1,high=1,scale=1,co,si,aspect,kx,ky,lens,wx;
    bool warp;
    optics::OpticalProfile optProfile;
    bool hasOptDist=false;

    Plane(int w,int h,const Corrections& c):w(w),h(h),turns(c.turns),optProfile(c.profile) {
        const int rw=turns%2?h:w,rh=turns%2?w:h;
        aspect=double(rw)/rh;
        wx=double(w)*w/(double(w)*w+double(h)*h);
        const double angle=c.angle*(3.14159265358979323846/180.);
        co=std::cos(angle); si=std::sin(angle);
        kx=.003*c.horizontal; ky=.003*c.vertical; lens=.0025*c.distortion;
        hasOptDist=Optics && optProfile.enableDistortion && optProfile.distortion.active() && optProfile.strength>0;
        warp=angle || kx || ky || lens || hasOptDist;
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
        left=c.crop[0]; top=c.crop[1]; wide=c.crop[2]; high=c.crop[3];
        // Re-fit an aspect-locked crop against the real decoded dimensions.
        // Preview dimensions can be rounded, particularly on portrait RAWs.
        double ratio=c.aspect;
        if (ratio>0) {
            double nw=std::min(wide,high*ratio/aspect),nh=std::min(high,wide*aspect/ratio);
            left+=(wide-nw)*.5;top+=(high-nh)*.5;wide=nw;high=nh;
        }
        width=std::max(1,int(std::round(rw*wide)));
        height=std::max(1,int(std::round(rh*high)));
    }
    inline Point source(double x,double y) const {
        const double d=1./(1+kx*x+ky*y);
        double a=(co*x+si*y/aspect)*d,b=(co*y-si*x*aspect)*d;
        if (turns&1) {std::swap(a,b);b=-b;}
        if (turns&2) {a=-a;b=-b;}
        if (lens) {
            double rr=wx*a*a+(1-wx)*b*b;
            double k=1+lens*rr/(1+.5*rr);
            a*=k; b*=k;
        }
        if constexpr (Optics) if (hasOptDist) {
            double oa=a, ob=b;
            optProfile.evalDistortion(a, b, w, h, oa, ob);
            a=oa; b=ob;
        }
        return Point{a,b};
    }
    inline Point sample(int x,int y) const {
        auto pt=source((2*(left+wide*(x+.5)/width)-1)*scale,(2*(top+high*(y+.5)/height)-1)*scale);
        return {(pt.x+1)*(w*.5)-.5,(pt.y+1)*(h*.5)-.5};
    }
    bool identity() const { return !turns && !warp && width==w && height==h; }
    void axisAligned(int i,int row,int& x,int& y) const {
        const int rw=turns%2?h:w,rh=turns%2?w:h;
        x=std::clamp(int(std::lround(left*rw)),0,rw-width)+i;
        y=std::clamp(int(std::lround(top*rh)),0,rh-height)+row;
        if(turns&1) {std::swap(x,y); y=h-1-y;}
        if(turns&2) {x=w-1-x; y=h-1-y;}
    }
};

template<typename T> static inline T cubic(T a,T b,T c,T d,float f) {
    return b+.5f*f*((c-a)+f*((2.f*a-5.f*b+4.f*c-d)+f*((3.f*(b-c))+d-a)));
}
struct SerialRows {
    template<class F> void operator()(int count,F run) const {
        for(int i=0;i<count;++i) run(size_t(i));
    }
};

template<typename T>
inline float bicubicChannel(const T* data,int w,int h,double x,double y,int channel) {
    const int u=int(std::floor(x)),v=int(std::floor(y));
    float rows[4];
    for (int j=0;j<4;++j) {
        const auto* line=data+size_t(std::clamp(v+j-1,0,h-1))*w*4+channel;
        auto at=[&](int i){return float(line[4*std::clamp(i,0,w-1)]);};
        rows[j]=cubic(at(u-1),at(u),at(u+1),at(u+2),float(x-u));
    }
    return cubic(rows[0],rows[1],rows[2],rows[3],float(y-v));
}

template<class T,class Rows=SerialRows>
inline void project(const T* src,T* dst,const Plane<>& g,Rows each={}) {
    each(g.height,[&](size_t row) {
        T* out=dst+row*g.width*4;
        for (int i=0;i<g.width;++i) {
            if (!g.warp) {
                int x,y; g.axisAligned(i,int(row),x,y);
                std::memcpy(out+4*i,src+(size_t(y)*g.w+x)*4,4*sizeof(T));
            } else {
                auto p=g.sample(i,int(row));
                for (int c=0;c<4;++c) {
                    float value=bicubicChannel(src,g.w,g.h,p.x,p.y,c);
                    if constexpr (std::is_same_v<T,float>) out[4*i+c]=std::clamp(value,0.f,1.f);
                    else out[4*i+c]=T(std::clamp(value,0.f,float(std::numeric_limits<T>::max()))+.5f);
                }
            }
        }
    });
}

// Physically-based radial optical illumination correction in linear light (before film development).
// Positive values compensate optical cos^4 / mechanical corner falloff; negative values attenuate corners.
template<typename Rows>
inline bool vignette_linear(float* data, int w, int h, double amount,Rows each) {
    if (!amount || !data || w <= 0 || h <= 0) return true;
    // Scale -100..+100 into smooth polynomial coefficients k1, k2 (up to ~+2.2 EV corner lift at +100)
    const double s = std::clamp(amount, -100.0, 100.0) / 100.0;
    const double cx = (w - 1) * 0.5;
    const double cy = (h - 1) * 0.5;
    const double invR2 = 1.0 / std::max(1.0, cx * cx + cy * cy);
    each(h,[&](size_t y) {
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
template<typename Rows>
inline bool chromatic(float* data,int w,int h,int channel,double perMille,Rows each) {
    if (!perMille) return true;
    std::unique_ptr<float[],decltype(&free)> tmp(static_cast<float*>(malloc(size_t(w)*h*sizeof(float))),&free);
    if (!tmp) return false;
    float* plane=tmp.get();
    const double factor=1+perMille*.001;
    each(h,[&](size_t y) {
        auto row=data+y*w*4+channel;
        for(int x=0;x<w;++x) {
            double u=std::clamp((x+.5-.5*w)*factor+.5*w-.5,0.,w-1.);
            int i=int(u);
            plane[y*w+x]=cubic(row[std::max(0,i-1)*4],row[i*4],row[std::min(w-1,i+1)*4],row[std::min(w-1,i+2)*4],float(u-i));
        }
    });
    each(h,[&](size_t y) {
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

template<typename Rows>
inline bool vignette_profile_linear(float* data, int w, int h, const koma::optics::OpticalProfile& prof,Rows each) {
    if (!prof.enableVignette || !prof.vignette.active() || prof.strength <= 0.0 || !data || w <= 0 || h <= 0) return true;
    each(h,[&](size_t y) {
        float* row = data + y * size_t(w) * 4;
        for (int x = 0; x < w; ++x) {
            float gain = prof.evalVignetteGain(double(x), double(y), w, h);
            float* p = row + x * 4;
            p[0] *= gain;
            p[1] *= gain;
            p[2] *= gain;
        }
    });
    return true;
}

template<typename Rows>
inline bool chromatic_profile(float* data, int w, int h, int channel, const koma::optics::OpticalProfile& prof,Rows each) {
    if (!prof.enableCa || !prof.tca.active() || prof.strength <= 0.0 || !data || w <= 0 || h <= 0) return true;
    std::unique_ptr<float[], decltype(&free)> tmp(static_cast<float*>(malloc(size_t(w) * h * sizeof(float))), &free);
    if (!tmp) return false;
    float* plane = tmp.get();
    each(h,[&](size_t y) {
        const float* row = data + y * size_t(w) * 4 + channel;
        float* dst = plane + y * size_t(w);
        for (int x = 0; x < w; ++x) dst[x] = row[x * 4];
    });
    each(h,[&](size_t y) {
        for (int x = 0; x < w; ++x) {
            double sx = double(x), sy = double(y);
            prof.evalTcaCoord(double(x), double(y), w, h, channel, sx, sy);
            sx = std::clamp(sx, 0.0, double(w - 1));
            sy = std::clamp(sy, 0.0, double(h - 1));
            int ix = int(floor(sx)), iy = int(floor(sy));
            float fx = float(sx - ix), fy = float(sy - iy);
            int x0 = std::clamp(ix - 1, 0, w - 1), x1 = std::clamp(ix, 0, w - 1);
            int x2 = std::clamp(ix + 1, 0, w - 1), x3 = std::clamp(ix + 2, 0, w - 1);
            float rows[4];
            for (int r = 0; r < 4; ++r) {
                const float* srcRow = plane + size_t(std::clamp(iy + r - 1, 0, h - 1)) * w;
                rows[r] = cubic(srcRow[x0], srcRow[x1], srcRow[x2], srcRow[x3], fx);
            }
            float val = cubic(rows[0], rows[1], rows[2], rows[3], fy);
            data[(y * size_t(w) + x) * 4 + channel] = std::clamp(val, -2.f, 65504.f);
        }
    });
    return true;
}

// Sample the entire donor area before touching the target. Healing matches
// the boundary's mean color and first-order gradient in linear light.
inline bool patch(float* data,int w,int h,const Spot& spot) {
    const double x=spot.x*w-.5,y=spot.y*h-.5,sx=spot.sx*w-.5,sy=spot.sy*h-.5;
    const double r=std::max(1.,spot.radius*std::min(w,h));
    int x0=std::max(0,int(std::floor(x-r))),y0=std::max(0,int(std::floor(y-r)));
    int x1=std::min(w,int(std::ceil(x+r))+1),y1=std::min(h,int(std::ceil(y+r))+1);
    if (x1<=x0 || y1<=y0) return false;
    std::unique_ptr<float[],decltype(&free)> storage(static_cast<float*>(
        malloc(size_t(x1-x0)*(y1-y0)*sizeof(float)*3)),&free);
    if (!storage) return false;
    for(int c=0;c<3;++c) {
        auto at=[&](double a,double b) { return bicubicChannel(data,w,h,a,b,c); };
        float mean=0,dx=0,dy=0;
        if (!spot.clone) {
            constexpr int n=48;
            for(int i=0;i<n;++i) {
                double a=6.283185307179586*i/n,ux=std::cos(a),uy=std::sin(a);
                float diff=at(x+ux*r,y+uy*r)-at(sx+ux*r,sy+uy*r);
                mean+=diff/n; dx+=diff*float(2*ux/n); dy+=diff*float(2*uy/n);
            }
        }
        for(int j=y0;j<y1;++j) for(int i=x0;i<x1;++i) {
            float u=float((i-x)/r),v=float((j-y)/r),d=std::sqrt(u*u+v*v);
            if(d>=1) continue;
            float value=std::clamp(at(sx+i-x,sy+j-y)+mean+dx*u+dy*v,-2.f,65504.f);
            float t=spot.feather>0?std::min(1.f,(1-d)/spot.feather):1;
            float src=data[(size_t(j)*w+i)*4+c];
            storage[3*((j-y0)*(x1-x0)+i-x0)+c]=src+(value-src)*(spot.opacity*t*t*(3-2*t));
        }
    }
    for(int j=y0;j<y1;++j) for(int i=x0;i<x1;++i) {
        float u=float((i-x)/r),v=float((j-y)/r);
        if(std::sqrt(u*u+v*v)<1) std::memcpy(data+(size_t(j)*w+i)*4,&storage[3*((j-y0)*(x1-x0)+i-x0)],3*sizeof(float));
    }
    return true;
}

template<bool Optics=true,class Rows=SerialRows>
inline bool correct(float* pixels,int w,int h,const Corrections& c,Rows each={}) {
    if (!pixels || w<=0 || h<=0) return false;
    if constexpr (Optics) {
        if (!vignette_profile_linear(pixels,w,h,c.profile,each) ||
            !chromatic_profile(pixels,w,h,0,c.profile,each) ||
            !chromatic_profile(pixels,w,h,2,c.profile,each)) return false;
    }
    if (!vignette_linear(pixels,w,h,c.lensVignette,each) ||
        !chromatic(pixels,w,h,0,c.caRed,each) || !chromatic(pixels,w,h,2,c.caBlue,each)) return false;
    for (const auto& s:c.spots) if (!patch(pixels,w,h,s)) return false;
    return true;
}

} // namespace koma::geometry
