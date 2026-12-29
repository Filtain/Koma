// Synthetic references only. A backup produced on one host can be checked and
// edited on another. The input file always goes through the read-only restore path.
#include "koma_document.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>

#ifdef KOMA_MAC_CATALOG_PREFLIGHT
void preflightAppleCatalog(const std::string& path,const std::string& stage);
#endif
namespace fs=std::filesystem;
using namespace koma::catalog;
using namespace koma::studio;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error("Exchange line "+std::to_string(__LINE__)+": "+#expr); } while(false)
namespace {
struct Scratch {
    fs::path dir=fs::temp_directory_path()/("koma-exchange-"+Store::newId());
    Scratch() { CHECK(fs::create_directory(dir)); }
    ~Scratch() { std::error_code ec; fs::remove_all(dir,ec); }
};
constexpr const char* apple=u8"/Volumes/Fixture/光影/试片 01.dng";
constexpr const char* win=u8"D:\\Fixture\\光影\\试片 01.dng";
constexpr const char* album=u8"暗房 · 精选";
constexpr const char* blueCopy="beef0000cafe0110";
constexpr const char* version=u8"蓝调试印";
void create(const fs::path& output) {
    Scratch tmp;
    Store store;
    CHECK(store.open((tmp.dir/"source.sqlite").u8string()));
    Photo p;
    p.path=apple; p.folder=u8"/Volumes/Fixture/光影"; p.filename=u8"试片 01.dng"; p.ext="dng";
    p.raw=true; p.camera="Synthetic"; p.width=720; p.height=480;
    p.favorite=true; p.rating=4; p.colorTag=6;
    Ids ids;
    CHECK(store.importPhotos({p},"fixture",ids,{{album,{p.path},{}}}));
    auto edit=defaultEdit();
    edit["userExposureEv"]=.65;
    edit["grading"]={{"enabled",1},{"masks",Json::array({{{"kind",5},{"ev",.5},{"raster","AAIAAXicEwkAAAB6AGU="}}})}};
    edit["corrections"]={{"turns",1},{"crop",{.125,.1,.75,.8}}};
    edit["mount"]={{"style","palette"},{"values",{{"signature",u8"影像 · 01"}}}};
    CHECK(store.createCopy({ids.front(),blueCopy,edit.dump(),"apple-first"},version,u8"原始",defaultEdit().dump()));
    CHECK(store.backupTo(output.u8string()));
}
void consume(const fs::path& input,const fs::path& output) {
    Scratch tmp;
#ifdef KOMA_MAC_CATALOG_PREFLIGHT
    preflightAppleCatalog(input.u8string(),(tmp.dir/"apple").u8string());
#endif
    auto working=(tmp.dir/"copy.sqlite").u8string();
    Store::restoreCopy(input.u8string(),working,[](const auto& edit) { film(parse(edit)); });
    Store store;
    CHECK(store.open(working));
    Library lib;
    CHECK(store.query({},lib) && lib.photos.size()==1 && lib.albums.size()==1);
    auto p=lib.photos.front();
    CHECK(p.raw && p.width==720 && p.height==480 && p.favorite && p.rating==4 && p.colorTag==6);
    CHECK(lib.albums.front().name==album && lib.albums.front().count==1);
    CHECK(store.activeCopy(p.id)==blueCopy && store.variants(p.id).size()==2);
    auto history=store.history(p.id);
    CHECK(!history.empty() && history.back().request=="apple-first");
    auto doc=parse(store.photo(p.id)->editJson);
    auto masks=grade(doc["grading"]).layers;
    CHECK(masks.size()==1 && masks.front().raster==std::vector<uint8_t>({20,80}));
    CHECK(doc["corrections"]["turns"]==1 && doc["corrections"]["crop"][2]==.75);
    CHECK(doc["mount"]["values"]["signature"]==u8"影像 · 01");
    bool editing=!output.empty();
    if (editing) {
        CHECK(p.path==apple && history.size()==1 && doc["userExposureEv"]==.65);
        auto moved=p;
        moved.path=win; moved.folder=u8"D:\\Fixture\\光影";
        CHECK(store.relink(p,moved));
        doc["userExposureEv"]=-.35;
        CHECK(store.submit({p.id,blueCopy,doc.dump(),"windows-second"})==Save::committed);
        CHECK(store.backupTo(output.u8string()));
    } else {
        CHECK(p.path==win && history.size()==2 && history.front().request=="windows-second");
        CHECK(doc["userExposureEv"]==-.35 && parse(history.back().json)["userExposureEv"]==.65);
        bool found=false;
        for (auto& v:store.variants(p.id)) if (v.id==blueCopy) {
            CHECK(v.name==version && parse(v.json)==doc);
            found=true;
        }
        CHECK(found && store.revision(p.id)==2 && !store.pending());
    }
}
}
int main(int argc,char** argv) try {
    if (argc==1) {
        Scratch tmp;
        auto source=tmp.dir/"fixture.sqlite",result=tmp.dir/"return.sqlite";
        create(source); consume(source,result); consume(result,{});
    } else if (argc==3 && std::string(argv[1])=="--create") create(fs::u8path(argv[2]));
    else if (argc==4 && std::string(argv[1])=="--edit") consume(fs::u8path(argv[2]),fs::u8path(argv[3]));
    else if (argc==3 && std::string(argv[1])=="--check") consume(fs::u8path(argv[2]),{});
#ifdef KOMA_MAC_CATALOG_PREFLIGHT
    else if (argc==4 && std::string(argv[1])=="--stage") {
        preflightAppleCatalog(argv[2],argv[3]);
        return 0;
    }
    else if (argc==3 && std::string(argv[1])=="--preflight") {
        Scratch tmp;
        preflightAppleCatalog(argv[2],(tmp.dir/"apple").u8string());
        return 0;
    }
#endif
    else return 2;
    std::cout<<"PASS synthetic catalog exchange, UTF-8, relink, mask, history, active copy and album\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
