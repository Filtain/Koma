#pragma once
#include "WindowsSession.hpp"
#include "WebView.hpp"
#include <deque>
#include <mutex>
#ifdef KOMA_WINDOWS_SMOKE
#include <fstream>
#endif

namespace koma::windows {
enum Command : UINT { Import=21,Folder,OpenCatalog,DefaultCatalog,RestoreCatalog,Backup,Save,Exit,Export,Undo,Redo,History,Language,WriteXmp,External,AgentInstall,AgentAllow,AgentReview,AgentConfig };
enum class Test { Off, First, Reopen, Interrupt, Recover, Confirm, Tools };
inline std::string encoded(const Json& value) {
    return value.dump(-1,' ',false,Json::error_handler_t::replace);
}
class Desktop {
public:
#ifdef KOMA_AGENT
    void requestEditor(std::vector<Path> files) {
        requestControl_=true;
        startupPhotos_=std::move(files);
    }
#endif
    int run(HINSTANCE instance,int show,Test test,bool portable);
    LRESULT handle(HWND window,UINT event,WPARAM wp,LPARAM lp);
    void problem(const std::string& why);
private:
    HWND window_=nullptr;
    HMODULE loader_=nullptr;
    ComPtr<ICoreWebView2Environment> env_;
    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> web_;
    std::unique_ptr<Session> session_;
    Path home_;
    Test test_=Test::Off;
    std::mutex lock_;
    std::deque<Task> pending_;
    bool stopped_=false,ready_=false,closing_=false,saving_=false;
    int code_=0;
#ifdef KOMA_WINDOWS_SMOKE
    int setupSmoke(Test test);
    unsigned testStep_=0;
    std::string testPhoto_;
    Json testPair_;
    Bytes testCatalog_;
    Json masks_=Json::array();
    void testTools(const std::string& method,const Json& payload);
    std::ofstream testLog_;
    ULONGLONG started_=0;
#endif
#ifdef KOMA_AGENT
    std::vector<Path> startupPhotos_;
    bool requestControl_=false;
    HANDLE agentPipe_=INVALID_HANDLE_VALUE;
    bool agentReview_=false,agentPending_=false,agentRemembered_=false;
    std::string agentInput_,agentOutput_;
    size_t agentSent_=0;
    ULONGLONG agentDeadline_=0;
    uint64_t agentSerial_=0;
    void agentRestore();
    void agentConnect(bool enable);
    void agentPreferences(bool allow,bool review);
    void agentToggle(bool temporary=false);
    void agentTick();
    void agentReset();
    void agentDispatch(Json request);
#endif
    void post(Task task);
    void drain();
    void initialize();
    void bind();
    void startFailure(const std::string& message);
    void request(ICoreWebView2WebResourceRequestedEventArgs* args);
    void response(ICoreWebView2WebResourceRequestedEventArgs* args,Blob bytes,const wchar_t* type);
    void notify(const std::string& method,const Json& payload);
    void command(UINT id);
    void withSaved(Task then);
    void evaluate(std::wstring script,std::function<void(Json)> result={});
    void closing();
#ifdef KOMA_WINDOWS_SMOKE
    void testEvent(const std::string& event,const Json& info);
    void testTick();
    void capture(Task done);
    void trace(const std::string& line) {
        if (testLog_) { testLog_<<line<<'\n'; testLog_.flush(); }
    }
#else
    void testEvent(const std::string&,const Json&) {}
    void testTick() {}
    void trace(const std::string&) {}
#endif
};

} // namespace koma::windows
