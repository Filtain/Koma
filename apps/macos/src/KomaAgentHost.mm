#import "KomaAgentHost.hpp"

@implementation KomaAgentHost
- (void)transferEditorTo:(KomaAgentHost*)next {
    next.editorListener = self.editorListener;
    next.editorSession = self.editorSession;
    next.editorMenu.state = NSControlStateValueOn;
    self.editorSession = nil;
    self.editorListener = nil;
}

- (void)disconnectEditor {
    self.editorSession = nil;
    if (self.editorListener) dispatch_source_cancel(self.editorListener);
    self.editorListener = nil;
}

- (void)stopLocalHttpMcpServer {
    if (self.httpMcpTask.running) [self.httpMcpTask terminate];
    self.httpMcpTask = nil;
    self.httpMcpUrl = nil;
    self.httpMcpToken = nil;
    self.httpMcpMenu.state = NSControlStateValueOff;
}

- (void)dealloc {
    if (_editorListener) dispatch_source_cancel(_editorListener);
    if (_httpMcpTask.running) [_httpMcpTask terminate];
}
@end
