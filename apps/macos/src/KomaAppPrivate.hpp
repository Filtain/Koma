#pragma once
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#import "KomaRenderController.hpp"
#import "KomaExportCoordinator.hpp"
#import "KomaCatalogCoordinator.hpp"
#import "KomaWebBridgeRouter.hpp"
#import "KomaAgentHost.hpp"
#ifdef KOMA_USE_METAL_CANVAS
#import "KomaMetalCanvas.h"
#endif
struct ExportDestination;
namespace KomaReferenceMatch { struct ImageStats; }

@protocol CFDropDelegate <NSObject>
- (void)handleDroppedFileURLs:(NSArray<NSURL*>*)urls;
- (void)handleDragHover:(BOOL)hovering;
@end

@interface CFDropWebView : WKWebView
@property (nonatomic, weak) id<CFDropDelegate> dropDelegate;
@end

@interface ChromaFilmAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate, CFDropDelegate> {
    KomaRenderController _render;
    KomaExportCoordinator _exports;
    dispatch_source_t _memoryEvents;
    std::atomic<bool> _sessionStopped;
    CGSize _currentSourceSize;
    NSDictionary* _currentSourceMetadata;
#ifdef KOMA_USE_METAL_CANVAS
    std::string _canvasDisplayPhotoId;
    bool _snapshotMode, _metalCanvasEligible, _metalCanvasVisibleJS;
    NSRect _metalCanvasRect;
#endif
}
@property (nonatomic, strong, readonly) KomaAgentHost* agent;
@property (nonatomic, strong, readonly) KomaCatalogCoordinator* catalog;
@property (nonatomic, strong, readonly) KomaWebBridgeRouter* bridge;
@property (nonatomic, strong) NSWindow* window;
@property (nonatomic, strong) CFDropWebView* webView;
#ifdef KOMA_USE_METAL_CANVAS
@property (nonatomic, strong) KomaMetalCanvasView* metalCanvas;
#endif
@property (nonatomic, strong) NSString* resourceRoot;
@property (nonatomic, strong) NSString* cacheRoot;
@property (atomic, copy) NSString* currentPhotoId;
@property (atomic, copy) NSString* currentPhotoPath;
@property (nonatomic, strong) NSArray<NSURL*>* pendingOpenURLs;
@property (nonatomic, copy) NSString* pendingSnapshotCommand;
- (void)startSession;
- (void)presentImportDialog;
- (void)catalogWriteFailed;
- (void)pushLibraryRefresh;
- (void)importURLsAndRefresh:(NSArray<NSURL*>*)urls openFirst:(BOOL)openFirst;
- (NSString*)rawPreviewCachePathForPhotoId:(NSString*)photoId;
@end

@interface ChromaFilmAppDelegate (RenderPipeline)
@property (nonatomic) CFSoftProofMode softProofMode;
- (void)applyMetalCanvasPresentation;
- (void)prepareCanvasComparisonForPhoto:(const std::string&)pid;
- (void)updateMetalCanvasTextureUseGraded:(int)useGraded photoId:(const std::string&)pid;
- (void)resolvePaths;
- (void)initializeEngine:(char*)err capacity:(size_t)capacity;
- (void)updateThumbnail:(NSData*)jpg photoId:(NSString*)pid;
- (std::shared_ptr<DecodedPreviewEntry>)decodePreviewSyncAtPath:(NSString*)path photoId:(NSString*)photoId maxEdge:(uint32_t)maxEdge;
- (std::shared_ptr<DecodedPreviewEntry>)decodePreviewSyncAtPath:(NSString*)path photoId:(NSString*)photoId;
- (std::shared_ptr<DecodedPreviewEntry>)acquirePreviewAtPath:(NSString*)path photoId:(NSString*)photoId hitCache:(bool*)outHitCache;
- (void)prefetchPhotoIds:(NSArray<NSString*>*)photoIds;
- (bool)prepareGradeInput:(const std::string&)pid developMs:(double*)devMs darkMs:(double*)darkMs;
- (bool)ensureGpuDarkroomReadyForPhoto:(const std::string&)pid;
- (void)saveCompositionThumbnail:(NSDictionary*)edit photoId:(NSString*)pid;
- (void)loadPhotoById:(NSString*)photoId;
- (void)loadPhotoById:(NSString*)photoId fallbackEdit:(NSDictionary*)fallbackEdit prefetchIds:(NSArray<NSString*>*)prefetchIds;
- (void)loadPhotoById:(NSString*)photoId fallbackEdit:(NSDictionary*)fallbackEdit prefetchIds:(NSArray<NSString*>*)prefetchIds selection:(uint64_t)selection;
- (NSDictionary*)runClosedLoopReferenceMatch:(const KomaReferenceMatch::ImageStats&)refStats srcStats:(const KomaReferenceMatch::ImageStats&)srcStats entry:(const DecodedPreviewEntry&)entry thumbDataUrl:(NSString*)thumbDataUrl forAgent:(BOOL)forAgent;
- (NSDictionary*)runClosedLoopAutoGradeForEntry:(const DecodedPreviewEntry&)entry path:(NSString*)path intent:(NSString*)intent explicitRecipe:(NSString*)explicitRecipe resolveProfile:(NSDictionary* (^)(NSString* rid))resolveProfile;
@end

@interface ChromaFilmAppDelegate (Composition)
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

@interface ChromaFilmAppDelegate (WebBridge) <KomaWebAssetProvider>
@end

@interface ChromaFilmAppDelegate (ExportService)
- (bool)renderFullPhotoAtPath:(NSString*)srcPath photoId:(NSString*)photoId withParams:(NSDictionary*)params previewMeter:(const DecodedPreviewEntry*)preview formatTag:(NSString*)fmtTag targetURL:(NSURL*)targetURL savedURL:(NSURL* __strong*)saved destination:(ExportDestination*)outputDir;
- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params formatTag:(NSString*)formatTag targetURL:(NSURL*)url;
- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params formatTag:(NSString*)formatTag targetURL:(NSURL*)url savedURL:(NSURL* __strong*)saved;
- (bool)exportPhoto:(NSString*)path photoId:(NSString*)pid params:(NSDictionary*)params formatTag:(NSString*)formatTag targetURL:(NSURL*)url savedURL:(NSURL* __strong*)saved destination:(ExportDestination*)dest;
- (void)presentExportDialogWithParams:(NSDictionary*)params;
- (void)presentBatchExportDialogForPhotoIds:(NSArray<NSString*>*)photoIds fallbackParams:(NSDictionary*)fallbackParams;
@end

@interface ChromaFilmAppDelegate (EditorSession)
- (void)setEditorControl:(BOOL)enabled;
- (BOOL)editorControlGranted;
- (BOOL)editorApprovalRequired;
- (BOOL)rememberEditorControl:(BOOL)enabled;
- (void)menuEditorControl:(id)sender;
- (void)menuAgentApproval:(id)sender;
@end

@interface ChromaFilmAppDelegate (Agent)
- (int)runAgent:(NSArray<NSString*>*)args;
@end

@interface ChromaFilmAppDelegate (KomaAgentIntegration)
- (BOOL)startLocalHttpMcpServerForSource:(NSURL*)source output:(NSURL*)output
                                  images:(BOOL)images editor:(BOOL)editor
                                 toolset:(NSString*)toolset;
- (void)menuToggleHttpMcp:(id)sender;
- (void)menuInstallCli:(id)sender;
- (void)menuAgentConfig:(id)sender;
@end

extern ChromaFilmAppDelegate* activeController;
