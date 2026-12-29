#include "WindowsSession.hpp"
#include "koma_xmp.hpp"
#include <algorithm>
#include <cstdio>
#include <chrono>

namespace koma::windows {
using namespace studio;
namespace {
std::string reason(std::exception_ptr e) {
    try { if (e) std::rethrow_exception(e); }
    catch (const std::exception& error) { return error.what(); }
    catch (...) {}
    return "操作未完成";
}
catalog::Ids photoIds(const Json& body) {
    catalog::Ids ids;
    for (const auto& value:field(body,"photoIds")) {
        if (value.is_string() && !value.get_ref<const std::string&>().empty()) ids.push_back(value.get<std::string>());
    }
    if (ids.empty() && !text(body,"photoId").empty()) ids.push_back(text(body,"photoId"));
    if (ids.empty()) throw std::invalid_argument("请先选择照片");
    return ids;
}
bool availableCatalog(const Path& file) {
    std::error_code ec;
    return file.is_absolute() && fs::is_regular_file(file,ec);
}
bool available(const std::string& path) {
    auto file=fs::u8path(path);
    std::error_code ec;
    return file.is_absolute() && supported(file) && fs::is_regular_file(file,ec);
}
void checkStore(const catalog::Store& store,bool ok) {
    if (!ok) throw std::runtime_error(store.error().empty()?"图库操作失败":store.error());
}
Json loadEdit(const catalog::Photo& p,const Json& fallback) {
    if (p.editJson.empty() || p.editJson=="{}") return fallback;
    auto data=parse(p.editJson);
    film(data);
    return data;
}
enum class Pressure { Normal, Warning, Critical };
Pressure pressure() {
    MEMORYSTATUSEX mem{};
    mem.dwLength=sizeof(mem);
    if (!GlobalMemoryStatusEx(&mem)) return Pressure::Warning;
    if (mem.dwMemoryLoad>=95 || mem.ullAvailPhys<(512ull<<20)) return Pressure::Critical;
    if (mem.dwMemoryLoad>=85 || mem.ullAvailPhys<(1536ull<<20)) return Pressure::Warning;
    return Pressure::Normal;
}
std::string inputKey(const catalog::Photo& photo,unsigned edge) {
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExW(wide(photo.path).c_str(),GetFileExInfoStandard,&attr)) return {};
    const auto& t=attr.ftLastWriteTime;
    return Json::array({photo.id,photo.path,edge,attr.nFileSizeHigh,attr.nFileSizeLow,
                        t.dwHighDateTime,t.dwLowDateTime}).dump();
}
std::string frameKey(const std::string& input,CFSoftProofMode proof,const Json& doc) {
    if (input.empty()) return {};
    return input+"|"+std::to_string(int(proof))+"|"+doc.dump();
}
Bytes bytes(const std::string& value) { return Bytes(value.begin(),value.end()); }
} // namespace

Session::Session(HWND owner,Path home,Post post,Notify notify,bool testing)
    : owner_(owner),home_(std::move(home)),post_(std::move(post)),notify_(std::move(notify)),testing_(testing),
      compute_([this](auto e){failure(e);}),decode_([this](auto e){failure(e);}) {
    fs::create_directories(home_);
    const auto prefs=home_/L"preferences.json";
    if (!testing && fs::exists(prefs)) {
        try {
            const auto data=readFile(prefs);
            preferences_=parse(std::string(data.begin(),data.end()));
        } catch (...) {
            const auto saved=home_/(L"preferences-unreadable-"+wide(catalog::Store::newId())+L".json");
            if (!fs::copy_file(prefs,saved)) throw;
            startupWarning_="设置文件无法读取，已保留备份并打开主图库。";
        }
    }
    const auto saved=text(preferences_,"catalog");
    auto file=!saved.empty() && availableCatalog(fs::u8path(saved))?fs::u8path(saved):(home_/L"Library.sqlite");
    if (!saved.empty() && file!=fs::u8path(saved)) startupWarning_="上次的图库离线，已打开主图库。请连接磁盘后切换。";
    try { switchCatalog(file); }
    catch (...) {
        if (file==home_/L"Library.sqlite") throw;
        startupWarning_="上次的图库无法读取，已保留原文件并打开主图库。";
        switchCatalog(home_/L"Library.sqlite");
    }
    compute_.push([this] {
        std::string name,error;
        try {
            renderer_=std::make_unique<Renderer>();
            name=renderer_->device();
        } catch (...) { error=reason(std::current_exception()); }
        post_([this,name,error]{
            device_=name;
            initError_=error;
            if (ready_) {
                if (!error.empty()) report(error);
                else notify_("onDeviceReady",{{"gpu",device_},{"backend","OpenCL"}});
            }
        });
    });
}
Session::~Session() { stop(); }
void Session::stop() {
    if (stopping_.exchange(true)) return;
    tasks_.loadPhoto(); catalogGeneration_.cancel(); compare_.cancel(); diptych_.cancel();
    compute_.close();
    decode_.close();
    for (auto& item:awaiting_) for (auto& reply:item.second) reply(nullptr);
    awaiting_.clear();
}
Renderer& Session::renderer() {
    if (!renderer_) throw std::runtime_error("显卡尚未就绪，请检查 OpenCL 驱动");
    return *renderer_;
}
void Session::failure(std::exception_ptr error) {
    if (!stopping_) post_([this,why=reason(error)]{report(why);});
}
void Session::report(const std::string& message) { notify_("onError",message); }
void Session::flushPreferences() { replacePreference(home_/L"preferences.json",bytes(preferences_.dump())); }

void Session::switchCatalog(const Path& file) {
    if (busy()) throw std::runtime_error("请等待当前导入或导出完成");
    if (file==catalogPath_ && store_) return;
    if (store_ && !barrier(Json::array())) throw std::runtime_error("请先重试未完成的保存");
    auto next=std::make_unique<catalog::Store>();
    if (store_ && !dailyBackup()) throw std::runtime_error("当前图库自动备份失败，请检查磁盘空间和目录权限");
    if (!next->open(file.u8string())) throw std::runtime_error(next->error());
    if (ready_ && !testing_) {
        Json prefs=preferences_;
        prefs["catalog"]=file.u8string();
        replacePreference(home_/L"preferences.json",bytes(prefs.dump()));
        preferences_=std::move(prefs);
    }
    tasks_.loadPhoto(); catalogGeneration_.cancel(); compare_.cancel(); diptych_.cancel();
    thumbs_.clear();
    clearPhoto(); pair_.reset(); referenceThumb_.reset();
    filter_={};
    store_=std::move(next);
    catalogPath_=file;
    if (ready_) {
        notify_("onLibraryReset",Json::object());
        announced();
    }
}
bool Session::dailyBackup() {
    if (!store_) return true;
    SYSTEMTIME local{}; GetLocalTime(&local);
    char stamp[16]{};
    std::snprintf(stamp,sizeof(stamp),"%04u-%02u-%02u",unsigned(local.wYear),unsigned(local.wMonth),unsigned(local.wDay));
    auto dir=home_/L"Backups"/wide(store().id());
    return store().backupDaily(dir.u8string(),stamp);
}

void Session::restoreCatalog(const Path& source) {
    if (busy() || !barrier(Json::array())) throw std::runtime_error("请先完成当前任务和保存");
    const auto folder=home_/L"Catalogs";
    fs::create_directories(folder);
    auto stem=source.stem().wstring();
    auto file=folder/(stem.substr(0,60)+L"-"+wide(catalog::Store::newId().substr(0,8))+L".sqlite");
    catalog::Store::restoreCopy(source.u8string(),file.u8string(),[](const auto& json){
        auto doc=parse(json);
        film(doc);
        grade(field(doc,"grading"));
        corrections(field(doc,"corrections"));
    });
    switchCatalog(file);
    notify_("onToast",{{"message","已恢复为独立图库，原图库和照片已保留"}});
}

void Session::backup(const Path& path) {
    if (!barrier(Json::array())) throw std::runtime_error("请先完成保存");
    checkStore(store(),store().backupTo(path.u8string()));
    notify_("onToast",{{"message","图库备份已保存，原片仍保留在原位置"}});
}
void Session::announced() {
    const auto manifest=readFile(installPath()/L"recipes"/L"v1"/L"manifest.json");
    auto prefs=[&](const char* key){return field(preferences_,key).is_array()?preferences_.at(key):Json::array();};
    notify_("onEngineReady",{{"gpu",device_.empty()?"OpenCL":device_},{"backend","OpenCL"},{"metalCanvas",false},{"displaySpace","sRGB"},{"burstMethod","visual"},{"catalogSerial",catalogSerial()},
            {"catalogTitle",catalogPath_==home_/L"Library.sqlite"?"主图库":catalogPath_.stem().u8string()},
            {"manifest",Json::parse(manifest)},{"lang",text(preferences_,"lang","zh")},
            {"gradePresets",prefs("gradePresets")},{"mountPresets",prefs("mountPresets")}});
    if (!startupWarning_.empty()) { report(startupWarning_); startupWarning_.clear(); }
    if (store().recovered()) notify_("onSaveStatus",{{"state","recovered"},{"durable",true}});
    if (store().pending()) status();
    if (!initError_.empty()) report(initError_);
    query();
}
void Session::query(std::string openId) {
    catalog::Library library;
    checkStore(store(),store().query(filter_,library));
    auto result=snapshot(library,available,filter_.scope=="missing");
    if (!openId.empty()) result["openingPhotoId"]=openId;
    notify_("onLibraryData",result);
}
void Session::importPaths(std::vector<Path> files) {
    if (files.empty()) return;
    if (importing_) throw std::runtime_error("正在导入照片");
    importing_=true;
    notify_("onImportProgress",{{"state","scanning"}});
    decode_.push([this,files=std::move(files)] {
        std::vector<catalog::Photo> photos;
        size_t skipped=0;
        std::string error;
        try {
            Apartment com;
            std::set<Path> seen;
            auto add=[&](const Path& path) {
                if (!supported(path) || !seen.insert(path).second) return;
                try { photos.push_back(inspect(path)); }
                catch (...) { ++skipped; }
            };
            for (const auto& path:files) {
                if (stopping_) return;
                std::error_code ec;
                if (!fs::is_directory(path,ec)) { add(path); continue; }
                for (fs::recursive_directory_iterator it(path,fs::directory_options::skip_permission_denied,ec),end;
                     it!=end && !ec; it.increment(ec)) {
                    if (stopping_) return;
                    if (it->is_regular_file(ec)) add(it->path());
                }
                if (ec) ++skipped;
            }
        } catch (...) { error=reason(std::current_exception()); }
        post_([this,photos=std::move(photos),skipped,error] {
            importing_=false;
            if (!error.empty()) { report(error); return; }
            catalog::Ids ids;
            if (!photos.empty()) checkStore(store(),store().importPhotos(photos,catalog::Store::newId(),ids));
            auto id=ids.empty()?std::string{}:ids.front();
            notify_("onImportProgress",{{"state","done"},{"importedCount",ids.size()},{"firstPhotoId",id},{"skipped",skipped}});
            if (!id.empty()) {
                filter_={};
                query(id);
                select(id,defaultEdit(number(preferences_,"direct")!=0));
            }
            if (skipped) report("已跳过 "+std::to_string(skipped)+" 个无法读取的文件");
        });
    });
}
void Session::clearPhoto() {
    decoded_.clear(); frames_.clear();
    active_.clear(); input_.reset(); loading_=false;
    original_.reset(); originalVersion_=++version_;
    frame_.reset(); compareFrame_.reset(); switchFrame_.reset();
    compute_.push([this]{if (renderer_) renderer_->activate(nullptr);});
}

void Session::trimCaches() {
    auto level=pressure();
    if (level==Pressure::Critical) {
        decoded_.clear(); frames_.clear(); thumbs_.clear(); switchFrame_.reset();
        return;
    }
    bool warn=level==Pressure::Warning;
    size_t bytes=0,count=0;
    for (auto it=decoded_.begin();it!=decoded_.end();++it) {
        bytes+=it->data->source.pixels.capacity()*sizeof(float);
        if (++count>(warn?2u:6u) || bytes>((warn?64u:192u)<<20)) {
            decoded_.erase(it,decoded_.end());
            break;
        }
    }
    bytes=count=0;
    for (auto it=frames_.begin();it!=frames_.end();++it) {
        bytes+=it->result.image->capacity()+it->key.size()+it->openKey.size();
        if (++count>(warn?12u:32u) || bytes>((warn?8u:48u)<<20)) {
            frames_.erase(it,frames_.end());
            break;
        }
    }
    if (warn) while (thumbs_.size()>96) thumbs_.erase(thumbs_.begin());
}

void Session::cacheInput(const std::string& key,Input data) {
    if (key.empty()) return;
    decoded_.remove_if([&](const auto& item){return item.key==key;});
    decoded_.push_front({key,std::move(data)});
    trimCaches();
}

void Session::prefetch(const Json& ids,uint64_t serial) {
    if (!ids.is_array() || pressure()!=Pressure::Normal) return;
    std::vector<std::pair<catalog::Photo,std::string>> work;
    for (const auto& value:ids) {
        if (!value.is_string() || value==active_) continue;
        auto p=store().photo(value.get<std::string>());
        if (!p || !available(p->path)) continue;
        auto key=inputKey(*p,1440);
        if (key.empty() || std::any_of(decoded_.begin(),decoded_.end(),[&](const auto& item){return item.key==key;})) continue;
        work.emplace_back(*p,key);
        if (work.size()==2) break;
    }
    if (work.empty()) return;
    decode_.push([this,work=std::move(work),serial]{
        for (const auto& [photo,key]:work) {
            if (!tasks_.load.accepts(serial) || pressure()!=Pressure::Normal) break;
            try {
                Apartment com;
                auto data=Renderer::prepare(photo,1440);
                post_([this,serial,k=key,data]{
                    if (tasks_.load.accepts(serial) && pressure()==Pressure::Normal) cacheInput(k,data);
                });
            } catch (...) {} // A speculative read must never fail the active photo.
        }
    },&tasks_.load);
}

void Session::bindOriginal(const Json& doc,int view) {
    auto key=std::to_string(film(doc).version())+"|"+(view==64?"uncropped":field(doc,"corrections").dump());
    if (key==originalKey_) return;
    originalKey_=std::move(key);
    originalEdit_=doc;
    originalView_=view;
    original_.reset();
    originalVersion_=++version_;
}

void Session::select(const std::string& id,Json fallback,unsigned edge,int hd,uint64_t selection,Json neighbors) {
    if (hd && (loading_ || active_!=id)) return;
    auto serial=tasks_.loadPhoto();
    compare_.cancel();
    loading_=!hd;
    switchFrame_.reset();
    auto failed=[this,id,serial,hd,selection](std::string why){
        if (!tasks_.load.accepts(serial)) return;
        loading_=false;
        if (hd) notify_("onPreviewHDReady",{{"photoId",id},{"requestId",hd},{"ready",false}});
        else notify_("onLoadFailed",{{"id",id},{"selection",selection},{"message",why}});
    };
    try {
        auto entry=store().photo(id);
        if (!entry || !available(entry->path)) {failed("找不到原片，请重新关联");return;}
        if (!fallback.is_object() || fallback.empty()) fallback=defaultEdit(number(preferences_,"direct")!=0);
        trimCaches();
        auto key=inputKey(*entry,edge);
        Input hit;
        for (auto it=decoded_.begin();it!=decoded_.end();++it) if (it->key==key) {
            hit=it->data;
            decoded_.splice(decoded_.begin(),decoded_,it);
            break;
        }
        if (selection && !key.empty()) {
            auto pending=store().pendingJson(id);
            if (!pending.empty()) entry->editJson=std::move(pending);
            const auto open=frameKey(key,proof_,loadEdit(*entry,fallback));
            for (const auto& frame:frames_) if (frame.openKey==open || frame.key==open) {
                switchFrame_=frame.result.image;
                switchVersion_=serial;
                notify_("onSwitchPreview",{{"photoId",id},{"selection",selection},{"version",serial}});
                break;
            }
        }
        const auto now=GetTickCount64();
        const auto due=selection && lastSelect_ && now-lastSelect_<240?now+100:now;
        if (!hd) lastSelect_=now;
        compute_.push([this,photo=*entry,fallback=std::move(fallback),serial,edge,hd,failed,selection,
                       neighbors=std::move(neighbors),key,hit,due] {
            while (GetTickCount64()<due && tasks_.load.accepts(serial))
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if (!tasks_.load.accepts(serial)) return;
            try {
                Apartment com;
                (void)renderer();
                Input data=hit?hit:Renderer::prepare(photo,edge);
                if (!tasks_.load.accepts(serial)) return;
                post_([this,id=photo.id,fallback,serial,hd,failed,data,selection,neighbors,key,edge,cached=bool(hit)] {
                    if (!tasks_.load.accepts(serial)) return;
                    try {
                        auto current=store().photo(id);
                        if (!current || current->path!=data->photo.path || inputKey(*current,edge)!=key) {
                            failed("照片已更改，请重新选择"); return;
                        }
                        auto pending=store().pendingJson(id);
                        if (!pending.empty()) current->editJson=std::move(pending);
                        auto edit=hd?lastEdit_:loadEdit(*current,fallback);
                        grade(field(edit,"grading"));
                        corrections(field(edit,"corrections"));
                        auto copies=variants(store().variants(id));
                        auto info=data->info;
                        info["rating"]=current->rating;
                        info["favorite"]=current->favorite;
                        if (cached) info["decodeMs"]=0;
                        if (!hd && !cached) cacheInput(key,data);
                        sourceKey_=key;
                        input_=data;
                        originalKey_.clear();
                        bindOriginal(edit,0);
                        openKey_=frameKey(key,proof_,edit);
                        compute_.push([this,data]{renderer().activate(data);});
                        loading_=false;
                        if (hd) {
                            notify_("onPreviewHDReady",{{"photoId",id},{"requestId",hd},{"ready",true},{"originalVersion",originalVersion_}});
                        } else {
                            active_=id;
                            lastEdit_=edit;
                            frame_.reset(); compareFrame_.reset();
                            info.update({{"version",originalVersion_},{"selection",selection},{"effectiveEdit",edit},
                                         {"variants",std::move(copies)},{"activeVariantId",store().activeCopy(id)}});
                            notify_("onPhotoLoaded",info);
                            prefetch(neighbors,serial);
                        }
                    } catch (...) { failed(reason(std::current_exception())); }
                });
            } catch (...) { post_([failed,why=reason(std::current_exception())]{failed(why);}); }
        },&tasks_.load);
    } catch (...) {failed(reason(std::current_exception()));}
}
void Session::draw(const Json& body,bool compare) {
    if (loading_ || active_.empty() || text(body,"photoId",active_)!=active_) return;
    auto edit=field(body,"edit");
    if (!edit.is_object()) edit=lastEdit_;
    if (!compare) lastEdit_=edit;
    auto load=tasks_.load.current();
    auto& generation=compare?compare_:tasks_.frame;
    auto ticket=generation.issue();
    int view=std::clamp(int(std::clamp(number(body,"gradeView"),0.,64.)),0,64);
    if (text(body,"action")=="framing" && number(body,"editing")) view=64;
    auto id=active_,variant=text(body,"variantId"),label=text(body,"label");
    // Only a normal final frame may be reused. The saved edit may omit
    // defaults filled by the web UI, so keep its key for provisional display
    // only. A final cache hit always requires the full serialized document.
    const bool cacheable=!compare && !view && field(body,"previewGrade").is_null();
    auto key=cacheable?frameKey(sourceKey_,proof_,edit):std::string{};
    std::string open;
    if (!compare) {
        if (text(body,"action")=="develop") open=std::move(openKey_);
        openKey_.clear();
    }
    auto publish=[this,&generation,id,load,ticket,compare,variant,label,key,open,edit,view](Rendered result) {
        if (id!=active_ || !tasks_.load.accepts(load) || !generation.accepts(ticket)) return;
        if (compare) {
            compareFrame_=result.image;
            notify_("onVariantCompareReady",{{"photoId",id},{"variantId",variant},{"label",label},
                    {"active",true},{"version",++version_}});
            return;
        }
        bindOriginal(edit,view);
        if (!key.empty() && text(result.info,"stage")!="cached") {
            frames_.remove_if([&](const auto& f){return f.key==key;});
            frames_.push_front({key,open,result});
            trimCaches();
        }
        frame_=std::move(result.image);
        result.info["version"]=++version_;
        result.info["originalVersion"]=originalVersion_;
        notify_("onFrameRendered",result.info);
    };
    if (!key.empty()) for (auto it=frames_.begin();it!=frames_.end();++it) if (it->key==key) {
        frames_.splice(frames_.begin(),frames_,it);
        auto result=frames_.front().result;
        result.info.update({{"stage","cached"},{"developMs",0},{"darkroomMs",0},{"gradingMs",0}});
        publish(std::move(result));
        return;
    }
    compute_.push([this,&generation,id,load,ticket,view,publish=std::move(publish),
                   edit=std::move(edit),alt=field(body,"previewGrade"),proof=proof_] {
        if (!tasks_.load.accepts(load) || !generation.accepts(ticket) || renderer().currentId()!=id) return;
        try {
            Apartment com;
            auto result=renderer().render(edit,view,alt,proof);
            if (!generation.accepts(ticket)) return;
            post_([publish,result=std::move(result)]() mutable {publish(std::move(result));});
        } catch (...) {
            post_([this,&generation,load,ticket,why=reason(std::current_exception())] {
                if (tasks_.load.accepts(load) && generation.accepts(ticket)) report(why);
            });
        }
    },&generation);
}

void Session::status(const Json& payload) {
    bool failed=store().pending() || !rejected_.empty();
    notify_("onSaveStatus",{{"photoId",text(payload,"photoId")},{"request",text(payload,"request")},
        {"state",failed?"failed":"saved"},{"durable",store().durable() && rejected_.empty()}});
}
void Session::save(const Json& payload) {
    auto id=text(payload,"photoId"),variant=text(payload,"variantId");
    const auto key=std::make_pair(id,variant);
    try {
        auto& doc=field(payload,"edit");
        film(doc);
        corrections(field(doc,"corrections"));
        grade(field(doc,"grading"));
        auto result=store().submit({id,variant,doc.dump(),text(payload,"request")});
        if (result==catalog::Save::rejected) rejected_[key]=payload;
        else rejected_.erase(key);
        if (id==active_ && result!=catalog::Save::rejected) lastEdit_=doc;
    } catch (...) { rejected_[key]=payload; }
    status(payload);
}
void Session::retry() {
    store().retry();
    auto retry=rejected_;
    for (const auto& pair:retry) save(pair.second);
    status();
}
bool Session::barrier(const Json& requests) {
    if (!requests.is_array()) return false;
    for (const auto& item:requests) {
        if (!item.is_object() || text(item,"request").empty() || text(item,"photoId").empty()) return false;
        save(item);
    }
    if (!rejected_.empty() || store().pending()) retry();
    return rejected_.empty() && !store().pending();
}
void Session::updateVariants(const std::string& id,const std::string& activated,const std::string& deleted) {
    notify_("onVariantsUpdated",{{"photoId",id},{"activeVariantId",activated},{"deletedId",deleted},
                                 {"variants",variants(store().variants(id))}});
}
void Session::writeSidecars(const Json& body) {
    if (busy() || !barrier(Json::array())) throw std::runtime_error("请先完成当前任务和保存");
    const auto ids=photoIds(body);
    struct Item { std::string path; catalog::xmp::Data data; };
    std::map<std::wstring,Item> records;
    for (const auto& id:ids) {
        auto p=store().photo(id);
        if (!p || !available(p->path)) continue;
        auto key=fs::u8path(p->path).replace_extension(L".xmp").wstring();
        CharLowerBuffW(key.data(),DWORD(key.size()));
        auto [it,added]=records.emplace(key,Item{p->path,{}});
        if (!added) { it->second.path.clear(); continue; } // RAW + JPEG with the same stem
        auto edit=p->editJson.empty()?Json::object():parse(p->editJson);
        auto& data=it->second.data;
        data.rating=p->rating;
        data.colorTag=p->colorTag;
        data.favorite=p->favorite?1:0;
        data.recipe=text(edit,"recipeId");
        data.film=text(edit,"filmCode");
        data.version=int(number(edit,"renderVersion",CF_RENDER_VERSION));
    }
    if (!testing_) {
        auto prompt=L"为所选的 "+std::to_wstring(ids.size())+
            L" 张照片写入 XMP 文件？已有的 XMP 将先备份到同目录的 .koma-xmp-backups。原片保持不变。";
        if (MessageBoxW(owner_,prompt.c_str(),L"Koma",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return;
    }
    sidecars_=true;
    decode_.push([this,records=std::move(records),total=ids.size()] {
        size_t count=0;
        for (auto& row:records) {
            auto& item=row.second;
            if (!item.path.empty() && catalog::xmp::write(item.path,item.data)) ++count;
        }
        post_([this,count,total] {
            sidecars_=false;
            notify_("onToast",{{"message","已写入 "+std::to_string(count)+" 个 XMP 文件，跳过 "+
                    std::to_string(total-count)+" 个"},{"xmpWritten",count},{"xmpSkipped",total-count}});
        });
    });
}

void Session::exportCurrent(const Path& output,const Json& edit) {
    if (loading_ || text(edit,"photoId",active_)!=active_) throw std::runtime_error("照片已切换，请重新导出");
    if (output.empty()) { notify_("onExportState",{{"state","idle"}}); return; }
    if (exporting_) throw std::runtime_error("导出任务尚未完成");
    auto photo=store().photo(active_);
    if (!photo) throw std::runtime_error("请先选择照片");
    exporting_=true;
    notify_("onExportState",{{"state","working"}});
    compute_.push([this,photo=*photo,edit,output] {
        std::string error;
        try {
            Apartment com;
            if (extension(output)=="cube") renderer().exportLut(edit,output);
            else renderer().exportTo(photo,edit,output);
        } catch (...) { error=reason(std::current_exception()); }
        post_([this,error,output] {
            exporting_=false;
            notify_("onExportState",{{"state",error.empty()?"done":"error"},
                    {"fileName",output.filename().u8string()},{"error",error}});
        });
    });
}

void Session::composition(const Json& body,bool sheet,bool preview,const Path& testOutput) {
    if (!preview && exporting_) throw std::runtime_error("导出任务尚未完成");
    auto ticket=diptych_.issue();
    auto finish=[this,preview,ticket](const Path& output,Blob result,const std::string& error) {
        if (preview) {
            if (!diptych_.accepts(ticket)) return;
            pair_=std::move(result);
            notify_("onDiptychPreview",{{"ok",bool(pair_)},{"message",error},
                    {"dataUrl",pair_?"https://koma.local/__pair?v="+std::to_string(++version_):""}});
        } else {
            exporting_=false;
            notify_("onExportState",{{"state",error.empty()?"done":"error"},
                                     {"fileName",output.filename().u8string()},{"error",error}});
        }
    };
    try {
        if (!barrier(Json::array())) throw std::runtime_error("请先重试未完成的保存");
        catalog::Ids ids=sheet?photoIds(body):catalog::Ids{text(body,"leftPhotoId"),text(body,"rightPhotoId")};
        if (ids.size()>48) throw std::runtime_error("请一次选择不超过 48 张照片");
        std::vector<Source> items;
        for (const auto& id:ids) {
            auto photo=store().photo(id);
            if (!photo || !available(photo->path)) throw std::runtime_error("请重新关联离线原片");
            items.push_back({*photo,loadEdit(*photo,defaultEdit())});
        }
        Path output;
        if (!preview) {
            output=testing_?testOutput:chooseDestination(owner_,sheet?L"Koma_ContactSheet.jpg":L"Koma_Diptych.jpg");
            if (output.empty()) return;
            exporting_=true;
            notify_("onExportState",{{"state","working"}});
        }
        compute_.push([this,items=std::move(items),body,sheet,preview,ticket,output,finish] {
            if (preview && !diptych_.accepts(ticket)) return;
            Blob result;
            std::string error;
            try {
                Apartment com;
                result=renderer().compose(items,body,sheet,output);
            } catch (...) { error=reason(std::current_exception()); }
            post_([finish,output,result,error]{finish(output,result,error);});
        },preview?&diptych_:nullptr);
    } catch (...) { finish({},nullptr,reason(std::current_exception())); }
}

void Session::batch(const Json& body,bool copies) {
    if (exporting_ || testing_) return;
    if (!barrier(Json::array())) throw std::runtime_error("请先重试未完成的保存");
    struct Item { catalog::Photo photo; Json edit; Path name; };
    std::vector<Item> work;
    const auto& fallback=field(body,"fallbackParams");
    for (const auto& id:photoIds(body)) {
        auto photo=store().photo(id);
        if (!photo) continue;
        auto stem=fs::u8path(photo->filename).stem().wstring();
        if (copies) {
            int i=0;
            for (auto& v:store().variants(id)) work.push_back({*photo,parse(v.json),stem+L"-"+std::to_wstring(++i)+L".jpg"});
        } else work.push_back({*photo,loadEdit(*photo,fallback.is_object()?fallback:defaultEdit()),stem+L"-Koma.jpg"});
    }
    if (work.empty()) return;
    auto folders=choosePhotos(owner_,true,true);
    if (folders.empty()) return;
    exporting_=true;
    cancelExport_=false;
    compute_.push([this,work=std::move(work),dir=folders[0]] {
        size_t done=0,failed=0,numbered=0;
        for (const auto& item:work) {
            if (cancelExport_) break;
            try {
                Apartment com;
                auto file=uniqueDestination(dir,item.name);
                if (file.filename()!=item.name) ++numbered;
                renderer().exportTo(item.photo,item.edit,file);
                ++done;
            } catch (...) { ++failed; }
            post_([this,done,total=work.size(),name=item.photo.filename]{
                notify_("onBatchExportProgress",{{"state","working"},{"done",done},{"total",total},{"fileName",name}});
            });
        }
        post_([this,done,failed,numbered,total=work.size()]{
            exporting_=false;
            notify_("onBatchExportProgress",{{"state",cancelExport_?"cancelled":"done"},{"done",done},
                    {"total",total},{"failed",failed},{"numbered",numbered},{"remaining",total-done-failed}});
        });
    });
}

void Session::libraryCommand(const std::string& action,const Json& body) {
    auto id=text(body,"photoId"),variant=text(body,"variantId");
    if (action=="queryLibrary") { filter_=filter(field(body,"filter")); query(); return; }
    if (action=="selectPhoto") { select(id,field(body,"fallbackEdit"),1440,0,
            uint64_t(std::clamp(number(body,"selection"),0.,9007199254740991.)),field(body,"prefetchIds")); return; }
    if (action=="upgradePreviewHD") {
        if (!loading_ && id==active_) select(id,lastEdit_,2560,int(number(body,"requestId")));
        return;
    }
    if (action=="createVariant") {
        auto copy=catalog::Store::newId();
        const auto& edited=field(body,"edit");
        film(edited);
        checkStore(store(),store().createCopy({id,copy,edited.dump(),{}},text(body,"name","副本"),
                text(body,"primaryName","主方案"),field(body,"currentEdit").is_object()?body.at("currentEdit").dump():""));
        updateVariants(id,copy);
        query();
        return;
    }
    if (action=="renameVariant" || action=="deleteVariant") {
        bool remove=action=="deleteVariant";
        checkStore(store(),remove?store().deleteCopy(id,variant):store().renameCopy(id,variant,text(body,"name")));
        updateVariants(id,"",remove?variant:"");
        return;
    }
    if (action=="createAlbum") {
        if (store().createAlbum(text(body,"name")).empty()) throw std::runtime_error("新建相册失败");
    } else if (action=="deleteAlbum") {
        checkStore(store(),store().deleteAlbum(text(body,"albumId")));
        filter_={};
    } else if (action=="addToAlbum" || action=="removeFromAlbum") {
        checkStore(store(),store().membership(photoIds(body),text(body,"albumId"),action=="addToAlbum"));
    } else if (action=="updateMeta") {
        catalog::Metadata patch;
        if (body.contains("favorite")) patch.favorite=number(body,"favorite")!=0;
        if (body.contains("rating")) patch.rating=int(std::clamp(number(body,"rating"),0.,5.));
        if (body.contains("colorTag")) patch.colorTag=int(std::clamp(number(body,"colorTag"),0.,7.));
        checkStore(store(),store().updateMeta(photoIds(body),patch));
    } else if (action=="removeFromLibrary") {
        if (!barrier(Json::array())) throw std::runtime_error("请先完成保存");
        auto ids=photoIds(body);
        if (testing_ || MessageBoxW(owner_,L"从图库移除所选照片及其编辑记录？磁盘上的原片会保留。",
                   L"Koma",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return;
        checkStore(store(),store().removePhotos(ids));
        if (std::find(ids.begin(),ids.end(),active_)!=ids.end()) {
            tasks_.loadPhoto(); clearPhoto();
            notify_("onLibraryReset",Json::object());
        }
    } else if (action=="relinkPhoto") {
        auto photo=store().photo(id);
        if (!photo || testing_) return;
        auto files=choosePhotos(owner_,true);
        if (files.empty()) return;
        auto replacement=inspect(files.front());
        if (photo->ext!=replacement.ext) throw std::runtime_error("请选择相同格式的原片");
        checkStore(store(),store().relink(*photo,replacement));
        thumbs_.erase(id);
        if (active_==id) select(id);
    } else if (action=="pasteEdit" || action=="pasteMount") {
        if (!barrier(Json::array())) throw std::runtime_error("请先完成保存");
        std::vector<catalog::Change> changes;
        for (const auto& target:photoIds(body)) {
            auto photo=store().photo(target);
            if (!photo) throw std::runtime_error("所选照片已不在图库中");
            auto edited=loadEdit(*photo,defaultEdit());
            if (action=="pasteMount") {
                edited["mount"]=field(body,"mount");
                edited["filmBorder"]=text(edited["mount"],"style")=="film"?1:0;
            } else {
                const auto& incoming=field(body,"edit");
                if (!incoming.is_object()) throw std::runtime_error("无效的编辑数据");
                for (const auto& [key,v]:incoming.items())
                    if (key!="corrections" && key!="rawGray" && key!="dateText") edited[key]=v;
            }
            film(edited);
            grade(field(edited,"grading"));
            changes.push_back({target,{},edited.dump(),{}});
        }
        checkStore(store(),store().batch(changes));
        if (std::any_of(changes.begin(),changes.end(),[&](const auto& item){return item.photo==active_;})) select(active_);
    } else {
        report("当前 Windows 版本尚未支持此操作");
        return;
    }
    query();
}

void Session::message(const Json& body) {
    if (!body.is_object() || number(body,"protocol")!=1) return;
    auto action=text(body,"action");
    if (action=="ready") { if (!ready_) { ready_=true; announced(); } return; }
    if (!ready_) return;
    if (action=="saveEdit") save(body);
    else if (action=="retrySaves") retry();
    else if (action=="writeXmpSidecars") writeSidecars(body);
    else if (action=="importFiles" || action=="importFolder") {
        if (!testing_) importPaths(choosePhotos(owner_,false,action=="importFolder"));
    } else if (action=="develop" || action=="grading" || action=="framing" || action=="darkroom") draw(body);
    else if (action=="compareVariant") draw(body,true);
    else if (action=="clearVariantCompare") { compare_.cancel(); compareFrame_.reset(); }
    else if (action=="setSoftProof") { proof_=edit::softProof(text(body,"mode")); draw(body); }
    else if (action=="setImportSource" || action=="setLanguage" || action=="saveMountPresets" || action=="saveGradePresets") {
        if (action=="setLanguage") preferences_["lang"]=text(body,"lang")=="en"?"en":"zh";
        else if (action=="setImportSource") preferences_["direct"]=number(body,"filmDisabled")!=0;
        else {
            const auto& items=field(body,"presets");
            if (!items.is_array() || items.size()>100) throw std::runtime_error("预设数据无效");
            preferences_[action=="saveGradePresets"?"gradePresets":"mountPresets"]=items;
        }
        flushPreferences();
        if (action=="saveGradePresets") notify_("onGradePresets",{{"list",field(body,"presets")}});
    } else if (action=="selectRegion") {
        selection(body);
    } else if (action=="cancelSelection") {
        tasks_.selection.cancel();
    } else if (action=="autoGradeDesktop" || action=="pickReferencePhoto" ||
               action=="analyzeReferencePhoto" || action=="clusterBurstPhotos") {
        analysis(body);
    } else if (action=="gradeSample") {
        const auto ticket=tasks_.load.current();
        compute_.push([this,body,edit=lastEdit_,ticket] {
            if (!tasks_.load.accepts(ticket) || renderer().currentId()!=text(body,"photoId")) return;
            auto sample=renderer().sample(body,edit);
            sample["photoId"]=text(body,"photoId"); sample["token"]=field(body,"token");
            post_([this,sample,ticket] {
                if (tasks_.load.accepts(ticket) && active_==text(sample,"photoId")) notify_("onGradeSample",sample);
            });
        });
    } else if (action=="exportFile" || action=="exportCubeLut") {
        if (testing_) return;
        try {
            if (loading_ || text(body,"photoId",active_)!=active_) throw std::runtime_error("请等待照片载入完成");
            auto photo=store().photo(active_);
            if (!photo || !barrier(Json::array())) throw std::runtime_error("请先完成保存");
            bool lut=action=="exportCubeLut";
            auto name=fs::u8path(photo->filename).stem().wstring()+(lut?L"-Koma.cube":L"-Koma.jpg");
            auto output=chooseDestination(owner_,name,!lut);
            if (active_!=photo->id) throw std::runtime_error("照片已切换，请重新导出");
            exportCurrent(output,lut?field(body,"edit"):body);
        } catch (...) { notify_("onExportState",{{"state","error"},{"error",reason(std::current_exception())}}); }
    } else if (action=="previewDiptych" || action=="exportDiptych" || action=="exportContactSheet") {
        composition(body,action=="exportContactSheet",action=="previewDiptych");
    } else if (action=="batchExport" || action=="exportAllVariants") batch(body,action=="exportAllVariants");
    else if (action=="cancelBatchExport") cancelExport_=true;
    else if (action!="debugLog" && action!="syncMetalCanvas" && action!="setEdrDisplay")
        libraryCommand(action,body);
}

void Session::finishResource(const std::string& key,Blob data) {
    auto it=awaiting_.find(key);
    if (it==awaiting_.end()) return;
    auto replies=std::move(it->second);
    awaiting_.erase(it);
    for (auto& reply:replies) reply(data);
}
void Session::resource(const std::string& route,const Json& params,Reply reply) {
    if (route=="__reference") {reply(referenceThumb_);return;}
    if (route=="__pair") {reply(pair_);return;}
    if (route=="__frame") { reply(frame_); return; }
    if (route=="__switch") {
        reply(text(params,"v")==std::to_string(switchVersion_)?switchFrame_:nullptr);
        return;
    }
    if (route=="__original") {
        const auto version=originalVersion_;
        if (!input_ || text(params,"v",std::to_string(version))!=std::to_string(version)) {reply(nullptr);return;}
        if (original_) {reply(original_);return;}
        auto key=route+std::to_string(version);
        auto& waiting=awaiting_[key];
        waiting.push_back(std::move(reply));
        if (waiting.size()>1) return;
        decode_.push([this,key,version,input=input_,doc=originalEdit_,view=originalView_]{
            Blob data;
            try {
                Apartment com;
                data=Renderer::original(*input,doc,view);
            } catch (...) {}
            post_([this,key,version,data]{
                if (version==originalVersion_) original_=data;
                finishResource(key,version==originalVersion_?data:nullptr);
            });
        });
        return;
    }
    if (route=="__variant_compare") { reply(compareFrame_); return; }
    if (route!="__thumb" && route!="__compare_photo") { reply(nullptr); return; }
    auto id=text(params,"id");
    bool isThumb=route=="__thumb";
    if (isThumb && thumbs_.count(id)) { reply(thumbs_.at(id)); return; }
    auto photo=store().photo(id);
    if (!photo || !available(photo->path)) { reply(nullptr); return; }
    const auto ticket=catalogGeneration_.current();
    bool graded=!isThumb && text(params,"mode")=="graded";
    auto key=std::to_string(ticket)+route+id+(graded?"-grade-"+text(params,"v"):"");
    auto& waiting=awaiting_[key];
    waiting.push_back(std::move(reply));
    if (waiting.size()>1) return;
    if (graded) {
        auto latest=store().pendingJson(id);
        if (!latest.empty()) photo->editJson=std::move(latest);
        compute_.push([this,photo=*photo,key,ticket] {
            Blob data;
            if (catalogGeneration_.accepts(ticket) && !stopping_) try {
                Apartment com;
                data=renderer().compare(photo,loadEdit(photo,defaultEdit()),1280);
            } catch (...) {}
            post_([this,key,ticket,data] {finishResource(key,catalogGeneration_.accepts(ticket)?data:nullptr);});
        });
        return;
    }
    decode_.push([this,photo=*photo,key,ticket,isThumb] {
        Blob data;
        if (catalogGeneration_.accepts(ticket) && !stopping_) try {
            Apartment com;
            data=thumbnail(fs::u8path(photo.path),isThumb?300u:1280u);
        } catch (...) {}
        post_([this,id=photo.id,key,ticket,isThumb,data] {
            if (!catalogGeneration_.accepts(ticket)) { finishResource(key,nullptr); return; }
            if (data && isThumb) {
                if (thumbs_.size()>=512) thumbs_.erase(thumbs_.begin());
                thumbs_[id]=data;
            }
            finishResource(key,data);
        });
    });
}
} // namespace koma::windows
