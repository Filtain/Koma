// Single photo per process. stdout carries an oriented, Extended Linear sRGB RGBA32F frame ("RAW5").
#include <libraw/libraw.h>
#if !LIBRAW_COMPILE_CHECK_VERSION_NOTLESS(0, 21)
#error "Koma RAW5 requires LibRaw 0.21 or newer for Rec.2020 output and raw_inset_crops"
#endif
#include "koma_resize.hpp"
#include "koma_raw_probe.hpp"
#include <ctime>
#include <cstring>
#include "../color/koma_color_constants.gen.hpp"
#include <cstdlib>
#include <memory>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <vector>

#ifdef _WIN32
#include <cwchar>
static int number(const wchar_t* text) { return int(std::wcstol(text, nullptr, 10)); }
int wmain(int argc, wchar_t** argv) {
#else
static int number(const char* text) { return std::atoi(text); }
int main(int argc, char** argv) {
#endif
    if (argc < 3 || argc > 4) return 2;
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
#ifdef _WIN32
    bool probe=std::wcscmp(argv[2],L"--probe")==0;
#else
    bool probe=std::strcmp(argv[2],"--probe")==0;
#endif
    const int edge = number(argv[2]);
    if (edge < 0 || edge > 8192) return 2;
    int hlMode = 2; // default: LibRaw blend
    if (argc == 4) {
        int m = number(argv[3]);
        if (m < 0 || m > 9) return 2;
        hlMode = m;
    }
    // Reject a mismatched shared library before using its versioned structs.
    if (!LIBRAW_RUNTIME_CHECK_VERSION_EXACT()) {
        std::fputs("LibRaw headers and runtime must have the same major and minor version.\n", stderr);
        return 3;
    }
    LibRaw raw;
    if (raw.open_file(argv[1])) return 3;
    auto sizes = raw.imgdata.sizes;
    if (probe) {
        koma::raw::Probe info{};
        auto w=sizes.width,h=sizes.height;
        auto crop=sizes.raw_inset_crops[0];
        if (crop.cwidth && crop.cheight && crop.cleft+crop.cwidth<=w && crop.ctop+crop.cheight<=h) {
            w=crop.cwidth; h=crop.cheight;
        }
        if (!w || !h || uint64_t(w)*h>150000000) return 6;
        if (sizes.flip>0 && (sizes.flip&4)) std::swap(w,h);
        info.width=w;
        info.height=h;
        const auto& other=raw.imgdata.other;
        info.iso=other.iso_speed;
        info.aperture=other.aperture;
        info.shutter=other.shutter;
        info.focal=other.focal_len;
        const auto& model=raw.imgdata.idata.model;
        const auto& lens=raw.imgdata.lens.Lens;
        std::memcpy(info.camera,model,std::min(sizeof(info.camera)-1,sizeof(model)));
        std::memcpy(info.lens,lens,std::min(sizeof(info.lens)-1,sizeof(lens)));
        if (other.timestamp>0) {
            const auto* time=std::localtime(&other.timestamp);
            if (time) std::strftime(info.capture,sizeof(info.capture),"%Y:%m:%d %H:%M:%S",time);
        }
        return fwrite(&info,1,sizeof(info),stdout)==sizeof(info) && !fflush(stdout)?0:8;
    }
    auto &p = raw.imgdata.params;
    p.output_bps = 16;
    p.gamm[0] = p.gamm[1] = 1;
    p.no_auto_bright = 1;
    p.use_camera_wb = 1;
    p.output_color = 8; // Rec.2020 D65 linear (wide gamut, avoids clipping out-of-sRGB colors)
    p.user_flip = 0; // crop on sensor axes, rotate afterwards
    p.highlight = hlMode;
    if (raw.unpack() || raw.dcraw_process()) return 4;
    std::unique_ptr<libraw_processed_image_t, decltype(&LibRaw::dcraw_clear_mem)>
        img(raw.dcraw_make_mem_image(), &LibRaw::dcraw_clear_mem);
    if (!img || img->type != LIBRAW_IMAGE_BITMAP || img->bits != 16 || img->colors != 3) return 5;
    const auto crop = sizes.raw_inset_crops[0];
    int left = 0, top = 0, w = img->width, h = img->height;
    if (crop.cwidth && crop.cheight && crop.cleft + crop.cwidth <= w && crop.ctop + crop.cheight <= h) {
        left = crop.cleft; top = crop.ctop; w = crop.cwidth; h = crop.cheight;
    }
    const int flip = sizes.flip < 0 ? 0 : sizes.flip;
    const size_t width = (flip & 4) ? h : w, height = (flip & 4) ? w : h;
    if (!width || !height || width*height > 150000000 ||
        uint64_t(img->width)*img->height*6 > img->data_size) return 6;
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
            const auto linear = koma::color_spec::kRec2020ToSRGB *
                koma::Vec3{s[0] * kInv65535, s[1] * kInv65535, s[2] * kInv65535};
            auto* d = pixels.data()+4*(y*width+x);
            d[0] = linear.x;
            d[1] = linear.y;
            d[2] = linear.z;
            d[3] =  1.0f;
        }
    }
    img.reset();
    size_t nw = width, nh = height;
    if (edge && std::max(width,height) > size_t(edge)) {
        const double scale = double(edge)/std::max(width,height);
        nw = std::max(1L, lround(width*scale));
        nh = std::max(1L, lround(height*scale));
        std::vector<float> resized(nw*nh*4);
        if (!koma::raw::resize_preview(pixels.data(), width, height, resized.data(), nw, nh)) return 7;
        pixels.swap(resized);
    }
    const uint32_t header[] = {0x35574152, uint32_t(nw), uint32_t(nh)};
    return fwrite(header,1,sizeof header,stdout) == sizeof header &&
           fwrite(pixels.data(),sizeof(float),pixels.size(),stdout) == pixels.size() && !fflush(stdout) ? 0 : 8;
}
