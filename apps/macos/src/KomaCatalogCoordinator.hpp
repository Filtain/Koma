#pragma once
#import "CFLibraryStore.hpp"

@interface KomaCatalogCoordinator : NSObject
@property(nonatomic, strong, readonly) dispatch_queue_t queue;
@property(nonatomic, strong, readonly) dispatch_queue_t thumbQueue;
@property(nonatomic, strong) CFLibraryStore* library;
@property(nonatomic, copy) NSString* catalogRoot;
@property(nonatomic, copy) NSString* catalogKey;
@property(atomic, copy) NSDictionary* lastLibraryFilter;
@property(nonatomic) BOOL switching, migrating, backingUp;
@property(atomic) BOOL directForImport;
@property(atomic, readonly) BOOL saveFailed;

// The writer queue also serializes acknowledgements, retries and save barriers.
@property(nonatomic, copy) void (^saveStatus)(NSDictionary* status);
- (NSString*)pendingEdit:(NSString*)pid;
- (BOOL)persistEdit:(NSDictionary*)payload;
- (void)retryPendingWrites;
- (BOOL)finishSaves:(id)requests;
- (void)resumeRecovery;
@end
