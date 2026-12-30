#include "WindowsDesktop.hpp"
#include "WindowsAgent.hpp"
#include <shellapi.h>
#include <algorithm>
#include <shlwapi.h>
#include <string_view>

namespace koma::windows {
using namespace studio;
namespace {
constexpr wchar_t origin[]=L"https://koma.local/";
constexpr wchar_t page[]=L"https://koma.local/index.html";
constexpr UINT messages=WM_APP+20;
HMENU menuBar() {
    auto bar=CreateMenu(),file=CreatePopupMenu(),edit=CreatePopupMenu();
    AppendMenuW(file,MF_STRING,Import,L"导入照片…\tCtrl+O");
    AppendMenuW(file,MF_STRING,Folder,L"导入文件夹…\tCtrl+Shift+O");
    AppendMenuW(file,MF_SEPARATOR,0,nullptr);
    AppendMenuW(file,MF_STRING,External,L"只读导入 Lightroom / Capture One 目录…");
    AppendMenuW(file,MF_STRING,OpenCatalog,L"切换工作图库…");
    AppendMenuW(file,MF_STRING,RestoreCatalog,L"从备份或旧图库恢复为独立副本…");
    AppendMenuW(file,MF_STRING,DefaultCatalog,L"返回主图库");
    AppendMenuW(file,MF_STRING,Backup,L"备份图库…");
    AppendMenuW(file,MF_SEPARATOR,0,nullptr);
    AppendMenuW(file,MF_STRING,Save,L"保存编辑\tCtrl+S");
    AppendMenuW(file,MF_STRING,WriteXmp,L"写入 XMP 侧车文件…");
    AppendMenuW(file,MF_STRING,Export,L"导出成片…\tCtrl+E");
#ifdef KOMA_AGENT
    AppendMenuW(file,MF_SEPARATOR,0,nullptr);
    AppendMenuW(file,MF_STRING,AgentInstall,L"连接 AI 助手（自动安装）…");
    AppendMenuW(file,MF_STRING,AgentConfig,L"复制 Agent 连接配置…");
    AppendMenuW(file,MF_STRING,AgentAllow,L"允许 Agent 控制编辑窗口");
    AppendMenuW(file,MF_STRING,AgentReview,L"Agent 调色先提交提案");
#endif
    AppendMenuW(file,MF_STRING,Exit,L"退出\tAlt+F4");
    AppendMenuW(edit,MF_STRING,Undo,L"撤销\tCtrl+Z");
    AppendMenuW(edit,MF_STRING,Redo,L"重做\tCtrl+Shift+Z");
    AppendMenuW(edit,MF_STRING,History,L"恢复上一版编辑…");
    AppendMenuW(edit,MF_SEPARATOR,0,nullptr);
    AppendMenuW(edit,MF_STRING,Language,L"切换语言 / Switch language");
    AppendMenuW(bar,MF_POPUP,reinterpret_cast<UINT_PTR>(file),L"文件(&F)");
    AppendMenuW(bar,MF_POPUP,reinterpret_cast<UINT_PTR>(edit),L"编辑(&E)");
    return bar;
}

} // namespace

LRESULT CALLBACK windowProc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
    auto self=reinterpret_cast<Desktop*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (message==WM_NCCREATE) {
        self=static_cast<Desktop*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    if (self) {
        try { return self->handle(hwnd,message,wp,lp); }
        catch (const std::exception& e) { self->problem(e.what()); return 0; }
    }
    return DefWindowProcW(hwnd,message,wp,lp);
}
void Desktop::post(Task task) {
    std::lock_guard<std::mutex> guard(lock_);
    if (stopped_) return;
    pending_.push_back(std::move(task));
    PostMessageW(window_,messages,0,0);
}
void Desktop::drain() {
    std::deque<Task> jobs;
    { std::lock_guard<std::mutex> guard(lock_); jobs.swap(pending_); }
    for (auto& job:jobs) {
        if (stopped_) return;
        try { job(); } catch (const std::exception& e) { problem(e.what()); }
    }
}
void Desktop::problem(const std::string& why) {
    if (stopped_) return;
    if (test_!=Test::Off) {
        trace("FAIL "+why);
        code_=20;
        PostMessageW(window_,WM_APP+21,0,0);
    } else if (ready_) notify("onError",why);
    else startFailure(why);
}
void Desktop::startFailure(const std::string& message) {
    if (test_!=Test::Off) { problem(message); return; }
    MessageBoxW(window_,wide(message).c_str(),L"Koma",MB_OK|MB_ICONERROR);
    code_=1;
    PostMessageW(window_,WM_APP+21,0,0);
}
void Desktop::notify(const std::string& method,const Json& payload) {
    if (!web_ || stopped_) return;
    const auto body=wide(encoded({{"method",method},{"payload",payload},{"protocol",1}}));
    HRESULT hr=web_->PostWebMessageAsJson(body.c_str());
    if (FAILED(hr)) { startFailure("无法连接本地编辑界面"); return; }
    if (test_!=Test::Off) testEvent(method,payload);
}

void Desktop::initialize() {
    auto dll=installPath()/L"WebView2Loader.dll";
    loader_=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!loader_) throw std::runtime_error("缺少 WebView2Loader.dll。请完整解压 Koma 文件夹。");
    using CreateEnvironment=HRESULT (STDAPICALLTYPE*)(PCWSTR,PCWSTR,ICoreWebView2EnvironmentOptions*,
                                                      ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
    auto create=reinterpret_cast<CreateEnvironment>(GetProcAddress(loader_,"CreateCoreWebView2EnvironmentWithOptions"));
    if (!create) throw std::runtime_error("无法加载 WebView2");
    auto profile=home_/L"WebView";
    trace("Starting WebView2");
    auto hr=create(nullptr,profile.c_str(),nullptr,KOMA_EVENT(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
        [this](HRESULT rc,ICoreWebView2Environment* env)->HRESULT {
            if (stopped_) return S_OK;
            try {
                check(rc,"WebView2 runtime");
                if (!env) throw std::runtime_error("WebView2 Runtime 不可用");
                env_=env;
                trace("Environment ready");
                check(env_->CreateCoreWebView2Controller(window_,KOMA_EVENT(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
                    [this](HRESULT result,ICoreWebView2Controller* ctl)->HRESULT{
                        if (stopped_) return S_OK;
                        try {
                            check(result,"WebView2 controller");
                            if (!ctl) throw std::runtime_error("无法创建编辑窗口");
                            controller_=ctl;
                            check(ctl->get_CoreWebView2(&web_),"WebView2 browser");
                            bind();
                            RECT bounds{};
                            GetClientRect(window_,&bounds);
                            ctl->put_Bounds(bounds);
                            ctl->put_IsVisible(TRUE);
                            check(web_->Navigate(page),"Open Koma editor");
                            trace("Loading studio");
                        } catch(const std::exception& e) { startFailure(e.what()); }
                        return S_OK;
                    })),"Create controller");
            } catch (const std::exception& e) { startFailure(e.what()); }
            return S_OK;
        }));
    if (FAILED(hr)) throw std::runtime_error("无法启动 WebView2。请安装 Microsoft Edge WebView2 Runtime。");
}

void Desktop::bind() {
    ComPtr<ICoreWebView2Settings> settings;
    check(web_->get_Settings(&settings),"WebView2 settings");
    settings->put_IsWebMessageEnabled(TRUE);
    settings->put_AreHostObjectsAllowed(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_AreDefaultContextMenusEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_IsZoomControlEnabled(FALSE);
    EventRegistrationToken token{};
    check(web_->add_NavigationStarting(KOMA_EVENT(ICoreWebView2NavigationStartingEventHandler,
        [this](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* a)->HRESULT {
            WebString uri;
            if (FAILED(a->get_Uri(&uri.value)) || std::wstring_view(uri.get())!=page || ready_) a->put_Cancel(TRUE);
            return S_OK;
        }),&token),"Restrict navigation");
    check(web_->add_NewWindowRequested(KOMA_EVENT(ICoreWebView2NewWindowRequestedEventHandler,
        [](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* a)->HRESULT {return a->put_Handled(TRUE);}),&token),
        "Block popups");
    check(web_->add_PermissionRequested(KOMA_EVENT(ICoreWebView2PermissionRequestedEventHandler,
        [](ICoreWebView2*,ICoreWebView2PermissionRequestedEventArgs* a)->HRESULT {
            return a->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
        }),&token),"Local editor permissions");
    check(web_->AddWebResourceRequestedFilter(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL),"Resource filter");
    check(web_->add_WebResourceRequested(KOMA_EVENT(ICoreWebView2WebResourceRequestedEventHandler,
        [this](ICoreWebView2*,ICoreWebView2WebResourceRequestedEventArgs* a)->HRESULT {
            try { request(a); }
            catch (...) { response(a,nullptr,L"text/plain"); }
            return S_OK;
        }),&token),"Local resource handler");
    // Keep the Agent build guard outside the event macro's arguments for MSVC.
    const auto receiveMessage =
        [this](ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs* a)->HRESULT {
            WebString uri,data;
            if (FAILED(a->get_Source(&uri.value)) || std::wstring_view(uri.get())!=page ||
                FAILED(a->get_WebMessageAsJson(&data.value)) || !data.value) return S_OK;
            try {
                auto body=parse(utf8(data.get()));
                if (number(body,"protocol")!=1) return S_OK;
                if (text(body,"action")=="ready") ready_=true;
                // Native dialogs must be opened outside the WebView callback.
                post([this,body=std::move(body)]{
                    auto action=text(body,"action");
                    if (action!="ready" && number(body,"catalogSerial",-1)!=double(session_->catalogSerial())) return;
                    if (action=="mountExternalCatalog") {
                        if (test_==Test::Off) command(External);
                    } else if (action=="switchCatalog" || action=="migrateCatalog") {
                        if (test_==Test::Off) command(action=="switchCatalog"?OpenCatalog:RestoreCatalog);
                    } else session_->message(body);
#ifdef KOMA_AGENT
                    if(action=="ready" && requestControl_) {
                        requestControl_=false;
                        if(!startupPhotos_.empty()) session_->importPaths(std::move(startupPhotos_));
                        if(agentPipe_==INVALID_HANDLE_VALUE && !agentRemembered_) agentToggle(true);
                    }
#endif
                });
            } catch (const std::exception& e) { problem(e.what()); }
            return S_OK;
        };
    check(web_->add_WebMessageReceived(KOMA_EVENT(ICoreWebView2WebMessageReceivedEventHandler,
        receiveMessage),&token),"Studio message handler");
    check(web_->add_NavigationCompleted(KOMA_EVENT(ICoreWebView2NavigationCompletedEventHandler,
        [this](ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs* args)->HRESULT {
            BOOL ok=FALSE;
            args->get_IsSuccess(&ok);
            if (!ok && !ready_) startFailure("无法读取 Koma 内置界面，请检查 web 文件夹。");
            else trace("Navigation complete");
            return S_OK;
        }),&token),"Open editor");
    check(web_->add_ProcessFailed(KOMA_EVENT(ICoreWebView2ProcessFailedEventHandler,
        [this](ICoreWebView2*,ICoreWebView2ProcessFailedEventArgs* args)->HRESULT {
            COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
            args->get_ProcessFailedKind(&kind);
            if (kind==COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED ||
                kind==COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) {
                post([this]{startFailure("编辑窗口已意外关闭。请重新启动 Koma 以恢复已记录的编辑。");});
            }
            return S_OK;
        }),&token),"WebView2 process handler");
    check(controller_->add_AcceleratorKeyPressed(KOMA_EVENT(ICoreWebView2AcceleratorKeyPressedEventHandler,
        [this](ICoreWebView2Controller*,ICoreWebView2AcceleratorKeyPressedEventArgs* args)->HRESULT {
            UINT key=0;
            COREWEBVIEW2_KEY_EVENT_KIND kind{};
            args->get_KeyEventKind(&kind); args->get_VirtualKey(&key);
            if (kind==COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && (GetKeyState(VK_CONTROL)&0x8000)) {
                UINT cmd=key=='O'?((GetKeyState(VK_SHIFT)&0x8000)?Folder:Import):key=='S'?Save:key=='E'?Export:Command(0);
                if (cmd) { args->put_Handled(TRUE); PostMessageW(window_,WM_COMMAND,cmd,0); }
                if (key=='R') args->put_Handled(TRUE);
            }
            if (key==VK_F5) args->put_Handled(TRUE);
            return S_OK;
        }),&token),"Accelerators");
}

void Desktop::response(ICoreWebView2WebResourceRequestedEventArgs* args,Blob bytes,const wchar_t* type) {
    if (!env_) return;
    const bool ok=bytes && !bytes->empty();
    ComPtr<IStream> stream;
    if (ok) stream.Attach(SHCreateMemStream(bytes->data(),UINT(bytes->size())));
    if (ok && !stream) throw std::bad_alloc();
    std::wstring headers=L"Content-Type: "+std::wstring(type)+L"\r\nCache-Control: no-store\r\n"
        L"X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
        L"Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
        L"img-src 'self' blob: data:; font-src 'self' data:; connect-src 'self'; worker-src 'self' blob:; "
        L"object-src 'none'; frame-src 'none'; base-uri 'none'; form-action 'none'\r\n";
    ComPtr<ICoreWebView2WebResourceResponse> result;
    check(env_->CreateWebResourceResponse(stream.Get(),ok?200:404,ok?L"OK":L"Not Found",headers.c_str(),&result),"Web content");
    check(args->put_Response(result.Get()),"Web response");
}
void Desktop::request(ICoreWebView2WebResourceRequestedEventArgs* args) {
    ComPtr<ICoreWebView2WebResourceRequest> request;
    check(args->get_Request(&request),"Resource");
    WebString uri,method;
    check(request->get_Uri(&uri.value),"URI");
    check(request->get_Method(&method.value),"HTTP method");
    std::wstring url=uri.get();
    if (url.rfind(origin,0)!=0 || std::wstring_view(method.get())!=L"GET") {
        response(args,nullptr,L"text/plain"); return;
    }
    auto id=utf8(url.substr(std::size(origin)-1));
    auto sep=id.find('?');
    auto route=id.substr(0,sep);
    if (route.find("..")!=std::string::npos || route.empty() ||
        route.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._")!=std::string::npos) {
        response(args,nullptr,L"text/plain"); return;
    }
    if (route=="__manifest") {
        auto data=readFile(installPath()/L"recipes"/L"v1"/L"manifest.json");
        response(args,std::make_shared<const Bytes>(std::move(data)),L"application/json; charset=utf-8");
        return;
    }
    if (route.rfind("__",0)==0) {
        Json params=Json::object();
        while (sep!=std::string::npos) {
            size_t next=id.find('&',sep+1);
            auto field=id.substr(sep+1,next-sep-1);
            auto eq=field.find('=');
            if (eq!=std::string::npos) params[field.substr(0,eq)]=field.substr(eq+1);
            sep=next;
        }
        ComPtr<ICoreWebView2Deferral> deferral;
        check(args->GetDeferral(&deferral),"Resource deferral");
        ComPtr<ICoreWebView2WebResourceRequestedEventArgs> held=args;
        auto finish=[this,held,deferral](Blob data){
            try { response(held.Get(),std::move(data),L"image/jpeg"); }
            catch (...) {}
            deferral->Complete();
        };
        try { session_->resource(route,params,finish); }
        catch (...) { finish(nullptr); }
        return;
    }
    const wchar_t* type=nullptr;
    auto ext=extension(fs::u8path(route));
    if (route=="index.html") type=L"text/html; charset=utf-8";
    else if (ext=="css") type=L"text/css; charset=utf-8";
    else if (ext=="js") type=L"text/javascript; charset=utf-8";
    if (!type) {response(args,nullptr,L"text/plain"); return;}
    auto data=readFile(installPath()/L"web"/fs::u8path(route));
    response(args,std::make_shared<const Bytes>(std::move(data)),type);
}

void Desktop::evaluate(std::wstring script,std::function<void(Json)> result) {
    if (!web_ || stopped_) return;
    check(web_->ExecuteScript(script.c_str(),KOMA_EVENT(ICoreWebView2ExecuteScriptCompletedHandler,
        [this,result=std::move(result)](HRESULT rc,LPCWSTR value)->HRESULT {
            if (stopped_ || !result) return S_OK;
            Json data;
            if (SUCCEEDED(rc) && value) data=Json::parse(utf8(value),nullptr,false);
            post([result,data=std::move(data)]{result(data);});
            return S_OK;
        })),"Studio command");
}

void Desktop::withSaved(Task then) {
    if (!ready_ || !web_) { then(); return; }
    if (saving_) return;
    saving_=true;
    try {
        evaluate(L"(()=>{document.documentElement.inert=true;return window.ChromaUI?.saveBarrier?.()})()",
            [this,then=std::move(then)](const Json& edits){
                auto resume=[this] {
                    saving_=closing_=false;
                    if (!stopped_ && web_) evaluate(L"document.documentElement.inert=false");
                };
                try {
                    if (!session_->barrier(edits)) throw std::runtime_error("尚有未完成的编辑。请重试保存后再继续。");
                    then();
                } catch (...) { resume(); throw; }
                resume();
            });
    } catch (...) { saving_=closing_=false; throw; }
}
void Desktop::closing() {
    if (closing_ || saving_) return;
    if (session_ && session_->busy()) { problem("请等待当前导入或导出完成"); return; }
    closing_=true;
    withSaved([this]{
        if (session_ && !session_->dailyBackup()) {
            if (test_!=Test::Off) {problem("Daily backup failed");return;}
            if (MessageBoxW(window_,L"编辑已保存，但自动备份失败。仍要退出吗？",L"Koma",
                            MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return;
        }
        DestroyWindow(window_);
    });
}
void Desktop::command(UINT command) {
    if (command==Exit) { closing(); return; }
    if (!session_ || !ready_ || saving_ || closing_) return;
#ifdef KOMA_AGENT
    if (command==AgentAllow) { agentToggle(); return; }
    if (command==AgentReview) {
        agentPreferences(agentRemembered_,!agentReview_);
        return;
    }
    if (command==AgentInstall || command==AgentConfig) {
        auto options=agentSetup(window_,command==AgentConfig,agentRemembered_);
        if (options.empty()) return;
        if (number(options,"editor") && !agentRemembered_ && agentPipe_==INVALID_HANDLE_VALUE) {
            agentToggle();
            if (!agentRemembered_) return;
        }
        // Pass only fixed option names. Paths and credentials stay in the wizard.
        std::wstring args=command==AgentInstall ? L"--agent-install" : L"--agent-copy";
        args+=L" --client "+wide(text(options,"client"))+L" --toolset "+wide(text(options,"toolset"));
        if (number(options,"editor")) args+=L" --editor";
        if (number(options,"include_images")) args+=L" --include-images";
        if (number(options,"custom")) args+=L" --custom";
        auto exe=installPath()/L"Koma.exe";
        if (INT_PTR(ShellExecuteW(window_,L"open",exe.c_str(),args.c_str(),nullptr,SW_NORMAL))<=32)
            throw std::runtime_error("无法启动 Agent 配置向导");
        return;
    }
#endif
    if (command==Import || command==Folder) {
        withSaved([this,command]{
            auto files=choosePhotos(window_,false,command==Folder);
            if (!files.empty()) session_->importPaths(std::move(files));
        });
    } else if (command==Save) withSaved([this]{notify("onToast",{{"message","编辑已保存"}});});
    else if (command==External) withSaved([this]{session_->mountExternal(chooseCatalog(window_,true));});
    else if (command==WriteXmp) withSaved([this]{evaluate(L"window.ChromaUI?.triggerWriteXmp?.()");});
    else if (command==Export) evaluate(L"document.getElementById('btn-export')?.click()");
    else if (command==Undo) evaluate(L"document.getElementById('edit-undo')?.click()");
    else if (command==Redo) evaluate(L"document.getElementById('edit-redo')?.click()");
    else if (command==Language) evaluate(L"window.KomaI18n?.setLang(window.KomaI18n.lang==='en'?'zh':'en',true)");
    else if (command==Backup || command==OpenCatalog || command==DefaultCatalog || command==RestoreCatalog) {
        withSaved([this,command]{
            if (command==Backup) {
                auto path=chooseDestination(window_,L"Koma-Backup.sqlite",false);
                if (!path.empty()) session_->backup(path);
                return;
            }
            auto path=command==DefaultCatalog?home_/L"Library.sqlite":chooseCatalog(window_);
            if (path.empty()) return;
            if (command==RestoreCatalog || path.parent_path().parent_path()==home_/L"Backups")
                session_->restoreCatalog(path);
            else session_->switchCatalog(path);
        });
    } else if (command==History) {
        withSaved([this]{
            auto id=session_->current();
            auto rows=session_->store().history(id,2);
            if (rows.size()<2) { problem("没有更早的编辑版本"); return; }
            if (MessageBoxW(window_,L"恢复上一次保存的编辑？当前版本会保留在历史记录里。",L"Koma",MB_YESNO)!=IDYES) return;
            notify("onRestoreEdit",{{"photoId",id},{"edit",parse(rows[1].json)}});
        });
    }
}

LRESULT Desktop::handle(HWND window,UINT event,WPARAM wp,LPARAM lp) {
    switch (event) {
    case WM_NCCREATE: window_=window; break;
    case messages: drain(); return 0;
    case WM_APP+21: DestroyWindow(window); return 0;
    case WM_COMMAND: command(LOWORD(wp)); return 0;
    case WM_CLOSE: closing(); return 0;
    case WM_GETMINMAXINFO: {
        auto info=reinterpret_cast<MINMAXINFO*>(lp);
        const auto dpi=GetDpiForWindow(window);
        MONITORINFO monitor{};
        monitor.cbSize=sizeof(monitor);
        auto width=MulDiv(864,dpi?dpi:96,96),height=MulDiv(600,dpi?dpi:96,96);
        if (GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor)) {
            width=std::min(width,int(monitor.rcWork.right-monitor.rcWork.left));
            height=std::min(height,int(monitor.rcWork.bottom-monitor.rcWork.top));
        }
        info->ptMinTrackSize={width,height};
        return 0;
    }
    case WM_SIZE: {
        if (controller_) {
            RECT area{}; GetClientRect(window,&area);
            controller_->put_Bounds(area);
            controller_->put_IsVisible(wp!=SIZE_MINIMIZED);
        }
        return 0;
    }
    case WM_DPICHANGED: {
        auto b=reinterpret_cast<RECT*>(lp);
        SetWindowPos(window,nullptr,b->left,b->top,b->right-b->left,b->bottom-b->top,SWP_NOZORDER|SWP_NOACTIVATE);
        return 0;
    }
    case WM_MOVE: if (controller_) controller_->NotifyParentWindowPositionChanged(); return 0;
    case WM_SETFOCUS: if (controller_) controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); return 0;
    case WM_DROPFILES: {
        auto drop=reinterpret_cast<HDROP>(wp);
        UINT count=DragQueryFileW(drop,0xffffffff,nullptr,0);
        std::vector<Path> paths;
        for (UINT i=0;i<count;++i) {
            UINT len=DragQueryFileW(drop,i,nullptr,0);
            std::wstring path(len+1,L'\0');
            if (DragQueryFileW(drop,i,path.data(),len+1)) { path.resize(len); paths.emplace_back(path); }
        }
        DragFinish(drop);
        if (ready_ && !closing_ && test_==Test::Off)
            withSaved([this,files=std::move(paths)]{ session_->importPaths(files); });
        return 0;
    }
    case WM_TIMER:
#ifdef KOMA_AGENT
        if (wp==3) agentTick();
#endif
        if (wp==1) testTick();
        if (wp==2 && session_) session_->trimCaches();
        return 0;
    case WM_DESTROY:
        { std::lock_guard<std::mutex> guard(lock_); stopped_=true; }
#ifdef KOMA_AGENT
        if(agentPipe_!=INVALID_HANDLE_VALUE) {CloseHandle(agentPipe_);agentPipe_=INVALID_HANDLE_VALUE;}
#endif
        KillTimer(window,1);
        KillTimer(window,2);
        if (session_) session_->stop();
        if (controller_) controller_->Close();
        web_.Reset(); controller_.Reset(); env_.Reset();
        PostQuitMessage(code_);
        return 0;
    }
    return DefWindowProcW(window,event,wp,lp);
}

int Desktop::run(HINSTANCE instance,int show,Test test,bool portable) {
    test_=test;
    const bool testing=test!=Test::Off;
    if (testing) {
#ifdef KOMA_WINDOWS_SMOKE
        if (auto error=setupSmoke(test)) return error;
#else
        return 2;
#endif
    } else home_=portable?installPath()/L"UserData":dataPath();
    WNDCLASSW cls{};
    cls.hInstance=instance; cls.lpfnWndProc=windowProc; cls.lpszClassName=L"KomaStudioWindow";
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));
    if (!cls.hIcon) cls.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
    cls.hbrBackground=reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    if (!RegisterClassW(&cls)) return 3;
    RECT area{}; SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0);
    const auto dpi=GetDpiForSystem();
    auto size=[dpi](int extent,int minimum,int maximum) {
        return std::min(extent,std::clamp(int(extent*.91),MulDiv(minimum,dpi,96),MulDiv(maximum,dpi,96)));
    };
    int w=testing?1440:size(int(area.right-area.left),864,1700);
    int h=testing?940:size(int(area.bottom-area.top),600,1130);
    auto window=CreateWindowExW(WS_EX_ACCEPTFILES,cls.lpszClassName,L"Koma",WS_OVERLAPPEDWINDOW,
        testing?-18000:(area.right+area.left-w)/2,testing?-18000:(area.bottom+area.top-h)/2,
        w,h,nullptr,menuBar(),instance,this);
    if (!window) return 4;
    ShowWindow(window,testing?SW_SHOWNOACTIVATE:show);
    UpdateWindow(window);
    try {
        session_=std::make_unique<Session>(window_,home_,[this](Task fn){post(std::move(fn));},
                [this](const auto& method,const auto& payload){notify(method,payload);},testing);
#ifdef KOMA_AGENT
        if (!testing) {
            try { agentRestore(); }
            catch (const std::exception& e) { problem(e.what()); }
        }
#endif
        SetTimer(window_,2,2000,nullptr);
        initialize();
#ifdef KOMA_WINDOWS_SMOKE
        started_=GetTickCount64();
        if (testing) SetTimer(window_,1,300,nullptr);
#endif
    } catch (const std::exception& e) { startFailure(e.what()); }

    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    session_.reset();
    pending_.clear();
    // WebView2 owns asynchronous callbacks in the loader until process exit.
    return code_;
}

} // namespace koma::windows

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show) {
    using namespace koma::windows;
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(OleInitialize(nullptr))) return 1;
    int result=1;
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!argv) { OleUninitialize(); return 2; }
    const std::wstring mode=argc>1?argv[1]:L"";
    bool portable=mode==L"--portable";
    bool editor=false;
    std::vector<Path> startupPhotos;
#ifdef KOMA_AGENT
    if (mode==L"--agent" || mode==L"--mcp" || mode==L"--mcp-config" || mode==L"--mcp-http" ||
        mode==L"--cli" || mode==L"--version" || mode==L"--help" || mode==L"--agent-doubao" || mode==L"--agent-install" || mode==L"--agent-copy") {
        try { result=agentMain(argc,argv); } catch (...) { result=3; }
        LocalFree(argv);
        OleUninitialize();
        return result;
    }
    editor=mode==L"--editor";
    if(editor) {
        int i=2;
        if(i<argc && std::wstring(argv[i])==L"--portable") { portable=true; ++i; }
        for(;i<argc;++i) {
            std::error_code ec;
            auto path=fs::absolute(argv[i],ec);
            if(ec || !fs::is_regular_file(path,ec) || !supported(path)) {
                LocalFree(argv);
                OleUninitialize();
                return 2;
            }
            startupPhotos.push_back(std::move(path));
        }
    }
#endif
    LocalFree(argv);
#ifdef KOMA_WINDOWS_SMOKE
    const auto test=mode==L"--self-test-tools"?Test::Tools:mode==L"--self-test"?Test::First:mode==L"--self-test-reopen"?Test::Reopen:
                    mode==L"--self-test-interrupt"?Test::Interrupt:mode==L"--self-test-recover"?Test::Recover:
                    mode==L"--self-test-confirm"?Test::Confirm:Test::Off;
#else
    const auto test=Test::Off;
#endif
    if (!editor && argc>1 && (argc!=2 || (test==Test::Off && !portable))) { OleUninitialize(); return 2; }
    try {
        Desktop host;
#ifdef KOMA_AGENT
        if(editor) host.requestEditor(std::move(startupPhotos));
#endif
        result=host.run(instance,show,test,portable);
    } catch (const std::exception& e) {
        if (test==Test::Off) MessageBoxW(nullptr,wide(e.what()).c_str(),L"Koma",MB_ICONERROR|MB_OK);
    }
    OleUninitialize();
    return result;
}
