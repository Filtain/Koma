#pragma once
#include "koma_auto_grade.hpp"
#include "koma_document.hpp"
#include <array>

namespace koma::studio {
using Statistics=KomaReferenceMatch::ImageStats;
using Trial=std::function<Statistics(const Json&)>;
Json autoGrade(const Statistics& source,const std::string& intent,const std::string& recipe,const Trial& render);
Json referenceMatch(const Statistics& reference,const Statistics& source,const Trial& render);
struct Candidate {
    std::string id,name;
    std::array<float,16*16*3> patch{};
    double sharpness=0,score=0;
};
Candidate describe(const catalog::Photo& photo,const float* srgb,int width,int height);
Json groupBursts(const std::vector<Candidate>& items,double threshold);
} // namespace koma::studio
