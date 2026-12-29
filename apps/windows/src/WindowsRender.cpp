#include "WindowsRender.hpp"
#include "koma_compute_engine.hpp"
#include "koma_lut.hpp"
#include "koma_sample.hpp"
#include "koma_preview_color.hpp"
#include <chrono>
#include <iomanip>
#include <sstream>

namespace koma::windows {
using namespace studio;
namespace {
using Clock=std::chrono::steady_clock;
double elapsed(Clock::time_point start) { return std::chrono::duration<double,std::milli>(Clock::now()-start).count(); }

void completed(int rc,CFEngineRef e,const char* action) {
    if (rc) throw std::runtime_error(e && !e->error.empty()?e->error:action);
}
void correct(Image& image,edit::DevelopOptions& dev,bool direct,const geometry::Corrections& geometry) {
    if (image.raw) {
        size_t count=size_t(image.width)*image.height;
        float trim=KomaRawLight::trim(image.pixels.data(),count,dev.base_exposure_ev,dev.version);
        if ((!direct && dev.adjustRaw(trim)) || (direct && (dev.hasRawWb() || dev.rawHighlightMode!=0)))
            dev.applyRaw(image.pixels.data(),count,trim,!direct);
    }
    if (geometry.modifiesLight() && !geometry::correct(image.pixels.data(),int(image.width),int(image.height),geometry))
        throw std::runtime_error("镜头校正失败");
}
std::string negativeKey(const Json& doc) {
    // Only changes affecting scene light, emulsion or optics invalidate density.
    Json effective=Json::object();
    for (const char* key:{"renderVersion","filmDisabled","recipeId","stockCalibration","jpegDisabled",
                          "rawGray","rawTemp","rawTint","rawHighlightMode","formatMm","enableGrain",
                          "grainAmount","halationAmount","userExposureEv","pushStops","corrections"})
        if (doc.contains(key)) effective[key]=doc.at(key);
    return effective.dump();
}
std::string printKey(const Json& doc) {
    return Json::array({field(doc,"scannerHead"),field(doc,"outputMode"),
                        field(doc,"printExposureEv"),field(doc,"userWarmth")}).dump();
}

template<class T>
void project(std::vector<T>& pixels,const geometry::Plane<>& plane) {
    if (plane.identity()) return;
    std::vector<T> dest(size_t(plane.width)*plane.height*4);
    geometry::project(pixels.data(),dest.data(),plane);
    pixels.swap(dest);
}
void displayGrade(const Json& doc,const Json& compare,int view,edit::GradeOptions& out) {
    const bool solo=(view==16 || (view>=32 && view<44)) && compare.is_object();
    edit::grading(grade(solo?compare:field(doc,"grading")),out);
    if ((view==4 && out.tools.range_h>0) || (view>=32 && view<44 && out.masks)) {
        out.enabled=1;
        out.tools.diagnostic=float(view);
    }
    if (view==8) out.enabled=0;
}

float exposure(const Image& source,int version) {
    const auto* data=source.pixels.data();
    if (version==1 && source.raw) return cf_compute_scene_metering_ev_v1(data,source.width,source.height,1);
    return cf_compute_scene_metering_ev_for_version(data,source.width,source.height,source.raw,version<9?8:9);
}
} // namespace

Renderer::Renderer() {
    const auto root=installPath();
    char error[2048]{};
    engine_=cf_engine_create((root/L"koma.cl").u8string().c_str(),(root/L"recipes"/L"v1").u8string().c_str(),error,sizeof(error));
    if (!engine_) throw std::runtime_error(error[0]?error:"无法初始化 OpenCL，请检查显卡驱动");
    device_=cf_engine_gpu_name(engine_);
}
Renderer::~Renderer() { cf_engine_destroy(engine_); }
void Renderer::invalidate() { negativeKey_.clear(); printKey_.clear(); }
float Renderer::metering(int version) const { return version==1?legacyEv_:version<9?oldEv_:baseEv_; }

std::shared_ptr<Prepared> Renderer::prepare(const catalog::Photo& photo,unsigned edge) {
    auto start=Clock::now();
    auto next=std::make_shared<Prepared>();
    next->photo=photo;
    auto& image=next->source;
    image=decode(fs::u8path(photo.path),edge);
    next->base=exposure(image,CF_RENDER_VERSION);
    next->old=exposure(image,8);
    next->legacy=image.raw?exposure(image,1):next->old;
    next->strength=image.jpeg?cf_measure_jpeg_strength(photo.path.c_str(),image.pixels.data(),image.width,image.height):0;
    static const auto lenses=[] {
        optics::LensfunDatabase database;
        database.loadDirectory((installPath()/L"lensdb").u8string());
        return database;
    }();
    auto info=metadata(photo);
    info["lensProfile"]=lensInfo({&lenses,(dataPath()/L"LensProfiles").u8string()},photo);
    next->info={{"photoId",photo.id},{"fileName",photo.filename},{"isRaw",image.raw},{"isJpeg",image.jpeg},
               {"origWidth",image.width},{"origHeight",image.height},{"sourceWidth",photo.width?unsigned(photo.width):image.width},
               {"sourceHeight",photo.height?unsigned(photo.height):image.height},{"autoEv",next->base},
               {"rating",photo.rating},{"favorite",photo.favorite},{"extractedDate",photo.capturedAt},
               {"metadata",std::move(info)},{"decodeMs",elapsed(start)}};
    return next;
}

void Renderer::activate(std::shared_ptr<const Prepared> next) {
    invalidate();
    current_=std::move(next);
    if (!current_) { photo_={}; return; }
    oldEv_=current_->old; legacyEv_=current_->legacy; baseEv_=current_->base;
    jpegStrength_=current_->strength;
    photo_=current_->photo;
}

// The comparison is independent of the mutable OpenCL engine. Bind both
// pixels and geometry to the frame accepted by the UI, including on a hit.
Blob Renderer::original(const Prepared& data,const Json& doc,int view) {
    const auto& image=data.source;
    geometry::Plane<> plane(image.width,image.height,
        view==64?geometry::Corrections{}:corrections(field(doc,"corrections")));
    if (plane.identity()) return preview(image,data.base);
    Image aligned=image;
    OriginalPreview orig(image.raw,data.base,studio::film(doc).version());
    for (size_t i=0;i<aligned.pixels.size();i+=4) for(int c=0;c<3;++c)
        aligned.pixels[i+c]=oetf_channel(ColorSpace::SRGB,orig.srgb_linear(aligned.pixels[i+c]));
    project(aligned.pixels,plane);
    return jpeg(aligned.pixels.data(),unsigned(plane.width),unsigned(plane.height));
}
void Renderer::select(const edit::Film& film,float jpegStrength) {
    cf_engine_set_source(engine_,film.version(),film.jpegDisabled()?0:jpegStrength);
    auto profile=film.profile();
    if (profile!=edit::originalProfile) {
        char error[1024]{};
        if (cf_engine_load_recipe(engine_,profile.c_str(),error,sizeof(error)))
            throw std::runtime_error(error[0]?error:"胶片配置载入失败");
    }
}

Rendered Renderer::render(const Json& doc,int view,const Json& overrideGrade,CFSoftProofMode proof) {
    if (!current_) throw std::runtime_error("请先选择照片");
    const auto film=studio::film(doc);
    auto dev=film.develop(metering(film.version()));
    const auto dark=film.darkroom();
    const auto geometry=corrections(field(doc,"corrections"));
    const unsigned w=current_->source.width,h=current_->source.height;
    const bool direct=film.profile()==edit::originalProfile;
    const auto key=negativeKey(doc),paper=printKey(doc);
    std::string stage="grading";
    double developMs=0,darkMs=0,gradeMs=0;
    if (key!=negativeKey_) {
        invalidate();
        select(film,jpegStrength_);
        const float* src=current_->source.pixels.data();
        Image adjusted;
        if (geometry.modifiesLight() || current_->source.raw) {
            adjusted=current_->source;
            correct(adjusted,dev,direct,geometry);
            src=adjusted.pixels.data();
        }
        auto rc=direct?cf_engine_prepare_original(engine_,src,w,h,current_->source.raw,dev.base_exposure_ev,&developMs)
                      :cf_engine_develop_negative(engine_,src,w,h,&dev,&developMs);
        completed(rc,engine_,"底片显影失败");
        negativeKey_=key;
        stage="develop";
    }
    if (!direct && paper!=printKey_) {
        printKey_.clear();
        completed(cf_engine_output_darkroom(engine_,&dark,nullptr,nullptr,&darkMs),engine_,"暗房输出失败");
        printKey_=paper;
        if (stage!="develop") stage="darkroom";
    }
    edit::GradeOptions g{};
    displayGrade(doc,overrideGrade,view,g);
    std::vector<float> result(size_t(w)*h*4);
    auto start=Clock::now();
    if (dev.version>=8) {
        completed(cf_engine_apply_grading(engine_,&g,nullptr,nullptr,nullptr),engine_,"调色失败");
        completed(cf_engine_output_transform(engine_,g.enabled,CF_COLOR_SPACE_SRGB,proof,result.data(),nullptr),engine_,"显示转换失败");
    } else completed(cf_engine_apply_grading(engine_,&g,result.data(),nullptr,nullptr),engine_,"调色失败");
    gradeMs=elapsed(start);
    geometry::Plane<> plane(w,h,view==64?geometry::Corrections{}:geometry);
    project(result,plane);
    const auto dw_=unsigned(plane.width),dh_=unsigned(plane.height);
    auto& displayed_=result;
    CFHistogramData histogram{};
    compute_histogram(displayed_.data(),dw_,dh_,ColorSpace::SRGB,histogram);
    if (view==1 || view==2 || view==3) {
        for (size_t i=0;i<displayed_.size();i+=4) {
            auto p=displayed_.data()+i;
            if ((view&1) && std::min({p[0],p[1],p[2]})<.003f) {p[0]=0;p[1]=.22f;p[2]=1;}
            else if ((view&2) && std::max({p[0],p[1],p[2]})>.997f) {p[0]=1;p[1]=.08f;p[2]=0;}
        }
    }
    Print<float> print(plane.width,plane.height,std::move(result));
    auto inset=view==64?Inset{}:decorate(print,photo_,doc);
    auto data=jpeg(print.data.data(),print.w,print.h);
    return {data,{{"photoId",photo_.id},{"stage",stage},{"gpu",device_},{"gradeView",view},
            {"autoEv",dev.base_exposure_ev},{"developMs",developMs},{"darkroomMs",darkMs},{"gradingMs",gradeMs},
            {"histogram",studio::histogram(histogram)},{"width",print.w},{"height",print.h},
            {"frameInset",{{"left",inset.left},{"top",inset.top},{"right",inset.right},{"bottom",inset.bottom}}}}};
}

namespace {
std::string outputFormat(const Path& destination) {
    const auto format=extension(destination);
    if (format!="jpg" && format!="jpeg" && format!="png" && format!="tif" && format!="tiff")
        throw std::runtime_error("请选择 JPEG、PNG 或 TIFF 格式");
    if (fs::exists(destination)) throw std::runtime_error("同名文件已存在，未写入");
    return format;
}
template<class T>
Bytes serialize(const Print<T>& image,const std::string& format) {
    return encode(reinterpret_cast<const uint8_t*>(image.data.data()),image.w,image.h,format,int(8*sizeof(T)));
}
} // namespace

template<class T>
Print<T> Renderer::print(const catalog::Photo& photo,const Json& doc,unsigned edge,bool onlyDate) {
    auto film=studio::film(doc);
    auto full=decode(fs::u8path(photo.path),edge);
    const auto w=full.width,h=full.height;
    const bool match=photo_.id==photo.id && photo_.path==photo.path;
    const auto light=match?metering(film.version()):exposure(full,film.version());
    const float strength=match?jpegStrength_:!full.jpeg?0:cf_measure_jpeg_strength(photo.path.c_str(),full.pixels.data(),w,h);
    const bool direct=film.profile()==edit::originalProfile;
    auto dev=film.develop(light);
    auto dark=film.darkroom();
    edit::GradeOptions g{};
    displayGrade(doc,nullptr,0,g);
    const auto geometry=corrections(field(doc,"corrections"));
    correct(full,dev,direct,geometry);
    geometry::Plane<> plane(w,h,geometry);
    constexpr int bits=int(8*sizeof(T));
    invalidate();
    select(film,strength);
    std::vector<T> packed(size_t(w)*h*4);
    const auto capacity=packed.size()*sizeof(T);
    const auto rc=direct?cf_engine_render_original_packed(engine_,full.pixels.data(),w,h,1024,full.raw,
                                                         light,&g,packed.data(),bits,capacity)
                        :cf_engine_render_packed(engine_,full.pixels.data(),w,h,1024,&dev,&dark,&g,
                                                 packed.data(),bits,capacity);
    completed(rc,engine_,"成片渲染失败");
    full.pixels={};
    project(packed,plane);
    Print<T> result(plane.width,plane.height,std::move(packed));
    decorate(result,photo,doc,onlyDate);
    return result;
}

void Renderer::exportTo(const catalog::Photo& photo,const Json& doc,const Path& destination) {
    auto format=outputFormat(destination);
    auto data=format=="tiff" || format=="tif"?serialize(print<uint16_t>(photo,doc,0,false),format)
                                            :serialize(print<uint8_t>(photo,doc,0,false),format);
    publish(destination,data);
}

Blob Renderer::compare(const catalog::Photo& photo,const Json& doc,unsigned edge) {
    return std::make_shared<const Bytes>(serialize(print<uint8_t>(photo,doc,edge,true),"jpg"));
}

Blob Renderer::compose(const std::vector<Source>& sources,const Json& options,bool sheet,const Path& destination) {
    auto format=destination.empty()?"jpg":outputFormat(destination);
    auto build=[&](auto pixel) -> Bytes {
        using T=decltype(pixel);
        const auto edge=sheet?1400u:destination.empty()?900u:4200u;
        auto fetch=[&](size_t i) {
            const auto& item=sources.at(i);
            return print<T>(item.photo,item.edit,edge,true);
        };
        if (!sheet) {
            const auto& first=sources.at(0).edit;
            auto left=fetch(0),right=fetch(1);
            return serialize(join(left,right,options,number(first,"filmDisabled")?"ORIGINAL":text(first,"filmCode","KOMA")),format);
        }
        std::vector<catalog::Photo> photos;
        for (const auto& item:sources) {
            auto p=item.photo;
            auto plane=geometry::Plane<>(std::max(1,p.width),std::max(1,p.height),corrections(field(item.edit,"corrections")));
            p.width=plane.width; p.height=plane.height;
            p.formatMm=number(item.edit,"formatMm",36);
            photos.push_back(std::move(p));
        }
        return serialize(contactSheet<T>(photos,options,fetch),format);
    };
    auto bytes=format=="tiff" || format=="tif"?build(uint16_t{}):build(uint8_t{});
    if (!destination.empty()) {publish(destination,bytes);return nullptr;}
    return std::make_shared<const Bytes>(std::move(bytes));
}

void Renderer::exportLut(const Json& doc,const Path& destination) {
    auto film=studio::film(doc);
    invalidate();
    select(film,0);
    edit::GradeOptions grade{};
    displayGrade(doc,nullptr,0,grade);
    std::vector<float> rgb;
    constexpr int size=33;
    completed(edit::bakeLut(engine_,size,film.profile()==edit::originalProfile,CF_COLOR_SPACE_SRGB,
                            film.develop(0),film.darkroom(),grade,rgb),engine_,"生成 3D LUT 失败");
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out<<"# Koma sRGB\nTITLE \"Koma\"\nDOMAIN_MIN 0.0 0.0 0.0\nDOMAIN_MAX 1.0 1.0 1.0\nLUT_3D_SIZE "<<size<<'\n';
    out<<std::fixed<<std::setprecision(7);
    for (size_t i=0;i<rgb.size();i+=4)
        out<<unit_sample(rgb[i])<<' '<<unit_sample(rgb[i+1])<<' '<<unit_sample(rgb[i+2])<<'\n';
    auto data=out.str();
    publish(destination,Bytes(data.begin(),data.end()));
}

Json Renderer::sample(const Json& request,const Json& doc) {
    if (!current_) throw std::runtime_error("请等待预览完成");
    const auto x=number(request,"x"),y=number(request,"y");
    const auto stage=int(std::clamp(number(request,"stage"),1.,9.));
    const auto w=current_->source.width,h=current_->source.height;
    std::vector<float> diagnostic;
    if (stage==9) {
        if (!current_->source.raw) throw std::invalid_argument("需要 RAW 原片");
    } else {
        auto film=studio::film(doc);
        if (negativeKey(doc)!=negativeKey_ || (film.profile()!=edit::originalProfile && printKey(doc)!=printKey_))
            render(doc,0,nullptr,CF_SOFT_PROOF_NONE);
        edit::GradeOptions probe{};
        edit::grading(grade(field(request,"grading")),probe);
        probe.enabled=1;
        probe.tools.diagnostic=float(std::min(stage,7));
        diagnostic.resize(size_t(w)*h*4);
        if (film.version()>=8) {
            completed(cf_engine_apply_grading(engine_,&probe,nullptr,nullptr,nullptr),engine_,"取样失败");
            completed(cf_engine_output_transform(engine_,1,CF_COLOR_SPACE_SRGB,CF_SOFT_PROOF_NONE,
                                                  diagnostic.data(),nullptr),engine_,"取样转换失败");
        } else completed(cf_engine_apply_grading(engine_,&probe,diagnostic.data(),nullptr,nullptr),engine_,"取样失败");
    }
    auto rgb=edit::samplePatch(stage==9?current_->source.pixels.data():diagnostic.data(),int(w),int(h),x,y,stage==9);
    if (!rgb) throw std::runtime_error("无效的取样位置");
    return {{"x",x},{"y",y},{"rgb",*rgb}};
}
} // namespace koma::windows
