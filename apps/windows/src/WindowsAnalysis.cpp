#include "WindowsSession.hpp"
#include "koma_preview_color.hpp"
#include <wincrypt.h>
#include <algorithm>

namespace koma::windows {
using namespace studio;
namespace {
Image displaySource(Image source,float ev) {
    OriginalPreview tone(source.raw,ev,CF_RENDER_VERSION);
    for (size_t i=0;i<source.pixels.size();i+=4) for (int k=0;k<3;++k)
        source.pixels[i+k]=oetf_channel(ColorSpace::SRGB,tone.srgb_linear(source.pixels[i+k]));
    return source;
}
// Box downsample the already decoded linear preview exactly as the Metal
// analysis path does. A second decode can meter or demosaic differently.
Image trialInput(const Image& source) {
    const unsigned step=std::max(1u,std::max(source.width,source.height)/320);
    if (step==1) return source;
    Image preview;
    preview.raw=source.raw;
    preview.width=std::max(1u,source.width/step);
    preview.height=std::max(1u,source.height/step);
    preview.pixels.resize(size_t(preview.width)*preview.height*4,1.f);
    for (unsigned y=0;y<preview.height;++y) for (unsigned x=0;x<preview.width;++x) {
        double sum[3]{};
        unsigned count=0;
        for (unsigned j=y*step;j<std::min(source.height,(y+1)*step);++j) {
            for (unsigned i=x*step;i<std::min(source.width,(x+1)*step);++i) {
                for (int k=0;k<3;++k) sum[k]+=source.pixels[(size_t(j)*source.width+i)*4+k];
                ++count;
            }
        }
        for (int k=0;k<3;++k) preview.pixels[(size_t(y)*preview.width+x)*4+k]=float(sum[k])*(1.f/count);
    }
    return preview;
}
Image fromDataUrl(const std::string& data) {
    auto comma=data.find(',');
    if (data.size()>32*1024*1024 || comma==std::string::npos || comma>96 ||
        data.rfind("data:image/",0)!=0 || data.substr(0,comma).find(";base64")==std::string::npos)
        throw std::invalid_argument("请拖入不超过 24 MB 的图片，或使用文件选择器");
    const char* start=data.c_str()+comma+1;
    DWORD count=DWORD(data.size()-comma-1),needed=0;
    if (!CryptStringToBinaryA(start,count,CRYPT_STRING_BASE64,nullptr,&needed,nullptr,nullptr) || needed>24*1024*1024)
        throw std::invalid_argument("无法读取参考图");
    Bytes decoded(needed);
    if (!CryptStringToBinaryA(start,count,CRYPT_STRING_BASE64,decoded.data(),&needed,nullptr,nullptr))
        throw std::invalid_argument("参考图格式不正确");
    decoded.resize(needed);
    return decodeMemory(decoded,360);
}
} // namespace

// The image analysis API uses an encoded Display P3 thumbnail. Converting
// before quantization keeps P3 colors that are outside the sRGB triangle.
Statistics photoStatistics(const Image& image,float ev,SceneDescriptor* scene) {
    OriginalPreview tone(image.raw,ev,CF_RENDER_VERSION);
    Bytes rgba(image.pixels.size(),255);
    for (size_t i=0;i<rgba.size();i+=4) {
        auto p=image.pixels.data()+i;
        auto rgb=oetf(ColorSpace::DisplayP3,tone.p3_linear({p[0],p[1],p[2]}));
        rgba[i]=uint8_t(unit_sample(rgb.x)*255+.5f);
        rgba[i+1]=uint8_t(unit_sample(rgb.y)*255+.5f);
        rgba[i+2]=uint8_t(unit_sample(rgb.z)*255+.5f);
    }
    if (scene) *scene=sceneDescriptor(rgba.data(),image.width,image.height);
    return KomaReferenceMatch::analyze_rgba8(rgba.data(),image.width,image.height,true);
}

Json Renderer::analyze(const Json& request,const Statistics* reference,const std::function<bool()>& current,
                       const Statistics* target) {
    if (!current_) throw std::runtime_error("请先打开一张照片");
    auto input=trialInput(current_->source);
    auto baseline=target ? *target : photoStatistics(decode(fs::u8path(photo_.path),360),baseEv_);
    const float trim=input.raw ? KomaRawLight::trim(current_->source.pixels.data(),current_->source.pixels.size()/4,
                                                    baseEv_,CF_RENDER_VERSION) : 0.f;
    auto trial=[&](const Json& doc) -> Statistics {
        if (!current()) return {};
        auto film=studio::film(doc);
        auto dev=film.develop(metering(film.version()));
        dev.enable_grain=0;
        auto dark=film.darkroom();
        edit::GradeOptions gradeOptions{};
        edit::grading(grade(field(doc,"grading")),gradeOptions);
        invalidate();
        select(film,jpegStrength_);
        auto trialPixels=input.pixels;
        if (input.raw && dev.adjustRaw(trim)) dev.applyRaw(trialPixels.data(),trialPixels.size()/4,trim,!reference);
        std::vector<float> out(trialPixels.size());
        if (cf_engine_develop_negative(engine_,trialPixels.data(),input.width,input.height,&dev,nullptr) ||
            cf_engine_output_darkroom(engine_,&dark,nullptr,nullptr,nullptr) ||
            cf_engine_apply_grading(engine_,&gradeOptions,nullptr,nullptr,nullptr) ||
            cf_engine_output_transform(engine_,gradeOptions.enabled,CF_COLOR_SPACE_DISPLAY_P3,
                                       CF_SOFT_PROOF_NONE,out.data(),nullptr))
            throw std::runtime_error("无法评估调色结果");
        return KomaReferenceMatch::analyze_float_rgba(out.data(),input.width,input.height,true);
    };
    return reference?referenceMatch(*reference,baseline,trial)
                    :autoGrade(baseline,text(request,"intent","editorial_film"),text(request,"recipeId"),trial);
}

void Session::analysis(const Json& body) {
    auto action=text(body,"action");
    if (action=="clusterBurstPhotos") {
        std::vector<catalog::Photo> items;
        for (const auto& id:field(body,"photoIds")) {
            if (items.size()>=60) break;
            if (!id.is_string()) continue;
            auto p=store().photo(id.get<std::string>());
            if (p && fs::u8path(p->path).is_absolute() && supported(fs::u8path(p->path))) items.push_back(*p);
        }
        auto ticket=catalogSerial();
        decode_.push([this,items=std::move(items),ticket,threshold=number(body,"distanceThreshold",.55)] {
            Json result;
            try {
                Apartment com;
                std::vector<Candidate> photos;
                for (const auto& p:items) {
                    if (stopping_ || ticket!=catalogSerial()) return;
                    try {
                        auto image=decode(fs::u8path(p.path),360);
                        auto ev=cf_compute_scene_metering_ev_for_version(image.pixels.data(),image.width,image.height,image.raw,CF_RENDER_VERSION);
                        SceneDescriptor scene;
                        photos.push_back(describe(p,photoStatistics(image,ev,&scene)));
                        photos.back().scene=scene;
                    } catch (const std::exception&) {}
                }
                result=groupBursts(photos,threshold);
            } catch (const std::exception& e) {result={{"ok",false},{"message",e.what()}};}
            post_([this,ticket,result] {
                if (catalogSerial()==ticket) notify_("onBurstClusterResult",result);
            });
        });
        return;
    }
    const auto which=action=="autoGradeDesktop"?std::string("onAutoGradeResult"):std::string("onReferenceAnalyzed");
    const auto id=active_;
    if (id.empty()) { notify_(which,{{"ok",false},{"message","请先打开一张要调色的照片"}}); return; }
    Path reference;
    if (action=="pickReferencePhoto") {
        if (testing_) return;
        auto files=choosePhotos(owner_,true);
        if (files.empty()) return;
        reference=files.front();
    }
    const auto load=tasks_.load.current();
    const bool automatic=action=="autoGradeDesktop";
    auto& jobs=automatic?tasks_.grade:reference_;
    const auto ticket=jobs.issue();
    auto current=[this,load,ticket,&jobs]{return !stopping_ && tasks_.load.accepts(load) && jobs.accepts(ticket);};
    compute_.push([this,which,id,reference,body,automatic,current] {
        if (!current()) return;
        Json result;
        Blob thumb;
        try {
            Apartment com;
            if (renderer().currentId()!=id) throw std::runtime_error("请等待照片加载完成");
            if (automatic) result=renderer().analyze(body,nullptr,current);
            else {
                auto raw=reference.empty()?fromDataUrl(text(body,"base64")):decode(reference,360);
                auto ev=cf_compute_scene_metering_ev_for_version(raw.pixels.data(),raw.width,raw.height,raw.raw,CF_RENDER_VERSION);
                auto ref=photoStatistics(raw,ev);
                auto input=displaySource(std::move(raw),ev);
                thumb=jpeg(input.pixels.data(),input.width,input.height);
                result=renderer().analyze(body,&ref,current);
                result["name"]=reference.empty()?text(body,"name","参考图"):reference.filename().u8string();
            }
            result["photoId"]=id;
        } catch (const std::exception& e) { result={{"ok",false},{"message",e.what()}}; }
        post_([this,id,current,which,thumb,result=std::move(result)]() mutable {
            if (!current() || id!=active_) return;
            if (thumb && number(result,"ok")) {
                referenceThumb_=thumb;
                result["thumbnail"]="https://koma.local/__reference?v="+std::to_string(++version_);
            }
            notify_(which,result);
        });
    },&jobs);
}
} // namespace koma::windows
