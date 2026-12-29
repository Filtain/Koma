#pragma once
#include "koma_engine.h"

// Shared export planner. Only texture ownership and kernel dispatch are device specific.
namespace koma::tiles {
enum class Source { Film, OriginalRGB, OriginalRAW };
struct Job {
    Source source;
    CFColorSpace space;
    const CFDarkroomOptions* dark;
    const CFGradingOptions* grade;
    const float* input;
    uint32_t width,height,tile;
    void* output;
    int bits;
};
struct Driver {
    const Job& job;
    bool film,grade,transform;
    int version;
    Driver(const Job& j,int v) : job(j), film(j.source==Source::Film),
        grade(j.grade && j.grade->enabled),transform(v>=8 || j.space!=CF_COLOR_SPACE_SRGB),version(v) {}
    virtual ~Driver()=default;
    virtual bool scatter(const CFDevelopOptions&,double pitch)=0;
    virtual bool mist(const float*,uint32_t,uint32_t,const CFDevelopOptions&,const CFGradingOptions&)=0;
    virtual int draw(const float*,float*,uint32_t,uint32_t,const CFDevelopOptions&,const CFGradingOptions&)=0;
    int run(CFDevelopOptions options);
};
// Each GPU backend owns transient fields for the duration of a single job.
int dispatch(CFEngineRef engine, const Job& job, CFDevelopOptions options);
} // namespace koma::tiles
