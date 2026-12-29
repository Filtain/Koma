#pragma once

#import <Foundation/Foundation.h>

NSSet<NSString*>* cf_supported_extensions(void);
NSSet<NSString*>* cf_raw_extensions(void);

@interface CFLibraryStore : NSObject

- (instancetype)initWithBaseDirectory:(NSString*)baseDir cacheDirectory:(NSString*)cacheDir;
- (void)close;
// Current connection, including committed WAL pages. Never replaces an existing backup.
- (NSString*)backupInDirectory:(NSString*)folder automatic:(BOOL)automatic;
#ifdef KOMA_CATALOG_TEST
- (BOOL)limitPagesForTest;
#endif
// Returns nil on success. Keep the existing id, edits and album membership.
- (NSString*)relinkPhoto:(NSString*)pid toPath:(NSString*)newPath;

// Batch recursive import (files and/or folders, non-destructive reference)
// Returns dict: {importedCount, skippedCount, firstPhotoId, photoIds, batchId}
- (NSDictionary*)importURLs:(NSArray<NSURL*>*)urls;

// Read-only mount import from Lightroom Classic / Capture One parsed metadata
// Preserves existing Koma edits while syncing ratings, color tags, favorites and collections.
- (NSDictionary*)importExternalEntries:(NSArray<NSDictionary*>*)entries
                           collections:(NSArray<NSDictionary*>*)collections
                            sourceName:(NSString*)sourceName;

// Query full sidebar summary + filtered photo list
// filter: {scope: "all"|"recent"|"favorites"|"edited"|"folder"|"album",
//          format?: "all"|"raw"|"jpg"|"heic", folderPath?, albumId?, minRating?, colorTag?, search?, sortBy?}
- (NSDictionary*)queryLibrary:(NSDictionary*)filter;

// Lookup single photo row + saved edit JSON string
- (NSDictionary*)photoById:(NSString*)photoId;
- (NSDictionary*)photoByPath:(NSString*)path;

// Save per-photo Layer 1 + Layer 2 edit JSON
- (BOOL)saveEditJSON:(NSString*)jsonStr forPhotoId:(NSString*)photoId
             variant:(NSString*)variant request:(NSString*)request queued:(BOOL*)queued;
- (NSString*)pendingEditForPhoto:(NSString*)photoId;
- (BOOL)retryPendingWrites;
- (BOOL)hasPendingWrites;
- (BOOL)recoveryDurable;
- (NSInteger)recoveredEditCount;
- (NSString*)activeCopyForPhoto:(NSString*)photoId;
- (int64_t)revisionForPhoto:(NSString*)photoId;

// Batch apply edit JSON to multiple photos (Copy / Paste Settings)
- (NSInteger)applyEditJSON:(NSString*)jsonStr toPhotoIds:(NSArray<NSString*>*)photoIds;

- (BOOL)saveEditBatch:(NSDictionary<NSString*,NSString*>*)edits;

// Batch metadata update (NSNull or nil = leave unchanged)
- (BOOL)updateMetaForPhotoIds:(NSArray<NSString*>*)photoIds
                       rating:(NSNumber*)rating
                     colorTag:(NSNumber*)colorTag
                     favorite:(NSNumber*)favorite;

// Albums
- (NSDictionary*)createAlbumWithName:(NSString*)name;
- (BOOL)deleteAlbum:(NSString*)albumId;
- (BOOL)addPhotoIds:(NSArray<NSString*>*)photoIds toAlbum:(NSString*)albumId;
- (BOOL)removePhotoIds:(NSArray<NSString*>*)photoIds fromAlbum:(NSString*)albumId;

// Non-destructive remove from catalog (never deletes original files on disk)
- (BOOL)removePhotoIdsFromLibrary:(NSArray<NSString*>*)photoIds;

// Virtual Copies (Variants) per photo
- (NSArray<NSDictionary*>*)variantsForPhotoId:(NSString*)photoId;
- (NSDictionary*)createVariantForPhotoId:(NSString*)photoId name:(NSString*)name edit:(NSDictionary*)edit
                             currentEdit:(NSDictionary*)current primaryName:(NSString*)primaryName;
- (BOOL)renameVariantId:(NSString*)variantId photoId:(NSString*)photoId toName:(NSString*)name;
- (BOOL)deleteVariantId:(NSString*)variantId photoId:(NSString*)photoId;

// Fast 2-tier thumbnail lookup/generation (graded thumb preferred over original thumb)
- (NSData*)thumbnailDataForPhotoId:(NSString*)photoId preferOriginal:(BOOL)preferOriginal;
- (NSData*)gradedThumbnailOnlyForPhotoId:(NSString*)photoId;
- (void)saveGradedThumbnailFromJPEG:(NSData*)frameJpeg forPhotoId:(NSString*)photoId;

// Background non-destructive EXIF backfill for legacy catalogs migrated to v1.3 structured EXIF columns.
// Returns the number of rows updated in this batch.
- (NSInteger)backfillMissingExifBatch:(NSInteger)limit;

@end
