#include "koma_compute_engine.hpp"
#include <stdexcept>

namespace koma::compute {
using namespace film;
using Size2=std::array<uint32_t,2>;
using Size4=std::array<uint32_t,4>;

FilmRenderer::FilmRenderer(const std::string& shader,const std::string& recipes,const std::string& adapter)
    : gpu(shader,adapter),directory(recipes) {
    if (!optics.prepare(directory,"",error))
        throw std::runtime_error(error);
}

void FilmRenderer::load(const std::string& profile) {
    if (profile.empty()) throw std::invalid_argument("Missing film profile");
    if (profile==recipe.recipe_id) return;
    cf::RecipeData r;
    if (!optics.prepare(directory,profile,error) ||
        !cf::load_recipe_package(directory,profile,optics.forProfile(profile),r,error))
        throw std::runtime_error(error);
    auto lut=gpu.volume(r.lut_size,r.lut_rgba32f.data());
    auto curves=gpu.params(r.density_curves), base=gpu.params(r.base_density);
    auto triple=[&](const float table[][3]) {
        Float4 data[cf::N_WL]{};
        for (int i=0;i<cf::N_WL;++i) data[i]=pack(table[i][0],table[i][1],table[i][2],0);
        return gpu.params(data);
    };
    auto dye=triple(r.dye_density_eff);
    std::array<Memory,3> heads;
    for (int i=0;i<3;++i) {
        if (i && (r.is_positive || r.is_bw || r.cinema_print)) break;
        heads[i]=triple(r.is_positive ? r.slide_view_srgb : r.heads[i].response);
    }
    volume_=std::move(lut); curves_=std::move(curves); base_=std::move(base);
    dye_=std::move(dye); heads_=std::move(heads); recipe=std::move(r);
    density={}; working={}; graded={}; linear={};
}

void FilmRenderer::blur(const Image& src,const Image& dst,const Image& scratch,double sigma,uint32_t channels) {
    if (sigma<=1e-4) { gpu.copy(src,dst); return; }
    std::vector<Image> pyramid{src};
    if (sigma>5.5 && std::min(src.w,src.h)>=32) {
        double remaining=sigma;
        while (remaining>4.5 && std::min(pyramid.back().w,pyramid.back().h)>=24 && pyramid.size()<6) {
            auto& prev=pyramid.back();
            const uint32_t w=(prev.w+1)/2,h=(prev.h+1)/2;
            auto lower=gpu.image(w,h,nullptr,true);
            gpu.run("k_downsample2x",w,h,0,prev,lower,Size2{w,h});
            pyramid.push_back(lower);
            remaining*=.5;
        }
        const double scale=double(1u<<(pyramid.size()-1));
        sigma=std::sqrt(std::max(sigma*sigma-.25*(scale*scale-1),0.))/scale;
    }
    const auto lowResolution=pyramid.back();
    const auto w=lowResolution.w,h=lowResolution.h;
    auto tmp=pyramid.size()==1 ? scratch : gpu.image(w,h,nullptr,true);
    auto out=pyramid.size()==1 ? dst : gpu.image(w,h,nullptr,true);
    auto kernel=cf::build_gaussian_kernel_1d(sigma);
    auto weights=buffer(kernel),params=gpu.params(Conv1DParams{w,h,int32_t(kernel.size()/2),channels});
    gpu.run("k_sep_conv1d_h",w,h,0,lowResolution,tmp,weights,params);
    gpu.run("k_sep_conv1d_v",w,h,0,tmp,out,weights,params);
    for (size_t i=pyramid.size()-1;i>0;--i) {
        auto dest=i==1 ? dst : pyramid[i-1];
        gpu.run("k_upsample_bilinear",dest.w,dest.h,0,out,dest,Size4{dest.w,dest.h,uint32_t(version>=6),0});
        out=dest;
    }
}

void FilmRenderer::mix(const Image& a,const Image& b,const Image& dest,Blend3Params p,bool accumulate) {
    gpu.run(accumulate ? "k_accum_weighted" : "k_blend_per_channel",dest.w,dest.h,0,a,b,dest,gpu.params(p));
}

Float4 FilmRenderer::scatter(Image& image,double pitch,float amount) {
    auto plan=scatterPlan(recipe,version,amount);
    auto w=image.w,h=image.h;
    auto work=gpu.image(w,h),t0=gpu.image(w,h),t1=gpu.image(w,h),t2=gpu.image(w,h);
    Float4 direct{1,1,1,0};
    if (plan.scale>1e-4f) {
        auto& weights=plan.base;
        const bool radial=!recipe.radial.empty();
        bool first=true;
        if (radial) {
            int radius=0;
            auto matrix=radialWeights(recipe,pitch,radius);
            gpu.run("k_radial_return",w,h,0,image,t2,buffer(matrix),radius);
            for (int c=0;c<3;++c) weights[c]=recipe.scatter[c]*plan.scale;
            first=false;
        }
        for (int c=0;!radial && c<3;++c) {
            if (weights[c]<=1e-6f) continue;
            const auto& model=optics.forProfile(recipe.recipe_id).tir_mix[c];
            for (size_t j=0;j<model.weights.size();++j) {
                double sigma=double(model.sigmas_d[j])*(plan.compact?.64:1.)*recipe.base_thickness_um/pitch;
                blur(image,t1,t0,sigma,1u<<c);
                float m=model.weights[j];
                mix(first ? image : t2,t1,work,
                    {w,h,c==0?m:0.f,c==1?m:0.f,c==2?m:0.f,first?0.f:1.f,1.f,0.f},true);
                std::swap(t2,work);
                first=false;
            }
        }
        if (!first) {
            for (int c=0;c<3;++c) direct[c]-=weights[c];
            float edge=!radial && weights[0]>.08f ? std::clamp(weights[0]/.30f,0.f,1.f) : 0.f;
            mix(image,t2,work,{w,h,weights[0],weights[1],weights[2],edge,0.f,plan.compact?1.f:0.f});
            std::swap(image,work);
        }
    }
    if (recipe.bloom_fraction>1e-5f && recipe.bloom_radius_um>0) {
        blur(image,t1,t0,std::max(.45*recipe.bloom_radius_um/pitch,.5));
        blur(image,t2,t0,std::max(1.45*recipe.bloom_radius_um/pitch,1.5));
        mix(t1,t2,t0,{w,h,.38f,.38f,.38f,.62f,1.f,0.f},true);
        float f=plan.bloom;
        for (int c=0;c<3;++c) direct[c]*=1.f-f;
        mix(image,t0,work,{w,h,f,f,f,0,0,0});
        std::swap(image,work);
    }
    return direct;
}

void FilmRenderer::reduce(const Image& src,const Image& dest,uint32_t left,uint32_t top,
                          uint32_t x,uint32_t y,uint32_t step,uint32_t w,uint32_t h) {
    const uint32_t region[]={left,top,x/step,y/step,step,w,h};
    gpu.run("k_reduce_field",w,h,0,src,dest,gpu.params(region));
}

Field FilmRenderer::makeField(const Image& reduced,double pitch,uint32_t step,float amount) {
    auto w=reduced.w,h=reduced.h;
    Image filtered=gpu.image(w,h),light=gpu.image(w,h);
    gpu.copy(reduced,filtered);
    auto direct=scatter(filtered,pitch*step,amount);
    mix(filtered,reduced,light,{w,h,direct.x,direct.y,direct.z,1,-1,0},true);
    return {light,step,direct};
}

Image FilmRenderer::spectral(const float* pixels,uint32_t w,uint32_t h,const CFDevelopOptions& opt) {
    if (!volume_ || !pixels || !w || !h) throw std::invalid_argument("Missing recipe or source");
    auto input=gpu.image(w,h,pixels),exposure=gpu.image(w,h);
    auto params=entry(recipe,optics.forProfile(recipe.recipe_id),version,jpeg,opt,w,h);
    gpu.run("k_spectral_entry_3d",w,h,0,input,volume_,exposure,gpu.params(params));
    return exposure;
}

Image FilmRenderer::developDensity(const Image& exposure,const Negative& plan) {
    auto w=exposure.w,h=exposure.h;
    auto lam=gpu.image(w,h),u=gpu.image(w,h),v=gpu.image(w,h);
    auto ic=gpu.image(w,h),other=gpu.image(w,h);
    auto scratch=plan.diffuse?gpu.image(w,h):Image{};
    gpu.run("k_rd_init_lambda",w,h,0,exposure,lam,u,ic,curves_,gpu.params(plan.initial));
    auto step=gpu.params(plan.step);
    auto ki=buffer(plan.inhibitor),kc=buffer(plan.developer);
    auto conv=gpu.params(DualConv1DParams{w,h,int32_t(plan.inhibitor.size()/2),int32_t(plan.developer.size()/2)});
    for (int i=0;i<plan.steps;++i) {
        gpu.run("k_rd_react_step",w,h,0,lam,u,ic,v,other,step);
        std::swap(u,v); std::swap(ic,other);
        if (plan.diffuse) {
            gpu.run("k_sep_dual_conv1d_h",w,h,0,ic,scratch,ki,kc,conv);
            gpu.run("k_sep_dual_conv1d_v",w,h,0,scratch,other,ki,kc,conv);
            std::swap(ic,other);
        }
    }
    gpu.run("k_rd_calibrate_density",w,h,0,u,v,buffer(plan.reference),buffer(plan.wedge),gpu.params(plan.calibration));
    return v;
}

Image FilmRenderer::grain(const Image& base,const Negative& plan,const CFDevelopOptions& opt,double pitch) {
    auto w=base.w,h=base.h;
    auto layers=grainPlan(recipe,opt,version,pitch,w,h,plan);
    auto temp=gpu.image(w,h),real=gpu.image(w,h),mean=gpu.image(w,h);
    auto smoothed=gpu.image(w,h),expected=gpu.image(w,h);
    auto first=gpu.image(w,h),second=gpu.image(w,h);
    Image input=base;
    for (const auto& layer:layers) {
        auto params=gpu.params(layer.params);
        gpu.run("k_grain_sublayer_sample",w,h,0,base,real,mean,params);
        auto smooth=[&](const Image& src,const Image& dst) {
            if (recipe.is_bw) blur(src,dst,temp,layer.sigma[1]);
            else {
                blur(src,dst,temp,layer.sigma[0],1);
                blur(dst,src,temp,layer.sigma[1],2);
                blur(src,dst,temp,layer.sigma[2],4);
            }
        };
        smooth(real,smoothed); smooth(mean,expected);
        uint32_t flags=layer.params.density_gain>1 ? 4u : layer.params.coverage_coeff.w!=1 ? 2u : 0u;
        gpu.run("k_grain_sublayer_accum",w,h,flags,smoothed,expected,input,first,base,params);
        input=first;
        std::swap(first,second);
    }
    if (recipe.is_bw && !recipe.chromogenic_bw) {
        gpu.run("k_callier_effect",w,h,0,input,first,gpu.params(CallierParams{w,h,.55f,1.35f,.35f,0,0,0}));
        return first;
    }
    return input;
}

void FilmRenderer::develop(const float* pixels,uint32_t w,uint32_t h,CFDevelopOptions opt,const Field* field) {
    density={}; working={}; linear={}; graded={};
    auto exposure=spectral(pixels,w,h,opt);
    const auto longest=std::max(opt.full_width?opt.full_width:w,opt.full_height?opt.full_height:h);
    const double pitch=double(opt.format_width_mm>0?opt.format_width_mm:36.f)*
        (opt.crop_fraction>0?opt.crop_fraction:1.f)*1000./longest;
    bool pointwise=opt.optics_flags & CF_OPTICS_FLAG_POINTWISE;
    if (!pointwise) {
        float amount=effective_halation_amount(opt);
        Field local;
        auto step=field_step(pitch);
        if (!field && version>=6 && step>1) {
            auto reduced=gpu.image((w+step-1)/step,(h+step-1)/step);
            reduce(exposure,reduced,0,0,0,0,step,reduced.w,reduced.h);
            local=makeField(reduced,pitch,step,amount);
            field=&local;
        }
        if (field) {
            auto next=gpu.image(w,h);
            gpu.run("k_apply_field",w,h,0,exposure,field->light,next,
                    Size4{opt.tile_x0,opt.tile_y0,field->step,0},field->direct);
            exposure=next;
        } else scatter(exposure,pitch,amount);
        auto work=gpu.image(w,h),filtered=gpu.image(w,h),scratch=gpu.image(w,h);
        for (int c=0;c<3;++c) {
            float b=recipe.mtf_fraction[c];
            double sigma=recipe.mtf_sigma_um[c]/pitch;
            if (sigma<=.05) continue;
            blur(exposure,filtered,scratch,sigma,1u<<c);
            mix(exposure,filtered,work,{w,h,c==0?b:0.f,c==1?b:0.f,c==2?b:0.f,0,0,0});
            std::swap(work,exposure);
        }
    }
    auto plan=negativePlan(recipe,opt,pitch,w,h);
    auto d=developDensity(exposure,plan);
    if (!pointwise && opt.enable_grain && effective_grain_amount(opt)>1e-4f)
        d=grain(d,plan,opt,pitch);
    density=std::move(d);
}

} // namespace koma::compute
