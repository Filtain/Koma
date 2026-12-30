#include "koma_analysis.hpp"
#include "koma_catalog.hpp"
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace koma::studio {
namespace {
using namespace KomaReferenceMatch;
using Wheel=std::array<double,3>;
using Sectors=std::array<double,8>;
double rd3(double x) { return std::round(x*1000.)/1000.; }
double rd4(double x) { return std::round(x*10000.)/10000.; }

// Convert OkLab cast differences into Koma wheel coordinates.
Wheel wheel(float da,float db,float gain,float maxMag) {
    float dr = da * 1.15f + db * 0.45f;
    float dg = -da * 0.72f + db * 0.62f;
    float dbv = -db * 1.15f;
    float wx = (dr - 0.5f * dg - 0.5f * dbv) * (2.f / 3.f) * gain;
    float wy = (0.8660254f * (dg - dbv)) * (2.f / 3.f) * gain;
    float mag = std::hypot(wx, wy);
    if (mag > maxMag) {
        wx *= maxMag / mag;
        wy *= maxMag / mag;
    }
    return {rd3(wx),rd3(wy),0.};
}

template<size_t N>
std::array<double,N> scaled(std::array<double,N> values,float scale) {
    for (auto& v:values) v=rd3(v*scale);
    return values;
}

Json proposals(const Statistics& ref,const Statistics& src) {
    auto ranked = rank_all_stocks(ref);
    const StockSignature* top1 = !ranked.empty() ? ranked[0] : &all_stock_signatures()[0];
    const StockSignature* top2 = ranked.size() > 1 ? ranked[1] : top1;
    // Prefer a distinct category or clearly distinct stock for the 3rd ("film_pure") alternative
    for (size_t i = 1; i < ranked.size(); ++i) {
        if (std::strcmp(ranked[i]->recipeId, top1->recipeId) != 0) {
            top2 = ranked[i];
            if (i <= 4 && std::strcmp(ranked[i]->category, top1->category) != 0) break;
        }
    }

    float lumaDiff = std::clamp(ref.p50 - src.p50, -0.38f, 0.38f);
    float expEv = std::clamp(lumaDiff * 2.15f, -0.80f, 0.80f);
    float contrastDiff = std::clamp((ref.contrast - src.contrast) * 0.92f, -0.38f, 0.44f);
    float hiAdj = std::clamp((ref.p90 - src.p90) * 1.15f, -0.45f, 0.40f);
    float shAdj = std::clamp((ref.p10 - src.p10) * 1.25f, -0.42f, 0.45f);
    float blackLift = std::clamp(ref.p02 - 0.024f, 0.f, 0.10f);
    float whiteCeil = std::clamp(ref.p98, 0.88f, 1.0f);

    float dTemp = std::clamp((ref.midB - src.midB) * 2.8f, -0.32f, 0.34f);
    float dTint = std::clamp((ref.midA - src.midA) * 1.8f, -0.16f, 0.16f);
    float satRatio = src.meanChroma > 0.015f ? (ref.meanChroma / src.meanChroma - 1.f) : 0.f;
    float dSat = ref.isBW ? -1.f : std::clamp(satRatio * 0.46f, -0.32f, 0.32f);
    float dVib = ref.isBW ? 0.f : std::clamp(satRatio * 0.34f, -0.22f, 0.28f);

    Wheel wheelSh  = ref.isBW ? Wheel{} : wheel(ref.shA - src.shA * 0.5f, ref.shB - src.shB * 0.5f, 2.2f, 0.36f);
    Wheel wheelMid = ref.isBW ? Wheel{} : wheel((ref.midA - src.midA) * 0.35f, (ref.midB - src.midB) * 0.35f, 1.2f, 0.22f);
    Wheel wheelHi  = ref.isBW ? Wheel{} : wheel(ref.hiA - src.hiA * 0.6f, ref.hiB - src.hiB * 0.6f, 1.8f, 0.26f);

    Sectors hslHue{},hslSat{},hslLum{};
    for (int i = 0; i < 8; ++i) {
        float hAdj = 0.f, sAdj = 0.f, lAdj = 0.f;
        if (!ref.isBW && ref.secWeight[i] > 0.025f && src.secWeight[i] > 0.025f) {
            float dh = hue_diff_deg(ref.secHueDeg[i], src.secHueDeg[i]);
            hAdj = std::clamp(dh / 40.f, -0.40f, 0.40f);
            float sc = src.secChroma[i] > 0.02f ? (ref.secChroma[i] / src.secChroma[i] - 1.f) : 0.f;
            sAdj = std::clamp(sc * 0.35f, -0.35f, 0.35f);
            lAdj = std::clamp((ref.secLuma[i] - src.secLuma[i]) * 0.45f, -0.22f, 0.22f);
        }
        hslHue[i]=rd3(hAdj);
        hslSat[i]=rd3(sAdj);
        hslLum[i]=rd3(lAdj);
    }
    float flashGap = (ref.centerLuma - ref.outerLuma) - std::max(0.f, (src.centerLuma - src.outerLuma) * 0.5f);
    bool hasFlashSig = (ref.centerLuma - ref.outerLuma > 0.11f && ref.darkOuterFrac > 0.35f) || flashGap > 0.14f;
    float flashAmt = hasFlashSig ? std::clamp(0.28f + flashGap * 1.4f, 0.25f, 0.72f) : 0.f;
    float mistAmt = (ref.brightFrac > 0.04f || ref.p02 > 0.055f || koma::recipes::tuning_for(top1->recipeId).compactHalation)
                    ? std::clamp(0.18f + ref.brightFrac * 0.9f + blackLift * 1.5f, 0.16f, 0.48f)
                    : 0.10f;
    float mistWarm = std::clamp(ref.hiB * 4.5f, -0.45f, 0.55f);

    Json curve;
    if (blackLift > 0.018f || whiteCeil < 0.95f) {
        double p0 = rd3(blackLift);
        double p25 = rd3(std::clamp(0.25 + blackLift * 0.45 + shAdj * 0.06, 0.08, 0.40));
        double p75 = rd3(std::clamp(0.75 + hiAdj * 0.05, 0.62, 0.88));
        double p100 = rd3(std::clamp(static_cast<double>(whiteCeil), 0.90, 1.0));
        curve={{0,p0},{.25,p25},{.75,p75},{1,p100}};
    }
    auto grading=[&](float scale,float mistBoost,float flashBoost) {
        Json g={{"enabled",true},{"exposureEv",rd3(expEv*scale*.65)},{"contrast",rd3(contrastDiff*scale)},
                {"highlights",rd3(hiAdj*scale)},{"shadows",rd3(shAdj*scale)},{"blacks",0.},
                {"temp",rd3(dTemp*scale)},{"tint",rd3(dTint*scale)},{"vibrance",rd3(dVib*scale)},
                {"saturation",ref.isBW ? -1. : rd3(dSat*scale)},
                {"mistAmount",rd3(std::clamp(mistAmt*scale+mistBoost,0.f,.78f))},
                {"mistRadius",.48},{"mistThreshold",.50},{"mistWarmth",rd3(mistWarm)},
                {"flashAmount",rd3(std::clamp(flashAmt*scale+flashBoost,0.f,.82f))},{"flashFalloff",.48},
                {"wheelShadows",scaled(wheelSh,scale)},{"wheelMidtones",scaled(wheelMid,scale)},
                {"wheelHighlights",scaled(wheelHi,scale)}};
        if (!ref.isBW) {
            g["hslHue"]=scaled(hslHue,scale);
            g["hslSat"]=scaled(hslSat,scale);
            g["hslLum"]=scaled(hslLum,scale);
        }
        if (!curve.is_null()) {
            if (scale>=.85f) g["curveLuma"]=curve;
            else g["curveLuma"]={{0,rd3(blackLift*scale)},{.28,rd3(.28+blackLift*scale*.35)},{.74,.74},{1,.97}};
        }
        return g;
    };

    double userEv = rd3(std::clamp(expEv * 0.45, -0.55, 0.55));
    double userWarmth = ref.isBW ? 0.0 : rd3(std::clamp(dTemp * 0.45, -0.30, 0.30));

    auto make=[&](const char* id,const char* name,const char* badge,const StockSignature* stock,
                  const std::string& desc,bool subject,Json grade) {
        bool gentle=stock!=top1 || std::strcmp(id,"film_pure")==0;
        Json edit={{"recipeId",stock->recipeId},{"renderVersion",CF_RENDER_VERSION},{"filmDisabled",false},
                   {"userExposureEv",gentle ? rd3(userEv*.7) : userEv},
                   {"userWarmth",gentle ? rd3(userWarmth*.6) : userWarmth},
                   {"enableGrain",true},{"grading",std::move(grade)}};
        return Json{{"id",id},{"name",name},{"badge",badge},{"stockName",stock->nameZh},
                    {"desc",desc},{"suggestSubjectMask",subject},{"edit",edit}};
    };
    Json summary={{"mood",top1->moodTag},{"isBW",ref.isBW},{"isWideGamut",ref.isWideGamut},
                  {"hasFlash",hasFlashSig},{"luma",rd3(ref.p50)},{"contrast",rd3(ref.contrast)},
                  {"blackLift",rd3(blackLift)},{"primaryStock",top1->recipeId},{"primaryStockName",top1->nameZh},
                  {"altStock",top2->recipeId},{"altStockName",top2->nameZh},{"eligibleStocks",all_stock_signatures().size()}};
    Json looks=Json::array({
        make("balanced","精准仿色",top1->moodTag,top1,
             std::string("从 35 款物理胶片中匹配「")+top1->nameZh+"」，同步影调反差、三分区色偏与 8 色 HSL。",
             hasFlashSig,grading(1.f,0.f,0.f)),
        make("atmosphere","氛围增强",hasFlashSig ? "直闪 + 黑柔" : "黑柔光晕",top1,
             hasFlashSig ? "强化机顶直闪光衰与光学黑柔扩散，突出主体明暗层次。" :
                           "叠加光学黑柔高光扩散与立体暗角，画面更柔和有电影空气感。",
             true,grading(1.05f,.22f,hasFlashSig ? .16f : .12f)),
        make("film_pure","胶片克制",top2->nameZh,top2,
             std::string("采用次优匹配底片「")+top2->nameZh+"」自然发色，收轻后期滑杆，保留通透肤色与耐看质感。",
             false,grading(.55f,0.f,0.f))});
    return {{"ok",true},{"swatches",ref.swatches},{"summary",summary},{"proposals",looks}};
}

Wheel shiftWheel(const Json& value,Wheel shift,double limit) {
    auto w=value.get<Wheel>();
    w[0]+=shift[0]; w[1]+=shift[1];
    double magnitude=std::hypot(w[0],w[1]);
    if (magnitude>limit) {
        w[0]*=limit/magnitude;
        w[1]*=limit/magnitude;
    }
    return {rd3(w[0]),rd3(w[1]),rd3(std::clamp(w[2],-.35,.35))};
}

void adjust(Json& g,const Statistics& ref,const Statistics& best,float damp) {
    auto move=[&](const char* key,double delta,double lo,double hi) {
        g[key]=rd3(std::clamp(number(g,key)+delta*damp,lo,hi));
    };
    float mid=ref.p50-best.p50;
    move("exposureEv",mid*2.1,-1.35,1.35);
    move("contrast",(ref.contrast-best.contrast)*1.15,-.75,.85);
    move("highlights",(ref.p90-best.p90-mid)*1.35,-.85,.85);
    move("shadows",(ref.p10-best.p10-mid)*1.35,-.85,.85);
    move("blacks",(ref.p02-best.p02)*1.6,-.55,.65);
    if (ref.isBW) return;
    move("temp",(ref.midB-best.midB)*4.2,-.70,.70);
    move("tint",(ref.midA-best.midA)*3.,-.45,.45);
    g["wheelShadows"]=shiftWheel(g.at("wheelShadows"),wheel(ref.shA-best.shA,ref.shB-best.shB,1.8f*damp,.25f),.46);
    g["wheelHighlights"]=shiftWheel(g.at("wheelHighlights"),wheel(ref.hiA-best.hiA,ref.hiB-best.hiB,1.6f*damp,.22f),.42);
    move("saturation",(ref.meanChroma-best.meanChroma)*4.5,-.75,.70);
    move("vibrance",(ref.meanChroma-best.meanChroma)*3.2,-.50,.65);
    for (int i=0;i<8;++i) {
        if (ref.secWeight[i]<=.025f || best.secWeight[i]<=.025f) continue;
        auto& h=g.at("hslHue").at(i);
        auto& s=g.at("hslSat").at(i);
        double dh=hue_diff_deg(ref.secHueDeg[i],best.secHueDeg[i])/38.;
        double ds=(ref.secChroma[i]-best.secChroma[i])*4.;
        h=rd3(std::clamp(h.get<double>()+dh*damp,-.55,.55));
        s=rd3(std::clamp(s.get<double>()+ds*damp,-.55,.55));
    }
}
} // namespace

Json referenceMatch(const Statistics& ref,const Statistics& src,const Trial& render) {
    if (!ref.valid || !src.valid) throw std::invalid_argument("请检查参考图");
    auto result=proposals(ref,src);
    auto delta=diagnosticDelta(ref,src);
    result["delta"]={{"lumaDiff",delta.at("p50Delta")},{"contrastDiff",delta.at("contrastDelta")},
                     {"shadowCastDelta",delta.at("shadowCastDelta")},{"midtoneCastDelta",delta.at("midtoneCastDelta")},
                     {"highlightCastDelta",delta.at("highlightCastDelta")},
                     {"chromaRatio",rd3(src.meanChroma>.01f ? ref.meanChroma/src.meanChroma : 1.)}};
    if (!render) return result;
    auto& summary=result.at("summary");
    int total=0;
    float bestScore=-1;
    // Retain the three distinct looks in their original order. Only accept
    // changes that improve measured perceptual loss on the rendered image.
    for (auto& look:result.at("proposals")) {
        auto& edit=look.at("edit");
        auto best=render(edit);
        if (!best.valid) throw std::runtime_error("参考图匹配失败");
        const float initial=perceptual_loss(best,ref);
        float loss=initial;
        const bool gentle=look.at("id")=="film_pure";
        const int budget=gentle ? 1 : 3;
        float damp=gentle ? .45f : .78f;
        int accepted=0;
        for (int i=0;i<budget && loss>.035f;++i) {
            Json next=edit;
            adjust(next.at("grading"),ref,best,damp);
            auto measured=render(next);
            ++total;
            if (!measured.valid) throw std::runtime_error("参考图匹配失败");
            float candidate=perceptual_loss(measured,ref);
            if (candidate<loss-1e-4f) {
                edit=std::move(next);
                best=std::move(measured);
                loss=candidate;
                ++accepted;
                damp*=.82f;
            } else damp*=.45f;
        }
        const float score=loss_to_score(loss);
        look.update({{"matchScore",score},{"initialLoss",rd4(initial)},{"finalLoss",rd4(loss)},
                     {"iterations",accepted},{"refined",true}});
        if (score>bestScore) {
            bestScore=score;
            summary["initialLoss"]=rd4(initial);
            summary["finalLoss"]=rd4(loss);
        }
    }
    summary.update({{"closedLoop",true},{"bestMatchScore",bestScore},{"refinementRounds",total}});
    return result;
}
} // namespace koma::studio
