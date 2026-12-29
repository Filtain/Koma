#include "koma_sample.hpp"
#include "koma_edit.hpp"
#include "koma_tasks.hpp"
#include <cmath>
#include <cstring>
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

static void testFilm() {
    using namespace koma::edit;
    Film f;
    CHECK(f.version() == CF_RENDER_VERSION);
    auto d = f.develop(.6f);
    CHECK(d.base_exposure_ev == .6f && d.enable_grain && d.format_width_mm == 36);
    CHECK(!d.hasCard() && !d.hasRawWb() && !d.optics_flags);
    f.saved = true;
    f.values = {{"jpegDisabled",1},{"rawTemp",3900},{"rawTint",200},{"grainAmount",0},{"halationAmount",3}};
    f.calibration = "statusM1";
    f.scanner = "portraScan1";
    f.card = {.18,.17,.19};
    CHECK(f.version()==1 && !f.jpegDisabled() && f.profile()==f.recipe);
    CHECK(f.darkroom().output_mode==CF_OUTPUT_SCANNER);
    f.values["renderVersion"]=6;
    CHECK(f.profile()=="portra400_documentary_statusm1" && f.jpegDisabled());
    CHECK(f.darkroom().output_mode==CF_OUTPUT_SCAN_PORTRA_1);
    CHECK(!f.develop(0).hasCard());
    f.values["renderVersion"]=7;
    d=f.develop(1);
    CHECK(d.hasCard() && d.balanceDaylight && !d.hasRawWb());
    float rgba[4]={.18f,.17f,.19f,1};
    d.applyRaw(rgba,1,0);
    CHECK(d.base_exposure_ev==0 && std::abs(rgba[1]-.18f)<1e-6);
    f.values["renderVersion"]=8;
    d=f.develop(1);
    CHECK(d.hasRawWb() && d.rawTint==100 && d.halation_amount==2 && d.grain_amount==0);
    CHECK(d.optics_flags == (CF_OPTICS_FLAG_GRAIN_AMOUNT|CF_OPTICS_FLAG_HALATION_AMOUNT));
    CHECK(!validCard({.4,0,.4}) && !validCard({.3,.2,std::numeric_limits<double>::quiet_NaN()}));
    f.values["filmDisabled"]=1;
    CHECK(f.profile()==originalProfile);
    CHECK(softProof("p3")==CF_SOFT_PROOF_DISPLAY_P3 && softProof("unknown")==CF_SOFT_PROOF_NONE);
}

static void testGrade() {
    std::array<float,9*9*4> patch;
    patch.fill(.25f);
    patch[4*(4*9+4)]=1.f;
    patch[1]=NAN;
    auto raw=koma::edit::samplePatch(patch.data(),9,9,.5,.5,true);
    auto grade=koma::edit::samplePatch(patch.data(),9,9,.5,.5,false);
    CHECK(raw && grade && (*raw)[0]==.25 && (*raw)[1]==.25 && std::abs((*grade)[0]-.28)<1e-9);
    CHECK(!koma::edit::samplePatch(patch.data(),9,9,NAN,0.,false));
    CHECK(koma::edit::samplePatch(patch.data(),9,9,1.,1.,false));

    using namespace koma::edit;
    Grade controls;
    GradeOptions g{};
    grading(controls,g);
    CHECK(!g.enabled && !g.masks && g.vignette_feather==.55f && g.curve_g[128]==128.f/255);
    controls.values["exposureEv"]=1;
    controls.vectors["hslSat"]={.2f,-.3f};
    controls.curves["curveLuma"]={{1,1},{0,0},{.5f,.8f}};
    controls.muted={"light","mixer","curves"};
    grading(controls,g);
    CHECK(!g.enabled && !g.curve_enabled && !g.hsl_sat[1] && !g.exposure_ev);
    controls.muted.clear();
    grading(controls,g);
    CHECK(g.enabled && g.curve_enabled && g.hsl_sat[1]==-.3f && g.exposure_ev==1);
    CHECK(std::abs(g.curve_luma[128]-.8f)<.005);
    for (int i=1;i<256;i++) CHECK(g.curve_luma[i]>=g.curve_luma[i-1]);
    controls={};
    auto& layer=controls.layers.emplace_back();
    layer.values={{"kind",5},{"ev",1}};
    layer.width=2; layer.height=1; layer.raster={20,80};
    layer.strokes.push_back({.1f,.5f,1.f,{{.5f,.5f},{.7f,.7f}}});
    grading(controls,g);
    CHECK(g.enabled && g.owner && g.masks->segment_count==1 && g.masks->count==1);
    auto saved=g;
    controls.values["enabled"]=0;
    grading(controls,g);
    CHECK(!g.enabled && saved.masks && saved.masks->layers[0].ev==1);
    grading({},g);
    CHECK(!g.owner && !g.masks);
    CHECK(std::memcmp(saved.masks->grid+saved.masks->layers[0].raster_offset,layer.raster.data(),2)==0);
}

static void testQueue() {
    using namespace koma::tasks;
    RenderTasks tasks;
    const auto photo=tasks.loadPhoto();
    const auto old=tasks.grade.issue();
    const auto next=tasks.grade.issue();
    CHECK(tasks.load.accepts(photo) && !tasks.grade.accepts(old) && tasks.grade.accepts(next));
    tasks.loadPhoto();
    CHECK(!tasks.load.accepts(photo) && !tasks.grade.accepts(next));
    std::promise<void> release;
    std::vector<int> events;
    SerialQueue queue([&](std::exception_ptr ex){ if (ex) events.push_back(4); });
    queue.push([&]{release.get_future().wait();});
    queue.push([&]{events.push_back(1);},&tasks.frame);
    queue.push([&]{events.push_back(2);});
    queue.push([&]{events.push_back(3);},&tasks.frame);
    queue.push([]{ throw std::runtime_error("test fault"); });
    queue.push([&]{events.push_back(5);});
    release.set_value();
    queue.close();
    CHECK((events==std::vector<int>{2,3,4,5}));
    CHECK(!queue.push([]{}));
}

int main() {
    try {
        testFilm();
        testGrade();
        testQueue();
        std::cout<<"PASS film, grading, masks, cancellation, serial queue\n";
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
