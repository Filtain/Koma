#include "WindowsIO.hpp"
#include "koma_measurement.hpp"
#include <cmath>
#include <iostream>
#include <fstream>

using namespace koma::windows;
int wmain(int argc,wchar_t** argv) {
    try {
        if (argc!=3) throw std::runtime_error("test_windows_io fixtures new-report-dir");
        Apartment com;
        Path input=fs::absolute(argv[1]),dir=fs::absolute(argv[2]);
        if (!fs::create_directory(dir)) throw std::runtime_error("Use a fresh test directory");
        auto original=input/L"光影 sample.png";
        auto before=readFile(original);
        auto photo=inspect(original);
        if (photo.width!=1201 || photo.height!=743 || photo.raw || photo.path!=original.u8string()) return 2;
        auto image=decode(original,0);
        if (image.width!=1201 || image.height!=743 || image.pixels[0]!=0.f || image.pixels[(1201-1)*4]<.998f) return 3;
        auto rawMeta=inspect(input/L"胶片 raw.dng");
        if (!rawMeta.raw || rawMeta.width!=720 || rawMeta.height!=480 || rawMeta.camera.empty()) return 20;
        auto corrupt=dir/L"invalid.dng";
        publish(corrupt,Bytes{0,1,2});
        try { inspect(corrupt); return 21; } catch (const std::runtime_error&) {}
        std::cout<<"PASS isolated RAW metadata and damaged RAW rejection\n";
        auto raw=decode(input/L"胶片 raw.dng",512);
        if (!raw.raw || raw.width!=512 || raw.height!=341) return 4;
        double total=0;
        for (auto v:raw.pixels) {
            if (!std::isfinite(v)) return 5;
            total+=v;
        }
        if (total<.3*raw.pixels.size()) return 6;
        auto thumb=thumbnail(original);
        if (!thumb || thumb->empty()) return 7;
        std::cout<<"PASS Unicode, WIC, scaled thumbnail, RAW5 decoding\n";
        for (std::string format:{"jpg","png","tif"}) {
            const int bits=format=="tif"?16:8;
            Bytes bytes(size_t(image.width)*image.height*(bits/2));
            for (size_t i=0;i<image.pixels.size();i+=4) for (int c=0;c<4;++c) {
                float v=koma::unit_sample(koma::oetf_channel(koma::ColorSpace::SRGB,image.pixels[i+c]));
                if (bits==8) bytes[i+c]=uint8_t(std::lround(v*255));
                else reinterpret_cast<uint16_t*>(bytes.data())[i+c]=uint16_t(std::lround(v*65535));
            }
            auto path=dir/(L"输出 视图."+wide(format));
            auto encoded=encode(bytes.data(),image.width,image.height,format,bits);
            publish(path,encoded);
            try { publish(path,Bytes{1,2,3}); return 8; } catch (const std::runtime_error&) {}
            if (readFile(path)!=encoded) return 9;
            auto result=decode(path,0);
            if (image.width!=result.width || image.height!=result.height) return 10;
            double mae=0;
            for (size_t i=0;i<result.pixels.size();++i) mae+=std::abs(result.pixels[i]-image.pixels[i]);
            mae/=image.pixels.size();
            std::cout<<format<<" mean absolute linear error "<<mae<<"\n";
            if (!std::isfinite(mae) || mae>(format=="jpg"?.015:.0005)) return 11;
        }
        try { decode(input/L"broken.png",0); return 12; } catch (const std::runtime_error&) {}
        if (before!=readFile(original)) return 13;
        std::cout<<"PASS JPEG, PNG, 16-bit TIFF, existing-file guard, broken input, unchanged source\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
