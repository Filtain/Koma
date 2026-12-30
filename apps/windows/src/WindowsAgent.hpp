#pragma once
#include "WindowsRender.hpp"

namespace koma::windows {
int agentMain(int argc,wchar_t** argv);
Json agentSetup(HWND owner,bool copy,bool editor);
Json editorRequest(const Json& request);
std::string agentSelection(const catalog::Photo& photo,bool sky);
inline Json agentError(const std::string& code,const std::string& message) {
    return {{"ok",false},{"error",{{"code",code},{"message",message}}}};
}
}
