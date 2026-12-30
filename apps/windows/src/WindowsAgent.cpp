#include "WindowsAgent.hpp"
#include "WindowsAgentIds.h"
#include "koma_preview_color.hpp"
#include <cstdio>
#include <io.h>
#include <fcntl.h>
#include <numeric>

namespace koma::windows {
using namespace studio;
namespace {
struct Setup {
    bool copy,editor,images=true,custom=false;
    int client=0,tools=0;
};
INT_PTR CALLBACK setupDialog(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    if (message==WM_INITDIALOG) {
        auto* setup=reinterpret_cast<Setup*>(lp);
        SetWindowLongPtrW(window,DWLP_USER,lp);
        SetWindowTextW(window,setup->copy ? L"Koma Agent · 复制连接配置" : L"Koma Agent · 连接 AI 助手");
        SetDlgItemTextW(window,IDC_AGENT_CLIENT_LABEL,L"客户端");
        SetDlgItemTextW(window,IDC_AGENT_TOOLS_LABEL,L"工具集");
        SetDlgItemTextW(window,IDC_AGENT_IMAGES,L"开启视觉预览与取色（纯文本模型可关闭）");
        SetDlgItemTextW(window,IDC_AGENT_EDITOR,L"在客户端提供编辑窗口工具");
        SetDlgItemTextW(window,IDC_AGENT_FOLDERS,L"自定义读取与导出目录");
        SetDlgItemTextW(window,IDC_AGENT_DETAILS,GetWindow(window,GW_OWNER)
            ? L"编辑窗口需单独确认授权。仅配置后台工具不会撤销已有授权。"
            : L"编辑窗口需在 Koma 文件菜单中单独授权。");
        SetDlgItemTextW(window,IDOK,L"继续");
        SetDlgItemTextW(window,IDCANCEL,L"取消");
        const wchar_t* clients[]={setup->copy ? L"通用 MCP 配置" : L"自动检测本机客户端",
            L"Claude Desktop / Claude Code",L"Codex Desktop / CLI",L"Cursor",L"WorkBuddy / CodeBuddy",
            L"DeepSeek Harness / DSH NEXT",L"豆包工作台（本机 HTTP）",L"Gemini CLI",L"OpenCode CLI"};
        for (auto item:clients)
            SendDlgItemMessageW(window,IDC_AGENT_CLIENT,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item));
        for (auto item:{L"全部工具（后台 9 / 窗口 28）",L"精简核心（后台 6 / 窗口 10）",L"图库与批量导出（后台 5 / 窗口 12）"})
            SendDlgItemMessageW(window,IDC_AGENT_TOOLS,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item));
        SendDlgItemMessageW(window,IDC_AGENT_CLIENT,CB_SETCURSEL,0,0);
        SendDlgItemMessageW(window,IDC_AGENT_TOOLS,CB_SETCURSEL,0,0);
        CheckDlgButton(window,IDC_AGENT_IMAGES,BST_CHECKED);
        CheckDlgButton(window,IDC_AGENT_EDITOR,setup->editor ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    }
    if (message!=WM_COMMAND) return FALSE;
    if (LOWORD(wp)==IDCANCEL) { EndDialog(window,IDCANCEL); return TRUE; }
    if (LOWORD(wp)!=IDOK) return FALSE;
    auto* setup=reinterpret_cast<Setup*>(GetWindowLongPtrW(window,DWLP_USER));
    setup->client=int(SendDlgItemMessageW(window,IDC_AGENT_CLIENT,CB_GETCURSEL,0,0));
    setup->tools=int(SendDlgItemMessageW(window,IDC_AGENT_TOOLS,CB_GETCURSEL,0,0));
    setup->editor=IsDlgButtonChecked(window,IDC_AGENT_EDITOR)==BST_CHECKED;
    setup->images=IsDlgButtonChecked(window,IDC_AGENT_IMAGES)==BST_CHECKED;
    setup->custom=IsDlgButtonChecked(window,IDC_AGENT_FOLDERS)==BST_CHECKED;
    EndDialog(window,IDOK);
    return TRUE;
}
std::unique_ptr<Renderer> gpu;
Bytes rgba;
Renderer& renderer() {
    if (!gpu) gpu=std::make_unique<Renderer>();
    return *gpu;
}
Statistics analyzePhoto(const Path& path,SceneDescriptor* scene=nullptr) {
    auto image=decode(path,360);
    float ev=cf_compute_scene_metering_ev_for_version(image.pixels.data(),image.width,image.height,image.raw,CF_RENDER_VERSION);
    return photoStatistics(image,ev,scene);
}
Json measure(const Image& img,bool pixels,const Statistics& stats) {
    if (!stats.valid) throw std::runtime_error("Cannot analyze image");
    CFHistogramData hist{};
    compute_histogram(img.pixels.data(),img.width,img.height,ColorSpace::SRGB,hist);
    double sum=0;
    for (int i=0;i<256;++i) sum+=double(hist.luma[i])*i;
    Json d=diagnostics(stats,hist.luma,hist.total_pixels);
    Json result={{"width",img.width},{"height",img.height},{"diagnostics",d},{"meanLuma",sum/(255.*hist.total_pixels)},
                 {"shadowClipPct",hist.shadow_clip_pct},{"highlightClipPct",hist.highlight_clip_pct}};
    if (pixels) {
        rgba.resize(img.pixels.size());
        for (size_t i=0;i<rgba.size();++i) rgba[i]=uint8_t(unit_sample(img.pixels[i])*255+.5f);
        // Private, synchronous in-process buffer. Python copies before its next call.
        result["_pixels"]=reinterpret_cast<uintptr_t>(rgba.data());
    }
    return result;
}
Json dispatch(const Json& q) {
    auto op=text(q,"op");
    auto& a=field(q,"args");
    auto& doc=field(q,"edit");
    auto path=fs::u8path(text(q,"path"));
    auto out=fs::u8path(text(q,"destination"));
    if (op=="setup") return agentSetup(nullptr,number(q,"copy")!=0,false);
    if(op=="chooseFolder") {
        auto folders=choosePhotos(nullptr,true,true);
        return {{"directory",folders.empty()?std::string{}:folders.front().u8string()}};
    }
    if (op=="editor") return editorRequest(q);
    if (op=="lut") {
        renderer().exportLut(doc,out,int(number(a,"size",33)),text(a,"colorSpace")=="displayP3",text(a,"title","Koma"));
        return {{"bytes",fs::file_size(out)}};
    }
    if (op=="rank") {
        std::vector<Candidate> candidates;
        Json scored=Json::array();
        for (const auto& row:field(q,"rows")) {
            try {
                catalog::Photo p;
                p.id=text(row,"photoId"); p.filename=text(row,"filename");
                p.raw=number(row,"isRaw")!=0;
                SceneDescriptor scene;
                auto stats=analyzePhoto(fs::u8path(text(row,"path")),number(q,"cluster") ? &scene : nullptr);
                auto candidate=describe(p,stats,number(q,"live")!=0);
                if (number(q,"cluster")) {
                    candidate.scene=scene;
                    candidates.push_back(std::move(candidate));
                }
                else {
                    candidate.score["contrast"]=std::round(stats.contrast*1000.)/1000.;
                    candidate.score["p50"]=std::round(stats.p50*1000.)/1000.;
                    scored.push_back(std::move(candidate.score));
                }
            } catch(const std::exception&) {}
        }
        if (number(q,"cluster")) return groupBursts(candidates,number(a,"distanceThreshold",.55));
        std::stable_sort(scored.begin(),scored.end(),[](const Json& x,const Json& y){
            return number(x,"overallScore")>number(y,"overallScore");
        });
        return {{"evaluatedCount",scored.size()},{"ranked",scored}};
    }
    catalog::Photo p;
    try { p=inspect(path); }
    catch (const std::exception& e) {return agentError("decode_failed",e.what());}
    if (op=="mask") return {{"raster",agentSelection(p,number(q,"kind")==6)}};
    if (op=="export") {
        auto result=renderer().agentExport(p,doc,out,a);
        // Some RAW containers are only understood by the isolated LibRaw
        // helper. Pass capture fields, never the catalog entry or source path.
        if (p.raw && number(a,"keepMetadata",1))
            result["_capture"]={{"camera",p.camera},{"lens",p.lens},{"iso",p.iso},{"focal",p.focalMm},
                                {"aperture",p.aperture},{"shutter",p.shutter},{"date",p.capturedAt}};
        return result;
    }
    if (op=="exif") {
        // The Studio metadata object includes paths, ratings and catalog IDs.
        // Limit the public EXIF result to capture information, including RAWs
        // for which only the native helper can extract the camera settings.
        const auto info=metadata(p);
        auto exif=a.at("exif");
        for (const char* key:{"camera","lens","focal","aperture","iso"})
            if (!exif.contains(key) && !text(info,key).empty()) exif[key]=info.at(key);
        if (p.raw && !exif.contains("date") && !text(info,"date").empty()) exif["date"]=info.at("date");
        if (p.focalMm>0 && !exif.contains("focalMm")) exif["focalMm"]=p.focalMm;
        if (p.aperture>0 && !exif.contains("fNumber")) exif["fNumber"]=p.aperture;
        if (!p.shutter.empty() && !exif.contains("shutter")) exif["shutter"]=p.shutter+"s";
        // WIC does not expose all EXIF IFDs (notably PNG eXIf). Resolve
        // the lens only after merging those tags, without decoding a preview.
        p.camera=text(exif,"camera");
        p.lens=text(exif,"lens");
        p.focalMm=number(exif,"focalMm");
        p.aperture=number(exif,"fNumber");
        auto lens=Renderer::lensProfile(p,number(a,"subjectDistance",1000));
        if (lens.contains("opticalProfile")) {
            auto& profile=lens.at("opticalProfile");
            for (auto key:{"distParams","tcaParams","vigParams"})
                if (field(profile,key).empty()) profile.erase(key);
        }
        return {{"exif",exif},{"lensProfile",lens},{"colorProfile",text(a,"colorProfile")},
                {"width",p.width},{"height",p.height},{"isRaw",p.raw},{"targetFilename",p.filename}};
    }
    auto data=Renderer::prepare(p,unsigned(number(q,"edge",1600)));
    auto& r=renderer();
    r.activate(data);
    if(op=="auto") return r.analyze(a,nullptr,[]{return true;});
    Image image;
    Statistics stats;
    r.render(doc,0,nullptr,CF_SOFT_PROOF_NONE,&image,&stats);
    auto result=measure(image,number(q,"pixels")!=0,stats);
    if (number(a,"includeDelta") || text(a,"visualMode")=="compare") {
        result["deltaFromOriginal"]=diagnosticDelta(stats,analyzePhoto(path));
    }
    if (!text(q,"reference").empty()) {
        // Match the edited and cropped image the agent actually inspected.
        // The reference path is resolved by the folder boundary in Python.
        auto ref=analyzePhoto(fs::u8path(text(q,"reference")));
        auto match=r.analyze(a,&ref,[]{return true;},&stats);
        for (const char* key:{"summary","delta","proposals"}) result[key]=std::move(match.at(key));
        result["referenceDiagnostics"]=diagnostics(ref);
    }
    geometry::Plane<> plane(data->source.width,data->source.height,corrections(field(doc,"corrections")));
    for (auto& sample:field(a,"samples")) {
        auto pt=plane.source((2*(plane.left+plane.wide*number(sample,"x"))-1)*plane.scale,
                             (2*(plane.top+plane.high*number(sample,"y"))-1)*plane.scale);
        result["_source"].push_back({std::clamp((pt.x+1)*.5,0.,1.),std::clamp((pt.y+1)*.5,0.,1.)});
    }
    return result;
}
} // namespace

Json agentSetup(HWND owner,bool copy,bool editor) {
    Setup state{copy,editor};
    auto result=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_AGENT_SETUP),owner,
                                setupDialog,reinterpret_cast<LPARAM>(&state));
    if (result==-1) throw std::runtime_error("无法打开 Agent 设置");
    if (result!=IDOK) return Json::object();
    const char* clients[]={copy?"generic":"auto","claude","codex","cursor","workbuddy","deepseek","doubao","gemini","opencode"};
    const char* sets[]={"all","essential","catalog"};
    if (unsigned(state.client)>=std::size(clients) || unsigned(state.tools)>=std::size(sets)) return Json::object();
    return {{"client",clients[state.client]},{"toolset",sets[state.tools]},
            {"include_images",state.images},{"editor",state.editor},{"custom",state.custom}};
}

extern "C" __declspec(dllexport) const char* KomaAgentCall(const char* request) {
    static std::string response;
    Json result;
    try {result=dispatch(Json::parse(request));}
    catch (const std::invalid_argument& e) {result=agentError("invalid_edit",e.what());}
    catch (const std::exception& e) {result=agentError("operation_failed",e.what());}
    response=result.dump(-1,' ',false,Json::error_handler_t::replace);
    return response.c_str();
}

int agentMain(int argc,wchar_t** argv) {
    auto root=installPath(),runtime=root/L"runtime";
    // Capture redirected streams before attaching a console. GUI processes
    // may otherwise lose the parent's separate MCP input and output pipes.
    const DWORD ids[]={STD_INPUT_HANDLE,STD_OUTPUT_HANDLE,STD_ERROR_HANDLE};
    HANDLE streams[3]{};
    for(int i=0;i<3;++i) streams[i]=GetStdHandle(ids[i]);
    if(!streams[1] || streams[1]==INVALID_HANDLE_VALUE) AttachConsole(ATTACH_PARENT_PROCESS);
    auto crt=LoadLibraryExW(L"ucrtbase.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!crt) return 3;
    auto openFd=reinterpret_cast<int(__cdecl*)(intptr_t,int)>(GetProcAddress(crt,"_open_osfhandle"));
    auto dupFd=reinterpret_cast<int(__cdecl*)(int,int)>(GetProcAddress(crt,"_dup2"));
    auto closeFd=reinterpret_cast<int(__cdecl*)(int)>(GetProcAddress(crt,"_close"));
    if(!openFd || !dupFd || !closeFd) return 3;
    for(int i=0;i<3;++i) {
        auto h=streams[i];
        if(!h || h==INVALID_HANDLE_VALUE) h=GetStdHandle(ids[i]);
        if(!h || h==INVALID_HANDLE_VALUE || GetFileType(h)==FILE_TYPE_UNKNOWN)
            h=CreateFileW(L"NUL",i?GENERIC_WRITE:GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                          nullptr,OPEN_EXISTING,0,nullptr);
        HANDLE copy=nullptr;
        if(!DuplicateHandle(GetCurrentProcess(),h,GetCurrentProcess(),&copy,0,TRUE,DUPLICATE_SAME_ACCESS)) return 3;
        int fd=openFd(intptr_t(copy),_O_BINARY|(i?_O_WRONLY:_O_RDONLY));
        if(fd<0) return 3;
        if(fd!=i) {
            if(dupFd(fd,i)) return 3;
            closeFd(fd);
        }
    }
    auto dll=LoadLibraryExW((runtime/L"python313.dll").c_str(),nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    using Main=int(__cdecl*)(int,wchar_t**);
    auto run=dll?reinterpret_cast<Main>(GetProcAddress(dll,"Py_Main")):nullptr;
    if (!run) return 3;
    AddDllDirectory(runtime.c_str());
    bool cli=std::wstring(argv[1])==L"--cli" || std::wstring(argv[1])==L"--help" || std::wstring(argv[1])==L"--version";
    std::vector<std::wstring> args={(runtime/L"python.exe").wstring(),L"-I",L"-B",L"-X",L"utf8",
                                   (root/L"agent"/(cli?L"koma_cli.py":L"server.py")).wstring()};
    for(int i=std::wstring(argv[1])==L"--cli"?2:1;i<argc;++i) args.emplace_back(argv[i]);
    std::vector<wchar_t*> raw;
    for(auto& word:args) raw.push_back(word.data());
    raw.push_back(nullptr);
    int code=run(int(args.size()),raw.data());
    gpu.reset();
    return code;
}
} // namespace koma::windows
