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
double distance(const Candidate& a,const Candidate& b) {
    double sum=0;
    for (size_t i=0;i<a.patch.size();++i) {
        double d=a.patch[i]-b.patch[i];
        sum+=d*d;
    }
    return std::sqrt(sum/a.patch.size());
}
} // namespace

Json autoGrade(const Statistics& source,const std::string& intent,const std::string& recipe,const Trial& render) {
    auto result=KomaAutoGrade::optimize(source,intent,recipe,[&](const auto& state,const std::string& stock) {
        return render(trialEdit(stock,state));
    });
    if (result.trials.empty()) throw std::runtime_error("自动定调未能完成");
    return {{"ok",true},{"intent",result.target.intentId},{"intentLabel",result.target.labelZh},
            {"recipeId",result.recipeId},{"stockName",result.stockName},{"iterations",result.trials.size()},
            {"initialScore",KomaAutoGrade::loss_to_quality_score(result.initialLoss)},
            {"finalScore",KomaAutoGrade::loss_to_quality_score(result.finalLoss)},
            {"edit",trialEdit(result.recipeId,result.edit)}};
}

Json referenceMatch(const Statistics& ref,const Statistics& src,const Trial& render) {
    if (!ref.valid || !src.valid) throw std::invalid_argument("请检查参考图");
    auto choices=rank_all_stocks(ref);
    if (choices.empty()) throw std::runtime_error("没有可用的胶片配方");
    Json proposals=Json::array();
    for (size_t i=0;i<std::min<size_t>(choices.size(),3);++i) {
        const auto& signature=*choices[i];
        KomaAutoGrade::GradeState state{};
        state.isBW=signature.isBW;
        float best=std::numeric_limits<float>::max();
        Json proposal;
        auto observed=src;
        // Measure the actual rendered candidate after each change. Keep only
        // improvements and never apply a trial to the user's catalog.
        for (int j=0;j<4;++j) {
            const float gain=j==0?.65f:.88f;
            state.expEv+=std::clamp((ref.p50-observed.p50)*2.15f,-.8f,.8f)*gain;
            state.contrast+=(ref.contrast-observed.contrast)*1.1f*gain;
            state.highlights+=(ref.p90-observed.p90)*1.15f*gain;
            state.shadows+=(ref.p10-observed.p10)*1.25f*gain;
            state.blacks+=(ref.p02-observed.p02)*gain;
            state.whites+=(ref.p98-observed.p98)*gain;
            state.temp+=(ref.midB-observed.midB)*2.8f*gain;
            state.tint+=(ref.midA-observed.midA)*1.8f*gain;
            if (observed.meanChroma>.015f) {
                float ratio=ref.meanChroma/observed.meanChroma-1.f;
                state.saturation+=ratio*.46f*gain;
                state.vibrance+=ratio*.34f*gain;
            }
            state.shWheelX+=std::clamp((ref.shA-observed.shA)*2.2f*gain,-.14f,.14f);
            state.shWheelY+=std::clamp((ref.shB-observed.shB)*2.2f*gain,-.14f,.14f);
            state.hiWheelX+=std::clamp((ref.hiA-observed.hiA)*1.8f*gain,-.10f,.10f);
            state.hiWheelY+=std::clamp((ref.hiB-observed.hiB)*1.8f*gain,-.10f,.10f);
            state.clamp();
            auto doc=trialEdit(signature.recipeId,state);
            if (ref.isBW && !state.isBW) doc["grading"]["saturation"]=-1;
            observed=render(doc);
            if (!observed.valid) break;
            float loss=perceptual_loss(observed,ref);
            if (!(loss<best)) break;
            best=loss;
            proposal={{"name",signature.nameZh},{"badge",signature.moodTag},{"matchScore",loss_to_score(loss)},
                      {"edit",doc},{"suggestSubjectMask",false},{"recipeId",signature.recipeId}};
        }
        if (!proposal.is_null()) proposals.push_back(std::move(proposal));
    }
    if (proposals.empty()) throw std::runtime_error("参考图匹配失败");
    std::stable_sort(proposals.begin(),proposals.end(),[](const Json& a,const Json& b){
        return number(a,"matchScore")>number(b,"matchScore");
    });
    const auto& top=proposals.front();
    return {{"ok",true},{"swatches",ref.swatches},{"proposals",proposals},
            {"summary",{{"primaryStock",top["recipeId"]},{"primaryStockName",top["name"]},{"mood",top["badge"]},
                        {"bestMatchScore",top["matchScore"]},{"closedLoop",true}}}};
}

Candidate describe(const catalog::Photo& p,const float* data,int w,int h) {
    if (!data || w<1 || h<1) throw std::invalid_argument("无效的照片");
    auto stats=analyze_float_rgba(data,size_t(w),size_t(h));
    if (!stats.valid) throw std::invalid_argument("照片分析失败");
    Candidate c;
    c.id=p.id; c.name=p.filename; c.sharpness=stats.sharpnessScore;
    c.score=std::clamp(.70*c.sharpness+20*(1-std::abs(stats.p50-.48)*1.9)
                       +10*std::clamp(stats.contrast/.65,0.,1.),0.,100.);
    // Colour and structure descriptor in a fixed normalized grid, independent
    // of the original dimensions. Average bins suppress noise and resampling.
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
        const int x0=x*w/16,y0=y*h/16,x1=std::max(x0+1,(x+1)*w/16),y1=std::max(y0+1,(y+1)*h/16);
        auto cell=&c.patch[(y*16+x)*3];
        for (int j=y0;j<y1;++j) for (int i=x0;i<x1;++i) for (int k=0;k<3;++k)
            cell[k]+=data[(size_t(j)*w+i)*4+k];
        for (int k=0;k<3;++k) cell[k]/=float((x1-x0)*(y1-y0));
    }
    return c;
}
Json groupBursts(const std::vector<Candidate>& items,double threshold) {
    if (items.empty()) throw std::invalid_argument("没有可比较的照片");
    using Group=std::vector<const Candidate*>;
    std::vector<Group> groups;
    for (const auto& item:items) {
        double best=.24*std::clamp(threshold,.05,1.);
        Group* match=nullptr;
        for (auto& g:groups) {
            const auto d=distance(item,*g.front());
            if (d<best) { match=&g; best=d; }
        }
        if (match) match->push_back(&item); else groups.push_back({&item});
    }
    Json results=Json::array(),picks=Json::array();
    for(auto& g:groups) {
        std::stable_sort(g.begin(),g.end(),[](const auto* a,const auto* b){return a->score>b->score;});
        Json members=Json::array();
        for (auto p:g) members.push_back({{"photoId",p->id},{"filename",p->name},{"overallScore",p->score},
                                          {"sharpnessScore",p->sharpness},{"isBestPick",p==g.front()}});
        picks.push_back(members.front());
        results.push_back({{"clusterId",results.size()+1},{"count",g.size()},{"isBurst",g.size()>1},
                           {"bestPick",members.front()},{"members",members}});
    }
    return {{"ok",true},{"evaluatedCount",items.size()},{"clusterCount",groups.size()},
            {"clusters",results},{"bestPicks",picks}};
}
} // namespace koma::studio
