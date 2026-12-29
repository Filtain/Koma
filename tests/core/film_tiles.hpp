#pragma once
// Test through the same ABI and shader on each device. The image has odd
// dimensions and highlights that straddle both tiling grids.
static bool verify_tiles(CFEngineRef engine,bool large) {
    const unsigned w=large?4103u:1103u,h=large?2677u:621u;
    std::vector<float> scene(size_t(w)*h*4);
    for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
        float* p=scene.data()+4*(size_t(y)*w+x);
        const float u=float(x)/w,v=float(y)/h;
        const float halo=std::exp(-500*((u-.468f)*(u-.468f)+(v-.414f)*(v-.414f)))*1.8f;
        p[0]=.004f+u*u+halo;
        p[1]=.018f+v*v*.62f+halo;
        p[2]=.005f+.74f*(1-u)*v+halo;
        p[3]=1;
    }
    CFDevelopOptions dev{};
    dev.format_width_mm=36;
    dev.crop_fraction=1;
    dev.seed=12345;
    const char* isolate=std::getenv("KOMA_TILE_TEST");
    dev.enable_grain=!(isolate && std::strstr(isolate,"clean"));
    CFDarkroomOptions dark{};
    dark.output_mode=CF_OUTPUT_SCANNER;
    CFGradingOptions grade{};
    cf_grading_init_default(&grade);
    grade.enabled=1;
    grade.vignette_amount=-.45f;
    grade.tools.mist_amount=.38f;
    grade.tools.mist_threshold=.28f;
    grade.tools.mist_radius=.42f;
    if (isolate && std::strstr(isolate,"flat")) grade.enabled=0;
    if (isolate && std::strstr(isolate,"point")) dev.optics_flags=CF_OPTICS_FLAG_POINTWISE;
    char reason[512]{};
    cf_engine_set_source(engine,9,.6f);
    if (cf_engine_load_recipe(engine,"portra400_documentary",reason,sizeof(reason))) return false;
    std::vector<uint16_t> a(scene.size()),b(a.size());
    auto render=[&](unsigned tile,auto& dst,size_t capacity) {
        return cf_engine_render_packed_ex(engine,scene.data(),w,h,tile,&dev,&dark,&grade,
                                          CF_COLOR_SPACE_DISPLAY_P3,dst.data(),16,capacity);
    };
    if (render(512,a,2*a.size()-1)!=-1 || render(4097,a,2*a.size())!=-1) return false;
    const unsigned t1=large?1024:257,t2=isolate && std::strstr(isolate,"same")?t1:(large?1536:512);
    if (render(t1,a,2*a.size()) || render(t2,b,2*b.size())) return false;
    double sum=0,border=0,total=0;
    int peak=0;
    size_t spikes=0;
    size_t count=0;
    for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
        const bool seam=x%t1<2 || x%t2<2 || y%t1<2 || y%t2<2;
        auto n=4*(size_t(y)*w+x);
        if (a[n+3]!=65535 || b[n+3]!=65535) return false;
        for (unsigned c=0;c<3;++c) {
            int diff=std::abs(int(a[n+c])-int(b[n+c]));
            if (diff>=64 && ++spikes<=6)
                std::fprintf(stderr,"diff %u/%u ch%u %u vs %u\n",x,y,c,a[n+c],b[n+c]);
            sum+=diff;
            total+=a[n+c];
            peak=std::max(peak,diff);
            if (seam) { border+=diff; ++count; }
        }
    }
    const double mean=sum/(3.*w*h),edge=border/count,luma=total/(3.*w*h*65535);
    std::fprintf(stderr,"%ux%u tiles %u/%u RGB16 mean %.6f seam %.6f peak %d normalized mean %.6f\n",
                 w,h,t1,t2,mean,edge,peak,luma);
    const bool ok=luma>.05 && luma<.95 && mean<1 && edge<1 && peak<64;
    if (ok) std::fprintf(stderr,"PASS packed bounds, full-frame scatter, mist, grain and vignette\n");
    return ok;
}
