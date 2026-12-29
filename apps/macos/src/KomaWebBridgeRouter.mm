#import "KomaWebBridgeRouter.hpp"
#include <mutex>
#include <set>

@implementation KomaWebBridgeRouter {
    std::mutex _imageMutex;
    NSData* _original;
    NSData* (^_makeOriginal)(void);
    NSData* _switchFrame;
    uint64_t _switchVersion;
    NSData* _frame;
    uint64_t _originalVersion;
    std::set<uintptr_t> _activeTasks; // all WebKit callbacks run on main
}

- (NSData*)frame {
    std::lock_guard<std::mutex> lock(_imageMutex);
    return _frame;
}

// A provisional frame must never replace the image used by editing or export.
- (void)stageSwitchFrame:(NSData*)jpeg version:(uint64_t)version {
    std::lock_guard<std::mutex> lock(_imageMutex);
    _switchFrame = jpeg;
    _switchVersion = version;
}

- (void)deferOriginal:(NSData* (^)(void))provider version:(uint64_t)version cachedFrame:(NSData*)jpeg {
    std::lock_guard<std::mutex> lock(_imageMutex);
    _makeOriginal = [provider copy];
    _original = nil;
    _originalVersion = version;
    _frame = jpeg;
}

- (BOOL)completeSwitch:(NSData*)jpeg originalVersion:(uint64_t)version {
    std::lock_guard<std::mutex> lock(_imageMutex);
    if (_originalVersion != version) return NO;
    _frame = jpeg;
    return YES;
}

- (void)updateOriginal:(NSData*)original version:(uint64_t)version cachedFrame:(NSData*)cachedFrame {
    std::lock_guard<std::mutex> lock(_imageMutex);
    _makeOriginal = nil;
    _original = original;
    _originalVersion = version;
    if (cachedFrame) _frame = cachedFrame;
}

// The version belongs to these pixels. UI edits may already have advanced.
- (uint64_t)publishFrame:(NSData*)jpeg original:(NSData*)original version:(uint64_t)version {
    std::lock_guard<std::mutex> lock(_imageMutex);
    _frame = jpeg;
    if (_original != original || _makeOriginal) {
        _makeOriginal = nil;
        _original = original;
        _originalVersion = version;
    }
    return _originalVersion;
}

- (void)userContentController:(WKUserContentController*)controller didReceiveScriptMessage:(WKScriptMessage*)message {
    [self.owner userContentController:controller didReceiveScriptMessage:message];
}

- (void)evalJS:(NSString*)js {
    dispatch_async(dispatch_get_main_queue(), ^{
        [self.webView evaluateJavaScript:js completionHandler:nil];
    });
}

- (void)callJS:(NSString*)fnName withDict:(NSDictionary*)dict {
    if (!fnName.length) return;
    NSDictionary* event=@{@"protocol":@1, @"method":fnName, @"payload":dict ?: @{}};
    NSData* json = [NSJSONSerialization dataWithJSONObject:event options:0 error:nil];
    if (!json) return;
    NSString* args = [[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding];
    [self evalJS:[NSString stringWithFormat:@"window.KomaBridge?.receive(%@);",args]];
}

- (void)respond:(id<WKURLSchemeTask>)task data:(NSData*)data mime:(NSString*)mime {
    if (!data.length) {
        [task didFailWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorFileDoesNotExist userInfo:nil]];
        return;
    }
    NSDictionary* headers = @{@"Content-Type":mime, @"Content-Length":@(data.length).stringValue,
                              @"Cache-Control":@"no-store", @"Access-Control-Allow-Origin":@"*"};
    [task didReceiveResponse:[[NSHTTPURLResponse alloc] initWithURL:task.request.URL statusCode:200
                                                        HTTPVersion:@"HTTP/1.1" headerFields:headers]];
    [task didReceiveData:data];
    [task didFinish];
}

- (void)webView:(WKWebView*)webView startURLSchemeTask:(id<WKURLSchemeTask>)task {
    NSURL* url = task.request.URL;
    NSString* rel = url.path ?: @"";
    if ([rel hasPrefix:@"/"]) rel = [rel substringFromIndex:1];
    NSData* data = nil;
    NSString* mime = @"image/jpeg";
    if ([url.host isEqualToString:@"app"]) {
        BOOL thumbnail = [rel isEqualToString:@"__thumb"];
        if (thumbnail || [rel isEqualToString:@"__compare_photo"]) {
            NSString* pid = nil;
            BOOL original = !thumbnail;
            for (NSURLQueryItem* item in [NSURLComponents componentsWithURL:url resolvingAgainstBaseURL:NO].queryItems) {
                if ([item.name isEqual:@"id"]) pid = item.value;
                if (thumbnail && [item.name isEqual:@"orig"]) original = item.value.boolValue;
                if (!thumbnail && [item.name isEqual:@"mode"]) original = ![item.value isEqual:@"graded"];
            }
            id<KomaWebAssetProvider> owner = self.owner;
            if (owner && pid.length) {
                const uintptr_t key = reinterpret_cast<uintptr_t>((__bridge const void*)task);
                _activeTasks.insert(key);
                [owner loadWebPhoto:pid thumbnail:thumbnail original:original completion:^(NSData* result) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        if (self->_activeTasks.erase(key)) [self respond:task data:result mime:mime];
                    });
                }];
                return;
            }
        } else if ([rel isEqual:@"__switch"]) {
            uint64_t version = 0;
            for (NSURLQueryItem* item in [NSURLComponents componentsWithURL:url resolvingAgainstBaseURL:NO].queryItems)
                if ([item.name isEqual:@"v"]) version = item.value.longLongValue;
            std::lock_guard<std::mutex> lock(_imageMutex);
            if (version == _switchVersion) {
                data = _switchFrame;
                _switchFrame = nil;
            }
        } else if ([rel isEqual:@"__frame"]) {
            data = self.frame;
        } else if ([rel isEqual:@"__original"] || [rel isEqual:@"__variant_compare"]) {
            NSData* (^provider)(void) = nil;
            {
                std::lock_guard<std::mutex> lock(_imageMutex);
                data = [rel isEqual:@"__original"] ? _original : (self.variant ?: _original);
                if (!data) provider = _makeOriginal;
            }
            if (provider) {
                const uintptr_t key = reinterpret_cast<uintptr_t>((__bridge const void*)task);
                _activeTasks.insert(key);
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
                    NSData* result = provider();
                    dispatch_async(dispatch_get_main_queue(), ^{
                        if (self->_activeTasks.erase(key)) [self respond:task data:result mime:mime];
                    });
                });
                return;
            }
        } else if ([rel isEqual:@"__manifest"]) {
            data = [NSData dataWithContentsOfFile:[self.resourceRoot stringByAppendingPathComponent:@"recipes/v1/manifest.json"]];
            mime = @"application/json; charset=utf-8";
        } else {
            if (!rel.length) rel = @"index.html";
            NSString* base = self.webRoot.stringByStandardizingPath;
            NSString* full = [base stringByAppendingPathComponent:rel].stringByStandardizingPath;
            NSString* prefix = [base hasSuffix:@"/"] ? base : [base stringByAppendingString:@"/"];
            if ([full hasPrefix:prefix]) data = [NSData dataWithContentsOfFile:full];
            mime = @{@"html":@"text/html; charset=utf-8", @"css":@"text/css; charset=utf-8",
                     @"js":@"application/javascript; charset=utf-8"}[rel.pathExtension] ?: @"application/octet-stream";
        }
    }
    [self respond:task data:data mime:mime];
}

- (void)webView:(WKWebView*)webView stopURLSchemeTask:(id<WKURLSchemeTask>)task {
    _activeTasks.erase(reinterpret_cast<uintptr_t>((__bridge const void*)task));
}
@end
