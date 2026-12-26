#import "KomaRaw.hpp"
#import "CFLibraryStore.hpp"
#import "KomaCatalog.hpp"
#import "KomaXmpSidecar.hpp"
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <CommonCrypto/CommonDigest.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <sqlite3.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>
#include <vector>

NSSet<NSString*>* cf_supported_extensions(void) {
    static NSSet<NSString*>* s = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        s = [NSSet setWithObjects:
             @"arw", @"dng", @"cr2", @"cr3", @"nef", @"raf", @"rw2", @"orf", @"pef", @"srw", @"mrw",
             @"jpg", @"jpeg", @"png", @"heic", @"heif", @"tif", @"tiff", @"webp", nil];
    });
    return s;
}

NSSet<NSString*>* cf_raw_extensions(void) {
    static NSSet<NSString*>* s = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        s = [NSSet setWithObjects:
             @"arw", @"dng", @"cr2", @"cr3", @"nef", @"raf", @"rw2", @"orf", @"pef", @"srw", @"mrw", nil];
    });
    return s;
}

static NSString* cf_sha256_id(NSString* input) {
    NSData* d = [input dataUsingEncoding:NSUTF8StringEncoding];
    unsigned char hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(d.bytes, (CC_LONG)d.length, hash);
    char hex[17];
    for (int i = 0; i < 8; ++i) {
        std::snprintf(hex + i * 2, 3, "%02x", hash[i]);
    }
    hex[16] = '\0';
    return [NSString stringWithUTF8String:hex];
}

static NSString* cf_col_text(sqlite3_stmt* st, int col) {
    const unsigned char* s = sqlite3_column_text(st, col);
    return s ? [NSString stringWithUTF8String:reinterpret_cast<const char*>(s)] : @"";
}

@implementation CFLibraryStore {
    sqlite3* _db;
    std::mutex _mu;
    NSString* _dbPath;
    NSString* _thumbDir;
    NSString* _latestBatchId;
    NSMutableSet<NSString*>* _exifBackfillVisited;
}

- (instancetype)initWithBaseDirectory:(NSString*)baseDir cacheDirectory:(NSString*)cacheDir {
    self = [super init];
    if (!self) return nil;
    _exifBackfillVisited = [NSMutableSet set];

    NSFileManager* fm = [NSFileManager defaultManager];
    [fm createDirectoryAtPath:baseDir withIntermediateDirectories:YES attributes:nil error:nil];
    [fm createDirectoryAtPath:cacheDir withIntermediateDirectories:YES attributes:nil error:nil];

    _dbPath = [baseDir stringByAppendingPathComponent:@"library.sqlite"];
    _thumbDir = [cacheDir stringByAppendingPathComponent:@"thumbs"];
    [fm createDirectoryAtPath:_thumbDir withIntermediateDirectories:YES attributes:nil error:nil];

    BOOL existing=[fm fileExistsAtPath:_dbPath];
    if (existing && [fm attributesOfItemAtPath:_dbPath error:nil].fileSize==0) return nil;
    if (sqlite3_open(_dbPath.UTF8String, &_db) != SQLITE_OK) {
        fprintf(stderr, "CFLibraryStore sqlite3_open failed: %s\n", sqlite3_errmsg(_db));
        if (_db) { sqlite3_close(_db); _db = nullptr; }
        return nil;
    }
    sqlite3_busy_timeout(_db,3000);

    // Never turn an unrelated or damaged database into a blank catalog.
    if (existing) {
        sqlite3_stmt* check=nullptr;
        const char* sql="SELECT (SELECT count(*) FROM sqlite_master WHERE type='table' AND name IN ('photos','albums','album_photos'))=3 "
            "AND NOT EXISTS(SELECT 1 FROM pragma_quick_check WHERE quick_check!='ok') "
            "AND NOT EXISTS(SELECT 1 FROM pragma_foreign_key_check)";
        bool ok=sqlite3_prepare_v2(_db,sql,-1,&check,nullptr)==SQLITE_OK &&
                sqlite3_step(check)==SQLITE_ROW && sqlite3_column_int(check,0)==1;
        sqlite3_finalize(check);
        if (!ok) return nil;
    }

    const char* ddl =
        "PRAGMA journal_mode=WAL;"
        "PRAGMA synchronous=FULL;PRAGMA trusted_schema=OFF;"
        "PRAGMA foreign_keys=ON;"
        "CREATE TABLE IF NOT EXISTS photos ("
        "  id TEXT PRIMARY KEY,"
        "  path TEXT UNIQUE NOT NULL,"
        "  folder TEXT NOT NULL,"
        "  filename TEXT NOT NULL,"
        "  ext TEXT NOT NULL,"
        "  is_raw INTEGER NOT NULL DEFAULT 0,"
        "  width INTEGER NOT NULL DEFAULT 0,"
        "  height INTEGER NOT NULL DEFAULT 0,"
        "  captured_at TEXT NOT NULL DEFAULT '',"
        "  camera TEXT NOT NULL DEFAULT '',"
        "  imported_at INTEGER NOT NULL,"
        "  import_batch TEXT NOT NULL DEFAULT '',"
        "  rating INTEGER NOT NULL DEFAULT 0,"
        "  color_tag INTEGER NOT NULL DEFAULT 0,"
        "  favorite INTEGER NOT NULL DEFAULT 0,"
        "  edited INTEGER NOT NULL DEFAULT 0,"
        "  edit_json TEXT NOT NULL DEFAULT ''"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_photos_folder ON photos(folder);"
        "CREATE INDEX IF NOT EXISTS idx_photos_imported ON photos(imported_at DESC);"
        "CREATE INDEX IF NOT EXISTS idx_photos_batch ON photos(import_batch);"
        "CREATE TABLE IF NOT EXISTS albums ("
        "  id TEXT PRIMARY KEY,"
        "  name TEXT NOT NULL,"
        "  created_at INTEGER NOT NULL"
        ");"
        "CREATE TABLE IF NOT EXISTS album_photos ("
        "  album_id TEXT NOT NULL,"
        "  photo_id TEXT NOT NULL,"
        "  added_at INTEGER NOT NULL,"
        "  PRIMARY KEY (album_id, photo_id),"
        "  FOREIGN KEY (album_id) REFERENCES albums(id) ON DELETE CASCADE,"
        "  FOREIGN KEY (photo_id) REFERENCES photos(id) ON DELETE CASCADE"
        ");"
        "CREATE TABLE IF NOT EXISTS variants ("
        "  id TEXT PRIMARY KEY,"
        "  photo_id TEXT NOT NULL,"
        "  name TEXT NOT NULL,"
        "  edit_json TEXT NOT NULL DEFAULT '',"
        "  created_at INTEGER NOT NULL,"
        "  updated_at INTEGER NOT NULL,"
        "  FOREIGN KEY (photo_id) REFERENCES photos(id) ON DELETE CASCADE"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_variants_photo ON variants(photo_id, created_at ASC);";

    char* err = nullptr;
    if (sqlite3_exec(_db, ddl, nullptr, nullptr, &err) != SQLITE_OK) {
        fprintf(stderr, "CFLibraryStore DDL error: %s\n", err ? err : "unknown");
        if (err) sqlite3_free(err);
        return nil;
    }

    // Non-destructive v1.3 schema migration: structured EXIF lens/focal/aperture/ISO/shutter columns
    {
        NSMutableSet<NSString*>* existingCols = [NSMutableSet set];
        sqlite3_stmt* cst = nullptr;
        if (sqlite3_prepare_v2(_db, "PRAGMA table_info('photos');", -1, &cst, nullptr) == SQLITE_OK) {
            while (sqlite3_step(cst) == SQLITE_ROW) {
                [existingCols addObject:cf_col_text(cst, 1)];
            }
            sqlite3_finalize(cst);
        }
        const struct { const char* col; const char* alter; } kMigrations[] = {
            {"lens",     "ALTER TABLE photos ADD COLUMN lens TEXT NOT NULL DEFAULT '';"},
            {"focal_mm", "ALTER TABLE photos ADD COLUMN focal_mm REAL NOT NULL DEFAULT 0;"},
            {"aperture", "ALTER TABLE photos ADD COLUMN aperture REAL NOT NULL DEFAULT 0;"},
            {"iso",      "ALTER TABLE photos ADD COLUMN iso INTEGER NOT NULL DEFAULT 0;"},
            {"shutter",  "ALTER TABLE photos ADD COLUMN shutter TEXT NOT NULL DEFAULT '';"},
        };
        for (const auto& m : kMigrations) {
            if (![existingCols containsObject:[NSString stringWithUTF8String:m.col]]) {
                sqlite3_exec(_db, m.alter, nullptr, nullptr, nullptr);
            }
        }
        sqlite3_exec(_db, "CREATE INDEX IF NOT EXISTS idx_photos_lens ON photos(lens);", nullptr, nullptr, nullptr);
        sqlite3_exec(_db, "CREATE INDEX IF NOT EXISTS idx_photos_iso ON photos(iso);", nullptr, nullptr, nullptr);
    }

    // Load most recent import batch id
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(_db, "SELECT import_batch FROM photos ORDER BY imported_at DESC LIMIT 1;", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            _latestBatchId = cf_col_text(st, 0);
        }
        sqlite3_finalize(st);
    }
    return self;
}

- (NSString*)backupInDirectory:(NSString*)folder automatic:(BOOL)automatic {
    std::lock_guard<std::mutex> lock(_mu);
    if (!_db || !folder.length) return nil;
    if (automatic) {
        sqlite3_stmt* st=nullptr;
        if (sqlite3_prepare_v2(_db,"SELECT 1 FROM photos UNION ALL SELECT 1 FROM albums LIMIT 1",-1,&st,nullptr)!=SQLITE_OK) return nil;
        int rc=sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc!=SQLITE_ROW) return rc==SQLITE_DONE ? @"" : nil;
    }
    NSFileManager* fm=NSFileManager.defaultManager;
    if (![fm createDirectoryAtPath:folder withIntermediateDirectories:YES
        attributes:@{NSFilePosixPermissions:@0700} error:nil]) return nil;
    NSDateFormatter* fmt=[NSDateFormatter new];
    fmt.locale=[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    fmt.dateFormat=automatic ? @"yyyy-MM-dd" : @"yyyy-MM-dd-HHmmss";
    NSString* stamp=[fmt stringFromDate:NSDate.date];
    NSString* file=automatic ? [NSString stringWithFormat:@"Auto-%@.sqlite",stamp] :
        [NSString stringWithFormat:@"Koma-%@-%@.sqlite",stamp,[NSUUID.UUID.UUIDString substringToIndex:8]];
    NSString* final=[folder stringByAppendingPathComponent:file];
    if (automatic && [fm attributesOfItemAtPath:final error:nil].fileSize>0) return @"";
    NSString* stage=[folder stringByAppendingPathComponent:[@".pending-" stringByAppendingString:NSUUID.UUID.UUIDString]];
    if (![fm createDirectoryAtPath:stage withIntermediateDirectories:NO attributes:@{NSFilePosixPermissions:@0700} error:nil]) return nil;
    NSString* filePath=[stage stringByAppendingPathComponent:@"library.sqlite"];
    sqlite3* dest=nullptr;
    bool ok=sqlite3_open_v2(filePath.fileSystemRepresentation,&dest,SQLITE_OPEN_CREATE|SQLITE_OPEN_READWRITE,nullptr)==SQLITE_OK;
    if (ok) {
        sqlite3_backup* backup=sqlite3_backup_init(dest,"main",_db,"main");
        ok=backup && sqlite3_backup_step(backup,-1)==SQLITE_DONE;
        if (backup && sqlite3_backup_finish(backup)!=SQLITE_OK) ok=false;
        if (ok) ok=sqlite3_exec(dest,"PRAGMA journal_mode=DELETE",nullptr,nullptr,nullptr)==SQLITE_OK;
    }
    if (sqlite3_close(dest)!=SQLITE_OK) ok=false;
    ok=ok && inspect_catalog_copy(filePath,false) &&
        ![fm fileExistsAtPath:[filePath stringByAppendingString:@"-wal"]] &&
        [fm setAttributes:@{NSFilePosixPermissions:@0600} ofItemAtPath:filePath error:nil] &&
        [fm moveItemAtPath:filePath toPath:final error:nil];
    [fm removeItemAtPath:stage error:nil];
    return ok ? final : nil;
}

#ifdef KOMA_CATALOG_TEST
- (BOOL)limitPagesForTest {
    return sqlite3_exec(_db,"PRAGMA max_page_count=1",nullptr,nullptr,nullptr)==SQLITE_OK;
}
#endif

- (void)close {
    std::lock_guard<std::mutex> lk(_mu);
    if (_db) {
        sqlite3_close(_db);
        _db = nullptr;
    }
}

- (void)dealloc {
    [self close];
}

// Fast header-only EXIF metadata extraction (zero full image decode)
- (void)extractHeaderMetaForPath:(NSString*)path
                           width:(int*)outW
                          height:(int*)outH
                      capturedAt:(NSString**)outDate
                          camera:(NSString**)outCam
                            lens:(NSString**)outLens
                         focalMm:(double*)outFocal
                        aperture:(double*)outAperture
                             iso:(int*)outIso
                         shutter:(NSString**)outShutter {
    *outW = 0;
    *outH = 0;
    *outDate = @"";
    *outCam = @"";
    if (outLens) *outLens = @"";
    if (outFocal) *outFocal = 0.0;
    if (outAperture) *outAperture = 0.0;
    if (outIso) *outIso = 0;
    if (outShutter) *outShutter = @"";

    NSURL* url = [NSURL fileURLWithPath:path];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    if (src) {
        NSDictionary* props = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(src, 0, nullptr));
        if (props) {
            int pw = [props[(__bridge NSString*)kCGImagePropertyPixelWidth] intValue];
            int ph = [props[(__bridge NSString*)kCGImagePropertyPixelHeight] intValue];
            int ori = [props[(__bridge NSString*)kCGImagePropertyOrientation] intValue];
            if (ori >= 5 && ori <= 8) {
                std::swap(pw, ph);
            }
            *outW = pw;
            *outH = ph;
            NSDictionary* exif = props[(__bridge NSString*)kCGImagePropertyExifDictionary];
            NSDictionary* exifAux = props[(__bridge NSString*)kCGImagePropertyExifAuxDictionary];
            NSDictionary* tiff = props[(__bridge NSString*)kCGImagePropertyTIFFDictionary];
            NSString* dt = exif[(__bridge NSString*)kCGImagePropertyExifDateTimeOriginal]
                        ?: exif[(__bridge NSString*)kCGImagePropertyExifDateTimeDigitized]
                        ?: tiff[(__bridge NSString*)kCGImagePropertyTIFFDateTime];
            if ([dt isKindOfClass:[NSString class]]) {
                *outDate = dt;
            }
            NSString* model = tiff[(__bridge NSString*)kCGImagePropertyTIFFModel];
            if ([model isKindOfClass:[NSString class]]) {
                *outCam = [model stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
            }
            if (outLens) {
                NSString* l = exif[(__bridge NSString*)kCGImagePropertyExifLensModel]
                           ?: exifAux[(__bridge NSString*)kCGImagePropertyExifAuxLensModel];
                if ([l isKindOfClass:[NSString class]]) {
                    *outLens = [l stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
                }
            }
            if (outFocal) {
                NSNumber* fl = exif[(__bridge NSString*)kCGImagePropertyExifFocalLength];
                if ([fl isKindOfClass:[NSNumber class]] && std::isfinite(fl.doubleValue) && fl.doubleValue > 0) {
                    *outFocal = std::round(fl.doubleValue * 10.0) / 10.0;
                }
            }
            if (outAperture) {
                NSNumber* fn = exif[(__bridge NSString*)kCGImagePropertyExifFNumber];
                if ([fn isKindOfClass:[NSNumber class]] && std::isfinite(fn.doubleValue) && fn.doubleValue > 0) {
                    *outAperture = std::round(fn.doubleValue * 10.0) / 10.0;
                }
            }
            if (outIso) {
                id isoVal = exif[(__bridge NSString*)kCGImagePropertyExifISOSpeedRatings];
                if ([isoVal isKindOfClass:[NSArray class]] && [(NSArray*)isoVal count] > 0) {
                    *outIso = [isoVal[0] intValue];
                } else if ([isoVal isKindOfClass:[NSNumber class]]) {
                    *outIso = [isoVal intValue];
                }
            }
            if (outShutter) {
                NSNumber* et = exif[(__bridge NSString*)kCGImagePropertyExifExposureTime];
                if ([et isKindOfClass:[NSNumber class]] && std::isfinite(et.doubleValue) && et.doubleValue > 0) {
                    double sec = et.doubleValue;
                    if (sec >= 1.0) {
                        *outShutter = [NSString stringWithFormat:@"%.1fs", sec];
                    } else {
                        long denom = std::max<long>(1, std::lround(1.0 / sec));
                        *outShutter = [NSString stringWithFormat:@"1/%lds", denom];
                    }
                }
            }
        }
        CFRelease(src);
    }
    if ((*outDate).length == 0) {
        NSDictionary* attrs = [[NSFileManager defaultManager] attributesOfItemAtPath:path error:nil];
        NSDate* mod = attrs[NSFileModificationDate];
        if (mod) {
            static NSDateFormatter* fmt = nil;
            static dispatch_once_t once;
            dispatch_once(&once, ^{
                fmt = [NSDateFormatter new];
                fmt.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
                fmt.calendar = [[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian];
                fmt.dateFormat = @"yyyy:MM:dd HH:mm:ss";
            });
            *outDate = [fmt stringFromDate:mod] ?: @"";
        }
    }
}

- (void)extractHeaderMetaForPath:(NSString*)path
                           width:(int*)outW
                          height:(int*)outH
                      capturedAt:(NSString**)outDate
                          camera:(NSString**)outCam {
    [self extractHeaderMetaForPath:path width:outW height:outH capturedAt:outDate camera:outCam
                              lens:nullptr focalMm:nullptr aperture:nullptr iso:nullptr shutter:nullptr];
}

- (NSDictionary*)importURLs:(NSArray<NSURL*>*)urls {
    NSFileManager* fm = [NSFileManager defaultManager];
    NSSet<NSString*>* supported = cf_supported_extensions();
    NSSet<NSString*>* rawExts = cf_raw_extensions();

    // 1. Recursively collect all supported file paths
    NSMutableArray<NSString*>* filePaths = [NSMutableArray array];
    NSMutableSet<NSString*>* seen = [NSMutableSet set];

    for (NSURL* u in urls) {
        if (!u.isFileURL) continue;
        NSString* p = u.path.stringByStandardizingPath;
        BOOL isDir = NO;
        if (![fm fileExistsAtPath:p isDirectory:&isDir]) continue;

        if (!isDir) {
            NSString* name = p.lastPathComponent;
            NSString* ext = p.pathExtension.lowercaseString;
            if (![name hasPrefix:@"."] && [supported containsObject:ext] && ![seen containsObject:p]) {
                [seen addObject:p];
                [filePaths addObject:p];
            }
        } else {
            NSDirectoryEnumerator<NSURL*>* en = [fm enumeratorAtURL:[NSURL fileURLWithPath:p]
                                         includingPropertiesForKeys:@[NSURLIsDirectoryKey, NSURLIsHiddenKey]
                                                            options:NSDirectoryEnumerationSkipsHiddenFiles | NSDirectoryEnumerationSkipsPackageDescendants
                                                       errorHandler:nil];
            for (NSURL* child in en) {
                NSNumber* isD = nil;
                [child getResourceValue:&isD forKey:NSURLIsDirectoryKey error:nil];
                if (isD.boolValue) continue;
                NSString* cp = child.path.stringByStandardizingPath;
                NSString* name = cp.lastPathComponent;
                NSString* ext = cp.pathExtension.lowercaseString;
                if ([name hasPrefix:@"."] || [name hasPrefix:@"._"]) continue;
                if ([supported containsObject:ext] && ![seen containsObject:cp]) {
                    [seen addObject:cp];
                    [filePaths addObject:cp];
                }
            }
        }
    }

    // Sort deterministically by filename
    [filePaths sortUsingSelector:@selector(localizedStandardCompare:)];

    if (filePaths.count == 0) {
        return @{@"importedCount": @0, @"totalMatched": @0, @"firstPhotoId": @"", @"photoIds": @[]};
    }

    int64_t nowTs = (int64_t)([[NSDate date] timeIntervalSince1970] * 1000.0);
    NSString* batchId = [NSString stringWithFormat:@"batch_%lld_%u", nowTs, arc4random() % 10000];

    NSMutableArray<NSString*>* photoIds = [NSMutableArray arrayWithCapacity:filePaths.count];
    NSInteger newlyAdded = 0;

    std::lock_guard<std::mutex> lk(_mu);
    if (!_db) {
        return @{@"importedCount": @0, @"totalMatched": @0, @"firstPhotoId": @"", @"photoIds": @[]};
    }

    bool ok=sqlite3_exec(_db,"BEGIN IMMEDIATE",nullptr,nullptr,nullptr)==SQLITE_OK;
    const char* sql =
        "INSERT INTO photos (id, path, folder, filename, ext, is_raw, width, height, captured_at, camera, "
        "                    imported_at, import_batch, rating, color_tag, lens, focal_mm, aperture, iso, shutter) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, ?16, ?17, ?18, ?19) "
        "ON CONFLICT(path) DO UPDATE SET imported_at=excluded.imported_at, import_batch=excluded.import_batch, "
        "  lens=CASE WHEN photos.lens='' THEN excluded.lens ELSE photos.lens END, "
        "  focal_mm=CASE WHEN photos.focal_mm=0 THEN excluded.focal_mm ELSE photos.focal_mm END, "
        "  aperture=CASE WHEN photos.aperture=0 THEN excluded.aperture ELSE photos.aperture END, "
        "  iso=CASE WHEN photos.iso=0 THEN excluded.iso ELSE photos.iso END, "
        "  shutter=CASE WHEN photos.shutter='' THEN excluded.shutter ELSE photos.shutter END, "
        "  rating=CASE WHEN photos.rating=0 AND excluded.rating>0 THEN excluded.rating ELSE photos.rating END, "
        "  color_tag=CASE WHEN photos.color_tag=0 AND excluded.color_tag>0 THEN excluded.color_tag ELSE photos.color_tag END;";
    sqlite3_stmt* st = nullptr;
    if (ok && sqlite3_prepare_v2(_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        for (NSString* p in filePaths) {
            NSString* pid = [self idForPathLocked:p];
            if (!pid) {
                // Old versions derive ids from the path. A moved photo may still own that id.
                pid = cf_sha256_id(NSUUID.UUID.UUIDString);
            }
            NSString* folder = [p stringByDeletingLastPathComponent];
            NSString* fname = [p lastPathComponent];
            NSString* ext = fname.pathExtension.lowercaseString;
            int isRaw = [rawExts containsObject:ext] ? 1 : 0;

            int w = 0, h = 0, iso = 0;
            double focalMm = 0.0, aperture = 0.0;
            NSString *capAt = @"", *cam = @"", *lens = @"", *shutter = @"";
            [self extractHeaderMetaForPath:p width:&w height:&h capturedAt:&capAt camera:&cam
                                      lens:&lens focalMm:&focalMm aperture:&aperture iso:&iso shutter:&shutter];

            // Interop: if an Adobe XMP sidecar exists beside the file, import initial rating & color label
            auto xmp = KomaXmpSidecar::read_sidecar(p);
            int initRating = (xmp.found && xmp.rating > 0) ? xmp.rating : 0;
            int initTag = (xmp.found && xmp.colorTag > 0) ? xmp.colorTag : 0;

            sqlite3_reset(st);
            sqlite3_clear_bindings(st);
            sqlite3_bind_text(st, 1, pid.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 2, p.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 3, folder.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 4, fname.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 5, ext.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(st, 6, isRaw);
            sqlite3_bind_int(st, 7, w);
            sqlite3_bind_int(st, 8, h);
            sqlite3_bind_text(st, 9, capAt.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 10, cam.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(st, 11, nowTs);
            sqlite3_bind_text(st, 12, batchId.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(st, 13, initRating);
            sqlite3_bind_int(st, 14, initTag);
            sqlite3_bind_text(st, 15, lens.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_double(st, 16, focalMm);
            sqlite3_bind_double(st, 17, aperture);
            sqlite3_bind_int(st, 18, iso);
            sqlite3_bind_text(st, 19, shutter.UTF8String, -1, SQLITE_TRANSIENT);

            if (sqlite3_step(st) == SQLITE_DONE) {
                [photoIds addObject:pid];
                newlyAdded++;
            } else { ok=false; break; }
        }
        sqlite3_finalize(st);
    } else ok=false;
    if (!ok || sqlite3_exec(_db,"COMMIT",nullptr,nullptr,nullptr)!=SQLITE_OK) {
        sqlite3_exec(_db,"ROLLBACK",nullptr,nullptr,nullptr);
        return @{@"importedCount":@0,@"error":@"图库写入失败，未提交本次导入。请检查可用空间和权限。"};
    }
    _latestBatchId = batchId;

    return @{
        @"importedCount": @(newlyAdded),
        @"totalMatched": @(filePaths.count),
        @"firstPhotoId": photoIds.firstObject ?: @"",
        @"photoIds": photoIds,
        @"batchId": batchId,
    };
}

- (NSDictionary*)importExternalEntries:(NSArray<NSDictionary*>*)entries
                           collections:(NSArray<NSDictionary*>*)collections
                            sourceName:(NSString*)sourceName {
    if (!entries.count) {
        return @{@"importedCount": @0, @"albumsCreated": @0, @"firstPhotoId": @"", @"photoIds": @[]};
    }
    NSSet<NSString*>* rawExts = cf_raw_extensions();
    int64_t nowTs = (int64_t)([[NSDate date] timeIntervalSince1970] * 1000.0);
    NSString* batchId = [NSString stringWithFormat:@"ext_%lld_%u", nowTs, arc4random() % 10000];

    std::lock_guard<std::mutex> lk(_mu);
    if (!_db) return @{@"importedCount": @0, @"error": @"图库未就绪"};

    NSMutableArray<NSString*>* photoIds = [NSMutableArray arrayWithCapacity:entries.count];
    NSMutableDictionary<NSString*, NSString*>* pathToId = [NSMutableDictionary dictionaryWithCapacity:entries.count];
    NSInteger imported = 0;
    NSInteger albumsCreated = 0;

    bool ok = sqlite3_exec(_db, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) == SQLITE_OK;
    const char* sql =
        "INSERT INTO photos (id, path, folder, filename, ext, is_raw, width, height, captured_at, camera, "
        "                    imported_at, import_batch, rating, color_tag, favorite, lens, focal_mm, aperture, iso, shutter) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, ?16, ?17, ?18, ?19, ?20) "
        "ON CONFLICT(path) DO UPDATE SET "
        "  imported_at=excluded.imported_at, import_batch=excluded.import_batch, "
        "  lens=CASE WHEN photos.lens='' THEN excluded.lens ELSE photos.lens END, "
        "  focal_mm=CASE WHEN photos.focal_mm=0 THEN excluded.focal_mm ELSE photos.focal_mm END, "
        "  aperture=CASE WHEN photos.aperture=0 THEN excluded.aperture ELSE photos.aperture END, "
        "  iso=CASE WHEN photos.iso=0 THEN excluded.iso ELSE photos.iso END, "
        "  shutter=CASE WHEN photos.shutter='' THEN excluded.shutter ELSE photos.shutter END, "
        "  rating=CASE WHEN photos.rating=0 THEN excluded.rating ELSE photos.rating END, "
        "  color_tag=CASE WHEN photos.color_tag=0 THEN excluded.color_tag ELSE photos.color_tag END, "
        "  favorite=CASE WHEN photos.favorite=0 THEN excluded.favorite ELSE photos.favorite END;";
    sqlite3_stmt* st = nullptr;
    if (ok && sqlite3_prepare_v2(_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        for (NSDictionary* item in entries) @autoreleasepool {
            NSString* p = [item[@"path"] isKindOfClass:NSString.class] ? [item[@"path"] stringByStandardizingPath] : nil;
            if (!p.length) continue;
            NSString* pid = [self idForPathLocked:p];
            if (!pid) pid = cf_sha256_id(NSUUID.UUID.UUIDString);
            NSString* folder = [p stringByDeletingLastPathComponent];
            NSString* fname = [p lastPathComponent];
            NSString* ext = fname.pathExtension.lowercaseString;
            int isRaw = [rawExts containsObject:ext] ? 1 : 0;
            int rating = std::clamp([item[@"rating"] intValue], 0, 5);
            int colorTag = std::clamp([item[@"colorTag"] intValue], 0, 7);
            int fav = [item[@"favorite"] boolValue] ? 1 : 0;

            int w = 0, h = 0, iso = 0;
            double focalMm = 0.0, aperture = 0.0;
            NSString *capAt = @"", *cam = @"", *lens = @"", *shutter = @"";
            [self extractHeaderMetaForPath:p width:&w height:&h capturedAt:&capAt camera:&cam
                                      lens:&lens focalMm:&focalMm aperture:&aperture iso:&iso shutter:&shutter];

            sqlite3_reset(st);
            sqlite3_clear_bindings(st);
            sqlite3_bind_text(st, 1, pid.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 2, p.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 3, folder.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 4, fname.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 5, ext.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(st, 6, isRaw);
            sqlite3_bind_int(st, 7, w);
            sqlite3_bind_int(st, 8, h);
            sqlite3_bind_text(st, 9, capAt.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 10, cam.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(st, 11, nowTs);
            sqlite3_bind_text(st, 12, batchId.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(st, 13, rating);
            sqlite3_bind_int(st, 14, colorTag);
            sqlite3_bind_int(st, 15, fav);
            sqlite3_bind_text(st, 16, lens.UTF8String, -1, SQLITE_TRANSIENT);
            sqlite3_bind_double(st, 17, focalMm);
            sqlite3_bind_double(st, 18, aperture);
            sqlite3_bind_int(st, 19, iso);
            sqlite3_bind_text(st, 20, shutter.UTF8String, -1, SQLITE_TRANSIENT);
            if (sqlite3_step(st) == SQLITE_DONE) {
                [photoIds addObject:pid];
                pathToId[p] = pid;
                imported++;
            } else { ok = false; break; }
        }
        sqlite3_finalize(st);
    } else ok = false;

    // Import collections as Koma albums (prefixed with source catalog name for clarity)
    if (ok && collections.count > 0) {
        sqlite3_stmt* insAlb = nullptr;
        sqlite3_stmt* insLink = nullptr;
        if (sqlite3_prepare_v2(_db, "INSERT OR IGNORE INTO albums(id, name, created_at) VALUES(?1, ?2, ?3);", -1, &insAlb, nullptr) == SQLITE_OK &&
            sqlite3_prepare_v2(_db, "INSERT OR IGNORE INTO album_photos(album_id, photo_id, added_at) VALUES(?1, ?2, ?3);", -1, &insLink, nullptr) == SQLITE_OK) {
            for (NSDictionary* col in collections) @autoreleasepool {
                NSString* rawName = [col[@"name"] isKindOfClass:NSString.class] ? col[@"name"] : @"";
                NSArray* paths = [col[@"paths"] isKindOfClass:NSArray.class] ? col[@"paths"] : @[];
                if (!rawName.length || !paths.count) continue;
                NSString* albName = sourceName.length
                    ? [NSString stringWithFormat:@"%@ · %@", sourceName, rawName]
                    : rawName;
                NSString* albId = cf_sha256_id([@"ext_alb|" stringByAppendingString:albName]);

                sqlite3_reset(insAlb);
                sqlite3_bind_text(insAlb, 1, albId.UTF8String, -1, SQLITE_TRANSIENT);
                sqlite3_bind_text(insAlb, 2, albName.UTF8String, -1, SQLITE_TRANSIENT);
                sqlite3_bind_int64(insAlb, 3, nowTs);
                if (sqlite3_step(insAlb) == SQLITE_DONE && sqlite3_changes(_db) > 0) {
                    albumsCreated++;
                }

                for (NSString* p in paths) {
                    NSString* pid = pathToId[[p stringByStandardizingPath]];
                    if (!pid.length) continue;
                    sqlite3_reset(insLink);
                    sqlite3_bind_text(insLink, 1, albId.UTF8String, -1, SQLITE_TRANSIENT);
                    sqlite3_bind_text(insLink, 2, pid.UTF8String, -1, SQLITE_TRANSIENT);
                    sqlite3_bind_int64(insLink, 3, nowTs);
                    sqlite3_step(insLink);
                }
            }
        }
        if (insAlb) sqlite3_finalize(insAlb);
        if (insLink) sqlite3_finalize(insLink);
    }

    if (!ok || sqlite3_exec(_db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        sqlite3_exec(_db, "ROLLBACK;", nullptr, nullptr, nullptr);
        return @{@"importedCount": @0, @"error": @"写入外部目录引用失败，未提交本次挂载"};
    }
    _latestBatchId = batchId;
    return @{
        @"importedCount": @(imported),
        @"albumsCreated": @(albumsCreated),
        @"firstPhotoId": photoIds.firstObject ?: @"",
        @"photoIds": photoIds,
        @"batchId": batchId,
    };
}

- (NSDictionary*)rowToPhotoDict:(sqlite3_stmt*)st includeEdit:(BOOL)includeEdit {
    NSString* pid = cf_col_text(st, 0);
    NSString* path = cf_col_text(st, 1);
    BOOL exists = [[NSFileManager defaultManager] fileExistsAtPath:path];
    NSMutableDictionary* d = [NSMutableDictionary dictionaryWithDictionary:@{
        @"id": pid,
        @"path": path,
        @"folder": cf_col_text(st, 2),
        @"filename": cf_col_text(st, 3),
        @"ext": cf_col_text(st, 4),
        @"isRaw": @(sqlite3_column_int(st, 5) != 0),
        @"width": @(sqlite3_column_int(st, 6)),
        @"height": @(sqlite3_column_int(st, 7)),
        @"capturedAt": cf_col_text(st, 8),
        @"camera": cf_col_text(st, 9),
        @"importedAt": @(sqlite3_column_int64(st, 10)),
        @"rating": @(sqlite3_column_int(st, 12)),
        @"colorTag": @(sqlite3_column_int(st, 13)),
        @"favorite": @(sqlite3_column_int(st, 14) != 0),
        @"edited": @(sqlite3_column_int(st, 15) != 0),
        @"exists": @(exists),
    }];
    if (sqlite3_column_count(st) >= 22) {
        d[@"lens"] = cf_col_text(st, 17);
        d[@"focalMm"] = @(sqlite3_column_double(st, 18));
        d[@"aperture"] = @(sqlite3_column_double(st, 19));
        d[@"iso"] = @(sqlite3_column_int(st, 20));
        d[@"shutter"] = cf_col_text(st, 21);
    }
    NSString* editStr = cf_col_text(st, 16);
    if (editStr.length > 0) {
        NSRange r = [editStr rangeOfString:@"\"formatMm\":"];
        if (r.location != NSNotFound) {
            double mm = [[editStr substringFromIndex:NSMaxRange(r)] doubleValue];
            if (mm >= 15.0 && mm <= 130.0) d[@"formatMm"] = @(mm);
        }
    }
    if (includeEdit) {
        d[@"editJson"] = editStr;
    }
    return d;
}

- (NSDictionary*)queryLibrary:(NSDictionary*)filter {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db) {
        return @{@"counts": @{}, @"folders": @[], @"albums": @[], @"photos": @[]};
    }

    // 1. Global counts
    int cAll = 0, cFav = 0, cEd = 0, cRecent = 0;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(_db, "SELECT COUNT(*), COALESCE(SUM(favorite),0), COALESCE(SUM(edited),0) FROM photos;", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            cAll = sqlite3_column_int(st, 0);
            cFav = sqlite3_column_int(st, 1);
            cEd  = sqlite3_column_int(st, 2);
        }
        sqlite3_finalize(st);
    }
    if (_latestBatchId.length > 0) {
        if (sqlite3_prepare_v2(_db, "SELECT COUNT(*) FROM photos WHERE import_batch=?1;", -1, &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, _latestBatchId.UTF8String, -1, SQLITE_TRANSIENT);
            if (sqlite3_step(st) == SQLITE_ROW) cRecent = sqlite3_column_int(st, 0);
            sqlite3_finalize(st);
        }
    }

    // 2. Folder groups
    NSMutableArray* folders = [NSMutableArray array];
    if (sqlite3_prepare_v2(_db, "SELECT folder, COUNT(*) FROM photos GROUP BY folder ORDER BY folder ASC;", -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            NSString* fp = cf_col_text(st, 0);
            [folders addObject:@{
                @"path": fp,
                @"name": fp.lastPathComponent ?: fp,
                @"count": @(sqlite3_column_int(st, 1)),
            }];
        }
        sqlite3_finalize(st);
    }

    // 3. Albums
    NSMutableArray* albums = [NSMutableArray array];
    const char* albSql =
        "SELECT a.id, a.name, COUNT(ap.photo_id) "
        "FROM albums a LEFT JOIN album_photos ap ON a.id = ap.album_id "
        "GROUP BY a.id ORDER BY a.created_at ASC;";
    if (sqlite3_prepare_v2(_db, albSql, -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            [albums addObject:@{
                @"id": cf_col_text(st, 0),
                @"name": cf_col_text(st, 1),
                @"count": @(sqlite3_column_int(st, 2)),
            }];
        }
        sqlite3_finalize(st);
    }

    // 4. Filtered photos + EXIF facets
    NSString* scope = filter[@"scope"] ?: @"all";
    NSString* folderPath = filter[@"folderPath"] ?: @"";
    NSString* albumId = filter[@"albumId"] ?: @"";
    int minRating = [filter[@"minRating"] intValue];
    int colorTag = filter[@"colorTag"] ? [filter[@"colorTag"] intValue] : -1;
    NSString* search = filter[@"search"] ?: @"";
    NSString* sortBy = filter[@"sortBy"] ?: @"imported";
    NSString* cameraFilter = [filter[@"camera"] isKindOfClass:NSString.class] ? filter[@"camera"] : @"";
    NSString* lensFilter = [filter[@"lens"] isKindOfClass:NSString.class] ? filter[@"lens"] : @"";
    double minFocal = [filter[@"minFocal"] doubleValue];
    double maxFocal = [filter[@"maxFocal"] doubleValue];
    double maxAperture = [filter[@"maxAperture"] doubleValue];
    int minIso = [filter[@"minIso"] intValue];

    NSMutableString* sql = [NSMutableString stringWithString:
        @"SELECT p.id, p.path, p.folder, p.filename, p.ext, p.is_raw, p.width, p.height, "
        @"p.captured_at, p.camera, p.imported_at, p.import_batch, p.rating, p.color_tag, p.favorite, p.edited, p.edit_json, "
        @"p.lens, p.focal_mm, p.aperture, p.iso, p.shutter "
        @"FROM photos p "];

    NSMutableArray<NSString*>* conds = [NSMutableArray array];
    NSMutableArray<id>* binds = [NSMutableArray array];

    if ([scope isEqualToString:@"album"] && albumId.length > 0) {
        [sql appendString:@"INNER JOIN album_photos ap ON ap.photo_id = p.id "];
        [conds addObject:@"ap.album_id = ?"];
        [binds addObject:albumId];
    } else if ([scope isEqualToString:@"folder"] && folderPath.length > 0) {
        [conds addObject:@"p.folder = ?"];
        [binds addObject:folderPath];
    } else if ([scope isEqualToString:@"recent"] && _latestBatchId.length > 0) {
        [conds addObject:@"p.import_batch = ?"];
        [binds addObject:_latestBatchId];
    } else if ([scope isEqualToString:@"favorites"]) {
        [conds addObject:@"p.favorite = 1"];
    } else if ([scope isEqualToString:@"edited"]) {
        [conds addObject:@"p.edited = 1"];
    }

    NSString* format = filter[@"format"];
    if ([format isEqualToString:@"raw"]) [conds addObject:@"p.is_raw = 1"];
    if ([format isEqualToString:@"jpg"]) [conds addObject:@"p.ext IN ('jpg','jpeg')"];
    if ([format isEqualToString:@"heic"]) [conds addObject:@"p.ext IN ('heic','heif')"];

    if (minRating > 0) {
        [conds addObject:@"p.rating >= ?"];
        [binds addObject:@(minRating)];
    }
    if (colorTag > 0) {
        [conds addObject:@"p.color_tag = ?"];
        [binds addObject:@(colorTag)];
    }
    if (cameraFilter.length > 0) {
        [conds addObject:@"p.camera = ?"];
        [binds addObject:cameraFilter];
    }
    if (lensFilter.length > 0) {
        [conds addObject:@"p.lens = ?"];
        [binds addObject:lensFilter];
    }
    if (minFocal > 0) {
        [conds addObject:@"p.focal_mm >= ?"];
        [binds addObject:@(minFocal)];
    }
    if (maxFocal > 0) {
        [conds addObject:@"p.focal_mm > 0 AND p.focal_mm <= ?"];
        [binds addObject:@(maxFocal)];
    }
    if (maxAperture > 0) {
        [conds addObject:@"p.aperture > 0 AND p.aperture <= ?"];
        [binds addObject:@(maxAperture)];
    }
    if (minIso > 0) {
        [conds addObject:@"p.iso >= ?"];
        [binds addObject:@(minIso)];
    }
    if (search.length > 0) {
        [conds addObject:@"(p.filename LIKE ? OR p.camera LIKE ? OR p.lens LIKE ?)"];
        NSString* pat = [NSString stringWithFormat:@"%%%@%%", search];
        [binds addObject:pat];
        [binds addObject:pat];
        [binds addObject:pat];
    }

    if (conds.count > 0) {
        [sql appendFormat:@"WHERE %@ ", [conds componentsJoinedByString:@" AND "]];
    }

    if ([sortBy isEqualToString:@"name"]) {
        [sql appendString:@"ORDER BY p.filename COLLATE NOCASE ASC;"];
    } else if ([sortBy isEqualToString:@"rating"]) {
        [sql appendString:@"ORDER BY p.rating DESC, p.filename COLLATE NOCASE ASC;"];
    } else if ([sortBy isEqualToString:@"captured"]) {
        [sql appendString:@"ORDER BY p.captured_at DESC, p.filename COLLATE NOCASE ASC;"];
    } else {
        [sql appendString:@"ORDER BY p.imported_at DESC, p.filename COLLATE NOCASE ASC;"];
    }

    NSMutableArray* photos = [NSMutableArray array];
    if (sqlite3_prepare_v2(_db, sql.UTF8String, -1, &st, nullptr) == SQLITE_OK) {
        for (NSUInteger i = 0; i < binds.count; ++i) {
            id v = binds[i];
            int idx = (int)i + 1;
            if ([v isKindOfClass:[NSNumber class]]) {
                const char* t = [v objCType];
                if (t && (t[0] == 'd' || t[0] == 'f')) sqlite3_bind_double(st, idx, [v doubleValue]);
                else sqlite3_bind_int(st, idx, [v intValue]);
            } else if ([v isKindOfClass:[NSString class]]) {
                sqlite3_bind_text(st, idx, [(NSString*)v UTF8String], -1, SQLITE_TRANSIENT);
            }
        }
        while (sqlite3_step(st) == SQLITE_ROW) {
            NSDictionary* row=[self rowToPhotoDict:st includeEdit:NO];
            if (![scope isEqual:@"missing"] || ![row[@"exists"] boolValue]) [photos addObject:row];
        }
        sqlite3_finalize(st);
    }

    NSMutableArray* cameras = [NSMutableArray array];
    if (sqlite3_prepare_v2(_db, "SELECT camera, COUNT(*) FROM photos WHERE camera!='' GROUP BY camera ORDER BY COUNT(*) DESC, camera ASC;", -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            [cameras addObject:@{@"name": cf_col_text(st, 0), @"count": @(sqlite3_column_int(st, 1))}];
        }
        sqlite3_finalize(st);
    }
    NSMutableArray* lenses = [NSMutableArray array];
    if (sqlite3_prepare_v2(_db, "SELECT lens, COUNT(*) FROM photos WHERE lens!='' GROUP BY lens ORDER BY COUNT(*) DESC, lens ASC;", -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            [lenses addObject:@{@"name": cf_col_text(st, 0), @"count": @(sqlite3_column_int(st, 1))}];
        }
        sqlite3_finalize(st);
    }

    return @{
        @"counts": @{
            @"all": @(cAll),
            @"recent": @(cRecent),
            @"favorites": @(cFav),
            @"edited": @(cEd),
        },
        @"folders": folders,
        @"albums": albums,
        @"facets": @{@"cameras": cameras, @"lenses": lenses},
        @"photos": photos,
    };
}

- (NSDictionary*)photoById:(NSString*)photoId {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || photoId.length == 0) return nil;
    const char* sql =
        "SELECT id, path, folder, filename, ext, is_raw, width, height, captured_at, camera, "
        "imported_at, import_batch, rating, color_tag, favorite, edited, edit_json, "
        "lens, focal_mm, aperture, iso, shutter "
        "FROM photos WHERE id=?1 LIMIT 1;";
    sqlite3_stmt* st = nullptr;
    NSDictionary* res = nil;
    if (sqlite3_prepare_v2(_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, photoId.UTF8String, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW) {
            res = [self rowToPhotoDict:st includeEdit:YES];
        }
        sqlite3_finalize(st);
    }
    return res;
}

- (NSString*)idForPathLocked:(NSString*)path {
    sqlite3_stmt* st=nullptr;
    NSString* pid=nil;
    if (_db && sqlite3_prepare_v2(_db,"SELECT id FROM photos WHERE path=?1",-1,&st,nullptr)==SQLITE_OK) {
        sqlite3_bind_text(st,1,path.UTF8String,-1,SQLITE_TRANSIENT);
        if (sqlite3_step(st)==SQLITE_ROW) pid=cf_col_text(st,0);
    }
    sqlite3_finalize(st);
    return pid;
}

- (NSDictionary*)photoByPath:(NSString*)path {
    NSString* pid=nil;
    { std::lock_guard<std::mutex> lock(_mu); pid=[self idForPathLocked:path.stringByStandardizingPath]; }
    return pid ? [self photoById:pid] : nil;
}

- (NSString*)relinkPhoto:(NSString*)pid toPath:(NSString*)newPath {
    NSDictionary* row=[self photoById:pid];
    NSString* path=newPath.stringByStandardizingPath;
    NSFileManager* fm=NSFileManager.defaultManager;
    if (!row || [fm fileExistsAtPath:row[@"path"]]) return @"原片已在线或记录已移除，请刷新图库。";
    if (![fm isReadableFileAtPath:path] || ![path.pathExtension.lowercaseString isEqual:row[@"ext"]])
        return @"请选取可读取且格式相同的原片。";
    int w=0,h=0;
    NSString *camera=nil,*date=nil;
    [self extractHeaderMetaForPath:path width:&w height:&h capturedAt:&date camera:&camera];
    if (w<=0 || h<=0 || ([row[@"width"] intValue]>0 && (w!=[row[@"width"] intValue] || h!=[row[@"height"] intValue])) ||
        (camera.length && [row[@"camera"] length] && ![camera isEqual:row[@"camera"]]))
        return @"尺寸、相机或图像信息不匹配，未更改原记录。";
    std::lock_guard<std::mutex> lock(_mu);
    if (!_db) return @"图库未打开。";
    if ([self idForPathLocked:path]) return @"这张照片已经在图库中，未覆盖任何记录。";
    sqlite3_stmt* st=nullptr;
    bool ok=false;
    if (sqlite3_prepare_v2(_db,"UPDATE photos SET path=?1, folder=?2, filename=?3 WHERE id=?4 AND path=?5",-1,&st,nullptr)==SQLITE_OK) {
        NSArray* values=@[path,path.stringByDeletingLastPathComponent,path.lastPathComponent,pid,row[@"path"]];
        for (int i=0;i<5;i++) sqlite3_bind_text(st,i+1,[values[i] UTF8String],-1,SQLITE_TRANSIENT);
        ok=sqlite3_step(st)==SQLITE_DONE && sqlite3_changes(_db)==1;
    }
    sqlite3_finalize(st);
    if (!ok) return @"图库写入失败，请检查磁盘空间和权限。";
    for (NSString* suffix in @[@"_orig.jpg",@"_graded.jpg"]) {
        [fm removeItemAtPath:[_thumbDir stringByAppendingPathComponent:[pid stringByAppendingString:suffix]] error:nil];
    }
    return nil;
}

- (BOOL)saveEditJSON:(NSString*)jsonStr forPhotoId:(NSString*)photoId {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || photoId.length == 0) return NO;
    sqlite3_stmt* st = nullptr;
    const char* sql = "UPDATE photos SET edit_json=?1, edited=1 WHERE id=?2;";
    BOOL ok = NO;
    if (sqlite3_prepare_v2(_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, (jsonStr ?: @"").UTF8String, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, photoId.UTF8String, -1, SQLITE_TRANSIENT);
        ok = (sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(_db)==1);
        sqlite3_finalize(st);
    }
    return ok;
}

// The caller holds _mu. Report success only after COMMIT. A busy database,
// full volume or a missing target must not leave a half-applied selection.
- (BOOL)writeRows:(NSArray*)ids sql:(const char*)sql bind:(void (^)(sqlite3_stmt*,NSString*))bind
    allowUnchanged:(BOOL)allow {
    if (!_db || !ids.count || sqlite3_exec(_db,"BEGIN IMMEDIATE",nullptr,nullptr,nullptr)!=SQLITE_OK) return NO;
    sqlite3_stmt* st=nullptr;
    bool ok=sqlite3_prepare_v2(_db,sql,-1,&st,nullptr)==SQLITE_OK;
    for (NSString* pid in ids) {
        if (!ok) break;
        sqlite3_reset(st);
        sqlite3_clear_bindings(st);
        sqlite3_bind_text(st,1,pid.UTF8String,-1,SQLITE_TRANSIENT);
        if (bind) bind(st,pid);
        ok=sqlite3_step(st)==SQLITE_DONE && (allow || sqlite3_changes(_db)==1);
    }
    sqlite3_finalize(st);
    if (ok && sqlite3_exec(_db,"COMMIT",nullptr,nullptr,nullptr)==SQLITE_OK) return YES;
    sqlite3_exec(_db,"ROLLBACK",nullptr,nullptr,nullptr);
    return NO;
}

- (BOOL)saveEditBatch:(NSDictionary<NSString*,NSString*>*)edits {
    std::lock_guard<std::mutex> lock(_mu);
    BOOL ok=[self writeRows:edits.allKeys sql:"UPDATE photos SET edit_json=?2, edited=1 WHERE id=?1"
        bind:^(sqlite3_stmt* st,NSString* pid){
            sqlite3_bind_text(st,2,edits[pid].UTF8String,-1,SQLITE_TRANSIENT);
        } allowUnchanged:NO];
    if (ok) for (NSString* pid in edits) {
        NSString* path=[_thumbDir stringByAppendingPathComponent:[pid stringByAppendingString:@"_graded.jpg"]];
        [NSFileManager.defaultManager removeItemAtPath:path error:nil];
    }
    return ok;
}

- (NSInteger)applyEditJSON:(NSString*)jsonStr toPhotoIds:(NSArray<NSString*>*)photoIds {
    NSMutableDictionary* edits=[NSMutableDictionary dictionary];
    for (NSString* pid in photoIds) edits[pid]=jsonStr;
    return [self saveEditBatch:edits] ? edits.count : 0;
}

- (BOOL)updateMetaForPhotoIds:(NSArray<NSString*>*)photoIds
                       rating:(NSNumber*)rating
                     colorTag:(NSNumber*)colorTag
                     favorite:(NSNumber*)favorite {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || photoIds.count == 0) return NO;
    NSMutableArray<NSString*>* sets = [NSMutableArray array];
    if (rating && ![rating isKindOfClass:[NSNull class]]) [sets addObject:[NSString stringWithFormat:@"rating=%d", std::clamp(rating.intValue, 0, 5)]];
    if (colorTag && ![colorTag isKindOfClass:[NSNull class]]) [sets addObject:[NSString stringWithFormat:@"color_tag=%d", std::clamp(colorTag.intValue, 0, 7)]];
    if (favorite && ![favorite isKindOfClass:[NSNull class]]) [sets addObject:[NSString stringWithFormat:@"favorite=%d", favorite.boolValue ? 1 : 0]];
    if (sets.count == 0) return YES;

    NSString* sql = [NSString stringWithFormat:@"UPDATE photos SET %@ WHERE id=?1;", [sets componentsJoinedByString:@", "]];
    return [self writeRows:photoIds sql:sql.UTF8String bind:nil allowUnchanged:NO];
}

- (NSDictionary*)createAlbumWithName:(NSString*)name {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || name.length == 0) return nil;
    int64_t ts = (int64_t)([[NSDate date] timeIntervalSince1970] * 1000.0);
    NSString* aid = cf_sha256_id([NSString stringWithFormat:@"alb_%@_%lld_%u", name, ts, arc4random()]);
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(_db, "INSERT INTO albums (id, name, created_at) VALUES (?1, ?2, ?3);", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, aid.UTF8String, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, name.UTF8String, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 3, ts);
        bool ok=sqlite3_step(st)==SQLITE_DONE;
        sqlite3_finalize(st);
        if (!ok) return nil;
    } else return nil;
    return @{@"id": aid, @"name": name, @"count": @0};
}

- (BOOL)deleteAlbum:(NSString*)albumId {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || albumId.length == 0) return NO;
    sqlite3_stmt* st = nullptr;
    BOOL ok = NO;
    if (sqlite3_prepare_v2(_db, "DELETE FROM albums WHERE id=?1;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, albumId.UTF8String, -1, SQLITE_TRANSIENT);
        ok = (sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(_db)==1);
        sqlite3_finalize(st);
    }
    return ok;
}

- (BOOL)addPhotoIds:(NSArray<NSString*>*)photoIds toAlbum:(NSString*)albumId {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || albumId.length == 0 || photoIds.count == 0) return NO;
    int64_t ts = (int64_t)([[NSDate date] timeIntervalSince1970] * 1000.0);
    return [self writeRows:photoIds sql:"INSERT OR IGNORE INTO album_photos(album_id,photo_id,added_at) VALUES(?2,?1,?3)"
        bind:^(sqlite3_stmt* st,NSString* pid) {
            sqlite3_bind_text(st,2,albumId.UTF8String,-1,SQLITE_TRANSIENT);
            sqlite3_bind_int64(st,3,ts);
        } allowUnchanged:YES];
}

- (BOOL)removePhotoIds:(NSArray<NSString*>*)photoIds fromAlbum:(NSString*)albumId {
    std::lock_guard<std::mutex> lock(_mu);
    return [self writeRows:photoIds sql:"DELETE FROM album_photos WHERE album_id=?2 AND photo_id=?1"
        bind:^(sqlite3_stmt* st,NSString* pid){
            sqlite3_bind_text(st,2,albumId.UTF8String,-1,SQLITE_TRANSIENT);
        } allowUnchanged:NO];
}

- (BOOL)removePhotoIdsFromLibrary:(NSArray<NSString*>*)photoIds {
    std::lock_guard<std::mutex> lock(_mu);
    if (![self writeRows:photoIds sql:"DELETE FROM photos WHERE id=?1" bind:nil allowUnchanged:NO]) return NO;
    for (NSString* pid in photoIds) {
        for (NSString* suffix in @[@"_orig.jpg",@"_graded.jpg"])
            [NSFileManager.defaultManager removeItemAtPath:[_thumbDir stringByAppendingPathComponent:[pid stringByAppendingString:suffix]] error:nil];
    }
    return YES;
}

// Fast 2-tier JPEG thumbnail generator (< 5 ms for RAW embedded previews!)
- (NSData*)thumbnailDataForPhotoId:(NSString*)photoId preferOriginal:(BOOL)preferOriginal {
    if (photoId.length == 0) return nil;
    NSString* gradedPath = [_thumbDir stringByAppendingPathComponent:[NSString stringWithFormat:@"%@_graded.jpg", photoId]];
    NSString* origPath   = [_thumbDir stringByAppendingPathComponent:[NSString stringWithFormat:@"%@_orig.jpg", photoId]];
    NSFileManager* fm = [NSFileManager defaultManager];

    if (!preferOriginal && [fm fileExistsAtPath:gradedPath]) {
        NSData* d = [NSData dataWithContentsOfFile:gradedPath];
        if (d.length > 0) return d;
    }
    if ([fm fileExistsAtPath:origPath]) {
        NSData* d = [NSData dataWithContentsOfFile:origPath];
        if (d.length > 0) return d;
    }

    // Lookup path from DB
    NSDictionary* row = [self photoById:photoId];
    NSString* srcPath = row[@"path"];
    if (srcPath.length == 0 || ![fm fileExistsAtPath:srcPath]) return nil;

    // Extract hardware-accelerated embedded thumbnail via ImageIO
    NSURL* url = [NSURL fileURLWithPath:srcPath];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    NSData* jpgOut = nil;
    if (src) {
        NSDictionary* opts = @{
            (__bridge NSString*)kCGImageSourceCreateThumbnailFromImageIfAbsent: @YES,
            (__bridge NSString*)kCGImageSourceCreateThumbnailWithTransform: @YES,
            (__bridge NSString*)kCGImageSourceThumbnailMaxPixelSize: @360,
        };
        CGImageRef thumb = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)opts);
        if (thumb) {
            NSMutableData* mut = [NSMutableData data];
            CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)mut,
                                                                         (__bridge CFStringRef)UTTypeJPEG.identifier,
                                                                         1, nullptr);
            if (dst) {
                NSDictionary* jopts = @{(__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(0.82)};
                CGImageDestinationAddImage(dst, thumb, (__bridge CFDictionaryRef)jopts);
                if (CGImageDestinationFinalize(dst) && mut.length > 0) {
                    jpgOut = mut;
                }
                CFRelease(dst);
            }
            CGImageRelease(thumb);
        }
        CFRelease(src);
    }

    // Fallback for brand-new RAW cameras whose embedded preview ImageIO doesn't decode (e.g. Sony A7 V)
    if (!jpgOut && [row[@"isRaw"] boolValue]) {
        float* rgba = nullptr;
        uint32_t w=0,h=0;
        if (!koma_raw(srcPath,360,&rgba,&w,&h)) {
            const size_t pixelCount = size_t(w) * size_t(h);
            NSMutableData* bytes=[NSMutableData dataWithLength:pixelCount*4];
            auto* dst=static_cast<unsigned char*>(bytes.mutableBytes);
            auto srgb8 = [](float x) -> unsigned char {
                x = std::clamp(x, 0.f, 1.f);
                const float v = (x <= 0.0031308f) ? (12.92f * x) : (1.055f * powf(x, 1.f / 2.4f) - 0.055f);
                return static_cast<unsigned char>(std::clamp(static_cast<int>(lroundf(255.f * v)), 0, 255));
            };
            for (size_t p=0; p<pixelCount; ++p) {
                float r = rgba[4*p + 0];
                float g = rgba[4*p + 1];
                float b = rgba[4*p + 2];
                if (!std::isfinite(r)) r = 0.f;
                if (!std::isfinite(g)) g = 0.f;
                if (!std::isfinite(b)) b = 0.f;
                // koma_raw returns ExtendedLinearSRGB (negative channels possible for wide-gamut colors).
                // Apply luminance-preserving gamut fit toward Rec.709 luma before sRGB OETF so powf
                // never sees negative values and saturated colors stay smooth.
                const float y = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                const float minC = std::min({r, g, b});
                if (minC < 0.f) {
                    if (y <= 0.f) {
                        r = g = b = 0.f;
                    } else {
                        const float t = y / (y - minC);
                        r = y + t * (r - y);
                        g = y + t * (g - y);
                        b = y + t * (b - y);
                    }
                }
                dst[4*p + 0] = srgb8(r);
                dst[4*p + 1] = srgb8(g);
                dst[4*p + 2] = srgb8(b);
                dst[4*p + 3] = 255;
            }
            free(rgba);
            auto cs=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            auto ctx=CGBitmapContextCreate(dst,w,h,8,w*4,cs,kCGImageAlphaNoneSkipLast);
            CGColorSpaceRelease(cs);
            if (ctx) {
                auto image=CGBitmapContextCreateImage(ctx);
                CGContextRelease(ctx);
                if (image) {
                    NSMutableData* encoded=[NSMutableData data];
                    auto sink=CGImageDestinationCreateWithData((__bridge CFMutableDataRef)encoded,
                        (__bridge CFStringRef)UTTypeJPEG.identifier,1,nullptr);
                    if (sink) {
                        CGImageDestinationAddImage(sink,image,nullptr);
                        if (CGImageDestinationFinalize(sink)) jpgOut=encoded;
                        CFRelease(sink);
                    }
                    CGImageRelease(image);
                }
            }
        }
    }

    if (jpgOut.length > 0) {
        [jpgOut writeToFile:origPath atomically:YES];
    }
    return jpgOut;
}

- (NSArray<NSDictionary*>*)variantsForPhotoId:(NSString*)photoId {
    std::lock_guard<std::mutex> lk(_mu);
    NSMutableArray* list = [NSMutableArray array];
    if (!_db || !photoId.length) return list;
    const char* sql = "SELECT id, name, edit_json, created_at, updated_at FROM variants WHERE photo_id=?1 ORDER BY created_at ASC;";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, photoId.UTF8String, -1, SQLITE_TRANSIENT);
        while (sqlite3_step(st) == SQLITE_ROW) {
            NSString* vid = cf_col_text(st, 0);
            NSString* name = cf_col_text(st, 1);
            NSString* json = cf_col_text(st, 2);
            id parsed = nil;
            if (json.length > 0 && ![json isEqualToString:@"{}"]) {
                id obj = [NSJSONSerialization JSONObjectWithData:[json dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
                if (valid_catalog_edit(obj)) parsed = obj;
            }
            [list addObject:@{
                @"id": vid,
                @"photoId": photoId,
                @"name": name,
                @"edit": parsed ?: @{},
                @"createdAt": @(sqlite3_column_int64(st, 3)),
                @"updatedAt": @(sqlite3_column_int64(st, 4)),
            }];
        }
        sqlite3_finalize(st);
    }
    return list;
}

- (NSDictionary*)createVariantForPhotoId:(NSString*)photoId name:(NSString*)name editJSON:(NSString*)jsonStr {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || !photoId.length) return nil;
    NSString* trimmed = [name stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if (!trimmed.length) trimmed = @"虚拟副本";
    if (trimmed.length > 32) trimmed = [trimmed substringToIndex:32];
    int64_t now = (int64_t)([[NSDate date] timeIntervalSince1970] * 1000.0);
    NSString* seed = [NSString stringWithFormat:@"%@|%@|%lld|%@", photoId, trimmed, (long long)now, NSUUID.UUID.UUIDString];
    NSString* vid = cf_sha256_id(seed);
    const char* sql = "INSERT INTO variants(id, photo_id, name, edit_json, created_at, updated_at) VALUES(?1,?2,?3,?4,?5,?6);";
    sqlite3_stmt* st = nullptr;
    BOOL ok = NO;
    if (sqlite3_prepare_v2(_db, sql, -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, vid.UTF8String, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, photoId.UTF8String, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, trimmed.UTF8String, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 4, (jsonStr ?: @"").UTF8String, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 5, now);
        sqlite3_bind_int64(st, 6, now);
        ok = (sqlite3_step(st) == SQLITE_DONE);
        sqlite3_finalize(st);
    }
    if (!ok) return nil;
    return @{@"id": vid, @"photoId": photoId, @"name": trimmed, @"createdAt": @(now), @"updatedAt": @(now)};
}

- (BOOL)saveVariantEditJSON:(NSString*)jsonStr forVariantId:(NSString*)variantId {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || !variantId.length) return NO;
    int64_t now = (int64_t)([[NSDate date] timeIntervalSince1970] * 1000.0);
    sqlite3_stmt* st = nullptr;
    BOOL ok = NO;
    if (sqlite3_prepare_v2(_db, "UPDATE variants SET edit_json=?1, updated_at=?2 WHERE id=?3;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, (jsonStr ?: @"").UTF8String, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 2, now);
        sqlite3_bind_text(st, 3, variantId.UTF8String, -1, SQLITE_TRANSIENT);
        ok = (sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(_db) == 1);
        sqlite3_finalize(st);
    }
    return ok;
}

- (BOOL)renameVariantId:(NSString*)variantId toName:(NSString*)name {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || !variantId.length) return NO;
    NSString* trimmed = [name stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if (!trimmed.length) return NO;
    if (trimmed.length > 32) trimmed = [trimmed substringToIndex:32];
    int64_t now = (int64_t)([[NSDate date] timeIntervalSince1970] * 1000.0);
    sqlite3_stmt* st = nullptr;
    BOOL ok = NO;
    if (sqlite3_prepare_v2(_db, "UPDATE variants SET name=?1, updated_at=?2 WHERE id=?3;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, trimmed.UTF8String, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 2, now);
        sqlite3_bind_text(st, 3, variantId.UTF8String, -1, SQLITE_TRANSIENT);
        ok = (sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(_db) == 1);
        sqlite3_finalize(st);
    }
    return ok;
}

- (BOOL)deleteVariantId:(NSString*)variantId {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || !variantId.length) return NO;
    sqlite3_stmt* st = nullptr;
    BOOL ok = NO;
    if (sqlite3_prepare_v2(_db, "DELETE FROM variants WHERE id=?1;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, variantId.UTF8String, -1, SQLITE_TRANSIENT);
        ok = (sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(_db) == 1);
        sqlite3_finalize(st);
    }
    return ok;
}

- (NSData*)gradedThumbnailOnlyForPhotoId:(NSString*)photoId {
    if (!photoId.length) return nil;
    NSString* gradedPath = [_thumbDir stringByAppendingPathComponent:[NSString stringWithFormat:@"%@_graded.jpg", photoId]];
    if (![NSFileManager.defaultManager fileExistsAtPath:gradedPath]) return nil;
    NSData* d = [NSData dataWithContentsOfFile:gradedPath];
    return d.length > 0 ? d : nil;
}

- (NSInteger)backfillMissingExifBatch:(NSInteger)limit {
    if (limit <= 0) limit = 64;
    NSMutableArray<NSArray<NSString*>*>* todo = [NSMutableArray array];
    {
        std::lock_guard<std::mutex> lk(_mu);
        if (!_db) return -1;
        const char* sql =
            "SELECT id, path FROM photos "
            "WHERE lens='' AND focal_mm=0 AND aperture=0 AND iso=0 AND shutter='' "
            "ORDER BY imported_at DESC;";
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(_db, sql, -1, &st, nullptr) == SQLITE_OK) {
            while (sqlite3_step(st) == SQLITE_ROW && (NSInteger)todo.count < limit) {
                NSString* pid = cf_col_text(st, 0);
                NSString* path = cf_col_text(st, 1);
                if (!pid.length || [_exifBackfillVisited containsObject:pid]) continue;
                [_exifBackfillVisited addObject:pid];
                if (path.length) [todo addObject:@[pid, path]];
            }
            sqlite3_finalize(st);
        }
    }
    if (!todo.count) return -1;

    NSFileManager* fm = NSFileManager.defaultManager;
    NSMutableArray<NSDictionary*>* updates = [NSMutableArray array];
    for (NSArray<NSString*>* item in todo) @autoreleasepool {
        NSString* pid = item[0];
        NSString* path = item[1];
        if (![fm fileExistsAtPath:path]) continue;
        int w = 0, h = 0, iso = 0;
        double focal = 0.0, aperture = 0.0;
        NSString *date = @"", *cam = @"", *lens = @"", *shutter = @"";
        [self extractHeaderMetaForPath:path width:&w height:&h capturedAt:&date camera:&cam
                                  lens:&lens focalMm:&focal aperture:&aperture iso:&iso shutter:&shutter];
        if (lens.length || focal > 0.0 || aperture > 0.0 || iso > 0 || shutter.length || cam.length) {
            [updates addObject:@{
                @"id": pid, @"camera": cam ?: @"", @"lens": lens ?: @"",
                @"focal": @(focal), @"aperture": @(aperture), @"iso": @(iso), @"shutter": shutter ?: @""
            }];
        }
    }
    if (!updates.count) return 0;

    NSInteger updated = 0;
    {
        std::lock_guard<std::mutex> lk(_mu);
        if (!_db) return -1;
        sqlite3_exec(_db, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr);
        sqlite3_stmt* ust = nullptr;
        const char* usql =
            "UPDATE photos SET lens=?1, focal_mm=?2, aperture=?3, iso=?4, shutter=?5, "
            "camera=CASE WHEN camera='' THEN ?6 ELSE camera END WHERE id=?7;";
        if (sqlite3_prepare_v2(_db, usql, -1, &ust, nullptr) == SQLITE_OK) {
            for (NSDictionary* u in updates) {
                sqlite3_reset(ust);
                sqlite3_clear_bindings(ust);
                sqlite3_bind_text(ust, 1, [u[@"lens"] UTF8String], -1, SQLITE_TRANSIENT);
                sqlite3_bind_double(ust, 2, [u[@"focal"] doubleValue]);
                sqlite3_bind_double(ust, 3, [u[@"aperture"] doubleValue]);
                sqlite3_bind_int(ust, 4, [u[@"iso"] intValue]);
                sqlite3_bind_text(ust, 5, [u[@"shutter"] UTF8String], -1, SQLITE_TRANSIENT);
                sqlite3_bind_text(ust, 6, [u[@"camera"] UTF8String], -1, SQLITE_TRANSIENT);
                sqlite3_bind_text(ust, 7, [u[@"id"] UTF8String], -1, SQLITE_TRANSIENT);
                if (sqlite3_step(ust) == SQLITE_DONE && sqlite3_changes(_db) > 0) updated++;
            }
            sqlite3_finalize(ust);
        }
        sqlite3_exec(_db, "COMMIT;", nullptr, nullptr, nullptr);
    }
    return updated;
}

- (void)saveGradedThumbnailFromJPEG:(NSData*)frameJpeg forPhotoId:(NSString*)photoId {
    if (frameJpeg.length == 0 || photoId.length == 0) return;
    CGImageSourceRef src = CGImageSourceCreateWithData((__bridge CFDataRef)frameJpeg, nullptr);
    if (!src) return;
    NSDictionary* opts = @{
        (__bridge NSString*)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
        (__bridge NSString*)kCGImageSourceThumbnailMaxPixelSize: @360,
    };
    CGImageRef thumb = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)opts);
    CFRelease(src);
    if (!thumb) return;

    NSMutableData* mut = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)mut,
                                                                 (__bridge CFStringRef)UTTypeJPEG.identifier,
                                                                 1, nullptr);
    if (dst) {
        NSDictionary* jopts = @{(__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(0.82)};
        CGImageDestinationAddImage(dst, thumb, (__bridge CFDictionaryRef)jopts);
        if (CGImageDestinationFinalize(dst) && mut.length > 0) {
            NSString* gradedPath = [_thumbDir stringByAppendingPathComponent:[NSString stringWithFormat:@"%@_graded.jpg", photoId]];
            [mut writeToFile:gradedPath atomically:YES];
        }
        CFRelease(dst);
    }
    CGImageRelease(thumb);
}

@end
