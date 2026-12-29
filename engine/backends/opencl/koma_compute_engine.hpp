#pragma once
#include "koma_cl.hpp"
#include "koma_film_plan.hpp"
#include "koma_gpu_params.hpp"
#include "koma_measurement.hpp"
#include <array>
#include <vector>

namespace koma::compute {

struct Field {
    Image light;
    uint32_t step=1;
    film::Float4 direct{1,1,1,0};
};

class FilmRenderer {
public:
    FilmRenderer(const std::string& shader, const std::string& recipes,const std::string& adapter);
    void load(const std::string& profile);
    void original(const float* pixels,uint32_t w,uint32_t h,bool raw,float base);
    void develop(const float* pixels,uint32_t w,uint32_t h,CFDevelopOptions opt,const Field* field=nullptr);
    void darkroom(CFDarkroomOptions options,bool linear);
    void grade(const CFGradingOptions& options,const Image* mist=nullptr);
    Image output(bool graded,CFColorSpace target,CFSoftProofMode proof,bool canvas=false);
    Image source(bool graded) const;
    Field makeField(const Image& reduced,double pitch,uint32_t step,float amount);
    Image spectral(const float* pixels,uint32_t w,uint32_t h,const CFDevelopOptions& opt);
    Image mistField(const Image& image,const CFGradingOptions& opt,double edge);
    void reduce(const Image& src,const Image& dest,uint32_t left,uint32_t top,
                uint32_t x,uint32_t y,uint32_t step,uint32_t w,uint32_t h);

    Device gpu;
    const std::string directory;
    cf::OpticsBank optics;
    cf::RecipeData recipe;
    int version=CF_RENDER_VERSION;
    float jpeg=0;
    Image density, working, graded, linear;
    std::string error;
    bool wide() const { return version>=8; }
    template<class T> Memory buffer(const std::vector<T>& data) { return gpu.bytes(data.data(),sizeof(T)*data.size()); }
private:
    Memory volume_, curves_, dye_, base_;
    std::array<Memory,3> heads_;
    void blur(const Image& src,const Image& dst,const Image& scratch,double sigma,uint32_t channels=7u);
    void mix(const Image& a,const Image& b,const Image& dest,film::Blend3Params p,bool accumulate=false);
    film::Float4 scatter(Image& image,double pitch,float amount);
    Image developDensity(const Image& exposure,const film::Negative& plan);
    Image grain(const Image& base,const film::Negative& plan,const CFDevelopOptions& opt,double pitch);
};

} // namespace koma::compute

struct KomaEngine final : koma::compute::FilmRenderer {
    using FilmRenderer::FilmRenderer;
};
