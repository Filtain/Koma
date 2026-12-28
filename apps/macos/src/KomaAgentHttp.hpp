#pragma once
#import "KomaAgentProtocol.hpp"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#include <atomic>
#include <cctype>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

// Zero-dependency loopback-only (127.0.0.1) Streamable HTTP MCP transport
// (MCP 2025-03-26 / 2025-11-25) for Doubao Workbench, WorkBuddy HTTP connectors,
// Coze local bridge, and HTTP-capable MCP clients.
namespace KomaAgentHttp {

static std::atomic<bool> gHttpStopRequested{false};

static void onStopSignal(int) {
    gHttpStopRequested.store(true);
}

static std::string randomHexToken(size_t numBytes = 24) {
    std::vector<uint8_t> bytes(numBytes);
    arc4random_buf(bytes.data(), bytes.size());
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(numBytes * 2);
    for (uint8_t b : bytes) {
        out.push_back(kHex[(b >> 4) & 0xF]);
        out.push_back(kHex[b & 0xF]);
    }
    return out;
}

static bool constantTimeEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
    }
    return diff == 0;
}

static std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string trimAscii(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

static bool isAllowedLocalHost(const std::string& hostHeader) {
    if (hostHeader.empty()) return true;
    std::string h = toLowerAscii(trimAscii(hostHeader));
    std::string name;
    if (!h.empty() && h.front() == '[') {
        auto rb = h.find(']');
        if (rb == std::string::npos) return false;
        name = h.substr(0, rb + 1);
    } else {
        auto colon = h.find(':');
        name = (colon == std::string::npos) ? h : h.substr(0, colon);
    }
    return name == "127.0.0.1" || name == "localhost" || name == "[::1]";
}

static bool isExactLocalHttpOrigin(const std::string& o, const char* base) {
    const size_t n = std::strlen(base);
    if (o.size() < n || o.compare(0, n, base) != 0) return false;
    if (o.size() == n) return true;
    if (o[n] != ':' || n + 1 >= o.size()) return false;
    for (size_t i = n + 1; i < o.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(o[i]))) return false;
    }
    return true;
}

static bool isAllowedOrigin(const std::string& originHeader) {
    if (originHeader.empty()) return true; // Non-browser desktop/CLI clients omit Origin
    std::string o = toLowerAscii(trimAscii(originHeader));
    if (o == "null") return true; // Local file / desktop webview origin
    if (isExactLocalHttpOrigin(o, "http://127.0.0.1") ||
        isExactLocalHttpOrigin(o, "https://127.0.0.1") ||
        isExactLocalHttpOrigin(o, "http://localhost") ||
        isExactLocalHttpOrigin(o, "https://localhost") ||
        isExactLocalHttpOrigin(o, "http://[::1]") ||
        isExactLocalHttpOrigin(o, "https://[::1]")) {
        return true;
    }
    auto startsWith = [&](const char* pfx) { return o.rfind(pfx, 0) == 0; };
    return startsWith("app://") ||
           startsWith("doubao://") ||
           startsWith("workbuddy://");
}

static bool sendAll(int fd, const void* data, size_t len) {
    const char* p = static_cast<const char*>(data);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

static void sendHttpResponse(
    int fd,
    int statusCode,
    const char* statusText,
    const std::string& contentType,
    const std::string& body,
    const std::string& extraHeaders = ""
) {
    std::string resp = "HTTP/1.1 " + std::to_string(statusCode) + " " + statusText + "\r\n";
    if (!contentType.empty()) {
        resp += "Content-Type: " + contentType + "\r\n";
    }
    resp += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    resp += "Cache-Control: no-store\r\n";
    resp += "X-Content-Type-Options: nosniff\r\n";
    resp += "Connection: close\r\n";
    if (!extraHeaders.empty()) resp += extraHeaders;
    resp += "\r\n";
    if (!sendAll(fd, resp.data(), resp.size())) return;
    if (!body.empty()) sendAll(fd, body.data(), body.size());
}

struct HttpRequest {
    std::string method;
    std::string path;
    std::unordered_map<std::string, std::string> headers;
    std::string body;
    bool tooLarge = false;
    bool valid = false;
};

static HttpRequest readHttpRequest(int fd) {
    HttpRequest req{};
    constexpr size_t kMaxHeaders = 32768;
    constexpr size_t kMaxBody = 1048576; // 1 MiB cap matching stdio
    std::string buf;
    buf.reserve(4096);
    char chunk[4096];
    size_t headerEnd = std::string::npos;

    while (headerEnd == std::string::npos) {
        ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
        if (n <= 0) return req;
        buf.append(chunk, static_cast<size_t>(n));
        headerEnd = buf.find("\r\n\r\n");
        if (buf.size() > kMaxHeaders && headerEnd == std::string::npos) {
            req.tooLarge = true;
            return req;
        }
    }

    const std::string headBlock = buf.substr(0, headerEnd);
    const size_t bodyStart = headerEnd + 4;

    // Parse request line
    size_t lineEnd = headBlock.find("\r\n");
    std::string reqLine = (lineEnd == std::string::npos) ? headBlock : headBlock.substr(0, lineEnd);
    size_t sp1 = reqLine.find(' ');
    if (sp1 == std::string::npos) return req;
    size_t sp2 = reqLine.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) return req;
    req.method = reqLine.substr(0, sp1);
    std::string rawTarget = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);
    size_t qpos = rawTarget.find('?');
    req.path = (qpos == std::string::npos) ? rawTarget : rawTarget.substr(0, qpos);

    // Parse headers
    size_t pos = (lineEnd == std::string::npos) ? headBlock.size() : (lineEnd + 2);
    while (pos < headBlock.size()) {
        size_t next = headBlock.find("\r\n", pos);
        std::string line = (next == std::string::npos) ? headBlock.substr(pos) : headBlock.substr(pos, next - pos);
        pos = (next == std::string::npos) ? headBlock.size() : (next + 2);
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string k = toLowerAscii(trimAscii(line.substr(0, colon)));
        std::string v = trimAscii(line.substr(colon + 1));
        req.headers[k] = v;
    }

    size_t contentLen = 0;
    auto itLen = req.headers.find("content-length");
    if (itLen != req.headers.end()) {
        char* endp = nullptr;
        unsigned long long parsed = std::strtoull(itLen->second.c_str(), &endp, 10);
        if (!endp || *endp != '\0' || parsed > kMaxBody) {
            req.tooLarge = true;
            return req;
        }
        contentLen = static_cast<size_t>(parsed);
    }

    req.body = buf.substr(bodyStart);
    while (req.body.size() < contentLen) {
        size_t need = contentLen - req.body.size();
        ssize_t n = recv(fd, chunk, std::min(sizeof(chunk), need), 0);
        if (n <= 0) return req;
        req.body.append(chunk, static_cast<size_t>(n));
    }
    if (req.body.size() > contentLen) req.body.resize(contentLen);
    req.valid = true;
    return req;
}

static int serveStreamableHttp(
    uint16_t requestedPort,
    const std::string& token,
    NSString* toolsetName,
    bool images,
    bool editor,
    NSArray* tools,
    KomaAgent::Handler handler
) {
    gHttpStopRequested.store(false);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, onStopSignal);
    signal(SIGTERM, onStopSignal);

    int serverFd = socket(AF_INET, SOCK_STREAM, 0);
    if (serverFd < 0) {
        fprintf(stderr, "Koma HTTP MCP: failed to create socket.\n");
        return 2;
    }
    int yes = 1;
    setsockopt(serverFd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(requestedPort);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // Strictly 127.0.0.1 ONLY!
    if (bind(serverFd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        fprintf(stderr, "Koma HTTP MCP: failed to bind 127.0.0.1:%u.\n", requestedPort);
        close(serverFd);
        return 2;
    }
    if (listen(serverFd, 16) != 0) {
        fprintf(stderr, "Koma HTTP MCP: listen() failed.\n");
        close(serverFd);
        return 2;
    }

    socklen_t addrLen = sizeof(addr);
    if (getsockname(serverFd, reinterpret_cast<struct sockaddr*>(&addr), &addrLen) != 0) {
        close(serverFd);
        return 2;
    }
    const uint16_t boundPort = ntohs(addr.sin_port);
    const std::string baseUrl = "http://127.0.0.1:" + std::to_string(boundPort);
    const std::string mcpUrl = baseUrl + "/mcp";
    const std::string healthUrl = baseUrl + "/health";

    // Emit machine-readable readiness JSON on stdout (one line, flushed immediately).
    NSDictionary* ready = @{
        @"ok": @YES,
        @"transport": @"streamable-http",
        @"url": @(mcpUrl.c_str()),
        @"healthUrl": @(healthUrl.c_str()),
        @"port": @(boundPort),
        @"token": @(token.c_str()),
        @"toolset": toolsetName ?: @"all",
        @"tools": @(tools.count),
        @"editor": @(editor),
        @"includeImages": @(images)
    };
    NSData* readyData = [NSJSONSerialization dataWithJSONObject:ready options:NSJSONWritingWithoutEscapingSlashes error:nil];
    if (readyData) {
        fwrite(readyData.bytes, 1, readyData.length, stdout);
        putchar('\n');
        fflush(stdout);
    }

    // Session state table keyed by Mcp-Session-Id (plus a fallback phase for stateless HTTP clients).
    std::unordered_map<std::string, KomaAgent::Phase> sessions;
    KomaAgent::Phase defaultPhase = KomaAgent::Phase::New;

    while (!gHttpStopRequested.load()) {
        struct pollfd pfd{};
        pfd.fd = serverFd;
        pfd.events = POLLIN;
        int sel = poll(&pfd, 1, 250); // 250ms poll for responsive SIGINT/SIGTERM exit, no FD_SETSIZE cap
        if (sel <= 0 || !(pfd.revents & POLLIN)) continue;

        struct sockaddr_in clientAddr{};
        socklen_t clientLen = sizeof(clientAddr);
        int clientFd = accept(serverFd, reinterpret_cast<struct sockaddr*>(&clientAddr), &clientLen);
        if (clientFd < 0) continue;

        struct timeval ioTimeout{};
        ioTimeout.tv_sec = 10;
        ioTimeout.tv_usec = 0;
        setsockopt(clientFd, SOL_SOCKET, SO_RCVTIMEO, &ioTimeout, sizeof(ioTimeout));
        setsockopt(clientFd, SOL_SOCKET, SO_SNDTIMEO, &ioTimeout, sizeof(ioTimeout));

        @autoreleasepool {
            HttpRequest req = readHttpRequest(clientFd);
            if (req.tooLarge) {
                sendHttpResponse(clientFd, 413, "Payload Too Large", "application/json", "{\"error\":\"Payload exceeds 1 MiB\"}");
                close(clientFd);
                continue;
            }
            if (!req.valid) {
                sendHttpResponse(clientFd, 400, "Bad Request", "application/json", "{\"error\":\"Malformed HTTP request\"}");
                close(clientFd);
                continue;
            }

            // DNS rebinding & cross-site browser CSRF guard
            std::string hostHdr = req.headers.count("host") ? req.headers["host"] : "";
            std::string originHdr = req.headers.count("origin") ? req.headers["origin"] : "";
            if (!isAllowedLocalHost(hostHdr) || !isAllowedOrigin(originHdr)) {
                sendHttpResponse(clientFd, 403, "Forbidden", "application/json", "{\"error\":\"Origin or Host rejected\"}");
                close(clientFd);
                continue;
            }

            std::string corsHeaders;
            if (!originHdr.empty()) {
                corsHeaders += "Access-Control-Allow-Origin: " + originHdr + "\r\n";
                corsHeaders += "Access-Control-Allow-Methods: POST, DELETE, GET, OPTIONS\r\n";
                corsHeaders += "Access-Control-Allow-Headers: Content-Type, Authorization, Mcp-Session-Id, MCP-Protocol-Version\r\n";
                corsHeaders += "Access-Control-Expose-Headers: Mcp-Session-Id\r\n";
            }

            if (req.method == "OPTIONS") {
                sendHttpResponse(clientFd, 204, "No Content", "", "", corsHeaders);
                close(clientFd);
                continue;
            }

            if (req.path == "/health" && req.method == "GET") {
                NSDictionary* health = @{
                    @"ok": @YES,
                    @"server": @"koma",
                    @"version": [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ?: @"1.0.0",
                    @"transport": @"streamable-http",
                    @"toolset": toolsetName ?: @"all",
                    @"tools": @(tools.count),
                    @"editor": @(editor),
                    @"includeImages": @(images)
                };
                NSData* hdata = [NSJSONSerialization dataWithJSONObject:health options:NSJSONWritingWithoutEscapingSlashes error:nil];
                std::string body = hdata ? std::string(static_cast<const char*>(hdata.bytes), hdata.length) : "{}";
                sendHttpResponse(clientFd, 200, "OK", "application/json; charset=utf-8", body, corsHeaders);
                close(clientFd);
                continue;
            }

            if (req.path != "/mcp" && req.path != "/") {
                sendHttpResponse(clientFd, 404, "Not Found", "application/json", "{\"error\":\"Use POST /mcp or GET /health\"}", corsHeaders);
                close(clientFd);
                continue;
            }

            // Require Bearer Token authentication on /mcp
            if (!token.empty()) {
                std::string auth = req.headers.count("authorization") ? req.headers["authorization"] : "";
                const std::string prefix = "Bearer ";
                bool authed = false;
                if (auth.size() > prefix.size() && strncasecmp(auth.c_str(), prefix.c_str(), prefix.size()) == 0) {
                    std::string provided = trimAscii(auth.substr(prefix.size()));
                    authed = constantTimeEquals(provided, token);
                }
                if (!authed) {
                    sendHttpResponse(clientFd, 401, "Unauthorized", "application/json",
                                     "{\"error\":\"Missing or invalid Authorization: Bearer token\"}",
                                     corsHeaders + "WWW-Authenticate: Bearer realm=\"koma-mcp\"\r\n");
                    close(clientFd);
                    continue;
                }
            }

            if (req.method == "GET") {
                // Per MCP Streamable HTTP spec: return 405 when endpoint does not open a standalone SSE stream.
                sendHttpResponse(clientFd, 405, "Method Not Allowed", "application/json",
                                 "{\"error\":\"Streamable HTTP endpoint accepts POST /mcp and DELETE /mcp\"}",
                                 corsHeaders + "Allow: POST, DELETE, OPTIONS\r\n");
                close(clientFd);
                continue;
            }

            if (req.method == "DELETE") {
                auto itSid = req.headers.find("mcp-session-id");
                if (itSid != req.headers.end() && !itSid->second.empty()) {
                    sessions.erase(itSid->second);
                }
                sendHttpResponse(clientFd, 204, "No Content", "", "", corsHeaders);
                close(clientFd);
                continue;
            }

            if (req.method != "POST") {
                sendHttpResponse(clientFd, 405, "Method Not Allowed", "application/json",
                                 "{\"error\":\"Method not allowed\"}",
                                 corsHeaders + "Allow: POST, DELETE, OPTIONS\r\n");
                close(clientFd);
                continue;
            }

            NSData* raw = [NSData dataWithBytes:req.body.data() length:req.body.size()];
            id parsed = raw.length ? [NSJSONSerialization JSONObjectWithData:raw options:NSJSONReadingFragmentsAllowed error:nil] : nil;

            std::string sid = req.headers.count("mcp-session-id") ? trimAscii(req.headers["mcp-session-id"]) : "";
            std::string responseExtra = corsHeaders;
            bool emitSessionHeader = false;

            auto handleOne = [&](id item) -> NSDictionary* {
                BOOL isInit = [item isKindOfClass:NSDictionary.class] && [item[@"method"] isEqual:@"initialize"];
                if (isInit) {
                    if (sid.empty()) sid = randomHexToken(16);
                    if (sessions.size() > 64) sessions.clear();
                    sessions[sid] = KomaAgent::Phase::New;
                    emitSessionHeader = true;
                    NSDictionary* initReply = KomaAgent::route(item, true, sessions[sid], tools, handler, editor, images);
                    if (initReply && initReply[@"result"]) {
                        // Also mark defaultPhase ready so stateless HTTP clients that omit Mcp-Session-Id
                        // on follow-up tools/list or tools/call requests still work seamlessly.
                        defaultPhase = KomaAgent::Phase::Ready;
                    }
                    return initReply;
                }
                if (!sid.empty()) {
                    auto it = sessions.find(sid);
                    if (it != sessions.end()) {
                        emitSessionHeader = true;
                        return KomaAgent::route(item, true, it->second, tools, handler, editor, images);
                    }
                    // Allow seamless reconnect for clients that persist a stale Mcp-Session-Id across restarts
                    if (sessions.size() > 64) sessions.clear();
                    sessions[sid] = KomaAgent::Phase::Ready;
                    emitSessionHeader = true;
                    return KomaAgent::route(item, true, sessions[sid], tools, handler, editor, images);
                }
                // Stateless client without Mcp-Session-Id
                return KomaAgent::route(item, true, defaultPhase, tools, handler, editor, images);
            };

            if ([parsed isKindOfClass:NSArray.class]) {
                NSMutableArray* replies = [NSMutableArray array];
                for (id item in (NSArray*)parsed) {
                    NSDictionary* r = handleOne(item);
                    if (r) [replies addObject:r];
                }
                if (emitSessionHeader && !sid.empty()) responseExtra += "Mcp-Session-Id: " + sid + "\r\n";
                if (!replies.count) {
                    sendHttpResponse(clientFd, 202, "Accepted", "", "", responseExtra);
                } else {
                    NSData* rdata = [NSJSONSerialization dataWithJSONObject:replies options:NSJSONWritingWithoutEscapingSlashes error:nil];
                    std::string out = rdata ? std::string(static_cast<const char*>(rdata.bytes), rdata.length) : "[]";
                    sendHttpResponse(clientFd, 200, "OK", "application/json; charset=utf-8", out, responseExtra);
                }
            } else {
                NSDictionary* r = handleOne(parsed);
                if (emitSessionHeader && !sid.empty()) responseExtra += "Mcp-Session-Id: " + sid + "\r\n";
                if (!r) {
                    sendHttpResponse(clientFd, 202, "Accepted", "", "", responseExtra);
                } else {
                    NSData* rdata = [NSJSONSerialization dataWithJSONObject:r options:NSJSONWritingWithoutEscapingSlashes error:nil];
                    std::string out = rdata ? std::string(static_cast<const char*>(rdata.bytes), rdata.length) : "{}";
                    sendHttpResponse(clientFd, 200, "OK", "application/json; charset=utf-8", out, responseExtra);
                }
            }
            close(clientFd);
        }
    }

    close(serverFd);
    return 0;
}

} // namespace KomaAgentHttp
