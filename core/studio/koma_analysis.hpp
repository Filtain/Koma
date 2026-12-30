#pragma once
#include "koma_auto_grade.hpp"
#include "koma_document.hpp"
#include <array>

namespace koma::studio {
using Statistics=KomaReferenceMatch::ImageStats;
using Trial=std::function<Statistics(const Json&)>;
Json autoGrade(const Statistics& source,const std::string& intent,const std::string& recipe,const Trial& render);
Json referenceMatch(const Statistics& reference,const Statistics& source,const Trial& render);
Json diagnostics(const Statistics& stats,const uint32_t* luma=nullptr,uint32_t totalPixels=0);
Json diagnosticDelta(const Statistics& current,const Statistics& original);
struct SceneDescriptor {
    using Histogram = std::array<float,4*4*8>;
    Histogram fine{},smoothed{};
    float spread=0,detail=0,gradientX=0,gradientY=0;
    bool valid=false;
};
SceneDescriptor sceneDescriptor(const uint8_t* rgba,unsigned width,unsigned height);
struct Candidate {
    Statistics stats;
    Json score;
    SceneDescriptor scene;
};
Candidate describe(const catalog::Photo& photo,const Statistics& stats,bool live=true);
Json groupBursts(const std::vector<Candidate>& items,double threshold);
} // namespace koma::studio
