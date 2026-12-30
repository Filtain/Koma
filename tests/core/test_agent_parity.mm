// Compare both hosts on identical measurements, independent of the GPU, image
// decoder and monitor profile. Exercise every refinement step, not just the
// presence of tool names in the MCP schema.
#import "KomaAutoGrade.hpp"
#include "koma_analysis.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace koma::studio;
using namespace KomaReferenceMatch;

Json jsonOf(NSDictionary* object) {
    NSData* data=[NSJSONSerialization dataWithJSONObject:object options:0 error:nil];
    if (!data) throw std::runtime_error("No native analysis result");
    const auto* p=static_cast<const char*>(data.bytes);
    return Json::parse(p,p+data.length);
}

void same(const std::string& path,const Json& expected,const Json& actual) {
    if (expected.is_number() && actual.is_number() &&
        std::abs(expected.get<double>()-actual.get<double>())<.00001) return;
    if (expected.is_object() && actual.is_object()) {
        for (auto it=expected.begin();it!=expected.end();++it) {
            if (!actual.contains(it.key())) throw std::runtime_error(path+" missing "+it.key());
            same(path+"."+it.key(),it.value(),actual.at(it.key()));
        }
        for (auto it=actual.begin();it!=actual.end();++it)
            if (!expected.contains(it.key())) throw std::runtime_error(path+" unexpected "+it.key());
        return;
    }
    if (expected.is_array() && actual.is_array() && expected.size()==actual.size()) {
        for (size_t i=0;i<actual.size();++i) same(path+"["+std::to_string(i)+"]",expected[i],actual[i]);
        return;
    }
    if (expected!=actual) throw std::runtime_error(path+" expected "+expected.dump()+", got "+actual.dump());
}

Json clean(Json edit) {
    for (auto k:{"renderVersion","filmDisabled","stockCalibration"}) edit.erase(k);
    return edit;
}

void exercise(Statistics src,Statistics ref) {
    uint32_t histogram[256]{};
    histogram[0]=7; histogram[135]=28; histogram[255]=3;
    same("diagnostics",jsonOf(diagnostics_dict(src,histogram,38)),diagnostics(src,histogram,38));
    same("delta",jsonOf(delta_dict(ref,src)),diagnosticDelta(ref,src));
    auto avg=[](const auto& x){return (x[0]+x[1]+x[2])/3.;};
    auto score=describe({},src,false).score;
    score.erase("input");
    same("cull",jsonOf(cull_score_dict(src,avg(src.chClipLow),avg(src.chClipHigh))),score);

    // Feed the same alternating improvements/regressions to both optimizers,
    // keeping the trial documents for a direct comparison before acceptance.
    auto measured=[&](size_t i){
        auto frame=src;
        float weight=i%3==0 ? .08f : i%3==1 ? .14f : .45f;
        frame.p50+=(ref.p50-src.p50)*weight;
        frame.meanChroma+=(ref.meanChroma-src.meanChroma)*weight;
        return frame;
    };
    Json native=Json::array(),portable=Json::array();
    auto macTrial=[&](NSDictionary* e) {
        native.push_back(clean(jsonOf(e)));
        return measured(native.size());
    };
    auto winTrial=[&](const Json& e) {
        portable.push_back(clean(e));
        return measured(portable.size());
    };
    auto expected=jsonOf(build_agent_match(ref,src,macTrial));
    auto match=referenceMatch(ref,src,winTrial);
    same("match.trials",native,portable);
    match.erase("ok"); match.erase("swatches");
    for (auto& p:match.at("proposals")) p["edit"]=clean(p.at("edit"));
    same("reference",expected,match);

    for (const auto& intent:KomaAutoGrade::all_intents()) {
        native.clear(); portable.clear();
        auto grade=jsonOf(KomaAutoGrade::run_closed_loop_auto_grade(src,@(intent.intentId),@"",macTrial));
        auto result=autoGrade(src,intent.intentId,"",winTrial);
        result.erase("ok");
        result["edit"]=clean(result.at("edit"));
        same("grade.trials",native,portable);
        same("grade",grade,result);
    }
}
} // namespace

int main() try {
    @autoreleasepool {
        constexpr size_t side=48;
        std::vector<unsigned char> pixels(side*side*4,255);
        std::vector<Statistics> frames;
        for (int i=0;i<6;++i) {
            for (size_t y=0;y<side;++y) for (size_t x=0;x<side;++x) {
                auto p=&pixels[(y*side+x)*4];
                unsigned char v=static_cast<unsigned char>((x*7+y*3)%256);
                p[0]=i==0 ? v : i==1 ? 255 : i==2 ? v/5 : i==3 ? 246 : v;
                p[1]=i==0 ? v : i==1 ? v/3 : i==2 ? 2 : i==3 ? 222 : (x*3+y*9)%256;
                p[2]=i==0 ? v : i==1 ? 2 : i==2 ? 0 : i==3 ? 255 : (y*17)%256;
            }
            frames.push_back(analyze_rgba8(pixels.data(),side,side,i%2==0));
        }
        frames.back().centerLuma=.85f;
        frames.back().outerLuma=.15f;
        frames.back().darkOuterFrac=.65f;
        frames.back().outOfSrgbPct=15.f;
        for (const auto& src:frames) for (const auto& ref:frames) exercise(src,ref);
        std::cout << "PASS 36 Mac/portable image pairs, reference proposals and all auto-grade intents\n";
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
