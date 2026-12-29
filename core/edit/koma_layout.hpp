#pragma once
#include <algorithm>
#include <cmath>
#include <array>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>
#include <cstddef>
#include <string_view>

namespace koma::layout {
using std::size_t;
struct FilmLayout {
    size_t width,height;
    double band,gap;
};

inline FilmLayout filmLayout(size_t w,size_t h,float format) {
    double edge=std::min(w,h);
    if (format>75) {
        double side=std::max(std::round(edge*.056),24.);
        double bottom=std::max(std::round(edge*.070),30.);
        return {size_t(w+2*side),size_t(h+side+bottom),side,bottom};
    }
    bool medium=format>42;
    double band=std::max(std::round(edge*(medium ? .072 : .148)),medium?26.:44.);
    double gap=std::max(std::round(edge*(medium ? .026 : .028)),10.);
    return {size_t(w+2*(h>w?band:gap)),size_t(h+2*(h>w?gap:band)),band,gap};
}

inline void physicalGate(float formatMm, double imgAspect, double& outWmm, double& outHmm) {
    double a = std::clamp(imgAspect, 0.35, 3.0);
    if (formatMm <= 20.0f) {
        // Half-frame: 18x24mm (short side 18mm, long side 24mm)
        if (a <= 1.0) { outWmm = 18.0; outHmm = 18.0 / a; }
        else { outHmm = 18.0; outWmm = 18.0 * a; }
    } else if (formatMm <= 42.0f) {
        // 135 film: 36x24mm
        if (a >= 1.0) { outWmm = 36.0; outHmm = 36.0 / a; }
        else { outHmm = 36.0; outWmm = 36.0 * a; }
    } else if (formatMm <= 75.0f) {
        // 120 medium format: 56mm roll height (6x4.5, 6x6, 6x7)
        if (a >= 1.0) { outHmm = 56.0; outWmm = std::clamp(56.0 * a, 42.0, 84.0); }
        else { outWmm = 56.0; outHmm = std::clamp(56.0 / a, 42.0, 84.0); }
    } else {
        // 4x5 large format sheet: ~100x125mm
        if (a >= 1.0) { outHmm = 100.0; outWmm = std::clamp(100.0 * a, 90.0, 140.0); }
        else { outWmm = 100.0; outHmm = std::clamp(100.0 / a, 90.0, 140.0); }
    }
}

struct Mount {
    double unit,pad,size,lineHeight,textHeight,swatches,bottom,cw,ch;
    int left(double w) const { return int(std::floor((cw-w)/2)); }
    int top(double h) const { return int(std::floor((ch-h+pad-std::ceil(bottom))/2)); }
};

inline Mount mount(double w,double h,std::string_view style,std::string_view aspect,
                   double width,double fontSize,int rows,bool split) {
    bool blur=style=="blur",gear=style=="gear",film=style=="film",chips=style=="palette",instant=style=="instant";
    double unit=std::min(w,h)/100.;
    double pad=film?0:std::round(unit*std::clamp(width,0.,30.));
    double size=unit*std::clamp(fontSize,65.,155.)/100.;
    double lineHeight=4.6*size;
    double textHeight=rows ? (rows-split)*lineHeight+4.2*unit : 0;
    double swatches=chips?10*unit:0;
    double bottom=std::max(instant?22*unit:pad, textHeight+swatches+(blur && rows?4*unit:0));
    if (chips) bottom=swatches+std::max(pad,textHeight);
    if (gear && !rows && !pad) pad=bottom=std::round(unit*2);
    double cw=w+2*pad, ch=h+pad+std::ceil(bottom);
    double ratio=aspect=="1:1"?1:aspect=="3:4"?.75:aspect=="4:5"?.8:aspect=="9:16"?.5625:
                 aspect=="original"?w/h:0;
    if (ratio>0) {
        if (cw/ch>ratio) ch=std::round(cw/ratio);
        else cw=std::round(ch*ratio);
    }
    return {unit,pad,size,lineHeight,textHeight,swatches,bottom,cw,ch};
}
struct Pair {
    size_t left,right,height,septum;
    size_t width() const { return left+right+septum; }
};
inline Pair diptych(double lw,double lh,double rw,double rh,double gap) {
    size_t height=size_t(std::clamp(std::max(lh,rh),320.,4200.));
    size_t left=std::max<size_t>(1,size_t(std::lround(height*(lw/std::max(1.,lh)))));
    size_t right=std::max<size_t>(1,size_t(std::lround(height*(rw/std::max(1.,rh)))));
    size_t septum=std::max<size_t>(4,size_t(std::lround((left+right)*std::clamp(gap,.006,.06))));
    return {left,right,height,septum};
}
inline void parse_ymd_digits(const std::string& s, int& y, int& m, int& d, bool& ok) {
    ok = false;
    std::vector<int> nums;
    int cur = -1;
    for (char c : s) {
        if (c >= '0' && c <= '9') {
            cur = (cur < 0) ? (c - '0') : (std::min(cur,10000) * 10 + (c - '0'));
        } else if (cur >= 0) {
            nums.push_back(cur);
            cur = -1;
            if (nums.size() >= 3) break;
        }
    }
    if (cur >= 0 && nums.size() < 3) nums.push_back(cur);
    if (nums.size() >= 3 && nums[0] >= 1970 && nums[0] <= 2099 &&
        nums[1] >= 1 && nums[1] <= 12 && nums[2] >= 1 && nums[2] <= 31) {
        y = nums[0];
        m = nums[1];
        d = nums[2];
        ok = true;
    }
}

inline std::string formatDate(const std::string& rawDate, int dateStyle) {
    int y = 0, m = 0, d = 0;
    bool ok = false;
    parse_ymd_digits(rawDate, y, m, d, ok);
    if (!ok) {
        // If user entered a custom formatted string (e.g. "'98 07 14"), respect it verbatim!
        if (!rawDate.empty()) return rawDate;
        std::time_t now = std::time(nullptr);
        std::tm tmBuf{};
#ifdef _WIN32
        localtime_s(&tmBuf,&now);
#else
        localtime_r(&now,&tmBuf);
#endif
        y = tmBuf.tm_year + 1900;
        m = tmBuf.tm_mon + 1;
        d = tmBuf.tm_mday;
    }
    char buf[32];
    int yy = y % 100;
    if (dateStyle == 1) {
        std::snprintf(buf, sizeof(buf), "%04d.%02d.%02d", y, m, d);
    } else if (dateStyle == 2) {
        std::snprintf(buf, sizeof(buf), "%02d %02d '%02d", m, d, yy);
    } else {
        std::snprintf(buf, sizeof(buf), "'%02d %02d %02d", yy, m, d);
    }
    return buf;
}
using RGB=std::array<double,3>;
inline double luma(RGB x) { return .2126*x[0]+.7152*x[1]+.0722*x[2]; }
inline double distance2(RGB x, RGB y) {
    double a=x[0]-y[0], b=x[1]-y[1], c=x[2]-y[2];
    return a*a+b*b+c*c;
}

inline std::array<RGB,5> palette(std::array<RGB,4096>& samples) {
    constexpr int N=64;
    auto darker=[](RGB a,RGB b){return luma(a)<luma(b);};
    std::sort(samples.begin(),samples.end(),darker);
    std::array<RGB,5> colors{};
    for (int i=0;i<5;i++) colors[i]=samples[(2*i+1)*N*N/10];
    for (int pass=0;pass<10;pass++) {
        std::array<RGB,5> sum{};
        int count[5]{};
        for (RGB pixel:samples) {
            int k=0;
            for (int i=1;i<5;i++) if (distance2(pixel,colors[i])<distance2(pixel,colors[k])) k=i;
            count[k]++;
            for (int j=0;j<3;j++) sum[k][j]+=pixel[j];
        }
        for (int i=0;i<5;i++) if (count[i]) for (int j=0;j<3;j++) colors[i][j]=sum[i][j]/count[i];
    }
    std::sort(colors.begin(),colors.end(),darker);
    return colors;
}

} // namespace koma::layout
