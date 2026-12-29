#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace koma::selection {
using Plane=std::vector<float>;
inline constexpr int N=320;
inline constexpr float average[]={.485f,.456f,.406f};
inline constexpr float deviation[]={.229f,.224f,.225f};

// Constant-time box averages, then a guided filter using source luminance.
// This anchors the low resolution sky boundary to roofs and branches.
inline Plane mean(const Plane& input,int w,int h,int r) {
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

inline void refine(Plane& p,const uint8_t* data,int w,int h) {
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

inline Plane refineMask(Plane map,const uint8_t* data,int w,int h,bool sky) {
    if (!data || w<=0 || h<=0 || w>2048 || h>2048 || map.size()!=N*N) return {};
    float hi=*std::max_element(map.begin(),map.end());
    // Avoid per-image stretching on weak predictions in photos without sky.
    if (!std::isfinite(hi) || hi<(sky?.40f:.20f)) return {};
    if (!sky) {
        float lo=*std::min_element(map.begin(),map.end());
        if (!std::isfinite(lo) || hi-lo<.10f) return {};
        for (float& v:map) v=(v-lo)/(hi-lo);
    } else for(float& f:map)f=std::clamp((f-.06f)/.75f,0.f,1.f);
    Plane p(w*h);
    for(int y=0;y<h;y++)for(int x=0;x<w;x++) {
        float px=std::clamp((x+.5f)*N/w-.5f,0.f,float(N-1));
        float py=std::clamp((y+.5f)*N/h-.5f,0.f,float(N-1));
        int i=int(px),j=int(py);
        auto row=[&](int k){return map[k*N+i]*(1-(px-i))+map[k*N+std::min(i+1,N-1)]*(px-i);};
        p[y*w+x]=row(j)*(1-(py-j))+row(std::min(j+1,N-1))*(py-j);
    }
    refine(p,data,w,h);
    return p;
}
} // namespace koma::selection
