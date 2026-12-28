#import "KomaCatalog.hpp"
#import "KomaPresets.hpp"
#import "KomaSelection.hpp"
#include <fcntl.h>
#import "KomaExport.hpp"
#import "KomaRaw.hpp"
#import "KomaEditorIPC.hpp"
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#import <CoreImage/CoreImage.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "KomaOutput.hpp"
#import "KomaReferenceMatch.hpp"
#import "KomaAutoGrade.hpp"
#import "KomaBurstCluster.hpp"
#import "KomaExternalCatalog.hpp"
#import "KomaXmpSidecar.hpp"

#include "chromafilm_metal.h"
#import "CFLibraryStore.hpp"
#import "CFFilmFrame.hpp"
#ifdef KOMA_USE_METAL_CANVAS
#import "KomaMetalCanvas.h"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <future>
#include <list>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <unistd.h>
#include <vector>

#import "KomaImageCodec.hpp"
#import "KomaLutExport.hpp"

// Drag-and-Drop Enabled WKWebView Subclass (Supports Multi-File & Folders!)
// ---------------------------------------------------------------------------

@protocol CFDropDelegate <NSObject>
- (void)handleDroppedFileURLs:(NSArray<NSURL*>*)urls;
- (void)handleDragHover:(BOOL)hovering;
@end

@interface CFDropWebView : WKWebView
@property (nonatomic, weak) id<CFDropDelegate> dropDelegate;
@end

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

// ---------------------------------------------------------------------------
// Main macOS Application Delegate, Library Store & Metal Darkroom Controller
// ---------------------------------------------------------------------------

struct DecodedPreviewEntry {
    std::string photoId;
    std::string path;
    uint64_t size=0;
    double mtime=0;
    bool matches(NSString* file) const {
        NSDictionary* attrs=[NSFileManager.defaultManager attributesOfItemAtPath:file error:nil];
        return attrs && path==file.UTF8String && size==attrs.fileSize && mtime==attrs.fileModificationDate.timeIntervalSince1970;
    }
    std::vector<float> linearRgba;
    uint32_t width = 0;
    uint32_t height = 0;
    int isRaw = 0;
    float autoEv = 0.0f;
    float legacyAutoEv = 0.0f;
    float highlightTrim = 0.0f;
    float jpegStrength = 0.0f;
    float meteredEv(bool legacy) const { return legacy ? legacyAutoEv : autoEv; }
    NSData* origJpeg = nil;
    NSData* wideOrigJpeg = nil;
    NSData* legacyOrigJpeg = nil;
    std::mutex compareMutex;
    NSDictionary* compareSettings=nil;
    NSData* compareJpeg=nil;
    bool compareLegacy=false;
    bool compareWide=false;
    NSData* original(bool legacy,NSDictionary* corrections=nil,bool wideGamut=false) {
        if (legacy) wideGamut=false;
        NSData* base=legacy ? legacyOrigJpeg : (wideGamut && wideOrigJpeg ? wideOrigJpeg : origJpeg);
        if (!corrections.count) return base;
        std::lock_guard<std::mutex> lock(compareMutex);
        NSMutableDictionary* geometry=[corrections mutableCopy];
        [geometry removeObjectsForKeys:@[@"spots",@"caRed",@"caBlue"]];
        if (compareLegacy==legacy && compareWide==wideGamut && [compareSettings isEqual:geometry] && compareJpeg) return compareJpeg;
        KomaPhoto::Plane plane(width,height,geometry);
        if (plane.identity()) return base;
        compareLegacy=legacy;
        compareWide=wideGamut;
        compareSettings=geometry;
        compareJpeg=encode_linear_preview_to_srgb_jpeg(linearRgba.data(),width,height,isRaw,meteredEv(legacy),.88f,&plane,wideGamut);
        return compareJpeg;
    }
};

// Crop mode (64) exposes the entire corrected plane for its handles. It
// never changes the saved crop, filmstrip thumbnail or exported image.
static NSData* finish_preview(DecodedPreviewEntry& entry,bool legacy,const CFFilmFrameOptions& frame,
                              const float* pixels,CFHistogramData& hist,CFFrameInset& inset,
                              NSData* __strong* original,bool cropMode=false,bool wideGamut=false) {
    CFFilmFrameOptions visible=frame;
    if (cropMode) {
        NSMutableDictionary* c=[frame.corrections mutableCopy];
        [c removeObjectsForKeys:@[@"crop",@"aspect"]];
        visible=CFFilmFrameOptions{};
        visible.corrections=c;
    }
    KomaPhoto::Plane plane(entry.width,entry.height,visible.corrections);
    std::unique_ptr<float,decltype(&free)> mapped(nullptr,&free);
    if (!plane.identity()) {
        mapped.reset(KomaPhoto::project(pixels,plane));
        if (!mapped) return nil;
        pixels=mapped.get();
        KomaPhoto::histogram(pixels,plane.width,plane.height,hist);
    }
    if (original) *original=entry.original(legacy,visible.corrections,wideGamut);
    return encode_float_srgb_framed_to_jpeg(pixels,plane.width,plane.height,visible,.91f,&inset,
                                            wideGamut ? kCGColorSpaceDisplayP3 : kCGColorSpaceSRGB);
}

struct RenderedFrameEntry {
    std::string cacheKey;
    NSData* frameJpeg = nil;
    NSDictionary* histogram = nil;
    CFFrameInset inset{};
};

@interface ChromaFilmAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate, WKURLSchemeHandler, CFDropDelegate> {
    CFEngineRef _engine;
    dispatch_queue_t _gpuQueue;
    dispatch_queue_t _decodeQueue;
    dispatch_queue_t _selectionQueue;
    std::atomic<uint64_t> _selectionTicket;
    dispatch_source_t _memoryEvents;
    std::atomic<unsigned long> _pressure;
    dispatch_semaphore_t _decodeSem;
    dispatch_queue_t _libQueue;
    dispatch_queue_t _thumbQueue;

    // Active preview photo buffers (zero-copy shared_ptr from LRU cache!)
    std::shared_ptr<DecodedPreviewEntry> _activePreview;
    uint32_t _prevW;
    uint32_t _prevH;
    int _isRaw;
    int _renderVersion;
    bool _jpegDisabled;
    std::atomic<int> _softProofAtomic;
    std::atomic<bool> _directForImport;
#ifdef KOMA_USE_METAL_CANVAS
    id<MTLTexture> _canvasDisplayTex[2];   // gpuQueue ping-pong double buffer
    uint32_t _canvasDisplayIdx;            // gpuQueue only
    std::string _canvasComparePhotoId;     // gpuQueue only
    std::string _canvasCompareGeomKey;     // gpuQueue only
    std::string _canvasDisplayPhotoId;     // main queue only
    bool _snapshotMode;
    bool _metalCanvasEligible;             // main queue only
    bool _metalCanvasVisibleJS;            // main queue only
    NSRect _metalCanvasRect;               // main queue only (WebView top-left coords)
#endif
    std::string _loadedRecipeId;
    std::string _gpuNegativePhotoId;
    std::string _gpuDarkroomPhotoId;
    std::string _activeRecipeId;
    KomaDevelopOptions _lastDevOpt;
    CFDarkroomOptions _lastDarkOpt;
    KomaGradeOptions _lastGrading;
    CFFilmFrameOptions _lastFrameOpt;
    NSString* _currentCapturedAt;
    NSDictionary* _currentMetadata;
    CGSize _currentSourceSize; // main queue, for the export accessory
    NSDictionary* _currentSourceMetadata;

    // Fast In-Memory LRU Caches (turns photo switching from 1-4s -> < 10 ms!)
    std::mutex _cacheMutex;
    std::list<std::shared_ptr<DecodedPreviewEntry>> _previewLRU;     // up to 6 previews
    std::list<RenderedFrameEntry> _frameLRU;                         // up to 32 frames (~10 MB max)
    std::unordered_map<std::string, std::shared_future<std::shared_ptr<DecodedPreviewEntry>>> _inflightDecodes;

    // Thread-safe encoded image buffers served via chromafilm:// scheme
    std::mutex _imgMutex;
    NSData* _origJpeg;
    NSData* _frameJpeg;
    NSData* _variantCompareJpeg;
    bool _variantCompareActive; // gpuQueue only
    uint64_t _originalVersion; // guarded by _imgMutex
    std::atomic<uint64_t> _frameSeq;
    std::atomic<uint64_t> _latestLoadTicket;
    std::atomic<uint64_t> _latestDevTicket;
    std::atomic<uint64_t> _latestDarkTicket;
    std::atomic<uint64_t> _latestGradeTicket;
    std::atomic<uint64_t> _latestFrameTicket;
    bool _singleActive, _switching, _migrating, _backingUp;
    std::atomic<bool> _saveFailed;
    NSMutableDictionary<NSString*,NSString*>* _pendingWrites; // confined to _libQueue
    bool _batchActive; // main queue only
    std::atomic<bool> _batchCancelRequested;
    std::atomic<bool> _sessionStopped;

    // Track active in-flight async URL scheme tasks (eliminates pointer-reuse ABA & unbounded set growth)
    std::mutex _taskMutex;
    std::set<uintptr_t> _activeTasks;
}
@property (nonatomic, strong) dispatch_source_t editorListener;
@property (nonatomic, strong) NSUUID* editorSession;
@property (nonatomic, strong) NSMenuItem* editorMenu;
@property (nonatomic, strong) NSTask* httpMcpTask;
@property (nonatomic, copy) NSString* httpMcpUrl;
@property (nonatomic, copy) NSString* httpMcpToken;
@property (nonatomic, strong) NSMenuItem* httpMcpMenu;
@property (nonatomic, strong) NSWindow* window;
@property (nonatomic, strong) CFDropWebView* webView;
@property (nonatomic) CFSoftProofMode softProofMode;
#ifdef KOMA_USE_METAL_CANVAS
@property (nonatomic, strong) KomaMetalCanvasView* metalCanvas;
#endif
@property (nonatomic, strong) CFLibraryStore* library;
@property (nonatomic, copy) NSString* catalogRoot;
@property (nonatomic, copy) NSString* catalogKey;
@property (nonatomic, strong) NSString* resourceRoot;
@property (nonatomic, strong) NSString* webRoot;
@property (nonatomic, strong) NSString* cacheRoot;
@property (atomic, copy) NSString* currentPhotoId;
@property (atomic, copy) NSString* currentPhotoPath;
@property (nonatomic, strong) NSArray<NSURL*>* pendingOpenURLs;
@property (nonatomic, copy) NSString* pendingSnapshotCommand;
@property (atomic, copy) NSDictionary* lastLibraryFilter;
@end

@interface ChromaFilmAppDelegate (RenderPipeline)
- (CFSoftProofMode)softProofMode;
- (void)setSoftProofMode:(CFSoftProofMode)mode;
- (void)applyMetalCanvasPresentation;
- (void)updateMetalCanvasTextureUseGraded:(int)useGraded photoId:(const std::string&)pid;
- (void)handleMemoryPressure:(unsigned long)event;
- (void)resolvePaths;
- (void)initializeEngine:(char*)err capacity:(size_t)capacity;
- (void)updateThumbnail:(NSData*)jpg photoId:(NSString*)pid;
- (bool)lookupFrameCache:(const std::string&)key outJpeg:(NSData* __strong *)outJpg outHist:(NSDictionary* __strong *)outHist outInset:(CFFrameInset*)outInset;
- (void)storeFrameCache:(const std::string&)key jpeg:(NSData*)jpg hist:(NSDictionary*)hist inset:(const CFFrameInset&)inset;
- (std::shared_ptr<DecodedPreviewEntry>)decodePreviewSyncAtPath:(NSString*)path photoId:(NSString*)photoId maxEdge:(uint32_t)maxEdge;
- (std::shared_ptr<DecodedPreviewEntry>)decodePreviewSyncAtPath:(NSString*)path photoId:(NSString*)photoId;
- (std::shared_ptr<DecodedPreviewEntry>)acquirePreviewAtPath:(NSString*)path photoId:(NSString*)photoId hitCache:(bool*)outHitCache;
- (void)prefetchPhotoIds:(NSArray<NSString*>*)photoIds;
- (bool)prepareGradeInput:(const std::string&)pid developMs:(double*)devMs darkMs:(double*)darkMs;
- (bool)ensureGpuDarkroomReadyForPhoto:(const std::string&)pid;
- (void)saveCompositionThumbnail:(NSDictionary*)edit photoId:(NSString*)pid;
- (void)loadPhotoById:(NSString*)photoId;
- (void)loadPhotoById:(NSString*)photoId fallbackEdit:(NSDictionary*)fallbackEdit prefetchIds:(NSArray<NSString*>*)prefetchIds;
- (NSDictionary*)runClosedLoopReferenceMatch:(const KomaReferenceMatch::ImageStats&)refStats srcStats:(const KomaReferenceMatch::ImageStats&)srcStats entry:(const DecodedPreviewEntry&)entry thumbDataUrl:(NSString*)thumbDataUrl forAgent:(BOOL)forAgent;
- (NSDictionary*)runClosedLoopAutoGradeForEntry:(const DecodedPreviewEntry&)entry path:(NSString*)path intent:(NSString*)intent explicitRecipe:(NSString*)explicitRecipe resolveProfile:(NSDictionary* (^)(NSString* rid))resolveProfile;
- (CGImageRef)renderPhotoImageForId:(NSString*)pid fullRes:(BOOL)fullRes bits16:(BOOL)bits16 outFormatMm:(float*)outFmt outRecipeId:(std::string*)outRid outFilmCode:(std::string*)outCode;
@end

@interface ChromaFilmAppDelegate (CatalogSession)
- (NSString*)activeLanguage;
- (void)applyLanguage:(NSString*)lang notifyWeb:(BOOL)notifyWeb;
- (void)menuSetLanguageZh:(id)sender;
- (void)menuSetLanguageEn:(id)sender;
- (void)buildMainMenu;
- (void)libraryError:(NSString*)reason;
- (NSString*)catalogPath:(NSString*)key;
- (NSString*)catalogTitle:(NSString*)key;
- (void)retryPendingWrites;
- (NSString*)backupDirectory;
- (BOOL)automaticBackup;
- (void)menuBackup:(id)sender;
- (NSOpenPanel*)restorePanel;
- (void)menuRestore:(id)sender;
- (BOOL)installCatalogCopy:(NSString*)stage source:(NSString*)source key:(NSString*)key;
- (BOOL)recoverAtStartup;
- (void)switchCatalog:(NSString*)key;
- (void)menuCatalogs:(id)sender;
- (void)menuImportPresets:(id)sender;
- (void)menuMigrate:(id)sender;
- (void)prepareMigration:(NSString*)source;
- (void)locatePhoto:(NSString*)pid;
- (void)presentExternalCatalogDialog;
- (void)menuExportLut:(id)sender;
- (void)menuWriteXmpSidecar:(id)sender;
@end

@interface ChromaFilmAppDelegate (WebBridge) <WKScriptMessageHandler>
@end

@interface ChromaFilmAppDelegate (ExportService)
- (bool)renderFullPhotoAtPath:(NSString*)srcPath photoId:(NSString*)photoId withParams:(NSDictionary*)params previewMeter:(const DecodedPreviewEntry*)preview formatTag:(NSString*)fmtTag targetURL:(NSURL*)targetURL savedURL:(NSURL* __strong*)saved destination:(ExportDestination*)outputDir;
- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params formatTag:(NSString*)formatTag targetURL:(NSURL*)url;
- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params formatTag:(NSString*)formatTag targetURL:(NSURL*)url savedURL:(NSURL* __strong*)saved;
- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params formatTag:(NSString*)formatTag targetURL:(NSURL*)url savedURL:(NSURL* __strong*)saved destination:(ExportDestination*)dest;
- (void)presentExportDialogWithParams:(NSDictionary*)params;
- (void)presentBatchExportDialogForPhotoIds:(NSArray<NSString*>*)photoIds fallbackParams:(NSDictionary*)fallbackParams;
@end

@interface ChromaFilmAppDelegate (Agent)
- (void)setEditorControl:(BOOL)enabled;
- (BOOL)editorControlGranted;
- (BOOL)rememberEditorControl:(BOOL)enabled;
- (void)menuEditorControl:(id)sender;
- (int)runAgent:(NSArray<NSString*>*)args;
@end

static ChromaFilmAppDelegate* activeController;

@implementation ChromaFilmAppDelegate

- (instancetype)init {
    self = [super init];
    if (self) {
        _engine = nullptr;
        _gpuQueue    = dispatch_queue_create("com.chromafilm.metal.gpu", DISPATCH_QUEUE_SERIAL);
        _selectionQueue=dispatch_queue_create("dev.koma.selection",DISPATCH_QUEUE_SERIAL);
        _selectionTicket=0;
        _directForImport=false;
        _decodeQueue = dispatch_queue_create("com.chromafilm.preview.decode", DISPATCH_QUEUE_CONCURRENT);
        long decodeSlots = std::clamp<long>(static_cast<long>(NSProcessInfo.processInfo.activeProcessorCount / 2), 2, 4);
        _decodeSem   = dispatch_semaphore_create(decodeSlots);
        _pressure=0;
        _memoryEvents=dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE,0,
            DISPATCH_MEMORYPRESSURE_NORMAL|DISPATCH_MEMORYPRESSURE_WARN|DISPATCH_MEMORYPRESSURE_CRITICAL,
            dispatch_get_global_queue(QOS_CLASS_UTILITY,0));
        if (_memoryEvents) {
            __weak ChromaFilmAppDelegate* weakSelf=self;
            dispatch_source_set_event_handler(_memoryEvents,^{
                ChromaFilmAppDelegate* owner=weakSelf;
                if (owner) [owner handleMemoryPressure:dispatch_source_get_data(owner->_memoryEvents)];
            });
            dispatch_resume(_memoryEvents);
        }
        _libQueue    = dispatch_queue_create("com.chromafilm.library.db", DISPATCH_QUEUE_SERIAL);
        _thumbQueue  = dispatch_queue_create("com.chromafilm.library.thumbs", DISPATCH_QUEUE_CONCURRENT);
        _prevW = _prevH = 0;
        _isRaw = 0;
        _renderVersion = CF_RENDER_VERSION;
        _softProofAtomic.store(CF_SOFT_PROOF_NONE);
#ifdef KOMA_USE_METAL_CANVAS
        _snapshotMode = false;
        _metalCanvasEligible = false;
        _metalCanvasVisibleJS = false;
        _metalCanvasRect = NSZeroRect;
#endif
        _activeRecipeId = "portra400_documentary";
        std::memset(&_lastDevOpt, 0, sizeof(_lastDevOpt));
        _lastDevOpt.format_width_mm = 36.0f;
        _lastDevOpt.crop_fraction = 1.0f;
        _lastDevOpt.enable_grain = 1;
        _lastDevOpt.seed = 202;
        std::memset(&_lastDarkOpt, 0, sizeof(_lastDarkOpt));
        cf_grading_init_default(&_lastGrading);
        _lastFrameOpt = CFFilmFrameOptions{};
        _currentCapturedAt = @"";
        _saveFailed.store(false);
        _pendingWrites=[NSMutableDictionary dictionary];
        _frameSeq.store(0);
        _latestLoadTicket.store(0);
        _latestDevTicket.store(0);
        _latestDarkTicket.store(0);
        _latestGradeTicket.store(0);
        _latestFrameTicket.store(0);
        _batchCancelRequested.store(false);
        self.lastLibraryFilter = @{@"scope": @"all", @"sortBy": @"imported"};
    }
    return self;
}


- (void)evalJS:(NSString*)js {
    dispatch_async(dispatch_get_main_queue(), ^{
        [self.webView evaluateJavaScript:js completionHandler:nil];
    });
}

- (void)callJS:(NSString*)fnName withDict:(NSDictionary*)dict {
    if (!dict) dict = @{};
    NSError* jerr = nil;
    NSData* json = [NSJSONSerialization dataWithJSONObject:dict options:0 error:&jerr];
    if (!json || jerr) return;
    NSString* jsonStr = [[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding];
    NSString* js = [NSString stringWithFormat:@"window.ChromaNative && window.ChromaNative.%@(%@);", fnName, jsonStr];
    [self evalJS:js];
}


- (void)applicationDidFinishLaunching:(NSNotification*)notification { [self startSession]; }

- (void)startSession {
    [self resolvePaths];
    BOOL switching=self.catalogKey!=nil;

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
    self.catalogRoot=appSup;
    NSString* marker=[appSup stringByAppendingPathComponent:@"current.txt"];
    NSString* last=[NSString stringWithContentsOfFile:marker encoding:NSUTF8StringEncoding error:nil];
    if (!self.catalogKey) self.catalogKey=[[NSUUID alloc] initWithUUIDString:last ?: @""] ? last : @"main";
    // Only a first launch may create a blank catalog. A vanished database is a recovery event.
    BOOL first=!switching && !last.length && ![fm fileExistsAtPath:[appSup stringByAppendingPathComponent:@"Backups"]];
    for (;;) {
        NSString* base=[self catalogPath:self.catalogKey];
        self.cacheRoot=[caches stringByAppendingPathComponent:self.catalogKey];
        if (first || [fm fileExistsAtPath:[base stringByAppendingPathComponent:@"library.sqlite"]])
            self.library=[[CFLibraryStore alloc] initWithBaseDirectory:base cacheDirectory:self.cacheRoot];
        if (self.library) break;
        first=NO;
        NSAlert* alert=[NSAlert new];
        alert.messageText=@"无法打开图库";
        alert.informativeText=@"请检查数据库、目录权限及剩余磁盘空间。可以用备份创建独立图库。";
        if (switching) { [alert runModal]; return; }
        [alert addButtonWithTitle:@"从备份恢复…"];
        [alert addButtonWithTitle:@"退出"];
        if (![self.catalogKey isEqual:@"main"]) [alert addButtonWithTitle:@"返回主图库"];
        NSModalResponse response=[alert runModal];
        if (response==NSAlertFirstButtonReturn) { [self recoverAtStartup]; continue; }
        if (response==NSAlertThirdButtonReturn) { self.catalogKey=@"main"; continue; }
        [NSApp terminate:nil];
        return;
    }

    char err[512]{};
    [self initializeEngine:err capacity:sizeof(err)];
    if (!_engine) {
        NSAlert* alert = [NSAlert new];
        alert.messageText = @"Metal 引擎初始化失败";
        alert.informativeText = [NSString stringWithUTF8String:err];
        [alert runModal];
        if (!switching) [NSApp terminate:nil];
        return;
    }
    [self buildMainMenu];
    BOOL remembered=[self.catalogKey writeToFile:marker atomically:YES encoding:NSUTF8StringEncoding error:nil];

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
    self.window.title = [self catalogTitle:self.catalogKey];
    self.window.titleVisibility = NSWindowTitleHidden;
    self.window.titlebarAppearsTransparent = YES;
    self.window.movableByWindowBackground = YES;
    self.window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    self.window.backgroundColor = [NSColor colorWithSRGBRed:0.043 green:0.047 blue:0.059 alpha:1.0];
    self.window.minSize = NSMakeSize(1080, 700);
    [self.window center];

    WKWebViewConfiguration* cfg = [WKWebViewConfiguration new];
    [cfg setURLSchemeHandler:self forURLScheme:@"chromafilm"];
    [cfg.userContentController addScriptMessageHandler:self name:@"chromafilm"];

    const char* snapOutEnv = getenv("CHROMAFILM_SNAPSHOT_OUT");
#ifdef KOMA_USE_METAL_CANVAS
    _snapshotMode = (!switching && snapOutEnv && snapOutEnv[0]);
    if (!_snapshotMode) {
        id<MTLDevice> sharedDev = (__bridge id<MTLDevice>)cf_engine_metal_device(_engine);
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
                [self evalJS:[NSString stringWithFormat:@"window.ChromaUI && window.ChromaUI.selectRecipe('%@');", recipeOverride]];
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
        if (self.webView && _engine) {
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
    if (_engine) cf_engine_destroy(_engine);
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    if (!self.webView) return NSTerminateNow;
    if (_switching || _migrating || _backingUp) {
        [self callJS:@"onToast" withDict:@{@"message":@"请等图库操作完成后再退出。"}];
        return NSTerminateCancel;
    }
    if (_singleActive || _batchActive) {
        NSAlert* alert=[NSAlert new];
        alert.messageText=@"正在导出照片";
        alert.informativeText=@"退出时会等待当前照片完成，后续照片将不再导出。";
        [alert addButtonWithTitle:@"继续导出"];
        [alert addButtonWithTitle:@"停止并退出"];
        if ([alert runModal]!=NSAlertSecondButtonReturn) return NSTerminateCancel;
        _batchCancelRequested.store(true);
    }
    [self.webView evaluateJavaScript:@"window.ChromaUI?.flushSaveEdit()" completionHandler:^(id value,NSError* error){
        dispatch_async(self->_libQueue, ^{
            [self retryPendingWrites];
            BOOL backupOK=error || self->_saveFailed || [self automaticBackup];
            // AppKit spins a nested run loop for NSTerminateLater. The main dispatch
            // queue itself may be waiting inside terminate: and cannot drain again.
            CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{
                if (self->_saveFailed || error || !backupOK) {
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
    if (self.httpMcpTask && self.httpMcpTask.running) {
        [self.httpMcpTask terminate];
    }
    self.httpMcpTask = nil;
    [self setEditorControl:NO];
    _batchCancelRequested.store(true);
    dispatch_sync(_libQueue, ^{});
    dispatch_sync(_gpuQueue, ^{
        if (_engine) {
            cf_engine_destroy(_engine);
            _engine = nullptr;
        }
    });
    [self.library close];
}

// ---------------------------------------------------------------------------
// WKURLSchemeHandler: Web Assets, Live Frame & Async Thumbnails
// ---------------------------------------------------------------------------

- (void)webView:(WKWebView*)webView startURLSchemeTask:(id<WKURLSchemeTask>)urlSchemeTask {
    NSURL* url = urlSchemeTask.request.URL;
    NSString* host = url.host ?: @"";
    NSString* rel = url.path ?: @"";
    if ([rel hasPrefix:@"/"]) rel = [rel substringFromIndex:1];

    // Async Thumbnail Route: chromafilm://app/__thumb?id=<photoId>&orig=0
    if ([host isEqualToString:@"app"] && [rel isEqualToString:@"__thumb"]) {
        NSURLComponents* comps = [NSURLComponents componentsWithURL:url resolvingAgainstBaseURL:NO];
        NSString* pid = nil;
        BOOL preferOrig = NO;
        for (NSURLQueryItem* qi in comps.queryItems) {
            if ([qi.name isEqualToString:@"id"]) pid = qi.value;
            else if ([qi.name isEqualToString:@"orig"]) preferOrig = [qi.value boolValue];
        }
        uintptr_t taskKey = reinterpret_cast<uintptr_t>((__bridge const void*)urlSchemeTask);
        {
            std::lock_guard<std::mutex> lk(_taskMutex);
            _activeTasks.insert(taskKey);
        }
        dispatch_async(_thumbQueue, ^{
            NSData* thumbData = [self.library thumbnailDataForPhotoId:pid preferOriginal:preferOrig];
            dispatch_async(dispatch_get_main_queue(), ^{
                {
                    std::lock_guard<std::mutex> lk(_taskMutex);
                    if (_activeTasks.erase(taskKey) == 0) return;
                }
                if (!thumbData || thumbData.length == 0) {
                    [urlSchemeTask didFailWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorFileDoesNotExist userInfo:nil]];
                    return;
                }
                NSDictionary* hdrs = @{
                    @"Content-Type": @"image/jpeg",
                    @"Content-Length": [NSString stringWithFormat:@"%lu", (unsigned long)thumbData.length],
                    @"Cache-Control": @"no-store",
                    @"Access-Control-Allow-Origin": @"*",
                };
                NSHTTPURLResponse* resp = [[NSHTTPURLResponse alloc] initWithURL:url statusCode:200 HTTPVersion:@"HTTP/1.1" headerFields:hdrs];
                [urlSchemeTask didReceiveResponse:resp];
                [urlSchemeTask didReceiveData:thumbData];
                [urlSchemeTask didFinish];
            });
        });
        return;
    }

    // Async High-Res Compare Route (for 2-up / 4-up synchronized zoom burst compare):
    // chromafilm://app/__compare_photo?id=<photoId>&mode=<orig|graded>
    if ([host isEqualToString:@"app"] && [rel isEqualToString:@"__compare_photo"]) {
        NSURLComponents* comps = [NSURLComponents componentsWithURL:url resolvingAgainstBaseURL:NO];
        NSString* pid = nil;
        NSString* mode = @"orig";
        for (NSURLQueryItem* qi in comps.queryItems) {
            if ([qi.name isEqualToString:@"id"]) pid = qi.value;
            else if ([qi.name isEqualToString:@"mode"] && qi.value.length) mode = qi.value;
        }
        const BOOL wantGraded = [mode isEqualToString:@"graded"];
        uintptr_t taskKey = reinterpret_cast<uintptr_t>((__bridge const void*)urlSchemeTask);
        {
            std::lock_guard<std::mutex> lk(_taskMutex);
            _activeTasks.insert(taskKey);
        }
        dispatch_async(_libQueue, ^{
            NSDictionary* row = pid.length ? [self.library photoById:pid] : nil;
            NSString* pPath = row[@"path"];
            dispatch_async(_decodeQueue, ^{
                NSData* imgData = nil;
                if (wantGraded && pid.length) {
                    if ([pid isEqualToString:self.currentPhotoId]) {
                        std::lock_guard<std::mutex> lk(_imgMutex);
                        if (_frameJpeg.length) imgData = _frameJpeg;
                    }
                    if (!imgData.length) {
                        std::string prefix = std::string(pid.UTF8String) + "|";
                        std::lock_guard<std::mutex> lk(_cacheMutex);
                        for (const auto& f : _frameLRU) {
                            if (f.cacheKey.compare(0, prefix.size(), prefix) == 0 && f.frameJpeg.length) {
                                imgData = f.frameJpeg;
                                break;
                            }
                        }
                    }
                    if (!imgData.length) {
                        imgData = [self.library gradedThumbnailOnlyForPhotoId:pid];
                    }
                }
                if (!imgData.length && pPath.length) {
                    auto entry = [self acquirePreviewAtPath:pPath photoId:pid hitCache:nullptr];
                    if (entry) imgData = entry->wideOrigJpeg ?: entry->origJpeg;
                }
                if (!imgData.length && pid.length) {
                    imgData = [self.library thumbnailDataForPhotoId:pid preferOriginal:!wantGraded];
                }
                dispatch_async(dispatch_get_main_queue(), ^{
                    {
                        std::lock_guard<std::mutex> lk(_taskMutex);
                        if (_activeTasks.erase(taskKey) == 0) return;
                    }
                    if (!imgData.length) {
                        [urlSchemeTask didFailWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorFileDoesNotExist userInfo:nil]];
                        return;
                    }
                    NSDictionary* hdrs = @{
                        @"Content-Type": @"image/jpeg",
                        @"Content-Length": [NSString stringWithFormat:@"%lu", (unsigned long)imgData.length],
                        @"Cache-Control": @"no-store",
                        @"Access-Control-Allow-Origin": @"*",
                    };
                    NSHTTPURLResponse* resp = [[NSHTTPURLResponse alloc] initWithURL:url statusCode:200 HTTPVersion:@"HTTP/1.1" headerFields:hdrs];
                    [urlSchemeTask didReceiveResponse:resp];
                    [urlSchemeTask didReceiveData:imgData];
                    [urlSchemeTask didFinish];
                });
            });
        });
        return;
    }

    NSData* data = nil;
    NSString* mime = @"application/octet-stream";

    if ([host isEqualToString:@"app"]) {
        if ([rel isEqualToString:@"__frame"]) {
            std::lock_guard<std::mutex> lk(_imgMutex);
            data = _frameJpeg;
            mime = @"image/jpeg";
        } else if ([rel isEqualToString:@"__original"]) {
            std::lock_guard<std::mutex> lk(_imgMutex);
            data = _origJpeg;
            mime = @"image/jpeg";
        } else if ([rel isEqualToString:@"__variant_compare"]) {
            std::lock_guard<std::mutex> lk(_imgMutex);
            data = _variantCompareJpeg ?: _origJpeg;
            mime = @"image/jpeg";
        } else if ([rel isEqualToString:@"__manifest"]) {
            NSString* mpath = [self.resourceRoot stringByAppendingPathComponent:@"recipes/v1/manifest.json"];
            data = [NSData dataWithContentsOfFile:mpath];
            mime = @"application/json; charset=utf-8";
        } else {
            if (rel.length == 0) rel = @"index.html";
            NSString* base = self.webRoot.stringByStandardizingPath;
            NSString* full = [base stringByAppendingPathComponent:rel].stringByStandardizingPath;
            NSString* prefix = [base hasSuffix:@"/"] ? base : [base stringByAppendingString:@"/"];
            if ([full hasPrefix:prefix]) {
                data = [NSData dataWithContentsOfFile:full];
            }
            if ([rel hasSuffix:@".html"]) mime = @"text/html; charset=utf-8";
            else if ([rel hasSuffix:@".css"]) mime = @"text/css; charset=utf-8";
            else if ([rel hasSuffix:@".js"]) mime = @"application/javascript; charset=utf-8";
        }
    }

    if (!data) {
        [urlSchemeTask didFailWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorFileDoesNotExist userInfo:nil]];
        return;
    }

    NSDictionary* hdrs = @{
        @"Content-Type": mime,
        @"Content-Length": [NSString stringWithFormat:@"%lu", (unsigned long)data.length],
        @"Cache-Control": @"no-store",
        @"Access-Control-Allow-Origin": @"*",
    };
    NSHTTPURLResponse* resp = [[NSHTTPURLResponse alloc] initWithURL:url statusCode:200 HTTPVersion:@"HTTP/1.1" headerFields:hdrs];
    [urlSchemeTask didReceiveResponse:resp];
    [urlSchemeTask didReceiveData:data];
    [urlSchemeTask didFinish];
}

- (void)webView:(WKWebView*)webView stopURLSchemeTask:(id<WKURLSchemeTask>)urlSchemeTask {
    uintptr_t taskKey = reinterpret_cast<uintptr_t>((__bridge const void*)urlSchemeTask);
    std::lock_guard<std::mutex> lk(_taskMutex);
    _activeTasks.erase(taskKey);
}

// ---------------------------------------------------------------------------
// Batch Import, Drag & Drop, and Photo Loading
// ---------------------------------------------------------------------------

- (void)handleDragHover:(BOOL)hovering {
    [self evalJS:[NSString stringWithFormat:@"window.ChromaNative && window.ChromaNative.onDragHover(%@);",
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
    [self callJS:@"onError" withDict:@{@"message":@"图库更新失败，本次操作未提交。请检查记录和可用空间。"}];
}

- (void)pushLibraryRefresh {
    NSDictionary* filt = self.lastLibraryFilter ?: @{@"scope": @"all", @"sortBy": @"imported"};
    dispatch_async(_libQueue, ^{
        NSDictionary* snap = [self.library queryLibrary:filt];
        [self callJS:@"onLibraryData" withDict:snap];
    });
}

- (void)importURLsAndRefresh:(NSArray<NSURL*>*)urls openFirst:(BOOL)openFirst {
    [self callJS:@"onImportProgress" withDict:@{@"state": @"scanning"}];
    dispatch_async(_libQueue, ^{
        NSDictionary* res = [self.library importURLs:urls];
        if (res[@"error"]) { [self callJS:@"onError" withDict:@{@"message":res[@"error"]}]; return; }
        NSInteger count = [res[@"importedCount"] integerValue];
        NSString* firstId = res[@"firstPhotoId"] ?: @"";
        NSDictionary* snap = [self.library queryLibrary:self.lastLibraryFilter ?: @{@"scope": @"all"}];
        // The native import opens its first file. Prevent a simultaneous
        // automatic selection from publishing a second editor revision.
        NSMutableDictionary* imported=[snap mutableCopy];
        if (openFirst && firstId.length) imported[@"openingPhotoId"]=firstId;
        [self callJS:@"onLibraryData" withDict:imported];
        [self callJS:@"onImportProgress" withDict:@{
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

- (std::shared_ptr<DecodedPreviewEntry>)cachedPreviewForPhotoId:(const std::string&)pid {
    std::lock_guard<std::mutex> lk(_cacheMutex);
    for (auto it = _previewLRU.begin(); it != _previewLRU.end(); ++it) {
        if ((*it)->photoId == pid) {
            auto entry = *it;
            _previewLRU.erase(it);
            _previewLRU.push_front(entry);
            return entry;
        }
    }
    return nullptr;
}

- (void)storePreviewEntry:(std::shared_ptr<DecodedPreviewEntry>)entry {
    if (!entry) return;
    std::lock_guard<std::mutex> lk(_cacheMutex);
    for (auto it = _previewLRU.begin(); it != _previewLRU.end(); ++it) {
        if ((*it)->photoId == entry->photoId) {
            _previewLRU.erase(it);
            break;
        }
    }
    _previewLRU.push_front(entry);
    while (_previewLRU.size() > (_pressure.load() ? 1u : 6u)) {
        _previewLRU.pop_back();
    }
}

// Tag the comparison with the geometry of the delivered pixels. A slider
// can advance ahead of the renderer, so JS cannot infer this from its state.
- (uint64_t)publishFrame:(NSData*)jpeg original:(NSData*)original version:(uint64_t)version {
    std::lock_guard<std::mutex> lk(_imgMutex);
    _frameJpeg=jpeg;
    if (_origJpeg!=original) {
        _origJpeg=original;
        _originalVersion=version;
    }
    return _originalVersion;
}


@end

#import "KomaRenderPipeline.inc"
#import "KomaAgentIntegration.inc"
#import "KomaCatalogSession.inc"
#import "KomaWebBridge.inc"
#import "KomaExportService.inc"
#include "KomaAgentSession.inc"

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
