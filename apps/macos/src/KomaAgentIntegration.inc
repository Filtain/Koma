// KomaAgentIntegration.inc — Desktop AI Agent / MCP config builders,
// loopback Streamable HTTP server lifecycle, 1-click GUI installer & CLI installer.
#include <poll.h>

@interface ChromaFilmAppDelegate (KomaAgentIntegration)
- (void)stopLocalHttpMcpServer;
- (BOOL)startLocalHttpMcpServerForSource:(NSURL*)source output:(NSURL*)output
                                  images:(BOOL)images editor:(BOOL)editor
                                 toolset:(NSString*)toolset;
- (void)menuToggleHttpMcp:(id)sender;
- (void)menuInstallCli:(id)sender;
- (void)menuAgentConfig:(id)sender;
@end

static NSString* tomlQuote(NSString* s) {
    NSString* esc = [s stringByReplacingOccurrencesOfString:@"\\" withString:@"\\\\"];
    esc = [esc stringByReplacingOccurrencesOfString:@"\"" withString:@"\\\""];
    return [NSString stringWithFormat:@"\"%@\"", esc];
}

static NSString* yamlSingleQuote(NSString* s) {
    NSString* esc = [s stringByReplacingOccurrencesOfString:@"'" withString:@"''"];
    return [NSString stringWithFormat:@"'%@'", esc];
}

static NSString* deepseekHarnessYaml(NSString* exe, NSArray<NSString*>* args, BOOL includeImages) {
    NSMutableString* yaml = [NSMutableString string];
    [yaml appendString:@"# Merge into ~/.dsh/profiles/desktop/cordis.patch.yml (DSH NEXT Desktop) or ~/.dsh/profiles/web/cordis.patch.yml\n"];
    if (!includeImages) {
        [yaml appendString:@"# Mode 2 (Data-Only Fallback): for text-only models without vision — relies on numerical telemetry only; results are more limited than vision models.\n"];
    } else {
        [yaml appendString:@"# Mode 1 (Recommended · Dual-Track Vision): for vision-capable models (e.g. deepseek-flash) — sees rendered visuals + numerical telemetry for best results.\n"];
    }
    [yaml appendString:@"- insert:\n"];
    [yaml appendString:@"    - id: mcp-koma\n"];
    [yaml appendString:@"      name: '@deepseek-ai/dsh-mcp-client'\n"];
    [yaml appendString:@"      config:\n"];
    [yaml appendString:@"        serverName: koma\n"];
    [yaml appendString:@"        transport: stdio\n"];
    [yaml appendFormat:@"        command: %@\n", yamlSingleQuote(exe)];
    [yaml appendString:@"        args:\n"];
    for (NSString* a in args) {
        [yaml appendFormat:@"          - %@\n", yamlSingleQuote(a)];
    }
    return yaml;
}

static NSArray<NSString*>* agentStdioArgs(NSURL* source, NSURL* output, BOOL images, BOOL editor, NSString* toolset) {
    NSMutableArray* args=[@[@"--mcp",source.path,output.path] mutableCopy];
    if (images) [args addObject:@"--include-images"];
    if (editor) [args addObject:@"--editor"];
    if (toolset.length && ![toolset isEqualToString:@"all"]) {
        [args addObject:@"--toolset"];
        [args addObject:toolset];
    }
    return args;
}

static NSData* agentConfig(NSURL* source, NSURL* output, BOOL images, BOOL editor,
                           NSString* client=@"generic", NSString* toolset=@"all",
                           uint16_t httpPort=47219, NSString* httpToken=nil) {
    NSString* exe = NSBundle.mainBundle.executablePath;
    NSString* effectiveToolset = toolset.length ? toolset : @"all";
    NSArray<NSString*>* args = agentStdioArgs(source, output, images, editor, effectiveToolset);

    if ([client isEqualToString:@"codex"]) {
        NSMutableArray<NSString*>* quoted = [NSMutableArray arrayWithCapacity:args.count];
        for (NSString* a in args) [quoted addObject:tomlQuote(a)];
        NSString* toml = [NSString stringWithFormat:
            @"# Merge into ~/.codex/config.toml\n"
            @"[mcp_servers.koma]\n"
            @"command = %@\n"
            @"args = [%@]\n"
            @"startup_timeout_sec = 30\n"
            @"tool_timeout_sec = 180\n",
            tomlQuote(exe), [quoted componentsJoinedByString:@", "]];
        return [toml dataUsingEncoding:NSUTF8StringEncoding];
    }

    if ([client isEqualToString:@"workbuddy"]) {
        NSDictionary* server = @{@"type": @"stdio", @"command": exe, @"args": args};
        return [NSJSONSerialization dataWithJSONObject:@{@"mcpServers": @{@"koma": server}}
            options:NSJSONWritingPrettyPrinted|NSJSONWritingWithoutEscapingSlashes error:nil];
    }

    if ([client isEqualToString:@"doubao"]) {
        uint16_t port = httpPort ?: 47219;
        NSString* tok = httpToken.length ? httpToken : @"<replace-with-local-token>";
        NSString* dbToolset = [effectiveToolset isEqualToString:@"all"] ? @"essential" : effectiveToolset;
        NSString* url = [NSString stringWithFormat:@"http://127.0.0.1:%u/mcp", port];
        NSMutableArray* httpArgs = [@[@"--mcp-http", source.path, output.path] mutableCopy];
        if (images) [httpArgs addObject:@"--include-images"];
        if (editor) [httpArgs addObject:@"--editor"];
        [httpArgs addObjectsFromArray:@[@"--toolset", dbToolset, @"--port", [NSString stringWithFormat:@"%u", port], @"--token", tok]];
        NSDictionary* payload = @{
            @"client": @"doubao-workbench",
            @"transport": @"streamable-http",
            @"connector": @{
                @"name": @"koma",
                @"type": @"HTTP",
                @"url": url,
                @"headers": @{@"Authorization": [NSString stringWithFormat:@"Bearer %@", tok]}
            },
            @"mcpServers": @{
                @"koma": @{
                    @"type": @"streamable-http",
                    @"url": url,
                    @"headers": @{@"Authorization": [NSString stringWithFormat:@"Bearer %@", tok]}
                }
            },
            @"localServerCommand": @{@"command": exe, @"args": httpArgs}
        };
        return [NSJSONSerialization dataWithJSONObject:payload
            options:NSJSONWritingPrettyPrinted|NSJSONWritingWithoutEscapingSlashes error:nil];
    }

    if ([client isEqualToString:@"opencode"]) {
        NSMutableArray* cmd = [NSMutableArray arrayWithObject:exe];
        [cmd addObjectsFromArray:args];
        return [NSJSONSerialization dataWithJSONObject:@{@"mcp": @{@"koma": @{@"type": @"local", @"command": cmd}}}
            options:NSJSONWritingPrettyPrinted|NSJSONWritingWithoutEscapingSlashes error:nil];
    }

    if ([client isEqualToString:@"deepseek"]) {
        NSString* yaml = deepseekHarnessYaml(exe, args, images);
        return [yaml dataUsingEncoding:NSUTF8StringEncoding];
    }

    if ([client isEqualToString:@"all"]) {
        NSMutableArray<NSString*>* quoted = [NSMutableArray arrayWithCapacity:args.count];
        for (NSString* a in args) [quoted addObject:tomlQuote(a)];
        NSString* codexToml = [NSString stringWithFormat:
            @"[mcp_servers.koma]\ncommand = %@\nargs = [%@]\nstartup_timeout_sec = 30\ntool_timeout_sec = 180",
            tomlQuote(exe), [quoted componentsJoinedByString:@", "]];
        NSString* dshYaml = deepseekHarnessYaml(exe, args, images);
        uint16_t port = httpPort ?: 47219;
        NSString* tok = httpToken.length ? httpToken : @"<replace-with-local-token>";
        NSString* url = [NSString stringWithFormat:@"http://127.0.0.1:%u/mcp", port];
        NSDictionary* bundle = @{
            @"claude_and_cursor": @{@"mcpServers": @{@"koma": @{@"command": exe, @"args": args}}},
            @"workbuddy": @{@"mcpServers": @{@"koma": @{@"type": @"stdio", @"command": exe, @"args": args}}},
            @"codex_toml": codexToml,
            @"deepseek_harness_yaml": dshYaml,
            @"doubao_http": @{
                @"name": @"koma",
                @"type": @"HTTP",
                @"url": url,
                @"headers": @{@"Authorization": [NSString stringWithFormat:@"Bearer %@", tok]},
                @"recommendedToolset": @"essential"
            }
        };
        return [NSJSONSerialization dataWithJSONObject:bundle
            options:NSJSONWritingPrettyPrinted|NSJSONWritingWithoutEscapingSlashes error:nil];
    }

    NSDictionary* command=@{@"command":exe, @"args":args};
    return [NSJSONSerialization dataWithJSONObject:@{@"mcpServers":@{@"koma":command}}
        options:NSJSONWritingPrettyPrinted|NSJSONWritingWithoutEscapingSlashes error:nil];
}

@implementation ChromaFilmAppDelegate (KomaAgentIntegration)

- (void)stopLocalHttpMcpServer {
    if (self.httpMcpTask) {
        if (self.httpMcpTask.running) [self.httpMcpTask terminate];
        self.httpMcpTask = nil;
    }
    self.httpMcpUrl = nil;
    self.httpMcpToken = nil;
    if (self.httpMcpMenu) self.httpMcpMenu.state = NSControlStateValueOff;
}

- (BOOL)startLocalHttpMcpServerForSource:(NSURL*)source output:(NSURL*)output
                                  images:(BOOL)images editor:(BOOL)editor
                                 toolset:(NSString*)toolset {
    [self stopLocalHttpMcpServer];
    if (editor && ![self rememberEditorControl:YES]) return NO;

    uint8_t rawTok[24];
    arc4random_buf(rawTok, sizeof(rawTok));
    NSMutableString* token = [NSMutableString stringWithCapacity:48];
    for (size_t i = 0; i < sizeof(rawTok); ++i) [token appendFormat:@"%02x", rawTok[i]];

    NSTask* task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:NSBundle.mainBundle.executablePath];
    NSMutableArray<NSString*>* args = [@[@"--mcp-http", source.path, output.path] mutableCopy];
    if (images) [args addObject:@"--include-images"];
    if (editor) [args addObject:@"--editor"];
    [args addObjectsFromArray:@[@"--toolset", toolset.length ? toolset : @"essential", @"--port", @"0", @"--token", token]];
    task.arguments = args;
    NSPipe* outPipe = [NSPipe pipe];
    task.standardOutput = outPipe;
    task.standardError = NSFileHandle.fileHandleWithNullDevice;
    NSError* err = nil;
    if (![task launchAndReturnError:&err]) {
        [outPipe.fileHandleForReading closeFile];
        [outPipe.fileHandleForWriting closeFile];
        return NO;
    }
    [outPipe.fileHandleForWriting closeFile];

    // Read the first readiness JSON line with a bounded 3s poll timeout (never hangs main UI thread).
    NSFileHandle* fh = outPipe.fileHandleForReading;
    int rfd = fh.fileDescriptor;
    NSMutableData* lineData = [NSMutableData data];
    BOOL readyOk = NO;
    char buf[1024];
    for (int tries = 0; tries < 60; ++tries) {
        struct pollfd pfd{};
        pfd.fd = rfd;
        pfd.events = POLLIN;
        int pr = poll(&pfd, 1, 50);
        if (pr == 0) continue;
        if (pr < 0) break;
        ssize_t n = read(rfd, buf, sizeof(buf));
        if (n <= 0) break;
        [lineData appendBytes:buf length:static_cast<NSUInteger>(n)];
        if (lineData.length > 16384) break;
        const char* p = static_cast<const char*>(lineData.bytes);
        const void* nl = memchr(p, '\n', lineData.length);
        if (nl) {
            NSUInteger len = static_cast<NSUInteger>(static_cast<const char*>(nl) - p);
            NSDictionary* info = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:p length:len] options:0 error:nil];
            if ([info[@"ok"] boolValue] && [info[@"url"] isKindOfClass:NSString.class]) {
                self.httpMcpTask = task;
                self.httpMcpUrl = info[@"url"];
                self.httpMcpToken = token;
                if (self.httpMcpMenu) self.httpMcpMenu.state = NSControlStateValueOn;
                __weak ChromaFilmAppDelegate* weakSelf = self;
                task.terminationHandler = ^(NSTask* t) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        ChromaFilmAppDelegate* s = weakSelf;
                        if (s && s.httpMcpTask == t) {
                            s.httpMcpTask = nil;
                            s.httpMcpUrl = nil;
                            s.httpMcpToken = nil;
                            if (s.httpMcpMenu) s.httpMcpMenu.state = NSControlStateValueOff;
                        }
                    });
                };
                readyOk = YES;
            }
            break;
        }
    }
    [fh closeFile];
    if (readyOk) return YES;
    if (task.running) [task terminate];
    return NO;
}

- (void)menuToggleHttpMcp:(id)sender {
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    if (self.httpMcpTask && self.httpMcpTask.running) {
        NSAlert* alert = [NSAlert new];
        alert.messageText = en ? @"Local HTTP MCP Server Running" : @"本地 HTTP MCP 服务正在运行";
        alert.informativeText = [NSString stringWithFormat:
            @"URL: %@\nHeader: Authorization: Bearer %@\n\n%@",
            self.httpMcpUrl ?: @"", self.httpMcpToken ?: @"",
            en ? @"Paste into Doubao Workbench / WorkBuddy Custom HTTP Connector."
               : @"请粘贴到豆包工作台或 WorkBuddy 的「自定义 HTTP 连接器」。"];
        [alert addButtonWithTitle:(en ? @"Copy URL & Header" : @"复制地址与鉴权 Header")];
        [alert addButtonWithTitle:(en ? @"Stop Server" : @"停止服务")];
        [alert addButtonWithTitle:(en ? @"Close" : @"关闭")];
        NSModalResponse r = [alert runModal];
        if (r == NSAlertFirstButtonReturn) {
            NSString* text = [NSString stringWithFormat:@"URL: %@\nHeader Name: Authorization\nHeader Value: Bearer %@\n",
                self.httpMcpUrl ?: @"", self.httpMcpToken ?: @""];
            [NSPasteboard.generalPasteboard clearContents];
            [NSPasteboard.generalPasteboard setString:text forType:NSPasteboardTypeString];
            [self callJS:@"onToast" withDict:@{@"message": en ? @"Copied HTTP MCP URL & Bearer token" : @"已复制本地 HTTP MCP 地址与 Bearer Token"}];
        } else if (r == NSAlertSecondButtonReturn) {
            [self stopLocalHttpMcpServer];
            [self callJS:@"onToast" withDict:@{@"message": en ? @"Local HTTP MCP Server stopped" : @"已停止本地 HTTP MCP 服务"}];
        }
        return;
    }

    auto choose=[en](NSString* message, BOOL create) -> NSURL* {
        NSOpenPanel* panel=NSOpenPanel.openPanel;
        panel.canChooseFiles=NO;
        panel.canChooseDirectories=YES;
        panel.canCreateDirectories=create;
        panel.message=message;
        panel.prompt=en ? @"Choose" : @"选择";
        return [panel runModal]==NSModalResponseOK ? panel.URL : nil;
    };
    NSURL* source=choose(en ? @"Choose input folder for local HTTP MCP server:" : @"选择本地 HTTP MCP 可读取的照片目录：", NO);
    if (!source) return;
    NSURL* output=choose(en ? @"Choose output folder for local HTTP MCP server:" : @"选择本地 HTTP MCP 保存结果的目录：", YES);
    if (!output) return;
    if (![self startLocalHttpMcpServerForSource:source output:output images:YES editor:YES toolset:@"essential"]) {
        [self callJS:@"onToast" withDict:@{@"message": en ? @"Failed to start local HTTP MCP server" : @"启动本地 HTTP MCP 服务失败"}];
        return;
    }
    NSString* text = [NSString stringWithFormat:@"URL: %@\nHeader Name: Authorization\nHeader Value: Bearer %@\n",
        self.httpMcpUrl ?: @"", self.httpMcpToken ?: @""];
    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:text forType:NSPasteboardTypeString];
    [self callJS:@"onToast" withDict:@{@"message": en
        ? @"Local HTTP MCP started (127.0.0.1). URL & Bearer token copied."
        : @"本地 HTTP MCP 已启动（127.0.0.1），地址与 Bearer Token 已复制到剪贴板。"}];
}

- (NSArray<NSString*>*)detectedLocalAgentClients {
    NSFileManager* fm = NSFileManager.defaultManager;
    NSString* home = NSHomeDirectory();
    NSMutableArray<NSString*>* found = [NSMutableArray array];
    if ([fm fileExistsAtPath:[home stringByAppendingPathComponent:@".workbuddy"]] ||
        [fm fileExistsAtPath:[home stringByAppendingPathComponent:@".codebuddy"]] ||
        [fm fileExistsAtPath:@"/Applications/WorkBuddy.app"]) [found addObject:@"WorkBuddy"];
    if ([fm fileExistsAtPath:[home stringByAppendingPathComponent:@".dsh"]] ||
        [fm fileExistsAtPath:@"/Applications/DSH NEXT.app"]) [found addObject:@"DeepSeek Harness"];
    if ([fm fileExistsAtPath:[home stringByAppendingPathComponent:@".claude"]] ||
        [fm fileExistsAtPath:[home stringByAppendingPathComponent:@".claude.json"]] ||
        [fm fileExistsAtPath:[home stringByAppendingPathComponent:@"Library/Application Support/Claude"]] ||
        [fm fileExistsAtPath:@"/Applications/Claude.app"]) [found addObject:@"Claude"];
    if ([fm fileExistsAtPath:[home stringByAppendingPathComponent:@".cursor"]] ||
        [fm fileExistsAtPath:@"/Applications/Cursor.app"]) [found addObject:@"Cursor"];
    if ([fm fileExistsAtPath:[home stringByAppendingPathComponent:@".codex"]]) [found addObject:@"Codex"];
    if ([fm fileExistsAtPath:[home stringByAppendingPathComponent:@".gemini"]]) [found addObject:@"Gemini CLI"];
    if ([fm fileExistsAtPath:[home stringByAppendingPathComponent:@".config/opencode"]]) [found addObject:@"OpenCode"];
    if ([fm fileExistsAtPath:@"/Applications/Doubao.app"] ||
        [fm fileExistsAtPath:@"/Applications/豆包.app"] ||
        [fm fileExistsAtPath:[home stringByAppendingPathComponent:@".koma/doubao-http-mcp.json"]]) [found addObject:@"豆包工作台"];
    return found;
}

- (void)menuInstallCli:(id)sender {
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    NSString* binDir = [NSHomeDirectory() stringByAppendingPathComponent:@".local/bin"];
    NSString* target = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"cli/koma"];
    NSString* linkPath = [binDir stringByAppendingPathComponent:@"koma"];
    NSFileManager* fm = NSFileManager.defaultManager;
    if (![fm isReadableFileAtPath:target]) {
        [self callJS:@"onToast" withDict:@{@"message": en ? @"Bundled CLI tool not found in Koma.app" : @"未在应用包内找到命令行工具"}];
        return;
    }
    NSError* err = nil;
    [fm createDirectoryAtPath:binDir withIntermediateDirectories:YES attributes:nil error:&err];
    if ([fm fileExistsAtPath:linkPath] || [fm attributesOfItemAtPath:linkPath error:nil]) {
        [fm removeItemAtPath:linkPath error:nil];
    }
    if (![fm createSymbolicLinkAtPath:linkPath withDestinationPath:target error:&err]) {
        NSAlert* fail = [NSAlert new];
        fail.messageText = en ? @"CLI Installation Failed" : @"命令行工具安装失败";
        fail.informativeText = err.localizedDescription ?: @"";
        [fail runModal];
        return;
    }
    NSAlert* ok = [NSAlert new];
    ok.messageText = en ? @"Koma CLI Installed" : @"Koma 命令行工具已安装";
    ok.informativeText = [NSString stringWithFormat:en
        ? @"Installed symlink:\n%@\n\nTry in Terminal:\n  koma doctor\n  koma stocks\n  koma auto-grade photo.jpg -o graded.jpg\n\nIf Terminal says `command not found`, add this line to ~/.zshrc:\n  export PATH=\"$HOME/.local/bin:$PATH\""
        : @"已安装软链接：\n%@\n\n可在终端直接运行：\n  koma doctor\n  koma stocks\n  koma auto-grade photo.jpg -o graded.jpg\n\n如果终端提示找不到 koma，请在 ~/.zshrc 添加：\n  export PATH=\"$HOME/.local/bin:$PATH\"",
        linkPath];
    [ok addButtonWithTitle:(en ? @"Done" : @"完成")];
    [ok runModal];
    [self callJS:@"onToast" withDict:@{@"message": en ? @"Installed `koma` CLI to ~/.local/bin/koma" : @"已安装 `koma` 命令行工具到 ~/.local/bin/koma"}];
}

- (NSDictionary*)runBundledAgentInstallerWithClient:(NSString*)clientId
                                             source:(NSURL*)source
                                             output:(NSURL*)output
                                             images:(BOOL)images
                                             editor:(BOOL)editor
                                            toolset:(NSString*)toolset
                                              error:(NSString**)errorOut {
    NSString* script = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"agent/install_agent_integration.py"];
    if (![NSFileManager.defaultManager isReadableFileAtPath:script]) {
        if (errorOut) *errorOut = @"Bundled installer script not found inside Koma.app/Contents/Resources/agent/.";
        return nil;
    }
    NSString* py = @"/usr/bin/python3";
    if (![NSFileManager.defaultManager isExecutableFileAtPath:py]) py = @"/opt/homebrew/bin/python3";
    NSTask* task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:py];
    NSMutableArray<NSString*>* args = [@[
        script,
        @"--app", NSBundle.mainBundle.bundlePath,
        @"--input", source.path,
        @"--output", output.path,
        @"--client", clientId.length ? clientId : @"auto",
        @"--toolset", toolset.length ? toolset : @"all"
    ] mutableCopy];
    [args addObject:images ? @"--include-images" : @"--no-images"];
    [args addObject:editor ? @"--editor" : @"--no-editor"];
    task.arguments = args;
    NSPipe* outPipe = [NSPipe pipe];
    NSPipe* errPipe = [NSPipe pipe];
    task.standardOutput = outPipe;
    task.standardError = errPipe;
    NSError* launchErr = nil;
    if (![task launchAndReturnError:&launchErr]) {
        [outPipe.fileHandleForReading closeFile];
        [outPipe.fileHandleForWriting closeFile];
        [errPipe.fileHandleForReading closeFile];
        [errPipe.fileHandleForWriting closeFile];
        if (errorOut) *errorOut = launchErr.localizedDescription ?: @"Failed to launch installer.";
        return nil;
    }
    [outPipe.fileHandleForWriting closeFile];
    [errPipe.fileHandleForWriting closeFile];
    NSData* outData = [outPipe.fileHandleForReading readDataToEndOfFile];
    NSData* errData = [errPipe.fileHandleForReading readDataToEndOfFile];
    [outPipe.fileHandleForReading closeFile];
    [errPipe.fileHandleForReading closeFile];
    [task waitUntilExit];
    if (task.terminationStatus != 0) {
        NSString* errStr = [[NSString alloc] initWithData:errData encoding:NSUTF8StringEncoding];
        if (errorOut) *errorOut = errStr.length ? errStr : @"Installer exited with non-zero status.";
        return nil;
    }
    NSDictionary* parsed = [NSJSONSerialization JSONObjectWithData:outData options:0 error:nil];
    if (![parsed isKindOfClass:NSDictionary.class] || ![parsed[@"ok"] boolValue]) {
        if (errorOut) *errorOut = @"Unexpected installer output.";
        return nil;
    }
    return parsed;
}

- (void)menuAgentConfig:(id)sender {
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    NSUserDefaults* defs = NSUserDefaults.standardUserDefaults;
    NSString* defaultIn = [defs stringForKey:@"koma.agent.inputDir"]
        ?: [NSHomeDirectory() stringByAppendingPathComponent:@"Pictures/Koma-Input"];
    NSString* defaultOut = [defs stringForKey:@"koma.agent.outputDir"]
        ?: [NSHomeDirectory() stringByAppendingPathComponent:@"Pictures/Koma-Output"];
    NSArray<NSString*>* detected = [self detectedLocalAgentClients];
    NSString* detectedLine = detected.count
        ? [detected componentsJoinedByString:(en ? @", " : @"、")]
        : (en ? @"None detected yet (will generate standard configs)" : @"暂未检测到已安装目录（将生成通用配置）");

    NSAlert* alert=[NSAlert new];
    alert.messageText=en ? @"Connect Koma to AI Agents (1-Click Install)" : @"连接 AI 助手（一键安装与配置）";
    alert.informativeText=en
        ? [NSString stringWithFormat:@"Detected on this Mac: %@\nWorking Folders:\n  Input:  %@\n  Output: %@\n\nTwo Model Modes:\n• Vision Models (Recommended): Keep visual proofs ON — the model inspects BOTH curves/color metrics AND the real rendered photo for the best grading quality.\n• Text-Only Models (Limited): Turn visual proofs OFF — the model relies strictly on numerical data and cannot see the photo itself, so subjective quality is limited.",detectedLine,defaultIn,defaultOut]
        : [NSString stringWithFormat:@"本机已检测客户端：%@\n默认工作目录：\n  读取照片　%@\n  保存结果　%@\n\n接入模型分两种模式：\n• 视觉多模态模型（推荐，效果最佳）：保持勾选「实时视觉预览图」，模型既能分析曲线/色偏数据，又能亲自「看见」成片、对比图与局部细节。\n• 无视觉能力的纯文本模型（效果受限）：取消勾选「实时视觉预览图」，模型只能靠数值和曲线分析，看不到画面内容，效果可能达不到理想水准。",detectedLine,defaultIn,defaultOut];

    NSPopUpButton* clientPop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 420, 26) pullsDown:NO];
    [clientPop addItemsWithTitles:en
        ? @[@"Auto-Install to All Detected Clients (Recommended)",
            @"WorkBuddy / CodeBuddy (~/.workbuddy/mcp.json + Skill)",
            @"DeepSeek Harness / DSH NEXT (cordis.patch.yml + Skill)",
            @"Doubao Workbench (Start Local HTTP MCP + Launcher)",
            @"Claude Desktop & Code CLI (claude_desktop_config + ~/.claude.json)",
            @"Cursor (~/.cursor/mcp.json + Rule & Skill)",
            @"Codex Desktop & CLI (~/.codex/config.toml + Skill)",
            @"Gemini CLI (~/.gemini/settings.json + Skill)",
            @"OpenCode CLI (~/.config/opencode/opencode.json + Skill)"]
        : @[@"一键安装到本机全部已检测客户端（推荐）",
            @"腾讯 WorkBuddy / CodeBuddy（mcp.json + 技能）",
            @"DeepSeek Harness / DSH NEXT（desktop + web 技能）",
            @"豆包工作台（启动本地 HTTP MCP + 一键启动器）",
            @"Claude Desktop + Code CLI（双端配置 + 技能）",
            @"Cursor（~/.cursor/mcp.json + 规则与技能）",
            @"Codex Desktop + CLI（~/.codex/config.toml + 技能）",
            @"Gemini CLI（~/.gemini/settings.json + 技能）",
            @"OpenCode CLI（~/.config/opencode/opencode.json + 技能）"]];

    NSPopUpButton* toolsetPop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 420, 26) pullsDown:NO];
    [toolsetPop addItemsWithTitles:en
        ? @[@"All Tools (9 headless / 28 editor)", @"Essential Core (6 / 10 — recommended for Doubao)", @"Catalog & Batch (5 / 12)"]
        : @[@"全部工具（9 无头 / 28 窗口）", @"精简核心（6 / 10 工具 · 推荐豆包工作台）", @"图库与批量导出（5 / 12 工具）"]];

    NSButton* images=[NSButton checkboxWithTitle:(en ? @"Enable visual proofs (Recommended for vision models; uncheck for text-only models)" : @"开启实时视觉预览图与取色（推荐视觉模型，效果最佳；纯文本模型请取消勾选）") target:nil action:nil];
    images.state=NSControlStateValueOn;
    [images sizeToFit];
    NSButton* live=[NSButton checkboxWithTitle:(en ? @"Allow Agent to control editor window (remember approval)" : @"允许 Agent 控制编辑窗口并记住授权") target:nil action:nil];
    live.state=[self editorControlGranted] ? NSControlStateValueOn : NSControlStateValueOff;
    NSButton* customFolders=[NSButton checkboxWithTitle:(en ? @"Choose custom Input / Output folders instead of defaults" : @"自定义照片读取与导出目录（不勾选则自动使用上述默认目录）") target:nil action:nil];
    customFolders.state=NSControlStateValueOff;
    [customFolders sizeToFit];

    NSStackView* options=[NSStackView stackViewWithViews:@[clientPop, toolsetPop, images, live, customFolders]];
    options.orientation=NSUserInterfaceLayoutOrientationVertical;
    options.alignment=NSLayoutAttributeLeading;
    options.spacing=6;
    [options setFrameSize:options.fittingSize];
    alert.accessoryView=options;
    [alert addButtonWithTitle:(en ? @"1-Click Install" : @"一键自动安装")];
    [alert addButtonWithTitle:(en ? @"Copy Config Only" : @"仅复制配置")];
    [alert addButtonWithTitle:(en ? @"Cancel" : @"取消")];

    NSModalResponse resp = [alert runModal];
    if (resp == NSAlertThirdButtonReturn) return;

    NSURL* source = [NSURL fileURLWithPath:defaultIn isDirectory:YES];
    NSURL* output = [NSURL fileURLWithPath:defaultOut isDirectory:YES];
    if (customFolders.state == NSControlStateValueOn) {
        auto choose=[en](NSString* message, BOOL create) -> NSURL* {
            NSOpenPanel* panel=NSOpenPanel.openPanel;
            panel.canChooseFiles=NO;
            panel.canChooseDirectories=YES;
            panel.canCreateDirectories=create;
            panel.message=message;
            panel.prompt=en ? @"Choose" : @"选择";
            return [panel runModal]==NSModalResponseOK ? panel.URL : nil;
        };
        source = choose(en ? @"Choose the input folder that the Agent may read:" : @"选择允许 Agent 读取照片的文件夹：", YES);
        if (!source) return;
        output = choose(en ? @"Choose the output folder for previews and exports:" : @"选择保存预览和导出成片的文件夹：", YES);
        if (!output) return;
    } else {
        NSFileManager* fm = NSFileManager.defaultManager;
        [fm createDirectoryAtURL:source withIntermediateDirectories:YES attributes:nil error:nil];
        [fm createDirectoryAtURL:output withIntermediateDirectories:YES attributes:nil error:nil];
    }
    [defs setObject:source.path forKey:@"koma.agent.inputDir"];
    [defs setObject:output.path forKey:@"koma.agent.outputDir"];

    BOOL wantImages = (images.state == NSControlStateValueOn);
    BOOL editor = (live.state == NSControlStateValueOn);
    if (![self rememberEditorControl:editor]) return;

    NSArray* clientIds = @[@"auto", @"workbuddy", @"deepseek", @"doubao", @"claude", @"cursor", @"codex", @"gemini", @"opencode"];
    NSArray* toolsetIds = @[@"all", @"essential", @"catalog"];
    NSString* clientId = clientIds[std::min<NSInteger>(clientPop.indexOfSelectedItem, 8)];
    NSString* toolsetId = toolsetIds[std::min<NSInteger>(toolsetPop.indexOfSelectedItem, 2)];

    if (resp == NSAlertFirstButtonReturn) {
        // 1-Click Auto-Install directly into user's local AI clients (zero terminal!)
        NSString* errMsg = nil;
        NSDictionary* res = [self runBundledAgentInstallerWithClient:clientId source:source output:output
                                                              images:wantImages editor:editor toolset:toolsetId error:&errMsg];
        if (!res) {
            NSAlert* fail = [NSAlert new];
            fail.messageText = en ? @"Auto-Install Failed" : @"自动安装未完成";
            fail.informativeText = errMsg ?: (en ? @"Unknown error." : @"未知错误。");
            [fail runModal];
            return;
        }
        // For Doubao, also spin up the local Streamable HTTP server immediately and copy connector details.
        NSString* extraDoubao = @"";
        if ([clientId isEqualToString:@"doubao"]) {
            NSString* dbToolset = [toolsetId isEqualToString:@"all"] ? @"essential" : toolsetId;
            if ([self startLocalHttpMcpServerForSource:source output:output images:wantImages editor:editor toolset:dbToolset]) {
                NSString* clipStr = [NSString stringWithFormat:
                    @"URL: %@\nHeader Name: Authorization\nHeader Value: Bearer %@\n",
                    self.httpMcpUrl ?: @"", self.httpMcpToken ?: @""];
                [NSPasteboard.generalPasteboard clearContents];
                [NSPasteboard.generalPasteboard setString:clipStr forType:NSPasteboardTypeString];
                extraDoubao = [NSString stringWithFormat:en
                    ? @"\n\nLocal HTTP MCP Server is now RUNNING and copied to clipboard:\nURL: %@\nHeader: Authorization: Bearer %@"
                    : @"\n\n本地 HTTP MCP 服务已启动，连接参数已复制到剪贴板：\nURL: %@\nHeader: Authorization: Bearer %@",
                    self.httpMcpUrl ?: @"", self.httpMcpToken ?: @""];
            }
        }
        NSDictionary* clientsMap = [res[@"clients"] isKindOfClass:NSDictionary.class] ? res[@"clients"] : @{};
        NSMutableArray<NSString*>* lines = [NSMutableArray array];
        for (NSString* cname in [clientsMap.allKeys sortedArrayUsingSelector:@selector(compare:)]) {
            [lines addObject:[NSString stringWithFormat:@"• %@", cname]];
        }
        NSAlert* done = [NSAlert new];
        done.messageText = en ? @"Koma AI Agent Installed" : @"Koma AI 助手已一键安装完成";
        done.informativeText = [NSString stringWithFormat:en
            ? @"Configured clients (original configs backed up as *.bak-koma):\n%@\n\nInput Folder: %@\nOutput Folder: %@\n\nDeepSeek Harness hot-reloads automatically; restart WorkBuddy / Claude / Cursor / Codex if already open.%@"
            : @"已自动写入配置并安装暗房技能（原配置已备份为 *.bak-koma）：\n%@\n\n读取照片目录：%@\n导出成片目录：%@\n\nDeepSeek Harness（DSH NEXT）会自动热加载；WorkBuddy / Claude / Cursor / Codex 重启后即可直接对话修图。%@",
            [lines componentsJoinedByString:@"\n"], source.path, output.path, extraDoubao];
        [done addButtonWithTitle:(en ? @"Done" : @"完成")];
        [done runModal];
        [self callJS:@"onToast" withDict:@{@"message": en ? @"Koma MCP & Skill installed." : @"已完成 Koma MCP 与技能一键安装。"}];
        return;
    }

    // Secondary button: Copy Config Only
    NSString* copyClient = [clientId isEqualToString:@"auto"] ? @"all"
        : (([clientId isEqualToString:@"claude"] || [clientId isEqualToString:@"cursor"] || [clientId isEqualToString:@"gemini"]) ? @"generic" : clientId);
    NSString* clipStr = nil;
    if ([copyClient isEqualToString:@"doubao"]) {
        NSString* dbToolset = [toolsetId isEqualToString:@"all"] ? @"essential" : toolsetId;
        if ([self startLocalHttpMcpServerForSource:source output:output images:wantImages editor:editor toolset:dbToolset]) {
            clipStr = [NSString stringWithFormat:
                @"# 豆包工作台 · 自定义连接器（Streamable HTTP）\n"
                @"服务器名称: koma\n"
                @"传输类型: HTTP\n"
                @"服务器 URL: %@\n"
                @"Header 名称: Authorization\n"
                @"Header 值: Bearer %@\n",
                self.httpMcpUrl ?: @"", self.httpMcpToken ?: @""];
        } else {
            NSData* fallback = agentConfig(source, output, wantImages, editor, @"doubao", dbToolset);
            clipStr = fallback ? [[NSString alloc] initWithData:fallback encoding:NSUTF8StringEncoding] : nil;
        }
    } else {
        NSData* data=agentConfig(source, output, wantImages, editor, copyClient, toolsetId);
        clipStr = data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : nil;
    }

    NSPasteboard* board=NSPasteboard.generalPasteboard;
    [board clearContents];
    BOOL ok = clipStr.length && [board setString:clipStr forType:NSPasteboardTypeString];
    [self callJS:@"onToast" withDict:@{@"message":ok
        ? ([copyClient isEqualToString:@"doubao"]
            ? (en ? @"Local HTTP MCP started & Doubao connector details copied." : @"已启动本地 HTTP MCP 服务并复制豆包连接器参数。")
            : (en ? @"Copied. Merge into your Agent's MCP config." : @"已复制。请合并到对应 Agent 的 MCP 配置中。"))
        : (en ? @"Failed to write to clipboard" : @"无法写入剪贴板")}];
}

@end
