#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "KomaAppPrivate.hpp"
#import "KomaImageCodec.hpp"

#include <unistd.h>

@implementation CFDropWebView

- (instancetype)initWithFrame:(NSRect)frame configuration:(WKWebViewConfiguration*)configuration {
    self = [super initWithFrame:frame configuration:configuration];
    if (self) {
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    }
    return self;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    [self.dropDelegate handleDragHover:YES];
    return NSDragOperationCopy;
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
    [self.dropDelegate handleDragHover:NO];
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    [self.dropDelegate handleDragHover:NO];
    NSPasteboard* pb = [sender draggingPasteboard];
    NSArray<NSURL*>* urls = [pb readObjectsForClasses:@[[NSURL class]]
                                              options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    if (urls.count > 0) {
        [self.dropDelegate handleDroppedFileURLs:urls];
        return YES;
    }
    return NO;
}

@end

ChromaFilmAppDelegate* activeController;

@implementation ChromaFilmAppDelegate

- (instancetype)init {
    self = [super init];
    if (self) {
        _catalog = [KomaCatalogCoordinator new];
        _agent = [KomaAgentHost new];
        _bridge = [KomaWebBridgeRouter new];
        _bridge.owner = self;
        __weak ChromaFilmAppDelegate* receiver=self;
        _catalog.saveStatus = ^(NSDictionary* status) {
            [receiver.bridge callJS:@"onSaveStatus" withDict:status];
        };
        _sessionStopped.store(false);
        _memoryEvents=dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE,0,
            DISPATCH_MEMORYPRESSURE_NORMAL|DISPATCH_MEMORYPRESSURE_WARN|DISPATCH_MEMORYPRESSURE_CRITICAL,
            dispatch_get_global_queue(QOS_CLASS_UTILITY,0));
        if (_memoryEvents) {
            __weak ChromaFilmAppDelegate* weakSelf=self;
            dispatch_source_set_event_handler(_memoryEvents,^{
                ChromaFilmAppDelegate* owner=weakSelf;
                if (owner) owner->_render.memoryPressure(dispatch_source_get_data(owner->_memoryEvents));
            });
            dispatch_resume(_memoryEvents);
        }
    }
    return self;
}


- (void)applicationDidFinishLaunching:(NSNotification*)notification { [self startSession]; }

- (void)startSession {
    [self resolvePaths];
    BOOL switching=self.catalog.catalogKey!=nil;

    // Initialize embedded SQLite Library Store
    NSFileManager* fm=NSFileManager.defaultManager;
    NSString* libraryName = [NSBundle.mainBundle objectForInfoDictionaryKey:@"KomaLibraryName"] ?: [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleName"] ?: @"Koma";
    NSString* appSupBase = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    NSString* cachesBase = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject;
    const char* dbOverride = getenv("CHROMAFILM_LIBRARY_DIR");
    // Seamless upgrade: if no fresh "Koma" catalog exists yet and a legacy P7-P10
    // catalog ("Koma P7") exists on this Mac, continue using it automatically.
    if ((!dbOverride || !dbOverride[0]) && [libraryName isEqual:@"Koma"] &&
        ![fm fileExistsAtPath:[appSupBase stringByAppendingPathComponent:@"Koma"]] &&
        [fm fileExistsAtPath:[appSupBase stringByAppendingPathComponent:@"Koma P7/library.sqlite"]]) {
        libraryName = @"Koma P7";
    }
    NSString* appSup = [appSupBase stringByAppendingPathComponent:libraryName];
    NSString* caches = [cachesBase stringByAppendingPathComponent:libraryName];
    if (dbOverride && dbOverride[0]) {
        appSup = [NSString stringWithUTF8String:dbOverride];
        caches = [appSup stringByAppendingPathComponent:@"cache"];
    }
    self.catalog.catalogRoot=appSup;
    NSString* marker=[appSup stringByAppendingPathComponent:@"current.txt"];
    NSString* last=[NSString stringWithContentsOfFile:marker encoding:NSUTF8StringEncoding error:nil];
    if (!self.catalog.catalogKey) self.catalog.catalogKey=[[NSUUID alloc] initWithUUIDString:last ?: @""] ? last : @"main";
    // Only a first launch may create a blank catalog. A vanished database is a recovery event.
    BOOL first=!switching && !last.length && ![fm fileExistsAtPath:[appSup stringByAppendingPathComponent:@"Backups"]];
    for (;;) {
        NSString* base=[self catalogPath:self.catalog.catalogKey];
        self.cacheRoot=[caches stringByAppendingPathComponent:self.catalog.catalogKey];
        if (first || [fm fileExistsAtPath:[base stringByAppendingPathComponent:@"library.sqlite"]])
            self.catalog.library=[[CFLibraryStore alloc] initWithBaseDirectory:base cacheDirectory:self.cacheRoot];
        if (self.catalog.library) break;
        first=NO;
        NSAlert* alert=[NSAlert new];
        alert.messageText=@"无法打开图库";
        alert.informativeText=@"请检查数据库、目录权限及剩余磁盘空间。可以用备份创建独立图库。";
        if (switching) { [alert runModal]; return; }
        [alert addButtonWithTitle:@"从备份恢复…"];
        [alert addButtonWithTitle:@"退出"];
        if (![self.catalog.catalogKey isEqual:@"main"]) [alert addButtonWithTitle:@"返回主图库"];
        NSModalResponse response=[alert runModal];
        if (response==NSAlertFirstButtonReturn) { [self recoverAtStartup]; continue; }
        if (response==NSAlertThirdButtonReturn) { self.catalog.catalogKey=@"main"; continue; }
        [NSApp terminate:nil];
        return;
    }

    char err[512]{};
    [self initializeEngine:err capacity:sizeof(err)];
    if (!_render.engine) {
        NSAlert* alert = [NSAlert new];
        alert.messageText = @"Metal 引擎初始化失败";
        alert.informativeText = [NSString stringWithUTF8String:err];
        [alert runModal];
        if (!switching) [NSApp terminate:nil];
        return;
    }
    [self buildMainMenu];
    BOOL remembered=[self.catalog.catalogKey writeToFile:marker atomically:YES encoding:NSUTF8StringEncoding error:nil];

    // Collect command-line file/folder arguments for immediate batch import
    NSMutableArray<NSURL*>* cliURLs = [NSMutableArray array];
    NSArray<NSString*>* args = [[NSProcessInfo processInfo] arguments];
    for (NSUInteger i = 1; !switching && i < args.count; ++i) {
        NSString* a = args[i];
        if (![a hasPrefix:@"-"] && [[NSFileManager defaultManager] fileExistsAtPath:a]) {
            [cliURLs addObject:[NSURL fileURLWithPath:a]];
        }
    }
    if (cliURLs.count > 0) {
        self.pendingOpenURLs = cliURLs;
    }

    // Create frameless full-bleed darkroom macOS window
    NSRect frame = NSMakeRect(0, 0, 1440, 900);
    NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                              NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable |
                              NSWindowStyleMaskFullSizeContentView;
    self.window = [[NSWindow alloc] initWithContentRect:frame styleMask:style backing:NSBackingStoreBuffered defer:NO];
    self.window.releasedWhenClosed=NO;
    self.window.delegate=self;
    self.window.title = [self catalogTitle:self.catalog.catalogKey];
    self.window.titleVisibility = NSWindowTitleHidden;
    self.window.titlebarAppearsTransparent = YES;
    self.window.movableByWindowBackground = YES;
    self.window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    self.window.backgroundColor = [NSColor colorWithSRGBRed:0.043 green:0.047 blue:0.059 alpha:1.0];
    self.window.minSize = NSMakeSize(1080, 700);
    [self.window center];

    WKWebViewConfiguration* cfg = [WKWebViewConfiguration new];
    [cfg setURLSchemeHandler:self.bridge forURLScheme:@"chromafilm"];
    [cfg.userContentController addScriptMessageHandler:self.bridge name:@"chromafilm"];

    const char* snapOutEnv = getenv("CHROMAFILM_SNAPSHOT_OUT");
#ifdef KOMA_USE_METAL_CANVAS
    _snapshotMode = (!switching && snapOutEnv && snapOutEnv[0]);
    if (!_snapshotMode) {
        id<MTLDevice> sharedDev = (__bridge id<MTLDevice>)cf_engine_metal_device(_render.engine);
        self.metalCanvas = [[KomaMetalCanvasView alloc] initWithFrame:NSZeroRect device:sharedDev];
        self.metalCanvas.inputColorSpace = KomaCanvasInputExtendedLinearP3;
        self.metalCanvas.inputIsLinear = YES;
        self.metalCanvas.hidden = YES;
        [self.window.contentView addSubview:self.metalCanvas];
    }
#endif
    if (!switching && snapOutEnv && snapOutEnv[0]) {
        NSString* errHook =
            @"window.addEventListener('error', e => { window.webkit?.messageHandlers?.chromafilm?.postMessage({action:'debugLog', level:'error', msg: String(e.message || e)}); });"
            @"window.addEventListener('unhandledrejection', e => { window.webkit?.messageHandlers?.chromafilm?.postMessage({action:'debugLog', level:'error', msg: String(e.reason || e)}); });";
        WKUserScript* script = [[WKUserScript alloc] initWithSource:errHook
                                                      injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                                                   forMainFrameOnly:YES];
        [cfg.userContentController addUserScript:script];
    }

    self.webView = [[CFDropWebView alloc] initWithFrame:self.window.contentView.bounds configuration:cfg];
    self.bridge.webView = self.webView;
    self.webView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    self.webView.dropDelegate = self;
    [self.webView setValue:@NO forKey:@"drawsBackground"];
    [self.window.contentView addSubview:self.webView];

    NSURL* startURL = [NSURL URLWithString:@"chromafilm://app/index.html"];
    [self.webView loadRequest:[NSURLRequest requestWithURL:startURL]];

    [self.window makeKeyAndOrderFront:nil];
    if (!switching && ([self editorControlGranted] || (args.count>1 && [args[1] isEqual:@"--editor"])))
        [self setEditorControl:YES];
    if (!remembered) [self libraryError:@"图库已打开，但无法记住本次选择。请检查可用空间，下次启动时核对图库名称。"];
    [NSApp activateIgnoringOtherApps:YES];

    // Automated visual verification snapshot harness
    if (!switching && snapOutEnv && snapOutEnv[0]) {
        NSString* snapOutPath = [NSString stringWithUTF8String:snapOutEnv];
        const char* recipeEnv = getenv("CHROMAFILM_RECIPE");
        NSString* recipeOverride = (recipeEnv && recipeEnv[0]) ? [NSString stringWithUTF8String:recipeEnv] : nil;
        const char* uiCmdEnv = getenv("CHROMAFILM_UI_CMD");
        NSString* uiCmd = (uiCmdEnv && uiCmdEnv[0]) ? [NSString stringWithUTF8String:uiCmdEnv] : nil;
        const char* waitEnv = getenv("CHROMAFILM_WAIT_MS");
        double waitSec = (waitEnv && waitEnv[0]) ? (atof(waitEnv) / 1000.0) : 3.2;

        if (recipeOverride) {
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.4 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                [self.bridge evalJS:[NSString stringWithFormat:@"window.ChromaUI && window.ChromaUI.selectRecipe('%@');", recipeOverride]];
            });
        }
        // WebKit can still be on its blank document two seconds after launch.
        // Only a snapshot test supplies this command. Consume it once on ready.
        self.pendingSnapshotCommand = uiCmd;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(waitSec * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            [self.webView evaluateJavaScript:
                @"JSON.stringify({ready: document.readyState, gpu: document.getElementById('gpu-badge-text')?.textContent, "
                @"title: document.getElementById('photo-title')?.textContent, "
                @"imgLoaded: Boolean(document.getElementById('film-photo')?.naturalWidth), "
                @"libCount: document.querySelectorAll('.lib-grid-card, .filmstrip-item').length, "
                @"histReady: Boolean(window.__chromaHistReady), "
                @"webgl: Boolean(window.__chromaGlass && window.__chromaGlass.gl)})"
                           completionHandler:^(id res, NSError* jsErr) {
                if (res) fprintf(stderr, "DOM_STATE: %s\n", [[NSString stringWithFormat:@"%@", res] UTF8String]);
                if (jsErr) fprintf(stderr, "JS_ERR: %s\n", jsErr.localizedDescription.UTF8String);
                WKSnapshotConfiguration* scfg = [WKSnapshotConfiguration new];
                scfg.rect = self.webView.bounds;
                [self.webView takeSnapshotWithConfiguration:scfg completionHandler:^(NSImage* image, NSError* snapErr) {
                    if (image && !snapErr) {
                        CGImageRef cg = [image CGImageForProposedRect:nullptr context:nil hints:nil];
                        if (cg) {
                            if (save_cgimage_to_url(cg, [NSURL fileURLWithPath:snapOutPath], @"png"))
                                fprintf(stderr, "SNAPSHOT_OK: %s\n", snapOutPath.UTF8String);
                            else fprintf(stderr, "SNAPSHOT_ERR: cannot save image\n");
                        }
                    } else {
                        fprintf(stderr, "SNAPSHOT_ERR: %s\n", snapErr.localizedDescription.UTF8String);
                    }
                    [NSApp terminate:nil];
                }];
            }];
        });
    }
}

- (void)application:(NSApplication*)application openURLs:(NSArray<NSURL*>*)urls {
    if (urls.count > 0) {
        if (self.webView && _render.engine) {
            [self importURLsAndRefresh:urls openFirst:YES];
        } else if (self.pendingOpenURLs.count > 0) {
            self.pendingOpenURLs = [self.pendingOpenURLs arrayByAddingObjectsFromArray:urls];
        } else {
            self.pendingOpenURLs = urls;
        }
    }
}

// Keep the window available if the user cancels a quit after a failed save.
- (BOOL)windowShouldClose:(NSWindow*)window {
    [NSApp terminate:nil];
    return NO;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    return YES;
}

- (void)dealloc {
    if (_memoryEvents) dispatch_source_cancel(_memoryEvents);
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    if (!self.webView) return NSTerminateNow;
    if (self.catalog.switching || self.catalog.migrating || self.catalog.backingUp) {
        [self.bridge callJS:@"onToast" withDict:@{@"message":@"请等图库操作完成后再退出。"}];
        return NSTerminateCancel;
    }
    if (_exports.singleActive || _exports.batchActive) {
        NSAlert* alert=[NSAlert new];
        alert.messageText=@"正在导出照片";
        alert.informativeText=@"退出时会等待当前照片完成，后续照片将不再导出。";
        [alert addButtonWithTitle:@"继续导出"];
        [alert addButtonWithTitle:@"停止并退出"];
        if ([alert runModal]!=NSAlertSecondButtonReturn) return NSTerminateCancel;
        _exports.batchCancelRequested.store(true);
    }
    [self.webView evaluateJavaScript:@"window.ChromaUI?.saveBarrier?.()" completionHandler:^(id value,NSError* error){
        dispatch_async(self.catalog.queue, ^{
            BOOL flushed = !error && [self.catalog finishSaves:value];
            BOOL backupOK=!flushed || self.catalog.saveFailed || [self automaticBackup];
            // AppKit spins a nested run loop for NSTerminateLater. The main dispatch
            // queue itself may be waiting inside terminate: and cannot drain again.
            CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{
                if (self.catalog.saveFailed || !flushed || !backupOK) {
                    NSAlert* alert=[NSAlert new];
                    alert.messageText=backupOK ? @"无法确认最后的编辑已保存" : @"编辑已保存，但自动备份失败。";
                    [alert addButtonWithTitle:@"返回图库"];
                    [alert addButtonWithTitle:@"仍然退出"];
                    [sender replyToApplicationShouldTerminate:([alert runModal]==NSAlertSecondButtonReturn)];
                } else [sender replyToApplicationShouldTerminate:YES];
            });
            CFRunLoopWakeUp(CFRunLoopGetMain());
        });
    }];
    return NSTerminateLater;
}

- (void)applicationWillTerminate:(NSNotification*)notification {
    _sessionStopped.store(true);
    [self.agent stopLocalHttpMcpServer];
    [self setEditorControl:NO];
    _exports.batchCancelRequested.store(true);
    dispatch_sync(self.catalog.queue, ^{});
    _exports.drain();
    dispatch_sync(_render.gpuQueue, ^{ _render.close(); });
    [self.catalog.library close];
}

// ---------------------------------------------------------------------------
// Batch Import, Drag & Drop, and Photo Loading
// ---------------------------------------------------------------------------

- (void)handleDragHover:(BOOL)hovering {
    [self.bridge evalJS:[NSString stringWithFormat:@"window.ChromaNative && window.ChromaNative.onDragHover(%@);",
                  hovering ? @"true" : @"false"]];
}

- (void)handleDroppedFileURLs:(NSArray<NSURL*>*)urls {
    [self importURLsAndRefresh:urls openFirst:YES];
}

- (void)presentImportDialog {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.canChooseFiles = YES;
    panel.canChooseDirectories = YES;
    panel.allowsMultipleSelection = YES;
    panel.title = @"批量导入照片或文件夹至 Koma 目录";
    panel.prompt = @"导入";
    panel.allowedContentTypes = @[UTTypeImage, UTTypeRAWImage, UTTypeFolder];
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp == NSModalResponseOK && panel.URLs.count > 0) {
            [self importURLsAndRefresh:panel.URLs openFirst:YES];
        }
    }];
}

- (void)catalogWriteFailed {
    [self pushLibraryRefresh];
    [self.bridge callJS:@"onError" withDict:@{@"message":@"图库更新失败，本次操作未提交。请检查记录和可用空间。"}];
}

- (void)pushLibraryRefresh {
    NSDictionary* filt = self.catalog.lastLibraryFilter ?: @{@"scope": @"all", @"sortBy": @"imported"};
    dispatch_async(self.catalog.queue, ^{
        NSDictionary* snap = [self.catalog.library queryLibrary:filt];
        [self.bridge callJS:@"onLibraryData" withDict:snap];
    });
}

- (void)importURLsAndRefresh:(NSArray<NSURL*>*)urls openFirst:(BOOL)openFirst {
    [self.bridge callJS:@"onImportProgress" withDict:@{@"state": @"scanning"}];
    dispatch_async(self.catalog.queue, ^{
        NSDictionary* res = [self.catalog.library importURLs:urls];
        if (res[@"error"]) { [self.bridge callJS:@"onError" withDict:@{@"message":res[@"error"]}]; return; }
        NSInteger count = [res[@"importedCount"] integerValue];
        NSString* firstId = res[@"firstPhotoId"] ?: @"";
        NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter ?: @{@"scope": @"all"}];
        // The native import opens its first file. Prevent a simultaneous
        // automatic selection from publishing a second editor revision.
        NSMutableDictionary* imported=[snap mutableCopy];
        if (openFirst && firstId.length) imported[@"openingPhotoId"]=firstId;
        [self.bridge callJS:@"onLibraryData" withDict:imported];
        [self.bridge callJS:@"onImportProgress" withDict:@{
            @"state": @"done",
            @"importedCount": @(count),
            @"firstPhotoId": firstId,
        }];
        if (openFirst && firstId.length > 0) {
            NSMutableArray<NSString*>* pf = [NSMutableArray array];
            NSArray* photos = [snap[@"photos"] isKindOfClass:[NSArray class]] ? snap[@"photos"] : nil;
            if (photos.count > 1) {
                for (NSUInteger i = 0; i < photos.count; ++i) {
                    NSString* pid = photos[i][@"id"];
                    if ([pid isEqualToString:firstId]) {
                        NSString* nextId = photos[(i + 1) % photos.count][@"id"];
                        if (nextId.length > 0 && ![nextId isEqualToString:firstId]) [pf addObject:nextId];
                        break;
                    }
                }
            }
            [self loadPhotoById:firstId fallbackEdit:nil prefetchIds:pf];
        }
    });
}

- (NSString*)rawPreviewCachePathForPhotoId:(NSString*)photoId {
    if (photoId.length == 0 || self.cacheRoot.length == 0) return nil;
    NSString* dir = [self.cacheRoot stringByAppendingPathComponent:@"raw_previews"];
    return [dir stringByAppendingPathComponent:[NSString stringWithFormat:@"%@.cfprev", photoId]];
}

@end

int main(int argc, const char* argv[]) {
    @autoreleasepool {
        if (argc>1 && (!strcmp(argv[1],"--cli") || !strcmp(argv[1],"-h") || !strcmp(argv[1],"--help") || !strcmp(argv[1],"--version"))) {
            NSString* cliPath = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"cli/koma"];
            if ([NSFileManager.defaultManager isReadableFileAtPath:cliPath]) {
                const char* py = [NSFileManager.defaultManager isExecutableFileAtPath:@"/usr/bin/python3"]
                    ? "/usr/bin/python3" : "/opt/homebrew/bin/python3";
                std::vector<char*> cargs;
                cargs.push_back(const_cast<char*>(py));
                cargs.push_back(const_cast<char*>("-B"));
                cargs.push_back(const_cast<char*>(cliPath.UTF8String));
                cargs.push_back(const_cast<char*>("--app"));
                cargs.push_back(const_cast<char*>(NSBundle.mainBundle.bundlePath.UTF8String));
                int start = !strcmp(argv[1], "--cli") ? 2 : 1;
                for (int i = start; i < argc; ++i) cargs.push_back(const_cast<char*>(argv[i]));
                cargs.push_back(nullptr);
                execv(py, cargs.data());
            }
            fprintf(stderr, "Koma CLI bundle missing at %s\n", cliPath.UTF8String);
            return 1;
        }
        if (argc>1 && (!strcmp(argv[1],"--mcp") || !strcmp(argv[1],"--mcp-http") || !strcmp(argv[1],"--agent") || !strcmp(argv[1],"--mcp-config")))
            return [[ChromaFilmAppDelegate new] runAgent:NSProcessInfo.processInfo.arguments];
        NSApplication* app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        activeController = [ChromaFilmAppDelegate new];
        app.delegate = activeController;
        [app run];
    }
    return 0;
}
