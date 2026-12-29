#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "KomaAppPrivate.hpp"
#import "KomaCatalog.hpp"
#import "KomaPresets.hpp"
#import "KomaImageCodec.hpp"
#import "KomaExternalCatalog.hpp"

// KomaCatalogSession.mm — Bilingual menu & language persistence, MCP config,
// SQLite catalog backup/restore/switch/migration, offline relink, and LR/C1 read-only mount.

@implementation ChromaFilmAppDelegate (CatalogSession)

- (NSString*)activeLanguage {
    const char* env = getenv("KOMA_LANG");
    if (env && *env) return strncasecmp(env, "en", 2) == 0 ? @"en" : @"zh";
    NSString* saved = [NSUserDefaults.standardUserDefaults stringForKey:@"koma.lang"];
    return [saved isEqualToString:@"en"] ? @"en" : @"zh";
}

- (void)applyLanguage:(NSString*)lang notifyWeb:(BOOL)notifyWeb {
    NSString* normalized = [lang isEqualToString:@"en"] ? @"en" : @"zh";
    if (!getenv("CHROMAFILM_SNAPSHOT_OUT") && !getenv("KOMA_LANG")) {
        [NSUserDefaults.standardUserDefaults setObject:normalized forKey:@"koma.lang"];
    }
    [self buildMainMenu];
    if (self.agent.editorMenu) {
        self.agent.editorMenu.state = self.agent.editorListener ? NSControlStateValueOn :
            ([self editorControlGranted] ? NSControlStateValueMixed : NSControlStateValueOff);
    }
    if (self.agent.approvalMenu) {
        self.agent.approvalMenu.state = [self editorApprovalRequired] ? NSControlStateValueOn : NSControlStateValueOff;
    }
    if (notifyWeb) {
        [self.bridge callJS:@"onLanguageChanged" withDict:@{@"lang": normalized}];
    }
}

- (void)menuSetLanguageZh:(id)sender { [self applyLanguage:@"zh" notifyWeb:YES]; }
- (void)menuSetLanguageEn:(id)sender { [self applyLanguage:@"en" notifyWeb:YES]; }

- (void)menuExportLut:(id)sender {
    [self.webView evaluateJavaScript:@"window.ChromaUI?.triggerExportLut?.()" completionHandler:nil];
}

- (void)menuWriteXmpSidecar:(id)sender {
    [self.webView evaluateJavaScript:@"window.ChromaUI?.triggerWriteXmp?.()" completionHandler:nil];
}

- (void)buildMainMenu {
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    NSMenu* mainMenu = [NSMenu new];

    NSMenuItem* appItem = [NSMenuItem new];
    [mainMenu addItem:appItem];
    NSMenu* appMenu = [[NSMenu alloc] initWithTitle:@"Koma"];
    [appMenu addItemWithTitle:(en ? @"About Koma" : @"关于 Koma") action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [appMenu addItem:NSMenuItem.separatorItem];
    [appMenu addItemWithTitle:(en ? @"Quit Koma" : @"退出 Koma") action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = appMenu;

    NSMenuItem* fileItem = [NSMenuItem new];
    [mainMenu addItem:fileItem];
    NSMenu* fileMenu = [[NSMenu alloc] initWithTitle:(en ? @"File" : @"文件")];
    NSMenuItem* importItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Import Photos or Folders…" : @"批量导入照片或文件夹…") action:@selector(menuImportFiles:) keyEquivalent:@"i"];
    importItem.target = self;
    [fileMenu addItem:importItem];
    NSMenuItem* openItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Open Photo…" : @"打开照片…") action:@selector(menuImportFiles:) keyEquivalent:@"o"];
    openItem.target = self;
    [fileMenu addItem:openItem];
    [fileMenu addItemWithTitle:(en ? @"Import Legacy Catalog…" : @"从旧图库创建副本…") action:@selector(menuMigrate:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Mount Lightroom / Capture One Catalog…" : @"挂载 Lightroom / Capture One 目录…") action:@selector(menuMountExternalCatalog:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Import Legacy Presets…" : @"导入旧版预设…") action:@selector(menuImportPresets:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Back Up Catalog Now" : @"立即备份图库记录") action:@selector(menuBackup:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Restore Catalog from Backup…" : @"从备份恢复图库…") action:@selector(menuRestore:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Switch Catalog…" : @"切换图库…") action:@selector(menuCatalogs:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Refresh File Status" : @"刷新原片状态") action:@selector(refreshCatalog:) keyEquivalent:@"r"].target=self;
    [fileMenu addItem:[NSMenuItem separatorItem]];
    NSMenuItem* expItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Export Current Photo…" : @"导出当前成片…") action:@selector(menuExportFile:) keyEquivalent:@"e"];
    expItem.target = self;
    [fileMenu addItem:expItem];
    [fileMenu addItemWithTitle:(en ? @"Export 3D LUT (.cube)…" : @"导出 3D LUT (.cube)…") action:@selector(menuExportLut:) keyEquivalent:@""].target = self;
    [fileMenu addItemWithTitle:(en ? @"Write XMP Sidecar Metadata" : @"写入 XMP Sidecar 元数据") action:@selector(menuWriteXmpSidecar:) keyEquivalent:@""].target = self;
    [fileMenu addItem:[NSMenuItem separatorItem]];
    [fileMenu addItemWithTitle:(en ? @"Connect AI Agent (1-Click Install / Config)…" : @"连接 AI 助手（一键安装 / 复制配置）…") action:@selector(menuAgentConfig:) keyEquivalent:@""].target=self;
    [fileMenu addItemWithTitle:(en ? @"Install Command-Line Tool (koma CLI)…" : @"安装命令行工具（koma CLI）…") action:@selector(menuInstallCli:) keyEquivalent:@""].target=self;
    self.agent.httpMcpMenu=[fileMenu addItemWithTitle:(en ? @"Start Local HTTP MCP Server (Doubao / WorkBuddy / DeepSeek)…" : @"启动本地 HTTP MCP 服务（豆包 / WorkBuddy / DeepSeek）…") action:@selector(menuToggleHttpMcp:) keyEquivalent:@""];
    self.agent.httpMcpMenu.target=self;
    self.agent.httpMcpMenu.state=(self.agent.httpMcpTask && self.agent.httpMcpTask.running) ? NSControlStateValueOn : NSControlStateValueOff;
    self.agent.editorMenu=[fileMenu addItemWithTitle:(en ? @"Allow Agent to Control Editor Window" : @"允许 Agent 控制编辑窗口") action:@selector(menuEditorControl:) keyEquivalent:@""];
    self.agent.editorMenu.target=self;
    self.agent.approvalMenu=[fileMenu addItemWithTitle:(en ? @"Stage Agent Edits for My Approval (Proposal Bar)" : @"Agent 调色先提案由我拍板（审阅条）") action:@selector(menuAgentApproval:) keyEquivalent:@""];
    self.agent.approvalMenu.target=self;
    self.agent.approvalMenu.state=[self editorApprovalRequired] ? NSControlStateValueOn : NSControlStateValueOff;
    fileItem.submenu = fileMenu;

    NSMenuItem* editItem = [NSMenuItem new];
    [mainMenu addItem:editItem];
    NSMenu* editMenu = [[NSMenu alloc] initWithTitle:(en ? @"Edit" : @"编辑")];
    [editMenu addItemWithTitle:(en ? @"Undo" : @"撤销") action:@selector(menuUndoEdit:) keyEquivalent:@"z"].target = self;
    NSMenuItem* redo = [editMenu addItemWithTitle:(en ? @"Redo" : @"重做") action:@selector(menuRedoEdit:) keyEquivalent:@"z"];
    redo.target = self;
    redo.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
    [editMenu addItem:[NSMenuItem separatorItem]];
    [editMenu addItemWithTitle:(en ? @"Cut" : @"剪切") action:@selector(cut:) keyEquivalent:@"x"];
    [editMenu addItemWithTitle:(en ? @"Copy" : @"复制") action:@selector(copy:) keyEquivalent:@"c"];
    [editMenu addItemWithTitle:(en ? @"Paste" : @"粘贴") action:@selector(paste:) keyEquivalent:@"v"];
    [editMenu addItemWithTitle:(en ? @"Select All" : @"全选") action:@selector(selectAll:) keyEquivalent:@"a"];
    editItem.submenu = editMenu;

    NSMenuItem* viewItem = [NSMenuItem new];
    [mainMenu addItem:viewItem];
    NSMenu* viewMenu = [[NSMenu alloc] initWithTitle:(en ? @"View" : @"视图")];
    NSMenuItem* libItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Toggle Library Sidebar" : @"切换图库目录") action:@selector(menuToggleLibrary:) keyEquivalent:@"l"];
    libItem.target = self;
    [viewMenu addItem:libItem];
    NSMenuItem* gridItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Toggle Grid View" : @"切换图库网格") action:@selector(menuToggleGrid:) keyEquivalent:@"g"];
    gridItem.target = self;
    [viewMenu addItem:gridItem];
    [viewMenu addItem:[NSMenuItem separatorItem]];
    NSMenuItem* langItem = [[NSMenuItem alloc] initWithTitle:(en ? @"Language / 语言" : @"语言 / Language") action:nil keyEquivalent:@""];
    NSMenu* langMenu = [[NSMenu alloc] initWithTitle:@"Language"];
    NSMenuItem* zhItem = [langMenu addItemWithTitle:@"简体中文" action:@selector(menuSetLanguageZh:) keyEquivalent:@""];
    zhItem.target = self;
    zhItem.state = en ? NSControlStateValueOff : NSControlStateValueOn;
    NSMenuItem* enItem = [langMenu addItemWithTitle:@"English" action:@selector(menuSetLanguageEn:) keyEquivalent:@""];
    enItem.target = self;
    enItem.state = en ? NSControlStateValueOn : NSControlStateValueOff;
    langItem.submenu = langMenu;
    [viewMenu addItem:langItem];
    viewItem.submenu = viewMenu;

    NSMenuItem* winItem = [NSMenuItem new];
    [mainMenu addItem:winItem];
    NSMenu* winMenu = [[NSMenu alloc] initWithTitle:(en ? @"Window" : @"窗口")];
    [winMenu addItemWithTitle:(en ? @"Minimize" : @"最小化") action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [winMenu addItemWithTitle:(en ? @"Close Window" : @"关闭窗口") action:@selector(performClose:) keyEquivalent:@"w"];
    winItem.submenu = winMenu;

    [NSApp setMainMenu:mainMenu];
}

- (void)libraryError:(NSString*)reason {
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    NSAlert* alert=[NSAlert new];
    alert.messageText=en ? @"Catalog Operation Failed" : @"图库操作未完成";
    alert.informativeText=reason;
    [alert beginSheetModalForWindow:self.window completionHandler:nil];
}

- (NSString*)catalogPath:(NSString*)key {
    return [key isEqual:@"main"] ? self.catalog.catalogRoot :
        [[self.catalog.catalogRoot stringByAppendingPathComponent:@"Catalogs"] stringByAppendingPathComponent:key];
}

- (NSString*)catalogTitle:(NSString*)key {
    if ([key isEqual:@"main"]) return [[self activeLanguage] isEqualToString:@"en"] ? @"Main Catalog" : @"主图库";
    return [NSString stringWithContentsOfFile:[[self catalogPath:key] stringByAppendingPathComponent:@"title.txt"]
        encoding:NSUTF8StringEncoding error:nil] ?: key;
}

- (NSString*)backupDirectory {
    return [[self.catalog.catalogRoot stringByAppendingPathComponent:@"Backups"] stringByAppendingPathComponent:self.catalog.catalogKey];
}

// self.catalog.queue serializes backup with edits. Never advertise a stale snapshot as a successful save.
- (BOOL)automaticBackup {
    return [self.catalog.library backupInDirectory:self.backupDirectory automatic:YES]!=nil;
}

- (void)menuBackup:(id)sender {
    if (self.catalog.switching || self.catalog.migrating || self.catalog.backingUp || _exports.batchActive || _exports.singleActive) {
        [self.bridge callJS:@"onToast" withDict:@{@"message":@"请等待当前任务完成后再备份。"}]; return;
    }
    self.catalog.backingUp=true;
    NSString* folder=self.backupDirectory;
    [self.webView evaluateJavaScript:@"window.ChromaUI?.saveBarrier?.()" completionHandler:^(id value,NSError* error){
        dispatch_async(self.catalog.queue,^{
            BOOL flushed = !error && [self.catalog finishSaves:value];
            NSString* file=(!flushed || self.catalog.saveFailed) ? nil : [self.catalog.library backupInDirectory:folder automatic:NO];
            dispatch_async(dispatch_get_main_queue(),^{
                self.catalog.backingUp=false;
                if (!file) { [self libraryError:@"备份失败，请检查编辑保存状态、图库完整性及可用空间。"]; return; }
                [self.bridge callJS:@"onToast" withDict:@{@"message":@"已备份图库记录，不含原片。请另存一份到其他磁盘。"}];
                [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[[NSURL fileURLWithPath:file]]];
            });
        });
    }];
}

- (NSOpenPanel*)restorePanel {
    NSOpenPanel* panel=NSOpenPanel.openPanel;
    panel.title=@"从备份恢复为独立图库";
    panel.message=@"每天首次切换或退出非空图库时自动备份一次。恢复不会替换现有图库，原片须另行保管。";
    NSString* folder=self.backupDirectory;
    if (![NSFileManager.defaultManager fileExistsAtPath:folder]) folder=folder.stringByDeletingLastPathComponent;
    panel.directoryURL=[NSURL fileURLWithPath:folder isDirectory:YES];
    panel.allowedContentTypes=@[[UTType typeWithFilenameExtension:@"sqlite"]];
    return panel;
}

- (void)menuRestore:(id)sender {
    NSOpenPanel* panel=self.restorePanel;
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
        if (r==NSModalResponseOK) [self prepareMigration:panel.URL.path];
    }];
}

- (BOOL)installCatalogCopy:(NSString*)stage source:(NSString*)source key:(NSString*)key {
    NSFileManager* fm=NSFileManager.defaultManager;
    NSString* base=[source.lastPathComponent isEqual:@"library.sqlite"] ?
        source.stringByDeletingLastPathComponent.lastPathComponent : source.lastPathComponent.stringByDeletingPathExtension;
    NSString* name=[NSString stringWithFormat:@"%@ · %@",base,[key substringToIndex:8]];
    NSString* dest=[self catalogPath:key];
    return [name writeToFile:[stage stringByAppendingPathComponent:@"title.txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil] &&
        [fm createDirectoryAtPath:dest.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil] &&
        [fm moveItemAtPath:stage toPath:dest error:nil];
}

- (BOOL)recoverAtStartup {
    NSOpenPanel* panel=self.restorePanel;
    if ([panel runModal]!=NSModalResponseOK) return NO;
    NSString* key=NSUUID.UUID.UUIDString;
    NSString* stage=[self.catalog.catalogRoot stringByAppendingPathComponent:[@".stage-" stringByAppendingString:key]];
    NSDictionary* info=snapshot_catalog(panel.URL.path,stage);
    if (info) {
        NSAlert* confirm=[NSAlert new];
        confirm.messageText=@"恢复为独立图库？";
        confirm.informativeText=[NSString stringWithFormat:@"%@ 张照片，%@ 张有编辑，%@ 个相册，%@ 张离线。原图库将保留。",
            info[@"photos"],info[@"edited"],info[@"albums"],info[@"missing"]];
        [confirm addButtonWithTitle:@"恢复并打开"];
        [confirm addButtonWithTitle:@"取消"];
        if ([confirm runModal]!=NSAlertFirstButtonReturn) {
            [NSFileManager.defaultManager removeItemAtPath:stage error:nil];
            return NO;
        }
        if ([self installCatalogCopy:stage source:panel.URL.path key:key]) {
            self.catalog.catalogKey=key;
            return YES;
        }
    }
    [NSFileManager.defaultManager removeItemAtPath:stage error:nil];
    NSAlert* failure=[NSAlert new];
    failure.messageText=@"无法恢复，请检查备份完整性和可用空间。";
    [failure runModal];
    return NO;
}

- (void)switchCatalog:(NSString*)key {
    if ([key isEqual:self.catalog.catalogKey]) return;
    if (_exports.batchActive || _exports.singleActive || self.catalog.switching || self.catalog.migrating || self.catalog.backingUp) { [self libraryError:@"请等当前导出或切换结束。"]; return; }
    self.catalog.switching=true;
    [self.webView evaluateJavaScript:@"window.ChromaUI?.saveBarrier?.()" completionHandler:^(id value,NSError* error) {
        dispatch_async(self.catalog.queue, ^{
            BOOL flushed = !error && [self.catalog finishSaves:value];
            BOOL backupOK=!flushed || self.catalog.saveFailed || [self automaticBackup];
            dispatch_async(dispatch_get_main_queue(), ^{
                self.catalog.switching=false;
                if (!flushed || self.catalog.saveFailed || self->_exports.batchActive || self->_exports.singleActive) {
                    [self libraryError:@"请先完成当前导出并确认编辑已保存。"]; return;
                }
                if (!backupOK) {
                    NSAlert* alert=[NSAlert new];
                    alert.messageText=@"编辑已保存，但自动备份失败。";
                    [alert addButtonWithTitle:@"返回图库"];
                    [alert addButtonWithTitle:@"继续切换"];
                    if ([alert runModal]!=NSAlertSecondButtonReturn) return;
                }
                NSString* path=[self catalogPath:key];
                if (![NSFileManager.defaultManager fileExistsAtPath:[path stringByAppendingPathComponent:@"library.sqlite"]]) {
                    [self libraryError:@"未找到所选图库。"]; return;
                }
                ChromaFilmAppDelegate* next=[ChromaFilmAppDelegate new];
                next.catalog.catalogKey=key;
                [next startSession];
                if (!next.window) return;
                // Keep the socket bound while replacing the window. In-flight calls
                // on the old controller lose their session before the swap.
                if (self.agent.editorListener && [next editorControlGranted]) {
                    [self.agent transferEditorTo:next.agent];
                } else {
                    [self setEditorControl:NO];
                }
                activeController=next;
                NSApp.delegate=next;
                [self.agent stopLocalHttpMcpServer];
                self->_sessionStopped.store(true);
                self->_render.tasks.loadPhoto();
                [self.webView.configuration.userContentController removeScriptMessageHandlerForName:@"chromafilm"];
                [self.webView stopLoading];
                [self.window close];
                self.window=nil;
                self.webView=nil;
#ifdef KOMA_USE_METAL_CANVAS
                self.metalCanvas=nil;
#endif
            });
        });
    }];
}

- (void)menuCatalogs:(id)sender {
    NSAlert* alert=[NSAlert new];
    alert.messageText=@"切换图库";
    alert.informativeText=@"各图库独立保存编辑。切回主图库时，其他副本仍会保留。";
    NSPopUpButton* picker=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,340,28) pullsDown:NO];
    NSMutableArray* keys=[NSMutableArray arrayWithObject:@"main"];
    NSString* dir=[self.catalog.catalogRoot stringByAppendingPathComponent:@"Catalogs"];
    for (NSString* key in [NSFileManager.defaultManager contentsOfDirectoryAtPath:dir error:nil]) {
        if ([[NSUUID alloc] initWithUUIDString:key]) [keys addObject:key];
    }
    for (NSString* key in keys) [picker addItemWithTitle:[self catalogTitle:key]];
    [picker selectItemAtIndex:[keys indexOfObject:self.catalog.catalogKey]];
    alert.accessoryView=picker;
    [alert addButtonWithTitle:@"切换"];
    [alert addButtonWithTitle:@"取消"];
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
        if (r==NSAlertFirstButtonReturn && picker.indexOfSelectedItem>=0) [self switchCatalog:keys[picker.indexOfSelectedItem]];
    }];
}

- (void)menuImportPresets:(id)sender {
    // Only read the version selected by the user. No library, image or Agent grant is copied.
    NSArray* sources=@[
        @[@"Koma P7",@"p7"],
        @[@"Koma Agent",@"agent1"], @[@"Koma Color 5.1",@"color5.1"], @[@"Koma Color 5",@"color5"],
        @[@"Koma Color 4",@"color4"], @[@"Koma Color 3",@"color3"], @[@"Koma Color 2",@"color2"],
        @[@"Koma Color",@"color1"], @[@"Koma P5",@"p5"], @[@"Koma P4.2",@"p42"],
        @[@"Koma P4.1",@"p41"], @[@"Koma P4",@"p4"],
        @[@"Koma P7.2 Color Lab",@"p72color"], @[@"Koma P8.1 Color Lab",@"p81color"]];
    NSAlert* panel=[NSAlert new];
    panel.messageText=@"导入旧版预设";
    panel.informativeText=@"可从旧版（P7–P10、Color Lab 或早期测试版）导入调色与装裱预设，保留现有内容。";
    NSPopUpButton* picker=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,300,28) pullsDown:NO];
    for (NSArray* entry in sources) [picker addItemWithTitle:entry[0]];
    panel.accessoryView=picker;
    [panel addButtonWithTitle:@"检查预设"];
    [panel addButtonWithTitle:@"取消"];
    if ([panel runModal]!=NSAlertFirstButtonReturn || picker.indexOfSelectedItem<0) return;
    NSArray* entry=sources[picker.indexOfSelectedItem];
    NSString* source=[self.catalog.catalogRoot.stringByDeletingLastPathComponent stringByAppendingPathComponent:entry[0]];
    NSUserDefaults* defaults=NSUserDefaults.standardUserDefaults;
    NSDictionary* legacy=[defaults persistentDomainForName:[@"dev.koma." stringByAppendingString:entry[1]]];
    NSArray* oldGrades=read_grade_presets(self.catalog.catalogRoot);
    NSArray* oldMounts=[defaults objectForKey:@"mountPresets"] ?: @[];
    NSArray* grades=merge_presets(oldGrades,read_grade_presets(source),@"grading");
    NSArray* mounts=merge_presets(oldMounts,legacy[@"mountPresets"] ?: @[],@"mount");
    if (!grades || !mounts) { [self libraryError:@"预设文件格式异常，未写入任何预设。"]; return; }
    if (grades.count>100) { [self libraryError:@"合并后超过 100 个调色预设（含归档），本次未导入。"]; return; }
    NSUInteger ng=grades.count-oldGrades.count, nm=mounts.count-oldMounts.count;
    if (!ng && !nm) {
        [self.bridge callJS:@"onToast" withDict:@{@"message":@"所选版本没有可新增的预设"}]; return;
    }
    NSAlert* confirm=[NSAlert new];
    confirm.messageText=[NSString stringWithFormat:@"从 %@ 导入预设？",entry[0]];
    confirm.informativeText=[NSString stringWithFormat:@"新增 %lu 个调色预设、%lu 个装裱预设。同名且参数相同的预设已跳过，参数不同的将自动编号。",(unsigned long)ng,(unsigned long)nm];
    [confirm addButtonWithTitle:@"导入"];
    [confirm addButtonWithTitle:@"取消"];
    if ([confirm runModal]!=NSAlertFirstButtonReturn) return;
    if (![oldGrades isEqual:read_grade_presets(self.catalog.catalogRoot)] ||
        ![oldMounts isEqual:([defaults objectForKey:@"mountPresets"] ?: @[])]) {
        [self libraryError:@"预设已变化，请重新检查。"]; return;
    }
    if (ng && ![[NSJSONSerialization dataWithJSONObject:grades options:0 error:nil]
            writeToFile:[self.catalog.catalogRoot stringByAppendingPathComponent:@"grade-presets.json"]
            options:NSDataWritingAtomic error:nil]) {
        [self libraryError:@"无法保存预设，请检查磁盘空间与权限。"]; return;
    }
    if (nm) [defaults setObject:mounts forKey:@"mountPresets"];
    [self.bridge callJS:@"onImportedPresets" withDict:@{@"gradePresets":grades,@"mountPresets":mounts}];
}

- (void)menuMigrate:(id)sender {
    NSOpenPanel* panel=[NSOpenPanel openPanel];
    panel.title=@"从旧图库创建副本";
    panel.message=@"请选择旧版 Koma 或 ChromaFilm 文件夹中的 library.sqlite。旧库和照片不会被移动。";
    panel.directoryURL=[NSURL fileURLWithPath:self.catalog.catalogRoot.stringByDeletingLastPathComponent isDirectory:YES];
    panel.allowedContentTypes=@[[UTType typeWithFilenameExtension:@"sqlite"]];
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
        if (r==NSModalResponseOK) [self prepareMigration:panel.URL.path];
    }];
}

- (void)prepareMigration:(NSString*)source {
    if (!source.length) return;
    if (self.catalog.migrating || _exports.batchActive || _exports.singleActive || self.catalog.switching || self.catalog.backingUp) { [self libraryError:@"请等当前任务结束。"]; return; }
    self.catalog.migrating=true;
    [self.bridge callJS:@"onToast" withDict:@{@"message":@"正在检查图库副本…"}];
    NSString* key=NSUUID.UUID.UUIDString;
    NSString* stage=[self.catalog.catalogRoot stringByAppendingPathComponent:[@".stage-" stringByAppendingString:key]];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSDictionary* info=snapshot_catalog(source,stage);
        dispatch_async(dispatch_get_main_queue(),^{
            self.catalog.migrating=false;
            NSFileManager* fm=NSFileManager.defaultManager;
            if (!info || !self.window) {
                [fm removeItemAtPath:stage error:nil];
                if (self.window) [self libraryError:@"无法获得完整快照。请退出旧版，检查文件、可用空间及图库版本后重试。"];
                return;
            }
            NSAlert* alert=[NSAlert new];
            alert.messageText=@"创建并打开独立图库？";
            alert.informativeText=[NSString stringWithFormat:@"%@\n%@ 张照片，%@ 张有编辑，%@ 个相册，%@ 张原片离线。\n仅复制图库记录，保留原有文件与当前图库。",source,info[@"photos"],info[@"edited"],info[@"albums"],info[@"missing"]];
            [alert addButtonWithTitle:@"创建并打开"];
            [alert addButtonWithTitle:@"取消"];
            [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
                if (r!=NSAlertFirstButtonReturn) { [fm removeItemAtPath:stage error:nil]; return; }
                if (![self installCatalogCopy:stage source:source key:key]) {
                    [fm removeItemAtPath:stage error:nil];
                    [self libraryError:@"无法保存新图库，请检查目录权限与可用空间。"]; return;
                }
                [self switchCatalog:key];
            }];
        });
    });
}

- (void)locatePhoto:(NSString*)pid {
    NSDictionary* row=[self.catalog.library photoById:pid];
    if (!row || [row[@"exists"] boolValue]) { [self pushLibraryRefresh]; return; }
    NSOpenPanel* panel=[NSOpenPanel openPanel];
    panel.title=@"重新定位原片";
    panel.message=[NSString stringWithFormat:@"原路径：%@\n请核对所选照片。仅更新目录引用，保留编辑和相册。",row[@"path"]];
    panel.prompt=@"确认关联";
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r){
        if (r!=NSModalResponseOK) return;
        NSString* path=panel.URL.path;
        dispatch_async(self.catalog.queue, ^{
            NSString* issue=[self.catalog.library relinkPhoto:pid toPath:path];
            if (issue) {
                dispatch_async(dispatch_get_main_queue(),^{ [self libraryError:issue]; });
                return;
            }
            {
                self->_render.invalidateAll();
            }
            NSString* cached=[self rawPreviewCachePathForPhotoId:pid];
            if (cached) [NSFileManager.defaultManager removeItemAtPath:cached error:nil];
            [self.bridge callJS:@"onThumbUpdated" withDict:@{@"photoId":pid}];
            [self pushLibraryRefresh];
            [self loadPhotoById:pid fallbackEdit:nil prefetchIds:nil];
        });
    }];
}

- (void)refreshCatalog:(id)sender { [self pushLibraryRefresh]; }
- (void)menuImportFiles:(id)sender { [self presentImportDialog]; }
- (void)menuMountExternalCatalog:(id)sender { [self presentExternalCatalogDialog]; }
- (void)menuExportFile:(id)sender { [self.bridge evalJS:@"document.getElementById('btn-export')?.click();"]; }
- (void)menuToggleLibrary:(id)sender { [self.bridge evalJS:@"window.ChromaUI && window.ChromaUI.toggleLibrary();"]; }
- (void)menuUndoEdit:(id)sender { [self.bridge evalJS:@"window.ChromaUI?.historyStep(-1)"]; }
- (void)menuRedoEdit:(id)sender { [self.bridge evalJS:@"window.ChromaUI?.historyStep(1)"]; }
- (void)menuToggleGrid:(id)sender { [self.bridge evalJS:@"window.ChromaUI && window.ChromaUI.toggleGrid();"]; }


- (void)presentExternalCatalogDialog {
    if (self.catalog.migrating || _exports.batchActive || _exports.singleActive || self.catalog.switching) {
        [self.bridge callJS:@"onToast" withDict:@{@"message": @"请等待当前任务完成"}];
        return;
    }
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.title = @"只读挂载 Lightroom / Capture One 目录";
    panel.message = @"选择 .lrcat、.cocatalog、.cocatalogdb 或 .cosessiondb。Koma 仅只读复制快照，绝不修改原目录或原片。";
    panel.canChooseFiles = YES;
    panel.canChooseDirectories = NO;
    panel.treatsFilePackagesAsDirectories = NO;
    panel.allowsMultipleSelection = NO;
    NSMutableArray<UTType*>* types = [NSMutableArray array];
    for (NSString* ext in @[@"lrcat", @"cocatalog", @"cocatalogdb", @"cosessiondb"]) {
        UTType* t = [UTType typeWithFilenameExtension:ext];
        if (t) [types addObject:t];
    }
    if (types.count) panel.allowedContentTypes = types;

    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSModalResponseOK || !panel.URL) return;
        NSString* path = panel.URL.path;
        auto targetLibrary=self.catalog.library;
        [self.bridge callJS:@"onToast" withDict:@{@"message": @"正在只读解析外部图库快照…"}];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            NSDictionary* info = KomaExternalCatalog::inspect_readonly(path, cf_supported_extensions());
            dispatch_async(dispatch_get_main_queue(), ^{
                if (targetLibrary!=self.catalog.library || self.catalog.switching) {
                    [self libraryError:@"当前图库已切换，已取消外部目录导入。"];
                    return;
                }
                if (![info[@"ok"] boolValue]) {
                    [self libraryError:info[@"error"] ?: @"无法解析该外部目录"];
                    return;
                }
                NSArray* entries = info[@"entries"];
                NSArray* collections = info[@"collections"];
                NSUInteger online = [info[@"onlineCount"] unsignedIntegerValue];
                NSUInteger offline = [info[@"offlineCount"] unsignedIntegerValue];
                if (online == 0) {
                    [self libraryError:[NSString stringWithFormat:@"检测到 %@ 目录「%@」，但磁盘上未找到可读取的在线原片（%lu 张离线）。",
                        info[@"kind"], info[@"name"], (unsigned long)offline]];
                    return;
                }
                NSAlert* alert = [NSAlert new];
                alert.messageText = [NSString stringWithFormat:@"只读挂载 %@ 目录「%@」？", info[@"kind"], info[@"name"]];
                alert.informativeText = [NSString stringWithFormat:
                    @"找到 %lu 张在线原片（%lu 张离线已跳过）、%lu 个收藏集/相册。\n\n"
                    @"Koma 将以非破坏方式引用磁盘原片，并为新照片导入星标、色标和相册，保留当前图库的已有标记。不会修改原 %@ 目录或移动任何照片文件。",
                    (unsigned long)online, (unsigned long)offline, (unsigned long)collections.count, info[@"kind"]];
                [alert addButtonWithTitle:@"确认挂载"];
                [alert addButtonWithTitle:@"取消"];
                [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r) {
                    if (r != NSAlertFirstButtonReturn) return;
                    dispatch_async(self.catalog.queue, ^{
                        if (targetLibrary!=self.catalog.library) return;
                        NSDictionary* res = [targetLibrary importExternalEntries:entries
                                                                    collections:collections
                                                                     sourceName:info[@"name"]];
                        if (res[@"error"]) {
                            dispatch_async(dispatch_get_main_queue(), ^{ [self libraryError:res[@"error"]]; });
                            return;
                        }
                        self.catalog.lastLibraryFilter = @{@"scope": @"all", @"sortBy": @"imported"};
                        NSDictionary* snap = [self.catalog.library queryLibrary:self.catalog.lastLibraryFilter];
                        [self.bridge callJS:@"onLibraryData" withDict:snap];
                        NSString* msg = [NSString stringWithFormat:@"已挂载 %@：%@ 张照片，%@ 个相册",
                            info[@"kind"], res[@"importedCount"], res[@"albumsCreated"]];
                        [self.bridge callJS:@"onToast" withDict:@{@"message": msg}];
                        NSString* firstId = res[@"firstPhotoId"];
                        if (firstId.length > 0 && !self.currentPhotoId.length) {
                            [self loadPhotoById:firstId];
                        }
                    });
                }];
            });
        });
    }];
}


@end
