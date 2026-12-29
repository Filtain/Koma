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
Image measured(Image source) {
    auto ev=cf_compute_scene_metering_ev_for_version(source.pixels.data(),source.width,source.height,source.raw,CF_RENDER_VERSION);
    return displaySource(std::move(source),ev);
}
Statistics stats(const Image& preview) {
    return KomaReferenceMatch::analyze_float_rgba(preview.pixels.data(),preview.width,preview.height);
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
    return decodeMemory(decoded,480);
}
} // namespace

Json Renderer::analyze(const Json& request,const Image* reference,const std::function<bool()>& current) {
    if (!current_) throw std::runtime_error("请先打开一张照片");
    auto input=decode(fs::u8path(photo_.path),420);
    auto baseline=stats(displaySource(input,baseEv_));
    auto trial=[&](const Json& doc) -> Statistics {
        if (!current()) return {};
        auto film=studio::film(doc);
        auto dev=film.develop(metering(film.version()));
        auto dark=film.darkroom();
        edit::GradeOptions gradeOptions{};
        edit::grading(grade(field(doc,"grading")),gradeOptions);
        invalidate();
        select(film,jpegStrength_);
        auto trialPixels=input.pixels;
        if (input.raw) {
            float trim=KomaRawLight::trim(trialPixels.data(),trialPixels.size()/4,dev.base_exposure_ev,dev.version);
            if (dev.adjustRaw(trim)) dev.applyRaw(trialPixels.data(),trialPixels.size()/4,trim,true);
        }
        Bytes packed(input.pixels.size());
        if (cf_engine_render_packed(engine_,trialPixels.data(),input.width,input.height,512,&dev,&dark,&gradeOptions,
                                    packed.data(),8,packed.size())) throw std::runtime_error("无法评估调色结果");
        return KomaReferenceMatch::analyze_rgba8(packed.data(),input.width,input.height);
    };
    return reference?referenceMatch(stats(*reference),baseline,trial)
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
                        auto image=measured(decode(fs::u8path(p.path),320));
                        photos.push_back(describe(p,image.pixels.data(),int(image.width),int(image.height)));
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
                auto input=measured(reference.empty()?fromDataUrl(text(body,"base64")):decode(reference,480));
                thumb=jpeg(input.pixels.data(),input.width,input.height);
                result=renderer().analyze(body,&input,current);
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
