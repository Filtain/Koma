#pragma once
#include <string>
#import "KomaAgentProtocol.hpp"

namespace KomaAgentHttp {

std::string randomHexToken(size_t numBytes = 24);
int serveStreamableHttp(
    uint16_t requestedPort,
    const std::string& token,
    NSString* toolsetName,
    bool images,
    bool editor,
    NSArray* tools,
    KomaAgent::Handler handler
);
} // namespace KomaAgentHttp
