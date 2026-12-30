#pragma once
#include "WindowsComposition.hpp"
#include "koma_color_space.hpp"
#include "koma_geometry.hpp"

namespace koma::windows {
// One monochrome channel, log2 gain. The SDR image stays unmodified. Sample
// corrected scene light through the same crop and rotation as the final print.
struct GainMap {
    Bytes data;
    int width=0,height=0;
    float stops=0;

    template<class T>
    void build(const Image& scene,const geometry::Plane<>& plane,float ev,
               const Print<T>& base,const studio::Inset& inset,ColorSpace space) {
        double scale=std::min(1.,1024./std::max(base.w,base.h));
        width=std::max(1,int(std::round(base.w*scale)));
        height=std::max(1,int(std::round(base.h*scale)));
        std::vector<float> levels(size_t(width)*height);
        const auto weights=luma_weights(space),linear=luma_weights(ColorSpace::SRGB);
        const float exposure=std::exp2(std::clamp(ev,-6.f,6.f));
        float peak=2.4f;
        for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
            double u=(x+.5)/width,v=(y+.5)/height;
            if(u<inset.left || u>=1-inset.right || v<inset.top || v>=1-inset.bottom) continue;
            auto at=4*(size_t(v*base.h)*base.w+int(u*base.w));
            auto channel=[&](int c){return eotf_channel(space,base.data[at+c]/float(std::numeric_limits<T>::max()));};
            float lum=dot(weights,{channel(0),channel(1),channel(2)});
            float t=std::clamp((lum-.7f)/.3f,0.f,1.f);
            float optical=1.4f*std::pow(t*t*(3-2*t),1.35f);
            u=(u-inset.left)/(1-inset.left-inset.right);
            v=(v-inset.top)/(1-inset.top-inset.bottom);
            auto p=plane.sample(std::min(int(u*plane.width),int(plane.width)-1),
                                std::min(int(v*plane.height),int(plane.height)-1));
            int sx=std::clamp(int(std::round(p.x)),0,int(scene.width)-1);
            int sy=std::clamp(int(std::round(p.y)),0,int(scene.height)-1);
            const float* px=&scene.pixels[(size_t(sy)*scene.width+sx)*4];
            float light=dot(linear,{px[0],px[1],px[2]})*exposure;
            float extra=2.2f*(1-std::exp(-.72f*std::max(0.f,light-.8f)));
            peak=std::max(peak,1+extra);
            float gate=std::clamp((lum-.12f)/.30f,0.f,1.f);
            levels[size_t(y)*width+x]=std::log2(1+std::max(optical,extra*gate));
        }
        stops=std::log2(peak);
        data.resize(levels.size());
        for(size_t i=0;i<data.size();++i) data[i]=uint8_t(std::round(levels[i]*255/stops));
    }
};
} // namespace koma::windows
