#pragma once
#include "WindowsRender.hpp"
#include <list>
#include <map>
#include <set>

namespace koma::windows {
using Task=std::function<void()>;
using Post=std::function<void(Task)>;
using Notify=std::function<void(const std::string&,const Json&)>;
using Reply=std::function<void(Blob)>;

// The UI thread owns the catalog and every WebView2 object. Workers receive
// value snapshots only. They can publish results through the host message pump.
class Session {
public:
    Session(HWND owner,Path home,Post post,Notify notify,bool testing);
    ~Session();
    void message(const Json& body);
    void mountExternal(const Path& path);
    void importPaths(std::vector<Path> files);
    void resource(const std::string& route,const Json& params,Reply reply);
    bool barrier(const Json& edits);
    bool busy() const { return importing_ || exporting_ || sidecars_; }
    void backup(const Path& path);
    void switchCatalog(const Path& path);
    void restoreCatalog(const Path& source);
    bool dailyBackup();
    uint64_t catalogSerial() const { return catalogGeneration_.current(); }
    void exportCurrent(const Path& path,const Json& edit);
    void composition(const Json& body,bool sheet,bool preview,const Path& testOutput={});
    const Path& home() const { return home_; }
    const Path& catalogPath() const { return catalogPath_; }
    catalog::Store& store() { return *store_; }
    const std::string& current() const { return active_; }
    void stop();
    void trimCaches();
    Json agentResult(const Json& request,Json reply);
private:
    HWND owner_;
    Path home_,catalogPath_;
    Post post_;
    Notify notify_;
    bool testing_=false,ready_=false,importing_=false,exporting_=false,sidecars_=false;
    std::atomic<bool> stopping_{false},cancelExport_{false};
    std::unique_ptr<catalog::Store> store_;
    Json preferences_=Json::object(),lastEdit_=Json::object();
    std::string active_,device_,initError_,startupWarning_;
    std::map<std::pair<std::string,std::string>,Json> rejected_;
    catalog::Filter filter_;
    CFSoftProofMode proof_=CF_SOFT_PROOF_NONE;
    tasks::RenderTasks tasks_;
    tasks::Generation compare_,catalogGeneration_,diptych_,reference_;
    uint64_t version_=0,originalVersion_=0;
    Blob original_,frame_,compareFrame_,pair_,referenceThumb_,switchFrame_;
    // Only the UI thread mutates the LRU lists. Workers retain immutable inputs.
    using Input=std::shared_ptr<const Prepared>;
    struct Decoded { std::string key; Input data; };
    struct Frame { std::string key,openKey; Rendered result; };
    std::list<Decoded> decoded_;
    std::list<Frame> frames_;
    Input input_;
    std::string sourceKey_,openKey_,originalKey_;
    Json originalEdit_;
    int originalView_=0;
    uint64_t lastSelect_=0,switchVersion_=0;
    bool loading_=false;
    void cacheInput(const std::string& key,Input data);
    void prefetch(const Json& ids,uint64_t serial);
    void bindOriginal(const Json& doc,int view);
    void clearPhoto();
    std::map<std::string,Blob> thumbs_;
    std::map<std::string,std::vector<Reply>> awaiting_;
    std::unique_ptr<Renderer> renderer_;
    tasks::SerialQueue compute_,decode_;
    void failure(std::exception_ptr error);
    void report(const std::string& message);
    void announced();
    void query(std::string openId={});
    void select(const std::string& id,Json fallback={},unsigned edge=1440,int hdRequest=0,uint64_t selection=0,Json neighbors={});
    void draw(const Json& body,bool compare=false);
    void save(const Json& payload);
    void retry();
    void status(const Json& payload={});
    void flushPreferences();
    void updateVariants(const std::string& photo,const std::string& activated={},const std::string& deleted={});
    void writeSidecars(const Json& body);
    void batch(const Json& body,bool copies);
    void libraryCommand(const std::string& action,const Json& body);
    void analysis(const Json& body);
    void selection(const Json& body);
    void finishResource(const std::string& key,Blob data);
    Renderer& renderer();
};
} // namespace koma::windows
