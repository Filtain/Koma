#include "koma_compute_engine.hpp"
#include <stdexcept>

namespace koma::compute {
using namespace film;

void FilmRenderer::original(const float* pixels,uint32_t w,uint32_t h,bool raw,float base) {
    if (!pixels) throw std::invalid_argument("No original image");
    density={}; working={}; graded={}; linear={};
    auto src=gpu.image(w,h,pixels),dst=gpu.image(w,h);
    float gain=raw ? std::exp2(std::clamp(base*.65f,0.f,1.6f)) : 0.f;
    gpu.run("k_original",w,h,wide()?8:0,src,dst,gain);
    working=dst;
}

void FilmRenderer::darkroom(CFDarkroomOptions options,bool needLinear) {
    if (!density.data) throw std::logic_error("No developed negative");
    auto w=density.w,h=density.h;
    working={}; graded={}; linear={};
    auto dst=gpu.image(w,h),second=gpu.image(needLinear?w:1,needLinear?h:1);
    Float4 light[cf::N_WL]{};
    const auto& shared=optics.forProfile(recipe.recipe_id);
    auto plan=outputPlan(recipe,shared,options,version,w,h,needLinear,light);
    const uint32_t flags=(wide()?8:0)|(plan.paired?1:0);
    if (plan.paper<0) {
        gpu.run("k_output_scanner_81",w,h,flags,density,dst,second,dye_,base_,
                heads_[plan.scanner],gpu.params(plan.scan));
    } else {
        auto& p=shared.papers.at(plan.paper);
        Float4 paper[cf::N_WL]{},view[cf::N_WL]{};
        for (int i=0;i<cf::N_WL;++i) {
            for (int c=0;c<3;++c) {
                if (!plan.usesFiltered) light[i][c]=shared.enlarger_3200k_spd[i]*p.spectral_sensitivity[i][c];
                paper[i][c]=p.dye_density[i][c];
                view[i][c]=shared.viewing_d65_spd[i]*shared.cie_cmf[i][c];
            }
            paper[i].w=p.substrate_reflectance[i];
        }
        gpu.run("k_output_paper_wc_81",w,h,flags,density,dst,second,dye_,base_,gpu.params(light),
                gpu.params(paper),gpu.params(p.density_curves),buffer(p.wc_bounce_lut),
                gpu.params(view),gpu.params(plan.print));
    }
    working=dst;
    if (needLinear) linear=second;
}

namespace {
MistParams mistParams(uint32_t w,uint32_t h,const CFGradeTools& controls,bool wide) {
    return {w,h,std::clamp(controls.mist_amount,0.f,1.f),std::clamp(controls.mist_threshold,0.f,1.f),
            std::clamp(controls.mist_warmth,-1.f,1.f),uint32_t(wide),0,0};
}
}

Image FilmRenderer::mistField(const Image& image,const CFGradingOptions& opt,double edge) {
    auto w=image.w,h=image.h;
    auto light=gpu.image(w,h),scratch=gpu.image(w,h),out=gpu.image(w,h);
    auto params=mistParams(w,h,opt.tools,wide());
    gpu.run("k_mist_extract",w,h,0,image,light,gpu.params(params));
    auto sigma=edge*(.0055+.0165*std::clamp(opt.tools.mist_radius,0.f,1.f));
    if (w<opt.full_width || h<opt.full_height) sigma=std::min(sigma,48.);
    blur(light,out,scratch,sigma);
    return out;
}

void FilmRenderer::grade(const CFGradingOptions& opt,const Image* mist) {
    graded={};
    if (!working.data) throw std::logic_error("Missing grading input");
    if (!opt.enabled) return;
    auto w=working.w,h=working.h;
    float curves[1280];
    auto p=gradingPlan(opt,version,wide(),w,h,curves);
    auto dst=gpu.image(w,h);
    // The OpenCL ABI always has all arguments, even if there are no masks.
    auto empty=gpu.params(uint32_t(0));
    Memory layers=empty,strokes=empty,grid=empty;
    if (p.mask_count) {
        const auto& m=*opt.masks;
        if (p.mask_count>12 || !m.layers || !m.grid || m.grid_count<256*p.mask_count+1 ||
            m.segment_count>16000 || (m.segment_count && !m.segments)) throw std::invalid_argument("Invalid mask data");
        layers=gpu.bytes(m.layers,sizeof(CFMask)*m.count);
        if (m.segment_count) strokes=gpu.bytes(m.segments,sizeof(CFSegment)*m.segment_count);
        grid=gpu.bytes(m.grid,sizeof(uint32_t)*m.grid_count);
    }
    gpu.run("k_post_grading",w,h,wide()?8:0,working,dst,gpu.params(p),gpu.params(curves),layers,strokes,grid);
    if (opt.tools.mist_amount>1.e-4f && opt.tools.diagnostic==0.f) {
        auto out=gpu.image(w,h);
        auto params=mistParams(w,h,opt.tools,wide());
        if (mist) {
            MistFieldParams mp{w,h,p.tile_x0,p.tile_y0,p.full_width,p.full_height,
                params.amount,params.warmth,params.is_wide,0,0,0};
            gpu.run("k_mist_composite_field",w,h,0,dst,*mist,out,gpu.params(mp));
        } else {
            auto glow=mistField(dst,opt,std::max(p.full_width,p.full_height));
            gpu.run("k_mist_composite",w,h,0,dst,glow,out,gpu.params(params));
        }
        dst=out;
    }
    graded=dst;
}

Image FilmRenderer::source(bool useGrade) const {
    auto src=useGrade && graded.data ? graded : working;
    if (!src.data) throw std::logic_error("Missing rendered image");
    return src;
}
Image FilmRenderer::output(bool useGrade,CFColorSpace target,CFSoftProofMode proof,bool canvas) {
    const auto src=source(useGrade);
    if (target<CF_COLOR_SPACE_SRGB || target>CF_COLOR_SPACE_EXTENDED_LINEAR_P3 ||
        proof<CF_SOFT_PROOF_NONE || proof>CF_SOFT_PROOF_REC2020) throw std::invalid_argument("Unsupported transform");
    const auto w=src.w,h=src.h;
    auto dst=gpu.image(w,h);
    MetalOutputParams p{w,h,uint32_t(wide()),uint32_t(target),uint32_t(proof),uint32_t(version),uint32_t(canvas),0};
    gpu.run("k_output_transform",w,h,0,src,dst,gpu.params(p));
    return dst;
}
} // namespace koma::compute
