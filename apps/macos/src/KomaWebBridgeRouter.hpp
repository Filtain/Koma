#pragma once
#import <WebKit/WebKit.h>

@protocol KomaWebAssetProvider <WKScriptMessageHandler>
- (void)loadWebPhoto:(NSString*)pid thumbnail:(BOOL)thumbnail original:(BOOL)original
          completion:(void (^)(NSData*))completion;
@end

// WebKit retains its handlers. The router holds the owning session weakly so a
// catalog switch can tear down the old window even with pending thumbnail reads.
@interface KomaWebBridgeRouter : NSObject <WKURLSchemeHandler, WKScriptMessageHandler>
@property(nonatomic, weak) id<KomaWebAssetProvider> owner;
@property(nonatomic, weak) WKWebView* webView;
@property(nonatomic, copy) NSString* resourceRoot;
@property(nonatomic, copy) NSString* webRoot;
@property(atomic, strong) NSData* variant;
- (NSData*)frame;
- (void)stageSwitchFrame:(NSData*)jpeg version:(uint64_t)version;
- (void)deferOriginal:(NSData* (^)(void))provider version:(uint64_t)version cachedFrame:(NSData*)jpeg;
- (BOOL)completeSwitch:(NSData*)jpeg originalVersion:(uint64_t)version;
- (void)evalJS:(NSString*)js;
- (void)callJS:(NSString*)fnName withDict:(NSDictionary*)dict;
- (uint64_t)publishFrame:(NSData*)jpeg original:(NSData*)original version:(uint64_t)version;
- (void)updateOriginal:(NSData*)original version:(uint64_t)version cachedFrame:(NSData*)cachedFrame;
@end
