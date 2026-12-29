#include "koma_compute_engine.hpp"
#include "koma_grade_defaults.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {
using namespace koma;

void message(char* error,size_t capacity,const char* text) {
    if (error && capacity) std::snprintf(error,capacity,"%s",text);
}
template<class Operation>
int guarded(CFEngineRef e,double* elapsed,Operation op) {
    if (!e) return -1;
    try {
        auto start=std::chrono::steady_clock::now();
        e->error.clear();
        op();
        if (elapsed) {
            e->gpu.finish();
            *elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        }
        return 0;
    } catch (const std::exception& ex) {
        e->error=ex.what();
        return -5;
    }
}
void readback(CFEngineRef e,const compute::Image& image,float* dest,CFHistogramData* hist,ColorSpace space) {
    if (!dest && !hist) return;
    std::vector<float> pixels;
    if (!dest) { pixels.resize(size_t(image.w)*image.h*4); dest=pixels.data(); }
    e->gpu.read(image,dest);
    if (hist) compute_histogram(dest,image.w,image.h,space,*hist);
}
} // namespace

CFEngineRef cf_engine_create(const char* shader,const char* recipes,char* error,size_t capacity) {
    try {
        if (!shader || !recipes) throw std::invalid_argument("Missing shader or recipe directory");
        auto device=std::getenv("KOMA_GPU");
        return new KomaEngine(shader,recipes,device?device:"");
    } catch (const std::exception& ex) {
        message(error,capacity,ex.what());
        return nullptr;
    }
}
void cf_engine_destroy(CFEngineRef e) { delete e; }
const char* cf_engine_gpu_name(CFEngineRef e) { return e?e->gpu.name().c_str():""; }
void cf_grading_init_default(CFGradingOptions* opt) { koma::edit::resetGrade(opt); }
void cf_engine_set_source(CFEngineRef e,int version,float jpeg) {
    if (!e) return;
    e->version=std::clamp(version,1,CF_RENDER_VERSION);
    e->jpeg=e->version>=4 && std::isfinite(jpeg)?std::clamp(jpeg,0.f,1.f):0;
}
void cf_engine_set_render_version(CFEngineRef e,int v) { cf_engine_set_source(e,v,0); }
void cf_engine_set_legacy_paper_grade(CFEngineRef e,int enabled) { cf_engine_set_render_version(e,enabled?1:2); }
int cf_engine_load_recipe(CFEngineRef e,const char* name,char* error,size_t capacity) {
    int rc=guarded(e,nullptr,[&]{ e->load(name ? name : ""); });
    if (rc) message(error,capacity,e ? e->error.c_str() : "No engine");
    return rc;
}
int cf_engine_prepare_original(CFEngineRef e,const float* pixels,uint32_t w,uint32_t h,
                               int raw,float ev,double* elapsed) {
    return guarded(e,elapsed,[&]{ e->original(pixels,w,h,raw,ev); });
}
int cf_engine_develop_negative(CFEngineRef e,const float* pixels,uint32_t w,uint32_t h,
                               const CFDevelopOptions* opt,double* elapsed) {
    return guarded(e,elapsed,[&]{
        CFDevelopOptions settings{};
        settings.enable_grain=1;
        settings.seed=42;
        e->develop(pixels,w,h,opt?*opt:settings);
    });
}
int cf_engine_output_darkroom(CFEngineRef e,const CFDarkroomOptions* opt,float* srgb,float* linear,double* elapsed) {
    return guarded(e,elapsed,[&]{
        e->darkroom(opt?*opt:CFDarkroomOptions{},linear!=nullptr);
        e->gpu.read(e->working,srgb);
        e->gpu.read(e->linear,linear);
    });
}
int cf_engine_apply_grading(CFEngineRef e,const CFGradingOptions* opt,float* out,CFHistogramData* hist,double* elapsed) {
    return guarded(e,elapsed,[&]{
        e->grade(opt?*opt:CFGradingOptions{});
        readback(e,e->source(true),out,hist,e->wide()?koma::ColorSpace::Rec2020:koma::ColorSpace::SRGB);
    });
}
int cf_engine_compute_histogram(CFEngineRef e,int useGrade,CFHistogramData* out,double* elapsed) {
    if (!out) return -1;
    return guarded(e,elapsed,[&]{
        readback(e,e->source(useGrade),nullptr,out,e->wide()?koma::ColorSpace::Rec2020:koma::ColorSpace::SRGB);
    });
}
int cf_engine_read_cached_density(CFEngineRef e,float* out) {
    if (!e || !out || !e->density.data) return -1;
    return guarded(e,nullptr,[&]{ e->gpu.read(e->density,out); });
}
int cf_engine_output_transform_hist(CFEngineRef e,int useGrade,CFColorSpace space,CFSoftProofMode proof,
                                    float* out,CFHistogramData* hist,double* elapsed) {
    if (!out && !hist) return -1;
    return guarded(e,elapsed,[&]{
        readback(e,e->output(useGrade,space,proof),out,hist,static_cast<koma::ColorSpace>(space));
    });
}
int cf_engine_output_transform(CFEngineRef e,int useGrade,CFColorSpace space,CFSoftProofMode proof,
                               float* out,double* elapsed) {
    return cf_engine_output_transform_hist(e,useGrade,space,proof,out,nullptr,elapsed);
}
