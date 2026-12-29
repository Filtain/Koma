#include "koma_cl.hpp"
#include "koma_gpu_params.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

int main(int argc,char** argv) {
    if (argc<2 || argc>3) return 2;
    try {
        koma::compute::Device device(argv[1],argc>2?argv[2]:"");
        std::cout << "Device: " << device.name() << '\n';
        // The last band of a tiled frame has neither an aligned width nor
        // an aligned height. Exercise host->texture->texture->host as well.
        for (unsigned w : {353u,449u,608u,1103u}) for (unsigned h : {203u,205u,621u}) {
            std::vector<float> src(w*h*4),dst(src.size(),-1);
            for (size_t i=0;i<src.size();++i) src[i]=float(i+1)/float(src.size());
            auto tex=device.image(w,h,src.data()),tmp=device.image(w,h);
            device.read(tex,dst.data());
            if (src!=dst) throw std::runtime_error("Odd-size upload mismatch "+std::to_string(w)+"x"+std::to_string(h));
            device.copy(tex,tmp);
            std::fill(dst.begin(),dst.end(),-2.f);
            device.read(tmp,dst.data());
            if (src!=dst) throw std::runtime_error("Odd-size copy mismatch "+std::to_string(w)+"x"+std::to_string(h));
        }
        constexpr unsigned width=37, height=23;
        std::array<float,width*height*4> image{},result{};
        for (size_t i=0;i<image.size();++i) image[i]=(i%4==3)?1.f:float(i%253)/252.f;
        auto input=device.image(width,height,image.data());
        auto working=device.image(width,height);
        auto output=device.image(width,height);
        device.run("k_original",width,height,8,input,working,0.f);
        koma::MetalOutputParams settings{width,height,1,0,0,9,0,0};
        device.run("k_output_transform",width,height,8,working,output,device.params(settings));
        device.read(output,result.data());
        using namespace koma;
        const auto transform=film_output_options(9,ColorSpace::SRGB);
        const auto matrix=rgb_to_rgb_matrix(ColorSpace::SRGB,ColorSpace::Rec2020);
        float error=0;
        std::array<float,width*height*4> stage{};
        device.read(working,stage.data());
        size_t worst=0;
        for (size_t i=0;i<result.size();i+=4) {
            Vec3 linear{image[i],image[i+1],image[i+2]};
            const auto expected=output_transform_pixel(oetf(ColorSpace::SRGB,matrix*linear),transform);
            for (int k=0;k<4;++k) {
                if (!std::isfinite(result[i+k])) throw std::runtime_error("Non-finite output");
                const float delta=std::abs(result[i+k]-(k==3 ? 1.f : expected[k]));
                if (delta>error) {error=delta; worst=i;}
            }
        }
        std::cout << "sRGB error vs CPU maximum " << error << '\n';
        if (error>.002f) {
            Vec3 c{image[worst],image[worst+1],image[worst+2]};
            auto middle=oetf(ColorSpace::SRGB,matrix*c);
            auto expected=output_transform_pixel(middle,transform);
            for (int k=0;k<3;k++) std::cerr<<c[k]<<" -> "<<stage[worst+k]<<" CPU "<<middle[k]
                <<" -> "<<result[worst+k]<<" CPU "<<expected[k]<<'\n';
            throw std::runtime_error("Output drift");
        }
        std::cout << "PASS OpenCL source, command queue, readback, output transform\n";
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
