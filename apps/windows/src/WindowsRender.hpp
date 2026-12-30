#pragma once
#include "WindowsGainMap.hpp"
#include "koma_document.hpp"
#include "koma_analysis.hpp"
#include "koma_tasks.hpp"

namespace koma::windows {
using studio::Json;

struct Rendered {
    Blob image;
    Json info;
};

struct Source {
    catalog::Photo photo;
    Json edit;
};
struct Prepared {
    Image source;
    catalog::Photo photo;
    float base=0,old=0,legacy=0,strength=0;
    Json info;
};

studio::Statistics photoStatistics(const Image& image,float ev,studio::SceneDescriptor* scene=nullptr);

class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&)=delete;
    Renderer& operator=(const Renderer&)=delete;
    const std::string& device() const { return device_; }
    static Json lensProfile(const catalog::Photo& photo,double distance=1000);
    static std::shared_ptr<Prepared> prepare(const catalog::Photo& photo,unsigned edge);
    void activate(std::shared_ptr<const Prepared> source);
    static Blob original(const Prepared& source,const Json& edit,int view);
    Rendered render(const Json& edit,int view,const Json& previewGrade,CFSoftProofMode proof,Image* pixels=nullptr,studio::Statistics* stats=nullptr);
    void exportTo(const catalog::Photo& photo,const Json& edit,const Path& destination);
    void exportLut(const Json& edit,const Path& destination,int size=33,bool p3=false,std::string title="Koma");
    Json agentExport(const catalog::Photo& photo,const Json& edit,const Path& destination,const Json& options);
    Json sample(const Json& request,const Json& edit);
    Json analyze(const Json& body,const studio::Statistics* reference,const std::function<bool()>& current,
                 const studio::Statistics* target=nullptr);
    Blob compose(const std::vector<Source>& photos,const Json& options,bool sheet,const Path& destination);
    Blob compare(const catalog::Photo& photo,const Json& edit,unsigned edge);
    const std::string& currentId() const { return photo_.id; }
private:
    GainMap gainMap_;
    CFEngineRef engine_=nullptr;
    std::string device_,negativeKey_,printKey_;
    catalog::Photo photo_;
    std::shared_ptr<const Prepared> current_;
    float baseEv_=0,oldEv_=0,legacyEv_=0,jpegStrength_=0;
    template<class T>
    Print<T> print(const catalog::Photo& photo,const Json& doc,unsigned edge,bool onlyDate,CFColorSpace space=CF_COLOR_SPACE_SRGB,GainMap* gain=nullptr);
    void invalidate();
    float metering(int version) const;
    void select(const edit::Film& film,float jpegStrength);
};
} // namespace koma::windows
