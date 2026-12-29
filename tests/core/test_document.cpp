#include "koma_document.hpp"
#include "koma_canvas.hpp"
#include <iostream>
#include <stdexcept>

using namespace koma;
using namespace koma::studio;
#define CHECK(cond) do { if (!(cond)) throw std::runtime_error(std::string("line ") + std::to_string(__LINE__) + ": " #cond); } while(false)

template<class Work>
void rejected(Work work) {
    try { work(); } catch(const std::exception&) { return; }
    throw std::runtime_error("Invalid document accepted");
}
int main() try {
    catalog::Photo example;
    example.camera="SONY ILCE-7RM5"; example.lens="FE 35mm F1.4 GM"; example.focalMm=35; example.aperture=1.4;
    auto lens=lensInfo({},example);
    CHECK(lens.at("matched")==true && lens.at("source")=="database");
    example.aperture=5.6;
    CHECK(lensInfo({},example).at("lensVignette")<lens.at("lensVignette"));
    example.lens="Vintage 28mm";
    CHECK(lensInfo({},example).at("source")=="focal_estimate");
    auto filmFrame=layout::filmLayout(1201,743,36);
    CHECK(filmFrame.width==1243 && filmFrame.height==963);
    auto mount=layout::mount(1201,743,"gallery","1:1",8,100,0,false);
    CHECK(mount.cw==1319 && mount.ch==1319 && mount.left(1201)==59);
    CHECK(layout::formatDate("2026:10:03 08:30:00",2)=="10 03 '26");
    CHECK(layout::formatDate("2026-10-03",1)=="2026.10.03");
    auto joined=layout::diptych(360,480,360,480,.022);
    CHECK(joined.height==480 && joined.width()==736);
    Canvas<uint16_t> original(3,4,rgb(0x111111));
    original.data[0]=12345;
    Canvas<uint16_t> sheet(5,6,rgb(0xffffff));
    sheet.paste(original,1,1,0,0);
    CHECK(sheet.data[0]==65535 && sheet.data[24]==12345);
    rejected([]{Canvas<float> test(200000,200000,rgb(0));});
    auto settings=parse(defaultEdit().dump());
    CHECK(film(settings).version()==CF_RENDER_VERSION);
    CHECK(film(defaultEdit(true)).profile()==edit::originalProfile);
    CHECK(film(settings).profile()=="ks04_portra400_documentary_statusm1");
    auto gold=settings;
    gold["recipeId"]="gold200_vintage";
    CHECK(film(gold).profile()=="ks04_gold200_vintage_statusm1");
    gold["stockCalibration"]="statusM1";
    CHECK(film(gold).profile()=="gold200_vintage_statusm1");
    gold.erase("stockCalibration");
    CHECK(film(gold).profile()=="gold200_vintage");
    settings["rawGray"]={.2,.21,.19};
    CHECK(film(settings).card.size()==3);
    rejected([]{film({{"renderVersion",CF_RENDER_VERSION+1}});});
    rejected([]{film({{"recipeId","../bad"}});});
    rejected([]{film({{"rawGray",{1.,1.,1.}}});});
    rejected([]{parse("[]");});
    rejected([]{parse(R"({"x":1,"x":2})");});
    rejected([]{parse(R"({"x":{"nested":0,"nested":true}})");});
    rejected([]{parse("{\"a\":"+std::string(70,'[')+"0"+std::string(70,']')+"}");});
    const auto doc=parse(R"({
        "grading":{"exposureEv":1,"hslSat":[0.2,-0.3],"curveLuma":[[0,0],[0.5,0.8],[1,1]],
           "masks":[{"kind":5,"ev":0.5,"raster":"AAIAAXicEwkAAAB6AGU=",
               "strokes":[{"radius":0.1,"softness":0.5,"flow":1,"points":[[0.3,0.4],[0.4,0.5]]}]}]},
        "corrections":{"turns":1,"crop":[0.125,0.10,0.75,0.8],"lensVignette":10,
            "spots":[{"x":0.2,"y":0.2,"sx":0.3,"sy":0.3,"radius":0.02,"mode":"clone"}]}
    })");
    auto controls=grade(doc.at("grading"));
    CHECK(controls.layers.size()==1 && controls.layers.front().raster==std::vector<uint8_t>({20,80}));
    edit::GradeOptions g{};
    edit::grading(std::move(controls),g);
    CHECK(g.enabled && g.masks && g.masks->count==1 && g.masks->segment_count==1);
    CHECK(g.curve_enabled && g.hsl_sat[1]==-.3f && g.exposure_ev==1);
    auto c=corrections(doc.at("corrections"));
    CHECK(c.spots.size()==1 && c.spots[0].clone && c.modifiesLight());
    auto plane=geometry::Plane<>(720,480,c);
    CHECK(plane.width==360 && plane.height==576);
    std::vector<uint16_t> src={1,0,0,65535, 2,0,0,65535, 3,0,0,65535, 4,0,0,65535};
    auto dst=src;
    geometry::project(src.data(),dst.data(),geometry::Plane<>(2,2,corrections({{"turns",1}})));
    CHECK(dst[0]==3 && dst[4]==1 && dst[8]==4 && dst[12]==2);
    rejected([]{corrections({{"turns",.3}});});
    rejected([]{corrections({{"crop",{.2,0.,1.,1.}}});});
    rejected([]{corrections({{"spots",Json::array({{{"radius",1}}})}});});
    rejected([&]{auto v=doc.at("grading");v["masks"][0]["raster"]="AAIAAXicEwkAAAB6AAA=";grade(v);});
    rejected([&]{auto v=doc.at("grading");v["masks"][0]["raster"]="////////AAAAAAAAAAAA";grade(v);});
    for (const auto& bad:Json::array({
            {{"kind",5.5}},{{"kind",7}},{{"kind",true}},{{"kind",0}},{{"name",5}},
            {{"strokes",false}},{{"ev","oops"}},{{"strokes",Json::array({{{"points",{{.2,.3}}}}})}}
        })) {
        auto v=doc.at("grading");
        v["masks"][0].update(bad);
        rejected([&]{grade(v);});
    }
    rejected([]{grade({{"masks",Json::array({{{"kind",5},{"name","Sky"},{"strokes",Json::array()}}})}});});
    rejected([]{grade({{"masks",Json(std::vector<int>(13))}});});
    std::cout<<"PASS portable documents, grading, mask rasters, crop and rotation\n";
    return 0;
} catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
