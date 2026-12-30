#include "koma_document.hpp"
#include "koma_mask_rules.hpp"
#include "koma_catalog.hpp"
#include "koma_lens_fallback.hpp"
#include <zlib.h>
#include <cstdlib>
#include <set>
#include <stdexcept>

namespace koma::studio {
namespace {
void require(bool condition) {
    if (!condition) throw std::invalid_argument("无效的编辑数据");
}
double scalar(const Json& value,double fallback=0) {
    double x=fallback;
    if (value.is_number()) x=value.get<double>();
    else if (value.is_boolean()) x=value.get<bool>()?1:0;
    else if (value.is_string()) {
        const auto& s=value.get_ref<const std::string&>();
        char* end=nullptr;
        x=std::strtod(s.c_str(),&end);
        if (end==s.c_str() || end!=s.c_str()+s.size()) return fallback;
    }
    if (!std::isfinite(x) || std::abs(x)>std::numeric_limits<float>::max()) return fallback;
    return x;
}
void numeric(const Json& object,edit::Numbers& values) {
    if (!object.is_object()) return;
    for (const auto& it:object.items()) {
        if (it.value().is_number() || it.value().is_boolean() || it.value().is_string())
            values.values[it.key()]=float(scalar(it.value()));
    }
}
edit::Points points(const Json& data) {
    edit::Points out;
    require(data.is_array() && data.size()<=16000);
    for (const auto& point:data) {
        require(point.is_array() && point.size()==2 && point[0].is_number() && point[1].is_number());
        out.emplace_back(float(scalar(point[0])),float(scalar(point[1])));
    }
    return out;
}
void raster(const std::string& encoded,edit::Layer& layer) {
    require(encoded.size()>=12 && encoded.size()<=edit::mask::maxEncodedBytes && encoded.size()%4==0);
    static constexpr std::string_view alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<uint8_t> data;
    data.reserve(encoded.size()*3/4);
    uint32_t word=0,bits=0;
    size_t padding=0;
    for (char c:encoded) {
        if (c=='=') { ++padding; continue; }
        auto digit=alphabet.find(c);
        require(!padding && digit!=std::string_view::npos);
        word=word*64+uint32_t(digit);
        bits+=6;
        if (bits>=8) { bits-=8; data.push_back(uint8_t(word>>bits)); }
    }
    require(padding<=2 && bits==padding*2 && data.size()>4);
    layer.width=uint32_t(data[0])*256+data[1];
    layer.height=uint32_t(data[2])*256+data[3];
    require(layer.width && layer.height && layer.width<=edit::mask::maxExtent && layer.height<=edit::mask::maxExtent);
    uLongf length=layer.width*layer.height;
    layer.raster.resize(length);
    require(uncompress(layer.raster.data(),&length,data.data()+4,uLong(data.size()-4))==Z_OK &&
            length==layer.raster.size());
}
double bounded(const Json& value,double lo,double hi) {
    require(value.is_number());
    auto x=value.get<double>();
    require(x>=lo && x<=hi);
    return x;
}
double boundedField(const Json& object,const char* key,double lo,double hi,double fallback=0) {
    return object.contains(key)?bounded(object.at(key),lo,hi):fallback;
}
void optical(const Json& v,optics::OpticalProfile& p) {
    if (v.is_null()) return;
    require(v.is_object());
    p.source=text(v,"source","none"); p.name=text(v,"name");
    p.cropScale=boundedField(v,"cropScale",.1,10,1);
    p.strength=boundedField(v,"strength",0,1.5,1);
    p.distortion.model=optics::parseDistortionModel(text(v,"distModel","none"));
    p.vignette.model=optics::parseVignetteModel(text(v,"vigModel","none"));
    p.tca.model=optics::parseTcaModel(text(v,"tcaModel","none"));
    auto params=[&](const char* key,auto& dest,size_t limit) {
        if (!v.contains(key)) return;
        const auto& a=v.at(key);
        require(a.is_array() && a.size()<=limit);
        for (const auto& val:a) dest.push_back(bounded(val,-1e6,1e6));
    };
    params("distParams",p.distortion.params,24); params("vigParams",p.vignette.params,24);
    params("tcaParams",p.tca.params,36);
    p.enableDistortion=number(v,"enableDistortion",1)!=0;
    p.enableVignette=number(v,"enableVignette",1)!=0;
    p.enableCa=number(v,"enableCa",1)!=0;
    p.matched=p.hasPrecisionModel();
}
} // namespace

const Json& field(const Json& object,const char* key) {
    static const Json empty=nullptr;
    auto it=object.find(key);
    return it==object.end()?empty:*it;
}
std::string text(const Json& object,const char* key,const std::string& fallback) {
    const auto& value=field(object,key);
    return value.is_string()?value.get<std::string>():fallback;
}
double number(const Json& object,const char* key,double fallback) { return scalar(field(object,key),fallback); }
Json parse(const std::string& document) {
    if (document.empty()) return Json::object();
    require(document.size()<=32*1024*1024);
    // Do not let two hosts disagree about which value a repeated key means.
    std::vector<std::set<std::string>> objects;
    auto result=Json::parse(document,[&](int depth,Json::parse_event_t event,Json& value){
        require(depth<=64);
        if (event==Json::parse_event_t::object_start) objects.emplace_back();
        else if (event==Json::parse_event_t::object_end) objects.pop_back();
        else if (event==Json::parse_event_t::key) {
            const auto& key=value.get_ref<const std::string&>();
            require(key.find(char(0))==std::string::npos && objects.back().insert(key).second);
        }
        return true;
    });
    require(result.is_object());
    return result;
}
Json defaultEdit(bool original) {
    const auto* stock=recipes::find_stock(recipes::defaultRecipe);
    return {{"recipeId",recipes::defaultRecipe},{"stockCalibration",stock?stock->calibration:"original"},
            {"renderVersion",CF_RENDER_VERSION},{"filmDisabled",original}};
}
edit::Film film(const Json& document) {
    edit::Film value;
    require(document.is_object());
    value.saved=!document.empty();
    value.recipe=text(document,"recipeId",value.recipe);
    value.calibration=text(document,"stockCalibration","original");
    value.scanner=text(document,"scannerHead");
    numeric(document,value);
    if (document.contains("renderVersion")) {
        auto v=number(document,"renderVersion",-1);
        require(v>=0 && v<=CF_RENDER_VERSION && std::floor(v)==v);
    }
    require(recipes::find_stock(value.recipe)!=nullptr);
    if (document.contains("rawGray")) require(document.at("rawGray").is_array());
    for (const auto& x:field(document,"rawGray")) value.card.push_back(bounded(x,.012,.95));
    require(edit::validCard(value.card));
    return value;
}
edit::Grade grade(const Json& controls) {
    edit::Grade result;
    if (controls.is_null()) return result;
    require(controls.is_object());
    numeric(controls,result);
    for (const auto& [key,values]:controls.items()) {
        if (!values.is_array()) continue;
        if (key=="muted") {
            for (const auto& v:values) if(v.is_string()) result.muted.insert(v.get<std::string>());
        } else if (key.rfind("curve",0)==0) result.curves[key]=points(values);
        else if (key!="masks") {
            for (const auto& v:values) if (v.is_number()) result.vectors[key].push_back(float(scalar(v)));
        }
    }
    const auto& masks=field(controls,"masks");
    require(!controls.contains("masks") || (masks.is_array() && masks.size()<=edit::mask::maxLayers));
    size_t samples=0;
    for (const auto& mask:masks) {
        require(mask.is_object() && field(mask,"kind").is_number());
        require(!mask.contains("name") || field(mask,"name").is_string());
        require(!mask.contains("strokes") || field(mask,"strokes").is_array());
        require(edit::mask::validLayout(field(mask,"kind").get<double>(),mask.contains("raster"),
                                        mask.contains("name"),mask.contains("strokes")));
        for (const auto& [key,value]:mask.items()) {
            if (key=="name" || key=="strokes" || key=="raster") continue;
            require(value.is_boolean() || (value.is_number() && std::isfinite(value.get<float>())));
        }
        auto& layer=result.layers.emplace_back();
        numeric(mask,layer);
        for (const auto& stroke:field(mask,"strokes")) {
            for (const auto* key:{"radius","softness","flow"}) {
                auto& value=field(stroke,key);
                require(value.is_number() && std::isfinite(value.get<float>()));
            }
            auto path=points(field(stroke,"points"));
            samples+=path.size();
            require(!path.empty() && samples<=edit::mask::maxPoints);
            layer.strokes.push_back({float(number(stroke,"radius")),float(number(stroke,"softness")),
                                     float(number(stroke,"flow")),std::move(path)});
        }
        if (mask.contains("raster")) raster(text(mask,"raster"),layer);
    }
    return result;
}
geometry::Corrections corrections(const Json& v) {
    geometry::Corrections c;
    if (v.is_null()) return c;
    require(v.is_object());
    double turns=boundedField(v,"turns",0,3);
    require(std::floor(turns)==turns);
    c.turns=int(turns); c.angle=boundedField(v,"angle",-45,45); c.aspect=boundedField(v,"aspect",0,20);
    require(!c.aspect || c.aspect>=.05);
    c.horizontal=boundedField(v,"horizontal",-100,100); c.vertical=boundedField(v,"vertical",-100,100);
    c.distortion=boundedField(v,"distortion",-100,100); c.lensVignette=boundedField(v,"lensVignette",-100,100);
    c.caRed=boundedField(v,"caRed",-10,10); c.caBlue=boundedField(v,"caBlue",-10,10);
    if (v.contains("crop")) {
        const auto& box=v.at("crop");
        require(box.is_array() && box.size()==4);
        for (int i=0;i<4;++i) c.crop[i]=bounded(box[i],i<2?0:.01,1);
        require(c.crop[0]+c.crop[2]<=1.0000001 && c.crop[1]+c.crop[3]<=1.0000001);
    }
    optical(field(v,"opticalProfile"),c.profile);
    const auto& spots=field(v,"spots");
    require(spots.is_null() || (spots.is_array() && spots.size()<=100));
    for(const auto& spot:spots) {
        c.spots.push_back({bounded(field(spot,"x"),0,1),bounded(field(spot,"y"),0,1),
            bounded(field(spot,"sx"),0,1),bounded(field(spot,"sy"),0,1),
            bounded(field(spot,"radius"),.001,.15),float(boundedField(spot,"feather",0,1,.4)),
            float(boundedField(spot,"opacity",0,1,1)),text(spot,"mode")=="clone"});
    }
    return c;
}

Json lensInfo(const optics::ResolveContext& context,const catalog::Photo& row,double distance) {
    using optics::fallback::round1;
    optics::OpticalProfile p;
    if (!optics::resolveOpticalProfile(context,row.path,row.camera,row.lens,row.focalMm,row.aperture,distance,p)
        || !p.hasPrecisionModel()) {
        auto f=optics::fallback::match(row.camera,row.lens,row.focalMm,row.aperture);
        return {{"matched",f.matched},{"source",f.source},{"hasPrecisionModel",false},{"name",f.name},
                {"distortion",f.distortion},{"lensVignette",f.vignette},{"caRed",f.red},{"caBlue",f.blue}};
    }
    Json profile={{"name",p.name},{"source",p.source},{"cropScale",p.cropScale},
        {"distModel",optics::distortionModelName(p.distortion.model)},{"distParams",p.distortion.params},
        {"vigModel",optics::vignetteModelName(p.vignette.model)},{"vigParams",p.vignette.params},
        {"tcaModel",optics::tcaModelName(p.tca.model)},{"tcaParams",p.tca.params},
        {"enableDistortion",p.enableDistortion},{"enableVignette",p.enableVignette},
        {"enableCa",p.enableCa},{"strength",p.strength}};
    return {{"matched",true},{"hasPrecisionModel",true},{"source",p.source},{"name",p.name},
            {"hasDistortion",p.distortion.active()},{"hasVignette",p.vignette.active()},{"hasCa",p.tca.active()},
            {"distModel",profile["distModel"]},{"vigModel",profile["vigModel"]},{"tcaModel",profile["tcaModel"]},
            {"distortion",round1(p.approxDistortion)},{"lensVignette",round1(p.approxVignette)},
            {"caRed",round1(p.approxCaRed)},{"caBlue",round1(p.approxCaBlue)},{"opticalProfile",profile}};
}

catalog::Filter filter(const Json& v) {
    catalog::Filter f;
    f.scope=text(v,"scope"); f.folder=text(v,"folderPath"); f.album=text(v,"albumId");
    f.format=text(v,"format"); f.search=text(v,"search"); f.sortBy=text(v,"sortBy");
    f.camera=text(v,"camera"); f.lens=text(v,"lens");
    f.minRating=int(std::clamp(number(v,"minRating"),0.,5.));
    f.colorTag=int(std::clamp(number(v,"colorTag"),0.,10.));
    f.minIso=int(std::clamp(number(v,"minIso"),0.,1e8));
    f.minFocal=number(v,"minFocal"); f.maxFocal=number(v,"maxFocal"); f.maxAperture=number(v,"maxAperture");
    return f;
}
Json photo(const catalog::Photo& p,bool available) {
    Json result={{"id",p.id},{"path",p.path},{"folder",p.folder},{"filename",p.filename},{"ext",p.ext},
                 {"isRaw",p.raw},{"width",p.width},{"height",p.height},{"capturedAt",p.capturedAt},
                 {"camera",p.camera},{"importedAt",p.importedAt},{"rating",p.rating},{"colorTag",p.colorTag},
                 {"favorite",p.favorite},{"edited",p.edited},{"exists",available},{"lens",p.lens},
                 {"focalMm",p.focalMm},{"aperture",p.aperture},{"iso",p.iso},{"shutter",p.shutter}};
    if (p.formatMm>=15 && p.formatMm<=130) result["formatMm"]=p.formatMm;
    return result;
}
Json snapshot(const catalog::Library& l,const std::function<bool(const std::string&)>& exists,bool missing) {
    auto groups=[](const std::vector<catalog::Group>& source,const char* key=nullptr) {
        auto values=Json::array();
        for(const auto& g:source) {
            Json item={{"name",g.name},{"count",g.count}};
            if (key) item[key]=g.id;
            values.push_back(std::move(item));
        }
        return values;
    };
    auto rows=Json::array();
    for(const auto& p:l.photos) {
        const bool available=exists(p.path);
        if (!missing || !available) rows.push_back(photo(p,available));
    }
    return {{"counts",{{"all",l.all},{"recent",l.recent},{"favorites",l.favorites},{"edited",l.edited}}},
            {"folders",groups(l.folders,"path")},{"albums",groups(l.albums,"id")},
            {"facets",{{"cameras",groups(l.cameras)},{"lenses",groups(l.lenses)}}},{"photos",std::move(rows)}};
}
Json variants(const std::vector<catalog::Variant>& items) {
    auto result=Json::array();
    for (const auto& v:items)
        result.push_back({{"id",v.id},{"name",v.name},{"edit",parse(v.json)},{"createdAt",v.created},{"updatedAt",v.updated}});
    return result;
}
Json histogram(const CFHistogramData& d) {
    return {{"r",d.r},{"g",d.g},{"b",d.b},{"luma",d.luma},
            {"shadowClipPct",d.shadow_clip_pct},{"highlightClipPct",d.highlight_clip_pct}};
}
} // namespace koma::studio
