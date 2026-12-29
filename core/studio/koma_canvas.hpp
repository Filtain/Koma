#pragma once
#include "koma_layout.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace koma::studio {
using Colour=std::array<double,3>;
inline Colour rgb(unsigned hex) {
    return {double(hex>>16&255)/255,double(hex>>8&255)/255,double(hex&255)/255};
}
inline double luminance(const Colour& p) { return .2126*p[0]+.7152*p[1]+.0722*p[2]; }

struct Rect { int x,y,w,h; };
struct Inset { double left=0,top=0,right=0,bottom=0; };
inline void includeMargin(Inset& i, Rect placed, int width,int height) {
    i={(placed.x+i.left*placed.w)/width,(placed.y+i.top*placed.h)/height,
       (width-placed.x-placed.w+i.right*placed.w)/width,(height-placed.y-placed.h+i.bottom*placed.h)/height};
}

// Preserve native channel depth on the inner photo, including 16-bit TIFF.
template<typename T> struct Canvas {
    static constexpr double max=std::is_floating_point_v<T>?1.:double(std::numeric_limits<T>::max());
    int w,h;
    std::vector<T> data;
    static size_t count(int w,int h) {
        if (w<=0 || h<=0 || w>200000 || h>200000 || uint64_t(w)*h>150000000)
            throw std::length_error("装裱后的画布尺寸超出限制");
        return size_t(w)*h*4;
    }
    Canvas(int width,int height,Colour bg):w(width),h(height),data(count(w,h)) {
        std::array<T,4> pix{pack(bg[0]),pack(bg[1]),pack(bg[2]),T(max)};
        for (size_t i=0;i<data.size();i+=4) std::copy(pix.begin(),pix.end(),data.begin()+i);
    }
    Canvas(int width,int height,std::vector<T>&& src):w(width),h(height),data(std::move(src)) {
        if (data.size()!=count(w,h)) throw std::length_error("无效的图像缓冲区");
    }
    static T pack(double v) {
        if constexpr (std::is_floating_point_v<T>) return T(v);
        return T(std::clamp(v,0.,1.)*max+.5);
    }
    Colour at(int x,int y) const {
        const T* p=data.data()+(size_t(y)*w+x)*4;
        return {p[0]/max,p[1]/max,p[2]/max};
    }
    void paint(int x,int y,Colour col,double alpha=1) {
        if (x<0 || x>=w || y<0 || y>=h || alpha<=0) return;
        auto p=data.data()+(size_t(y)*w+x)*4;
        for (int k=0;k<3;k++) p[k]=pack((p[k]/max)*(1-alpha)+col[k]*alpha);
    }
    void rectangle(Rect r,Colour col,double radius=0,double opacity=1) {
        if (r.w<=0 || r.h<=0) return;
        radius=std::min(radius,.5*std::min(r.w,r.h));
        for (int y=std::max(r.y,0);y<std::min(r.y+r.h,h);++y) {
            auto dy=std::max(0.,radius-.5-std::min(y-r.y,r.y+r.h-1-y));
            double cut=radius-std::sqrt(std::max(0.,radius*radius-dy*dy));
            for (int x=std::max(r.x,0);x<std::min(r.x+r.w,w);++x)
                paint(x,y,col,opacity*std::clamp(1.+std::min(x-r.x,r.x+r.w-1-x)-cut,0.,1.));
        }
    }
    void paste(const Canvas& src,int x,int y,double radius,double shadow) {
        if (x<0 || y<0 || x+src.w>w || y+src.h>h) throw std::out_of_range("图片超出画布");
        const double blur=.023*std::min(src.w,src.h);
        radius=std::min(radius,.5*std::min(src.w,src.h));
        const int margin=shadow>0?int(std::ceil(4*blur)):0;
        for (int j=std::max(-y,-margin);j<std::min(h-y,src.h+margin);++j) {
            if (!radius && !margin) {
                std::copy_n(src.data.data()+size_t(j)*src.w*4,size_t(src.w)*4,data.data()+(size_t(y+j)*w+x)*4);
                continue;
            }
            for (int i=std::max(-x,-margin);i<std::min(w-x,src.w+margin);++i) {
                const double a=std::abs(i+.5-src.w*.5)-src.w*.5+radius;
                const double b=j+.5-src.h*.5;
                auto distance=[&](double offset) {
                    auto d=std::abs(b-offset)-src.h*.5+radius;
                    return std::hypot(std::max(a,0.),std::max(d,0.))+std::min(std::max(a,d),0.)-radius;
                };
                double alpha=std::clamp(.5-distance(0),0.,1.);
                if (shadow>0 && alpha<1) {
                    double z=std::max(0.,distance(.55*blur)/blur);
                    paint(x+i,y+j,rgb(0),shadow*std::exp(-.5*z*z));
                }
                if (alpha>0 && j>=0 && i>=0 && j<src.h && i<src.w) paint(x+i,y+j,src.at(i,j),alpha);
            }
        }
    }
    template<class U>
    void scale(const Canvas<U>& src,Rect box,bool crop=true,double opacity=1) {
        if (box.w<=0 || box.h<=0) return;
        double dx=double(src.w)/box.w,dy=double(src.h)/box.h;
        if (crop) dx=dy=std::min(dx,dy);
        for (int y=std::max(0,-box.y);y<std::min(box.h,h-box.y);++y) {
            double yy=std::clamp((y+.5-.5*box.h)*dy+.5*src.h-.5,0.,double(src.h-1));
            int top=int(yy),bottom=std::min(top+1,src.h-1);
            for (int x=std::max(0,-box.x);x<std::min(box.w,w-box.x);++x) {
                double xx=std::clamp((x+.5-.5*box.w)*dx+.5*src.w-.5,0.,double(src.w-1));
                int left=int(xx),right=std::min(left+1,src.w-1);
                const auto a=src.at(left,top),b=src.at(right,top),c=src.at(left,bottom),d=src.at(right,bottom);
                Colour out{};
                for (int k=0;k<3;++k) {
                    double u=a[k]+(b[k]-a[k])*(xx-left),v=c[k]+(d[k]-c[k])*(xx-left);
                    out[k]=u+(v-u)*(yy-top);
                }
                paint(x+box.x,y+box.y,out,opacity);
            }
        }
    }
    void backdrop(const Canvas& src,double blur) {
        const double factor=std::min(1.,320./std::max(w,h));
        Canvas<float> low(std::max(1,int(w*factor)),std::max(1,int(h*factor)),rgb(0));
        low.scale(src,{0,0,low.w,low.h});
        auto temp=low;
        int r=std::clamp(int(blur*factor+.5),1,42);
        for (int pass=0;pass<3;++pass) for (int axis=0;axis<2;++axis) {
            for (int j=0;j<low.h;++j) for (int i=0;i<low.w;++i) {
                Colour sum{};
                for (int k=-r;k<=r;++k) {
                    auto value=low.at(std::clamp(i+(axis?k:0),0,low.w-1),std::clamp(j+(axis?0:k),0,low.h-1));
                    for(int c=0;c<3;++c) sum[c]+=value[c]/(2*r+1);
                }
                temp.paint(i,j,sum);
            }
            low.data.swap(temp.data);
        }
        scale(low,{0,0,w,h},false,.81);
    }
};
} // namespace koma::studio
