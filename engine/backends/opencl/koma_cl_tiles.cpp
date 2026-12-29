#include "koma_compute_engine.hpp"
#include "koma_tiles.hpp"

namespace koma::tiles {
struct ComputeTiles final : Driver {
    compute::FilmRenderer& renderer;
    compute::Field field;
    compute::Image glow;
    ComputeTiles(CFEngineRef e,const Job& job) : Driver(job,e->version),renderer(*e) {}

    bool scatter(const CFDevelopOptions& opt,double pitch) override {
        auto& gpu=renderer.gpu;
        const auto w=job.width,h=job.height,step=koma::film::field_step(pitch);
        auto reduced=gpu.image((w+step-1)/step,(h+step-1)/step);
        // Exposure is nonlinear. Compute spectral entry before downsampling and
        // include the three-pixel JPEG detection border around every chunk.
        constexpr uint32_t chunk=1024;
        std::vector<float> input((chunk+6)*(chunk+6)*4);
        for (uint32_t y=0;y<h;y+=chunk) {
            for (uint32_t x=0;x<w;x+=chunk) {
                const auto left=std::min(x,3u),top=std::min(y,3u);
                const auto tw=left+std::min(w-x,chunk+3),th=top+std::min(h-y,chunk+3);
                const auto ow=(std::min(w-x,chunk)+step-1)/step,oh=(std::min(h-y,chunk)+step-1)/step;
                for (uint32_t r=0;r<th;++r) {
                    auto src=job.input+4*(size_t(y-top+r)*w+x-left);
                    std::copy_n(src,tw*4,input.data()+size_t(r)*tw*4);
                }
                auto exposure=renderer.spectral(input.data(),tw,th,opt);
                renderer.reduce(exposure,reduced,left,top,x,y,step,ow,oh);
                gpu.finish(); // bound in-flight allocations on large files
            }
        }
        field=renderer.makeField(reduced,pitch,step,koma::film::effective_halation_amount(opt));
        gpu.finish();
        return true;
    }
    void prepare(const float* input,uint32_t w,uint32_t h,const CFDevelopOptions& dev,
                 const compute::Field* scatter) {
        if (film) {
            renderer.develop(input,w,h,dev,scatter);
            renderer.darkroom(job.dark?*job.dark:CFDarkroomOptions{},false);
        } else renderer.original(input,w,h,job.source==Source::OriginalRAW,dev.base_exposure_ev);
    }
    bool mist(const float* input,uint32_t w,uint32_t h,const CFDevelopOptions& dev,
              const CFGradingOptions& options) override {
        prepare(input,w,h,dev,nullptr);
        renderer.grade(options);
        glow=renderer.mistField(renderer.source(true),*job.grade,std::max(w,h));
        renderer.gpu.finish();
        return true;
    }
    int draw(const float* input,float* dest,uint32_t w,uint32_t h,const CFDevelopOptions& dev,
             const CFGradingOptions& options) override {
        prepare(input,w,h,dev,field.light.data?&field:nullptr);
        if (grade) renderer.grade(options,glow.data?&glow:nullptr);
        auto image=transform?renderer.output(grade,job.space,CF_SOFT_PROOF_NONE):renderer.source(grade);
        renderer.gpu.read(image,dest);
        return 0;
    }
};

int dispatch(CFEngineRef eng,const Job& job,CFDevelopOptions opt) {
    try {
        eng->error.clear();
        return ComputeTiles(eng,job).run(opt);
    } catch (const std::exception& e) {
        eng->error=e.what();
        return -5;
    }
}
} // namespace koma::tiles
