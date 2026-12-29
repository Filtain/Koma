#import "KomaWebCommands.hpp"
#import "KomaCatalog.hpp"

// KomaWebBridge.mm — WKScriptMessageHandler bridge between Koma web UI and native engine/catalog.

@implementation ChromaFilmAppDelegate (WebBridge)

- (void)loadWebPhoto:(NSString*)pid thumbnail:(BOOL)thumbnail original:(BOOL)original
          completion:(void (^)(NSData*))completion {
    if (thumbnail) {
        dispatch_async(self.catalog.thumbQueue, ^{
            completion([self.catalog.library thumbnailDataForPhotoId:pid preferOriginal:original]);
        });
        return;
    }
    dispatch_async(self.catalog.queue, ^{
        NSString* path = [self.catalog.library photoById:pid][@"path"];
        dispatch_async(_render.decodeQueue, ^{
            NSData* image = nil;
            if (!original) {
                if ([pid isEqual:self.currentPhotoId]) image = self.bridge.frame;
                if (!image.length) image = _render.mostRecentFrame(std::string(pid.UTF8String) + "|");
                if (!image.length) image = [self.catalog.library gradedThumbnailOnlyForPhotoId:pid];
            }
            if (!image.length && path.length) {
                auto entry = [self acquirePreviewAtPath:path photoId:pid hitCache:nullptr];
                if (entry) image = entry->original(CF_RENDER_VERSION);
            }
            if (!image.length) image = [self.catalog.library thumbnailDataForPhotoId:pid preferOriginal:original];
            completion(image);
        });
    });
}

// ---------------------------------------------------------------------------
// JS -> Native Bridge Messages
// ---------------------------------------------------------------------------

- (void)userContentController:(WKUserContentController*)userContentController
      didReceiveScriptMessage:(WKScriptMessage*)message {
    if (![message.body isKindOfClass:[NSDictionary class]]) return;
    NSDictionary* body = (NSDictionary*)message.body;
    if (body[@"protocol"] && ![body[@"protocol"] isEqual:@1]) {
        [self.bridge callJS:@"onError" withDict:@{@"message":@"界面与应用版本不匹配，请重新打开 Koma。"}];
        return;
    }
    NSString* action = body[@"action"];
    if (![action isKindOfClass:NSString.class] || !action.length) return;
    for (NSString* key in @[@"edit", @"fallbackEdit", @"fallbackParams"]) {
        NSDictionary* value=body[key];
        if (value && (![value isKindOfClass:NSDictionary.class] || !KomaPhoto::valid(value[@"corrections"]))) {
            [self.bridge callJS:@"onError" withDict:@{@"message":@"修整参数无效，请检查裁剪框和修复点。"}];
            return;
        }
    }
    if (!KomaPhoto::valid(body[@"corrections"])) {
        [self.bridge callJS:@"onError" withDict:@{@"message":@"修整参数无效，请检查裁剪框和修复点。"}];
        return;
    }

    if ([self dispatchLibraryAction:action body:body]) return;
    if ([self dispatchVariantsAction:action body:body]) return;
    if ([self dispatchRenderAction:action body:body]) return;
    if ([self dispatchAnalysisAction:action body:body]) return;
    if ([self dispatchOutputAction:action body:body]) return;
}

@end
