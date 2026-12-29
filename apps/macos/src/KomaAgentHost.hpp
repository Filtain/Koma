#pragma once
#import <Cocoa/Cocoa.h>

@interface KomaAgentHost : NSObject
@property(nonatomic, strong) dispatch_source_t editorListener;
@property(nonatomic, strong) NSUUID* editorSession;
@property(nonatomic, strong) NSMenuItem* editorMenu;
@property(nonatomic, strong) NSMenuItem* approvalMenu;
@property(nonatomic, strong) NSTask* httpMcpTask;
@property(nonatomic, copy) NSString* httpMcpUrl;
@property(nonatomic, copy) NSString* httpMcpToken;
@property(nonatomic, strong) NSMenuItem* httpMcpMenu;
- (void)transferEditorTo:(KomaAgentHost*)next;
- (void)disconnectEditor;
- (void)stopLocalHttpMcpServer;
@end
