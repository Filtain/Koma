#include "WindowsDesktop.hpp"
#include "WindowsAgent.hpp"
#include <algorithm>
#include <wincrypt.h>

namespace koma::windows {
using namespace studio;
namespace {
constexpr size_t maxFrame=64*1024*1024;
std::wstring endpoint() {
    DWORD session=0;
    ProcessIdToSessionId(GetCurrentProcessId(),&session);
    return L"\\\\.\\pipe\\KomaEditor-"+std::to_wstring(session)+L"-"+
           std::to_wstring(std::hash<std::wstring>{}(installPath().wstring()));
}
// Keep consent outside portable catalogs, client settings and backup exports.
// A copied preference must not grant access to a different installation or user.
Path controlFile(const Path& home) {
    auto id=std::hash<std::wstring>{}(installPath().wstring());
    return home/(L"AgentControl-"+std::to_wstring(id)+L".bin");
}
Bytes protectedPreferences(const Path& home,Bytes input,bool protect) {
    std::string scope=installPath().u8string()+"\n"+home.u8string();
    DATA_BLOB data{DWORD(input.size()),input.data()};
    DATA_BLOB extra{DWORD(scope.size()),reinterpret_cast<BYTE*>(scope.data())};
    DATA_BLOB output{};
    BOOL ok=protect ? CryptProtectData(&data,L"Koma Agent",&extra,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&output)
                    : CryptUnprotectData(&data,nullptr,&extra,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&output);
    if (!ok) throw std::runtime_error("无法读取或保存本机 Agent 设置");
    std::unique_ptr<void,decltype(&LocalFree)> owner(output.pbData,&LocalFree);
    return Bytes(output.pbData,output.pbData+output.cbData);
}
struct Handle {
    HANDLE h;
    ~Handle() { if(h && h!=INVALID_HANDLE_VALUE) CloseHandle(h); }
};
// Reject remote clients, other logins, and other copies of the application.
bool sameApp(HANDLE pipe,bool server) {
    ULONG pid=0;
    if (!(server?GetNamedPipeClientProcessId(pipe,&pid):GetNamedPipeServerProcessId(pipe,&pid))) return false;
    Handle peer{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)};
    std::wstring path(32768,0);
    DWORD length=DWORD(path.size());
    if (!peer.h || !QueryFullProcessImageNameW(peer.h,0,path.data(),&length)) return false;
    path.resize(length);
    if (_wcsicmp(path.c_str(),(installPath()/L"Koma.exe").c_str())!=0) return false;
    auto login=[](HANDLE proc, TOKEN_STATISTICS& t) {
        Handle token{nullptr};
        DWORD len=0;
        return OpenProcessToken(proc,TOKEN_QUERY,&token.h) &&
               GetTokenInformation(token.h,TokenStatistics,&t,sizeof(t),&len);
    };
    TOKEN_STATISTICS a{},b{};
    return login(peer.h,a) && login(GetCurrentProcess(),b) &&
           a.AuthenticationId.HighPart==b.AuthenticationId.HighPart &&
           a.AuthenticationId.LowPart==b.AuthenticationId.LowPart;
}
bool writeSome(HANDLE pipe,const std::string& data,size_t& sent) {
    DWORD n=0;
    if (!WriteFile(pipe,data.data()+sent,DWORD(std::min<size_t>(data.size()-sent,32768)),&n,nullptr))
        return GetLastError()==ERROR_NO_DATA;
    sent+=n;
    return true;
}
bool readSome(HANDLE pipe,std::string& data) {
    char chunk[32768];
    DWORD n=0;
    while(ReadFile(pipe,chunk,sizeof(chunk),&n,nullptr) && n) {
        data.append(chunk,n);
        if(data.size()>maxFrame) return false;
        if(data.back()=='\n') return true;
    }
    return GetLastError()==ERROR_NO_DATA;
}
}
Json editorRequest(const Json& request) {
    auto name=endpoint();
    Handle pipe{INVALID_HANDLE_VALUE};
    // The last reply can be consumed before the UI timer recycles the instance.
    for(int attempt=0;attempt<30;++attempt) {
        pipe.h=CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                           SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
        if(pipe.h!=INVALID_HANDLE_VALUE || GetLastError()!=ERROR_PIPE_BUSY) break;
        Sleep(10);
    }
    if(pipe.h==INVALID_HANDLE_VALUE) {
        if(GetLastError()==ERROR_PIPE_BUSY) return agentError("editor_busy","Another request is pending.");
        return agentError("editor_offline","Open this copy of Koma and allow Agent control in File.");
    }
    DWORD mode=PIPE_READMODE_BYTE|PIPE_NOWAIT;
    if(!sameApp(pipe.h,false) || !SetNamedPipeHandleState(pipe.h,&mode,nullptr,nullptr))
        return agentError("editor_offline","Cannot verify editor.");
    auto input=encoded(request)+"\n";
    std::string output;
    size_t sent=0;
    auto until=GetTickCount64()+35000;
    while(GetTickCount64()<until) {
        if(sent<input.size()) {
            if(!writeSome(pipe.h,input,sent)) break;
        } else {
            if(!readSome(pipe.h,output)) break;
            if(!output.empty() && output.back()=='\n') return Json::parse(output);
        }
        Sleep(2);
    }
    return agentError("editor_busy","Connection lost. Check state before retrying.");
}

void Desktop::agentReset() {
    ++agentSerial_;
    DisconnectNamedPipe(agentPipe_);
    agentPending_=false;
    agentInput_.clear(); agentOutput_.clear();
    agentDeadline_=agentSent_=0;
}
void Desktop::agentPreferences(bool allow,bool review) {
    // Version, allow-editor, review-first. A temporary --editor connection
    // never becomes persistent when a user changes only the review policy.
    auto path=controlFile(home_);
    replacePreference(path,protectedPreferences(home_,{1,uint8_t(allow),uint8_t(review)},true));
    agentRemembered_=allow;
    agentReview_=review;
    CheckMenuItem(GetSubMenu(GetMenu(window_),0),AgentReview,review ? MF_CHECKED : MF_UNCHECKED);
}

void Desktop::agentRestore() {
    try {
        const auto path=controlFile(home_);
        if (!fs::is_regular_file(path)) return;
        auto data=protectedPreferences(home_,readFile(path,4096),false);
        if (data.size()!=3 || data[0]!=1 || data[1]>1 || data[2]>1) return;
        agentRemembered_=data[1]!=0;
        agentReview_=data[2]!=0;
    } catch (const std::exception&) {
        // Missing, malformed and foreign preferences never imply consent.
        return;
    }
    CheckMenuItem(GetSubMenu(GetMenu(window_),0),AgentReview,agentReview_ ? MF_CHECKED : MF_UNCHECKED);
    if (agentRemembered_) agentConnect(true);
}

void Desktop::agentToggle(bool temporary) {
    if (agentPipe_!=INVALID_HANDLE_VALUE || agentRemembered_) {
        agentConnect(false);
        if (agentRemembered_) {
            try { agentPreferences(false,agentReview_); }
            catch (const std::exception&) {
                CheckMenuItem(GetSubMenu(GetMenu(window_),0),AgentAllow,MF_CHECKED);
                throw std::runtime_error("本次连接已关闭，但未能保存撤销设置。请检查磁盘权限并再次撤销，以免下次自动连接。");
            }
        }
        return;
    }
    const wchar_t* prompt=temporary ?
        L"仅本次允许本机 Agent 读取当前图库、调色、管理照片副本和导出照片？修改会保存到图库。关闭窗口或取消勾选即可断开。" :
        L"允许本机 Agent 控制编辑窗口并记住授权？\n\n同一账户下的程序可读取当前图库、切换照片、调色、选片、管理副本和导出照片，包括输入目录以外的图库照片。修改会保存到图库。\n\n下次启动此安装或切换图库时自动开启。再次点击此菜单即可撤销。";
    if (MessageBoxW(window_,prompt,L"Koma Agent",MB_YESNO|MB_DEFBUTTON2)!=IDYES) return;
    agentConnect(true);
    if (!temporary) {
        try { agentPreferences(true,agentReview_); }
        catch (...) { agentConnect(false); throw; }
    }
}

void Desktop::agentConnect(bool enable) {
    if (enable!=(agentPipe_!=INVALID_HANDLE_VALUE)) {
        if (enable) {
            agentPipe_=CreateNamedPipeW(endpoint().c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_FIRST_PIPE_INSTANCE,
                            PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_NOWAIT|PIPE_REJECT_REMOTE_CLIENTS,1,
                            262144,262144,1000,nullptr);
            if (agentPipe_==INVALID_HANDLE_VALUE) throw std::runtime_error("无法启动 Agent，请检查其他 Koma 窗口");
            if (!SetTimer(window_,3,20,nullptr)) {
                CloseHandle(agentPipe_); agentPipe_=INVALID_HANDLE_VALUE;
                throw std::runtime_error("无法启动 Agent 计时器");
            }
        } else {
            KillTimer(window_,3);
            agentReset(); CloseHandle(agentPipe_); agentPipe_=INVALID_HANDLE_VALUE;
        }
    }
    CheckMenuItem(GetSubMenu(GetMenu(window_),0),AgentAllow,enable ? MF_CHECKED : MF_UNCHECKED);
}
void Desktop::agentTick() {
    if(agentPipe_==INVALID_HANDLE_VALUE) return;
    if(!agentDeadline_) {
        if(!ConnectNamedPipe(agentPipe_,nullptr)) {
            auto error=GetLastError();
            if(error==ERROR_PIPE_LISTENING) return;
            if(error!=ERROR_PIPE_CONNECTED){agentReset();return;}
        }
        if(!sameApp(agentPipe_,true)) {agentReset();return;}
        agentDeadline_=GetTickCount64()+30000;
    }
    if(GetTickCount64()>agentDeadline_ || !PeekNamedPipe(agentPipe_,nullptr,0,nullptr,nullptr,nullptr)) {
        agentReset();return;
    }
    if(!agentOutput_.empty()) {
        // Let the client close after consuming the complete reply; DisconnectNamedPipe discards unread data.
        while(agentSent_<agentOutput_.size()) {
            auto previous=agentSent_;
            if(!writeSome(agentPipe_,agentOutput_,agentSent_)) {agentReset();return;}
            if(previous==agentSent_) break;
        }
    } else if(!agentPending_) {
        if(!readSome(agentPipe_,agentInput_)) {agentReset();return;}
        if(agentInput_.empty() || agentInput_.back()!='\n') return;
        agentPending_=true;
        try {agentDispatch(Json::parse(agentInput_));}
        catch(const std::exception& e){agentOutput_=encoded(agentError("editor_error",e.what()))+"\n";}
    }
}
void Desktop::agentDispatch(Json q) {
    if(!session_ || !ready_ || saving_ || closing_ || session_->busy()) {
        agentOutput_=encoded(agentError("editor_busy","Wait for the editor."))+"\n";return;
    }
    auto serial=agentSerial_,catalog=session_->catalogSerial();
    auto name=text(q,"name");
    if(name.rfind("koma_editor_",0)!=0) throw std::runtime_error("Unknown editor command");
    if(agentReview_ && name=="koma_editor_apply") q["args"]["mode"]="propose";
    Json command={{"name",name},{"arguments",q.at("args")},{"photoId",session_->current()},{"profile",field(q,"profile")}};
    auto script=L"window.ChromaUI?.agent(JSON.parse("+wide(encoded(encoded(command)))+L"))";
    evaluate(script,[this,q,serial,catalog](Json result) {
        if(serial!=agentSerial_ || stopped_) return;
        try {
            if(!result.is_object() || !session_ || catalog!=session_->catalogSerial())
                result=agentError("editor_busy","Editor changed or unavailable.");
            else if(number(result,"ok")) result=session_->agentResult(q,std::move(result));
        } catch(const std::exception& e) {result=agentError("editor_error",e.what());}
        agentOutput_=encoded(result)+"\n";
    });
}

Json Session::agentResult(const Json& q,Json r) {
    auto name=text(q,"name");
    // WebView2 replies asynchronously. Never pair a prior edit with a new selection.
    if(r.contains("photoId") && text(r,"photoId")!=active_)
        return agentError("stale_revision","The active photo changed. Read koma_editor_state again.");
    auto& a=q.at("args");
    auto action=text(a,"action");
    auto get=[&](std::string id) {
        auto p=store().photo(id);
        if(!p) throw std::runtime_error("Unknown photo");
        return *p;
    };
    auto require=[](bool ok){if(!ok) throw std::runtime_error("Catalog operation failed");};
    if(r.contains("edit")) {
        auto& edit=r.at("edit");
        r["renderVersion"]=field(edit,"renderVersion");
        for(auto k:{"enableGrain","dateBack"}) edit[k]=number(edit,k)!=0;
        for(auto k:{"filmCode","filmMood","stockCalibration","renderVersion","withMat","filmBorder"}) edit.erase(k);
    }
    if(r.contains("savePresetsList")) {
        auto previous=preferences_;
        try {
            message({{"protocol",1},{"action","saveGradePresets"},{"presets",r.at("savePresetsList")}});
            r.erase("savePresetsList");
        } catch(const std::exception& e) {
            preferences_=std::move(previous);
            notify_("onGradePresets",{{"ok",false},{"list",field(preferences_,"gradePresets")}});
            return agentError("preset_save_failed",e.what());
        }
    }
    if(r.contains("metaPayload")) {
        r.erase("metaPayload");
        if(action=="listAlbums") {
            catalog::Library lib;
            require(store().query(filter_,lib));
            r["albums"]=Json::array();
            for(auto& group:lib.albums) r["albums"].push_back({{"id",group.id},{"name",group.name},{"count",group.count}});
        } else if(action=="createAlbum") {
            auto label=text(a,"albumName");
            auto id=store().createAlbum(label);
            require(!id.empty());
            r["album"]={{"id",id},{"name",label}};query();
        } else {
            libraryCommand(action=="update"?"updateMeta":action,a);
            if (action=="update") {
                r["updatedCount"]=a.at("photoIds").size();
                r["photoIds"]=a.at("photoIds");
            } else {
                r["count"]=a.at("photoIds").size();
                r["albumId"]=a.at("albumId");
            }
        }
    } else if(r.contains("exifPayload")) {
        auto p=get(text(r["exifPayload"],"photoId"));
        r.erase("exifPayload");r["path"]=p.path;r["targetPhotoId"]=p.id;
    } else if(r.contains("variantPayload")) {
        auto item=r.at("variantPayload"); r.erase("variantPayload");
        auto id=text(item,"photoId");
        require(barrier(Json::array()));
        if(action=="create") {
            auto copy=catalog::Store::newId(),label=text(item,"name");
            if(label.empty()) label="副本 "+std::to_string(store().variants(id).size()+1);
            require(store().createCopy({id,copy,item.at("edit").dump(),{}},label,text(item,"primaryName"),item.at("currentEdit").dump()));
            updateVariants(id,copy); query();
            r["variant"]={{"variantId",copy},{"name",label}};
        } else {
            libraryCommand(action=="rename"?"renameVariant":"deleteVariant",item);
            r[action=="rename"?"variantId":"deletedVariantId"]=item.at("variantId");
            if(action=="rename") r["name"]=item.at("name");
        }
        r["variantCount"]=store().variants(id).size();
    } else if(r.contains("syncPayload")) {
        auto s=r.at("syncPayload");r.erase("syncPayload");
        require(barrier(Json::array()));
        std::vector<catalog::Change> changes;
        for(auto& pid:s.at("photoIds")) {
            auto p=get(pid.get<std::string>());
            auto edit=p.editJson.empty() || p.editJson=="{}"?defaultEdit():parse(p.editJson);
            const auto& source=s.at("edit");
            if(number(s,"includeFilm")) {
                if(!p.raw || number(edit,"renderVersion")<7 || number(source,"renderVersion")<7) edit.erase("rawGray");
                for(auto k:{"recipeId","stockCalibration","renderVersion","filmDisabled","userExposureEv","pushStops",
                           "formatMm","enableGrain","grainAmount","halationAmount","jpegDisabled","userWarmth",
                           "printExposureEv","outputMode","scannerHead","filmCode","filmMood","rawTemp","rawTint","rawHighlightMode"}) {
                    if(source.contains(k)) edit[k]=source.at(k);
                    else edit.erase(k);
                }
            }
            if(number(s,"includeGrading") && source.contains("grading")) {
                auto masks=field(field(edit,"grading"),"masks");
                edit["grading"]=source.at("grading");
                if(!number(s,"includeMasks")) edit["grading"]["masks"]=masks.is_array()?masks:Json::array();
            }
            if(number(s,"includeMount")) for(auto k:{"mount","dateBack","dateStyle","dateText","withMat","filmBorder"})
                if(source.contains(k)) edit[k]=source.at(k);
            film(edit); grade(field(edit,"grading"));
            changes.push_back({p.id,{},edit.dump(),{}});
        }
        require(store().batch(changes));query();
        r["syncedCount"]=changes.size();r["photoIds"]=s.at("photoIds");
    } else if(r.contains("batchExportPayload") || r.contains("cullPayload") || r.contains("clusterPayload")) {
        require(barrier(Json::array()));
        auto key=r.contains("batchExportPayload")?"batchExportPayload":r.contains("cullPayload")?"cullPayload":"clusterPayload";
        auto s=r.at(key);r.erase(key);
        r["rows"]=Json::array();
        for(auto& pid:s.at("photoIds")) {
            auto p=get(pid.get<std::string>());
            Json row={{"photoId",p.id},{"filename",p.filename},{"path",p.path}};
            if(name!="koma_editor_batch_export") row["isRaw"]=p.raw;
            if(name=="koma_editor_batch_export") {
                auto ids=field(s,"variantIds");
                if(number(s,"includeAllVariants") || ids.is_array()) {
                    auto variants=store().variants(p.id);
                    if(!variants.empty() || ids.is_array()) {
                        for(auto& v:variants) {
                            if(ids.is_array() && std::find(ids.begin(),ids.end(),Json(v.id))==ids.end()) continue;
                            row["edit"]=parse(v.json); row["variantId"]=v.id; row["variantName"]=v.name;
                            r["rows"].push_back(row);
                        }
                        continue;
                    }
                }
                row["edit"]=p.editJson.empty() || p.editJson=="{}"?defaultEdit():parse(p.editJson);
            }
            r["rows"].push_back(row);
        }
    } else if(r.contains("snapshot") || r.contains("autoGradePayload") || (q.value("needPath",false) && !active_.empty())) {
        r["path"]=get(active_).path;
        r.erase("autoGradePayload");
    }
    return r;
}
} // namespace koma::windows
