// Single photo per process. stdout carries an oriented, Extended Linear sRGB RGBA32F frame ("RAW5").
#include <libraw/libraw.h>
#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) return 2;
    const int edge = atoi(argv[2]);
    if (edge < 0 || edge > 8192) return 2;
    int hlMode = 2; // default: LibRaw blend
    if (argc == 4) {
        int m = atoi(argv[3]);
        if (m < 0 || m > 9) return 2;
        hlMode = m;
    }
    LibRaw raw;
    if (raw.open_file(argv[1])) return 3;
    auto sizes = raw.imgdata.sizes;
    auto &p = raw.imgdata.params;
    p.output_bps = 16;
    p.gamm[0] = p.gamm[1] = 1;
    p.no_auto_bright = 1;
    p.use_camera_wb = 1;
    p.output_color = 8; // Rec.2020 D65 linear (wide gamut, avoids clipping out-of-sRGB colors)
    p.user_flip = 0; // crop on sensor axes, rotate afterwards
    p.highlight = hlMode;
    if (raw.unpack() || raw.dcraw_process()) return 4;
    auto* img = raw.dcraw_make_mem_image();
    if (!img || img->type != LIBRAW_IMAGE_BITMAP || img->bits != 16 || img->colors != 3) return 5;
    const auto crop = sizes.raw_inset_crops[0];
    int left = 0, top = 0, w = img->width, h = img->height;
    if (crop.cwidth && crop.cheight && crop.cleft + crop.cwidth <= w && crop.ctop + crop.cheight <= h) {
        left = crop.cleft; top = crop.ctop; w = crop.cwidth; h = crop.cheight;
    }
    const int flip = sizes.flip < 0 ? 0 : sizes.flip;
    const size_t width = (flip & 4) ? h : w, height = (flip & 4) ? w : h;
    if (!width || !height || width*height > 150000000 ||
        size_t(img->width)*img->height*6 > img->data_size) return 6;
    raw.recycle();
    const auto* rgb = reinterpret_cast<const uint16_t*>(img->data);
    std::vector<float> pixels(width*height*4);
    constexpr float kInv65535 = 1.0f / 65535.0f;
    // Exact ITU-R BT.2020 (D65) -> Extended Linear sRGB (D65) 3x3 matrix (row sums == 1.000000).
    // Preserves negative out-of-sRGB coordinates matching Core Image's kCGColorSpaceExtendedLinearSRGB.
    for (size_t y = 0; y < height; ++y) {
        for (size_t x = 0; x < width; ++x) {
            int u = (flip & 4) ? y : x, v = (flip & 4) ? x : y;
            if (flip & 1) u = w-1-u;
            if (flip & 2) v = h-1-v;
            const auto* s = rgb + 3*((top+v)*size_t(img->width)+left+u);
            const float r2020 = s[0] * kInv65535;
            const float g2020 = s[1] * kInv65535;
            const float b2020 = s[2] * kInv65535;
            auto* d = pixels.data()+4*(y*width+x);
            d[0] =  1.6604910021f*r2020 - 0.5876411388f*g2020 - 0.0728498633f*b2020;
            d[1] = -0.1245504745f*r2020 + 1.1328998971f*g2020 - 0.0083494226f*b2020;
            d[2] = -0.0181507634f*r2020 - 0.1005788980f*g2020 + 1.1187296614f*b2020;
            d[3] =  1.0f;
        }
    }
    LibRaw::dcraw_clear_mem(img);
    size_t nw = width, nh = height;
    if (edge && std::max(width,height) > size_t(edge)) {
        const double scale = double(edge)/std::max(width,height);
        nw = std::max(1L, lround(width*scale));
        nh = std::max(1L, lround(height*scale));
        std::vector<float> small(nw*nh*4);
        vImage_Buffer src{pixels.data(),height,width,width*16}, dst{small.data(),nh,nw,nw*16};
        if (vImageScale_ARGBFFFF(&src,&dst,nullptr,kvImageHighQualityResampling)) return 7;
        for (size_t i = 3; i < small.size(); i += 4) small[i] = 1.0f;
        pixels.swap(small);
    }
    const uint32_t header[] = {0x35574152, uint32_t(nw), uint32_t(nh)};
    return fwrite(header,1,sizeof header,stdout) == sizeof header &&
           fwrite(pixels.data(),sizeof(float),pixels.size(),stdout) == pixels.size() && !fflush(stdout) ? 0 : 8;
}
