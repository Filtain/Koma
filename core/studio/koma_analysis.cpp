#include "koma_analysis.hpp"
#include "koma_catalog.hpp"
#include <stdexcept>
#include <cmath>

namespace koma::studio {
namespace {
using namespace KomaReferenceMatch;
Json trialEdit(const std::string& id,const KomaAutoGrade::GradeState& state) {
    auto stock=recipes::find_stock(id);
    if (!stock) throw std::invalid_argument("未知胶片");
    auto values=KomaAutoGrade::controls(state);
    Json grade=values.grading;
    grade["enabled"]=true;
    for (const auto& [k,v]:values.wheels) grade[k]=v;
    Json result={{"recipeId",id},{"stockCalibration",stock->autoGradeCalibration},
                 {"renderVersion",CF_RENDER_VERSION},{"filmDisabled",false},
                 {"userExposureEv",values.exposure},{"grading",std::move(grade)}};
    if (values.setHalation) result["halationAmount"]=values.halation;
    return result;
}
double rd1(double x) { return std::round(x*10.)/10.; }
double rd3(double x) { return std::round(x*1000.)/1000.; }
double rd4(double x) { return std::round(x*10000.)/10000.; }

const char* focusVerdict(float value) {
    return value>=36 ? "sharp" : value>=18 ? "acceptable" : "soft";
}

// Match KomaReferenceMatch on the unrounded measurements. Diagnostics,
// selection and the optimizer must agree even at a threshold boundary.
Json anomalies(const Statistics& st) {
    Json list=Json::array();
    auto add=[&](const char* code,const char* severity,const char* detail) {
        list.push_back({{"code",code},{"severity",severity},{"detail",detail}});
    };
    if (st.chClipHigh[0] > 1.5f || st.chClipHigh[1] > 1.5f || st.chClipHigh[2] > 1.5f) {
        if (st.chClipHigh[0] > 2.0f && st.chClipHigh[0] > st.chClipHigh[1] * 2.0f)
            add("red_channel_clip", "warn", "Red channel highlights clipping; lower highlights, saturation, or red/orange luminance.");
        else if (st.chClipHigh[2] > 2.0f && st.chClipHigh[2] > st.chClipHigh[1] * 2.0f)
            add("blue_channel_clip", "warn", "Blue channel highlights clipping; recover sky/neon highlights or cool saturation.");
        else
            add("highlight_clip", "warn", "Highlights clipping above 99%; pull highlights/exposure or switch to RA-4 / soft highlight recovery.");
    }
    if (st.chClipLow[0] > 2.5f && st.chClipLow[1] > 2.5f && st.chClipLow[2] > 2.5f)
        add("shadow_crush", "warn", "Deep shadows crushed near 0%; lift shadows/blacks or curve toe.");
    else if (st.chClipLow[2] > 2.5f && st.chClipLow[2] > st.chClipLow[1] * 2.0f)
        add("blue_low_clip", "warn", "Blue channel shadows clipping near 0% (often caused by over-saturated green/yellow foliage); reduce saturation/vibrance or lift shadows.");
    if (st.p50 < 0.22f && st.p90 < 0.58f)
        add("underexposed", "warn", "Midtones and highlights are dim; consider lifting userExposureEv.");
    else if (st.p50 > 0.74f && st.p10 > 0.36f)
        add("overexposed", "warn", "Frame is bright/washed; consider pulling exposure or blacks.");
    if (st.contrast < 0.32f)
        add("low_contrast_flat", "info", "Low tonal spread (P90-P10 < 0.32); gentle S-curve or contrast lift may add separation.");
    if (!st.isBW) {
        // Avoid flagging natural heavy foliage (green/yellow hue sectors > 18%) as an ambient WB cast
        // when highlights are near-neutral.
        const bool foliageDominant = (st.secWeight[3] + st.secWeight[2] > 0.18f) &&
                                     (std::fabs(st.hiA) < 0.012f && std::fabs(st.hiB) < 0.018f);
        if (st.midB > 0.032f && !foliageDominant)
            add("warm_midtone_cast", "info", "Noticeably warm/yellow midtone cast (OkLab b* > +0.032).");
        else if (st.midB < -0.025f)
            add("cool_midtone_cast", "info", "Noticeably cool/blue midtone cast (OkLab b* < -0.025).");
        if (st.midA > 0.022f)
            add("magenta_cast", "info", "Magenta tint bias in midtones (OkLab a* > +0.022).");
        else if (st.midA < -0.022f && !foliageDominant)
            add("green_cast", "info", "Green tint bias in midtones (OkLab a* < -0.022).");
        if (st.shB < -0.024f) add("cool_shadow_cast", "info", "Cool blue/cyan shadow cast.");
        if (st.satOverPct > 6.0f) add("oversaturated_gamut", "warn", "High percentage of extreme-chroma pixels (>6%); verify gamut clipping.");
        if (st.outOfSrgbPct > 2.5f) add("wide_gamut_rich", "info", "Rich Display P3 / Rec.2020 colors outside sRGB; consider Display P3 export.");
    }
    if (st.skinFrac > 0.03f) {
        if (st.skinLuma < 0.44f) add("skin_too_dark", "warn", "Detected skin tones are dark (<0.44); consider subject mask or exposure lift.");
        else if (st.skinLuma > 0.74f) add("skin_overexposed", "warn", "Detected skin tones are bright (>0.74); protect highlights and orange luminance.");
    }
    if (st.sharpnessScore < 18.f)
        add("soft_focus", "info", "Low edge energy detected; inspect 1:1 crop (visualMode='crop') to verify focus.");
    return list;
}

Json quality(const Statistics& st) {
    const double shadowClipPct=(st.chClipLow[0]+st.chClipLow[1]+st.chClipLow[2])/3.;
    const double highlightClipPct=(st.chClipHigh[0]+st.chClipHigh[1]+st.chClipHigh[2])/3.;
    // Exposure balance score (ideal p50 around 0.30..0.62 depending on scene)
    double expErr = 0.0;
    if (st.p50 < 0.25f) expErr = (0.25 - st.p50) * 2.4;
    else if (st.p50 > 0.68f) expErr = (st.p50 - 0.68) * 2.4;
    double clipPen = std::min(0.45, highlightClipPct * 0.05 + shadowClipPct * 0.025 +
        std::max({st.chClipHigh[0], st.chClipHigh[1], st.chClipHigh[2]}) * 0.02);
    double exposureScore = std::clamp(100.0 * (1.0 - expErr - clipPen), 0.0, 100.0);

    // Tonal richness & dynamic range score
    double toneScore = std::clamp((st.contrast / 0.58) * 55.0 + (st.dynamicRangeStops / 8.5) * 45.0, 0.0, 100.0);
    double sharpScore = std::clamp<double>(st.sharpnessScore, 0.0, 100.0);

    // Weighted overall technical quality score
    double overall = std::clamp(0.45 * sharpScore + 0.35 * exposureScore + 0.20 * toneScore, 0.0, 100.0);
    int rating = overall >= 82.0 ? 5 : (overall >= 68.0 ? 4 : (overall >= 52.0 ? 3 : (overall >= 35.0 ? 2 : 1)));

    return {{"overallScore",rd1(overall)},{"sharpnessScore",rd1(sharpScore)},
            {"exposureScore",rd1(exposureScore)},{"toneScore",rd1(toneScore)},
            {"focusVerdict",focusVerdict(st.sharpnessScore)},{"recommendedRating",rating},
            {"hasPortraitSkin",st.skinFrac>.03f},{"anomalies",anomalies(st)}};
}

Json casts(const Statistics& cur,const Statistics& base) {
    return {{"shadowCastDelta",{{"a",rd4(cur.shA-base.shA)},{"b",rd4(cur.shB-base.shB)}}},
            {"midtoneCastDelta",{{"a",rd4(cur.midA-base.midA)},{"b",rd4(cur.midB-base.midB)}}},
            {"highlightCastDelta",{{"a",rd4(cur.hiA-base.hiA)},{"b",rd4(cur.hiB-base.hiB)}}}};
}

float fallbackDistance(const Statistics& a,const Statistics& b) {
    float d = std::fabs(a.p25 - b.p25) + std::fabs(a.p50 - b.p50) + std::fabs(a.p75 - b.p75);
    d += 4.0f * (std::hypot(a.shA - b.shA, a.shB - b.shB) +
                 std::hypot(a.midA - b.midA, a.midB - b.midB) +
                 std::hypot(a.hiA - b.hiA, a.hiB - b.hiB));
    for (int i = 0; i < 8; ++i) d += 0.35f * std::fabs(a.secWeight[i] - b.secWeight[i]);
    return d;
}

} // namespace

Json diagnosticDelta(const Statistics& cur,const Statistics& base) {
    auto d=casts(cur,base);
    d["p50Delta"]=rd3(cur.p50-base.p50);
    d["contrastDelta"]=rd3(cur.contrast-base.contrast);
    d["dynamicRangeStopsDelta"]=rd3(cur.dynamicRangeStops-base.dynamicRangeStops);
    d["meanChromaDelta"]=rd4(cur.meanChroma-base.meanChroma);
    d["skinLumaDelta"]=rd3(cur.skinLuma-base.skinLuma);
    d["outOfSrgbPctDelta"]=rd3(cur.outOfSrgbPct-base.outOfSrgbPct);
    return d;
}

Json diagnostics(const Statistics& s,const uint32_t* luma,uint32_t totalPixels) {
    if (!s.valid) return Json::object();
    Json rgb,curves,clip,sectors;
    for (int i=0;i<3;++i) {
        std::string k(1,"rgb"[i]);
        for (float bin:s.rgbHist16[i]) rgb[k].push_back(rd4(bin));
        curves[k]={{"p05",rd3(s.rgbP05[i])},{"p25",rd3(s.rgbP25[i])},{"p50",rd3(s.rgbP50[i])},
                   {"p75",rd3(s.rgbP75[i])},{"p95",rd3(s.rgbP95[i])}};
        clip[k+"High"]=rd3(s.chClipHigh[i]);
        clip[k+"Low"]=rd3(s.chClipLow[i]);
    }
    static constexpr const char* names[]={"red","orange","yellow","green","aqua","blue","purple","magenta"};
    for (int i=0;i<8;++i) {
        sectors[names[i]]={{"weight",rd4(s.secWeight[i])},{"hueDeg",rd1(s.secHueDeg[i])},
                           {"chroma",rd4(s.secChroma[i])},{"luma",rd3(s.secLuma[i])}};
    }
    Json d={
        {"toneCurve",{{"p00",rd3(s.p00)},{"p05",rd3(s.p05)},{"p10",rd3(s.p10)},{"p20",rd3(s.p20)},
                      {"p30",rd3(s.p30)},{"p40",rd3(s.p40)},{"p50",rd3(s.p50)},{"p60",rd3(s.p60)},
                      {"p70",rd3(s.p70)},{"p80",rd3(s.p80)},{"p90",rd3(s.p90)},{"p95",rd3(s.p95)},
                      {"p100",rd3(s.p100)}}},
        {"tones",{{"p02",rd3(s.p02)},{"p10",rd3(s.p10)},{"p25",rd3(s.p25)},{"p50",rd3(s.p50)},
                  {"p75",rd3(s.p75)},{"p90",rd3(s.p90)},{"p98",rd3(s.p98)},{"contrast",rd3(s.contrast)},
                  {"dynamicRange",rd3(std::max(0.f,s.p98-s.p02))},{"rmsContrast",rd3(s.rmsContrast)},
                  {"dynamicRangeStops",rd3(s.dynamicRangeStops)}}},
        {"rgbHistogram16",rgb},{"rgbCurves",curves},
        {"gamut",{{"isWideGamut",s.isWideGamut},{"srgbCoveragePct",rd3(std::clamp(100.-s.outOfSrgbPct,0.,100.))},
                  {"outOfSrgbPct",rd3(s.outOfSrgbPct)},{"outOfP3Pct",rd3(s.outOfP3Pct)},
                  {"channelClipPct",clip},{"hueSectors",sectors},
                  {"saturationDist",{{"neutralPct",rd3(s.satNeutralPct)},{"moderatePct",rd3(s.satModeratePct)},
                                     {"vividPct",rd3(s.satVividPct)},{"oversaturatedPct",rd3(s.satOverPct)}}}}},
        {"zones",{{"shadows",{{"a",rd4(s.shA)},{"b",rd4(s.shB)}}},
                  {"midtones",{{"a",rd4(s.midA)},{"b",rd4(s.midB)}}},
                  {"highlights",{{"a",rd4(s.hiA)},{"b",rd4(s.hiB)}}}}},
        {"chroma",{{"mean",rd4(s.meanChroma)},{"p90",rd4(s.p90Chroma)},{"isBW",s.isBW}}},
        {"skin",{{"fraction",rd4(s.skinFrac)},{"meanLuma",rd3(s.skinLuma)},{"warmthB",rd4(s.skinWarm)}}},
        {"quality",{{"sharpnessScore",rd1(s.sharpnessScore)},{"focusVerdict",focusVerdict(s.sharpnessScore)}}},
        {"framing",{{"centerLuma",rd3(s.centerLuma)},{"outerLuma",rd3(s.outerLuma)},
                    {"darkOuterFrac",rd3(s.darkOuterFrac)},{"brightFrac",rd3(s.brightFrac)}}},
        {"anomalies",anomalies(s)},{"swatches",s.swatches}};
    if (luma && totalPixels) {
        for (int i=0;i<256;i+=16) {
            uint64_t count=0;
            for (int j=0;j<16;++j) count+=luma[i+j];
            d["histogram16"].push_back(rd4(double(count)/totalPixels));
        }
    }
    return d;
}

Json autoGrade(const Statistics& source,const std::string& intent,const std::string& recipe,const Trial& render) {
    auto result=KomaAutoGrade::optimize(source,intent,recipe,[&](const auto& state,const std::string& stock) {
        return render(trialEdit(stock,state));
    });
    if (result.trials.empty()) throw std::runtime_error("自动定调未能完成");
    Json before=diagnostics(source),after=diagnostics(result.stats),trace=Json::array(),resolved=Json::array();
    for (const auto& t:result.trials) {
        trace.push_back({{"round",trace.size()+1},{"loss",rd3(t.loss)},{"score",t.score},
                         {"p50",rd3(t.p50)},{"contrast",rd3(t.contrast)}});
    }
    const auto& remaining=after.at("anomalies");
    for (const auto& entry:before.at("anomalies")) {
        if (std::find(remaining.begin(),remaining.end(),entry)==remaining.end()) resolved.push_back(entry);
    }
    float initial=KomaAutoGrade::loss_to_quality_score(result.initialLoss);
    float finalScore=KomaAutoGrade::loss_to_quality_score(result.finalLoss);
    return {{"ok",true},{"intent",result.target.intentId},{"intentLabel",result.target.labelZh},
            {"recipeId",result.recipeId},{"stockName",result.stockName},{"iterations",result.trials.size()},
            {"initialLoss",rd3(result.initialLoss)},{"finalLoss",rd3(result.finalLoss)},
            {"initialScore",initial},{"finalScore",finalScore},{"improvement",rd1(finalScore-initial)},
            {"trace",trace},{"initialAnomalies",before.at("anomalies")},{"remainingAnomalies",remaining},
            {"resolvedAnomalies",resolved},{"beforeDiagnostics",before},{"afterDiagnostics",after},
            {"edit",trialEdit(result.recipeId,result.edit)}};
}

Candidate describe(const catalog::Photo& p,const Statistics& stats,bool live) {
    if (!stats.valid) throw std::invalid_argument("照片分析失败");
    auto score=quality(stats);
    if (live) {
        score["photoId"]=p.id;
        score["filename"]=p.filename;
        score["isRaw"]=p.raw;
    } else score["input"]=p.filename;
    return {stats,std::move(score),{}};
}

// A compact, contrast-normalized histogram of oriented gradients. Center the
// grid on the edges and normalize its scale so a crop or exposure bracket
// does not outweigh the subject. Input is the same small P3 image as culling.
SceneDescriptor sceneDescriptor(const uint8_t* pixels,unsigned width,unsigned height) {
    SceneDescriptor out;
    if (!pixels || width<3 || height<3) return out;
    std::vector<float> luma(size_t(width)*height);
    double mean=0,square=0;
    for (size_t i=0;i<luma.size();++i) {
        auto p=pixels+i*4;
        float y=(.229f*p[0]+.692f*p[1]+.079f*p[2])/255.f;
        luma[i]=y;
        mean+=y;
        square+=y*y;
    }
    mean/=luma.size();
    out.spread=float(std::sqrt(std::max(0.,square/luma.size()-mean*mean)));
    // Keep fine-scale contrast and sharpness at the original resolution.
    // A second pass after binomial filtering suppresses one-pixel stair steps:
    // a slightly defocused copy must not acquire a different dominant angle.
    struct Edge { float x,y,weight,bin; };
    std::vector<Edge> edges;
    auto accumulate=[&](const std::vector<float>& plane,SceneDescriptor::Histogram& hist,bool fine) {
        edges.clear();
        double total=0,sx=0,sy=0,sxx=0,syy=0,energy=0,dxSum=0,dySum=0;
        for (unsigned y=1;y+1<height;++y) for (unsigned x=1;x+1<width;++x) {
            size_t i=size_t(y)*width+x;
            float dx=plane[i+1]-plane[i-1],dy=plane[i+width]-plane[i-width];
            float weight=std::hypot(dx,dy);
            if (fine) {
                energy+=weight*weight;
                dxSum+=dx; dySum+=dy;
            }
            if (weight<.015f) continue;
            float angle=std::atan2(dy,dx)*(8.f/3.14159265f);
            edges.push_back({float(x),float(y),weight,angle<0 ? angle+8 : angle});
            total+=weight;
            sx+=weight*x; sy+=weight*y;
            sxx+=weight*x*x; syy+=weight*y*y;
        }
        if (fine) {
            out.detail=float(std::min(1.,std::sqrt(energy/plane.size())/std::max(.02f,out.spread)));
            // Slopes also describe gentle gradients below the local edge threshold.
            out.gradientX=float(dxSum/height*.5);
            out.gradientY=float(dySum/width*.5);
        }
        if (edges.empty()) return;
        const double cx=sx/total,cy=sy/total;
        const double rx=std::sqrt(std::max(1.,sxx/total-cx*cx)),ry=std::sqrt(std::max(1.,syy/total-cy*cy));
        for (auto e:edges) {
            // Linear interpolation across both cells and orientation bins.
            double u=std::clamp(1.5+(e.x-cx)/rx,0.,3.),v=std::clamp(1.5+(e.y-cy)/ry,0.,3.);
            int x=int(u),y=int(v),bin=int(e.bin);
            for (int j=y;j<=std::min(y+1,3);++j) for (int i=x;i<=std::min(x+1,3);++i) {
                double w=e.weight/total*(1-std::abs(i-u))*(1-std::abs(j-v));
                auto h=&hist[(j*4+i)*8];
                h[bin%8]+=float(w*(1-(e.bin-bin)));
                h[(bin+1)%8]+=float(w*(e.bin-bin));
            }
        }
        for (auto& v:hist) v=std::sqrt(v);
    };
    accumulate(luma,out.fine,true);
    std::vector<float> horizontal(luma.size());
    for (unsigned y=0;y<height;++y) for (unsigned x=0;x<width;++x) {
        size_t i=size_t(y)*width+x;
        horizontal[i]=.25f*(luma[x?i-1:i]+2*luma[i]+luma[x+1<width?i+1:i]);
    }
    for (unsigned y=0;y<height;++y) for (unsigned x=0;x<width;++x) {
        size_t i=size_t(y)*width+x;
        luma[i]=.25f*(horizontal[y?i-width:i]+2*horizontal[i]+horizontal[y+1<height?i+width:i]);
    }
    accumulate(luma,out.smoothed,false);
    out.valid=true;
    return out;
}

namespace {
double orientationDistance(const SceneDescriptor::Histogram& a,const SceneDescriptor::Histogram& b) {
    // Hellinger distance on the spatial gradient histograms. Compare both
    // orientations to tolerate front-camera mirrors and flipped references.
    double direct=0,mirror=0;
    for (int j=0;j<4;++j) for (int i=0;i<4;++i) for (int k=0;k<8;++k) {
        int n=(j*4+i)*8+k,m=(j*4+3-i)*8+(8-k)%8;
        auto delta=a[n]-b[n],flipped=a[n]-b[m];
        direct+=delta*delta;
        mirror+=flipped*flipped;
    }
    return std::min(direct,mirror+.02)*.5;
}
float sceneDistance(const Candidate& a,const Candidate& b) {
    auto& x=a.scene;
    auto& y=b.scene;
    if (!x.valid || !y.valid) return fallbackDistance(a.stats,b.stats);
    double shape=1.5*orientationDistance(x.smoothed,y.smoothed)+.35*orientationDistance(x.fine,y.fine);
    double light=std::abs(a.stats.p50-b.stats.p50);
    double contrast=std::abs(x.spread-y.spread);
    double detail=std::abs(x.detail-y.detail);
    double slope=std::hypot(x.gradientX-y.gradientX,x.gradientY-y.gradientY);
    double color=std::abs(a.stats.meanChroma-b.stats.meanChroma);
    double hue=0;
    for (int k=0;k<8;++k) hue+=std::abs(a.stats.secWeight[k]-b.stats.secWeight[k]);
    double texture=std::min(x.detail,y.detail);
    // Hue changes matter most on plain images. On textured subjects an
    // exposure bracket may move many pixels across a hue-sector boundary.
    double palette=std::min(.44-.10*std::min(1.,3*texture),std::hypot(color*1.6,hue*.26));
    // A monochrome conversion removes the hue structure of a textured scene.
    double mono=std::abs(std::min(1.f,a.stats.p90Chroma*10)-std::min(1.f,b.stats.p90Chroma*10));
    return float(std::sqrt(shape+.40*light*light+2.8*contrast*contrast+.8*detail*detail+
                           .04*slope*slope+palette*palette+.39*texture*mono*mono));
}
} // namespace

Json groupBursts(const std::vector<Candidate>& items,double threshold) {
    bool usedScene=false;
    const double limit=std::clamp(threshold,.05,1.80);
    using Group=std::vector<size_t>;
    std::vector<Group> groups;
    std::vector<std::vector<float>> dist(items.size(),std::vector<float>(items.size()));
    for (size_t i=0;i<items.size();++i) {
        groups.push_back({i});
        for (size_t j=0;j<i;++j) {
            usedScene|=items[i].scene.valid && items[j].scene.valid;
            dist[j][i]=dist[i][j]=sceneDistance(items[i],items[j]);
        }
    }
    // Complete linkage prevents a sequence of near matches from bridging
    // two unrelated scenes. A request is capped at 60 photos.
    while (groups.size()>1) {
        double best=limit+1;
        size_t left=0,right=0;
        for (size_t i=0;i<groups.size();++i) for (size_t j=i+1;j<groups.size();++j) {
            float d=0;
            for (auto a:groups[i]) for (auto b:groups[j]) d=std::max(d,dist[a][b]);
            if (d<=limit && d<best) {best=d; left=i; right=j;}
        }
        if (best>limit) break;
        groups[left].insert(groups[left].end(),groups[right].begin(),groups[right].end());
        groups.erase(groups.begin()+right);
    }
    Json results=Json::array(),picks=Json::array();
    for (auto& g:groups) {
        std::stable_sort(g.begin(),g.end(),[&](size_t i,size_t j){
            const auto& a=items[i].score;
            const auto& b=items[j].score;
            auto diff=number(a,"overallScore")-number(b,"overallScore");
            return std::abs(diff)>.05 ? diff>0 : number(a,"sharpnessScore")>number(b,"sharpnessScore");
        });
        Json members=Json::array();
        double sum=0.;
        for (size_t i=0;i<g.size();++i) {
            for (size_t j=0;j<i;++j) sum+=dist[g[i]][g[j]];
            auto row=items[g[i]].score;
            row["distanceToBest"]=rd3(dist[g[i]][g.front()]);
            row["isBestPick"]=i==0;
            members.push_back(std::move(row));
        }
        const size_t pairs=g.size()*(g.size()-1)/2;
        results.push_back({{"count",g.size()},{"isBurst",g.size()>1},{"avgDistance",pairs ? rd3(sum/pairs) : 0.},
                           {"bestPick",members.front()},{"members",members}});
    }
    std::stable_sort(results.begin(),results.end(),[](const Json& a,const Json& b) {
        return number(a.at("bestPick"),"overallScore")>number(b.at("bestPick"),"overallScore");
    });
    for (auto& group:results) {
        group["clusterId"]=picks.size()+1;
        picks.push_back(group.at("bestPick"));
    }
    return {{"ok",true},{"engine",usedScene ? "hog_oklab" : "oklab_descriptor_fallback"},{"distanceThreshold",rd3(limit)},
            {"evaluatedCount",items.size()},{"clusterCount",groups.size()},{"clusters",results},{"bestPicks",picks}};
}
} // namespace koma::studio
