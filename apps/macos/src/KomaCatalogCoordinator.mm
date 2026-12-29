#import "KomaCatalogCoordinator.hpp"
#import "KomaCatalog.hpp"
#include <atomic>

@implementation KomaCatalogCoordinator {
    NSMutableDictionary<NSArray*,NSDictionary*>* _rejected;
    std::atomic<bool> _failed;
    NSInteger _retryStep;
    BOOL _retryScheduled;
}

- (instancetype)init {
    if ((self = [super init])) {
        _queue = dispatch_queue_create("dev.koma.catalog", DISPATCH_QUEUE_SERIAL);
        _thumbQueue = dispatch_queue_create("dev.koma.thumbnails", DISPATCH_QUEUE_CONCURRENT);
        _lastLibraryFilter = @{@"scope": @"all", @"sortBy": @"imported"};
        _rejected = [NSMutableDictionary dictionary];
        _failed.store(false);
    }
    return self;
}

- (BOOL)saveFailed { return _failed.load(); }

- (NSString*)pendingEdit:(NSString*)pid {
    dispatch_assert_queue(_queue);
    return [_library pendingEditForPhoto:pid];
}

- (void)scheduleRetry {
    if (_retryScheduled || !_library.hasPendingWrites) return;
    _retryScheduled=YES;
    const int seconds[] = {1,3,10,30};
    int delay=seconds[MIN(_retryStep,3)];
    _retryStep=MIN(_retryStep+1,3);
    __weak KomaCatalogCoordinator* weakSelf=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, int64_t(delay)*NSEC_PER_SEC), _queue, ^{
        KomaCatalogCoordinator* owner=weakSelf;
        if (!owner) return;
        owner->_retryScheduled=NO;
        if (owner.saveFailed) [owner retryPendingWrites];
    });
}

- (void)report:(NSDictionary*)payload recovered:(NSInteger)count {
    BOOL failed=_rejected.count || _library.hasPendingWrites;
    _failed.store(failed);
    if (failed) [self scheduleRetry];
    else _retryStep=0;
    if (!_saveStatus) return;
    NSString* pid=payload[@"photoId"];
    _saveStatus(@{@"photoId":pid ?: @"", @"request":payload[@"request"] ?: @"",
        @"state":failed ? @"failed" : (count ? @"recovered" : @"saved"),
        @"durable":@(!_rejected.count && _library.recoveryDurable),
        @"recovered":@(count), @"revision":@(pid.length ? [_library revisionForPhoto:pid] : 0)});
}

- (BOOL)persistEdit:(NSDictionary*)payload {
    dispatch_assert_queue(_queue);
    NSString* pid=payload[@"photoId"];
    NSString* vid=[payload[@"variantId"] isKindOfClass:NSString.class] ? payload[@"variantId"] : @"";
    NSString* request=[payload[@"request"] isKindOfClass:NSString.class] ? payload[@"request"] : @"";
    if (![pid isKindOfClass:NSString.class] || !pid.length) return NO;
    NSDictionary* edit=payload[@"edit"];
    NSData* data=valid_catalog_edit(edit) ? [NSJSONSerialization dataWithJSONObject:edit
        options:NSJSONWritingSortedKeys error:nil] : nil;
    NSString* json=data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : nil;
    BOOL queued=NO;
    BOOL saved=json && [_library saveEditJSON:json forPhotoId:pid variant:vid request:request queued:&queued];
    NSArray* key=@[pid,vid];
    if (saved || queued) [_rejected removeObjectForKey:key];
    else _rejected[key]=payload;
    [self report:payload recovered:0];
    return saved;
}

- (void)retryPendingWrites {
    dispatch_assert_queue(_queue);
    [_library retryPendingWrites];
    for (NSDictionary* payload in _rejected.allValues) [self persistEdit:payload];
    [self report:nil recovered:0];
}

- (void)resumeRecovery {
    dispatch_assert_queue(_queue);
    if (_library.hasPendingWrites || _library.recoveredEditCount)
        [self report:nil recovered:_library.recoveredEditCount];
}

// WKScriptMessage and evaluateJavaScript completions need not arrive in the
// same order. Replay unacknowledged requests by id before backup/switch/exit.
- (BOOL)finishSaves:(id)requests {
    dispatch_assert_queue(_queue);
    if (requests && ![requests isKindOfClass:NSArray.class]) return NO;
    for (id payload in requests) {
        if (![payload isKindOfClass:NSDictionary.class] || ![payload[@"request"] isKindOfClass:NSString.class]
            || ![payload[@"request"] length]) return NO;
        [self persistEdit:payload];
    }
    [self retryPendingWrites];
    return !self.saveFailed;
}
@end
