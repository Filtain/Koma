#pragma once
#import <Foundation/Foundation.h>
#import <sqlite3.h>
#include <mutex>
#include <set>
#include <string>

// Strictly Read-Only External Catalog Reader for Lightroom Classic (.lrcat)
// and Capture One (.cocatalog / .cocatalogdb / .cosessiondb).
// NEVER writes to or checkpoints the source database: always copies to an isolated
// temp snapshot and opens with SQLITE_OPEN_READONLY + PRAGMA query_only=ON.
namespace KomaExternalCatalog {

static inline NSString* col_str(sqlite3_stmt* st, int col) {
    const unsigned char* s = sqlite3_column_text(st, col);
    return s ? [NSString stringWithUTF8String:reinterpret_cast<const char*>(s)] : @"";
}

static inline bool has_table(sqlite3* db, const char* name) {
    sqlite3_stmt* st = nullptr;
    bool found = false;
    if (sqlite3_prepare_v2(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?1 LIMIT 1;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, name, -1, SQLITE_TRANSIENT);
        found = (sqlite3_step(st) == SQLITE_ROW);
        sqlite3_finalize(st);
    }
    return found;
}

static inline std::set<std::string> table_columns(sqlite3* db, const char* tableName) {
    std::set<std::string> cols;
    std::string sql = std::string("PRAGMA table_info('") + tableName + "');";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const unsigned char* c = sqlite3_column_text(st, 1);
            if (c) cols.insert(reinterpret_cast<const char*>(c));
        }
        sqlite3_finalize(st);
    }
    return cols;
}

static inline int map_lr_color_label(NSString* label) {
    if (!label.length) return 0;
    NSString* l = label.lowercaseString;
    if ([l containsString:@"red"] || [l containsString:@"红"]) return 1;
    if ([l containsString:@"orange"] || [l containsString:@"橙"]) return 2;
    if ([l containsString:@"yellow"] || [l containsString:@"黄"]) return 3;
    if ([l containsString:@"green"] || [l containsString:@"绿"]) return 4;
    if ([l containsString:@"cyan"] || [l containsString:@"青"]) return 5;
    if ([l containsString:@"blue"] || [l containsString:@"蓝"]) return 6;
    if ([l containsString:@"purple"] || [l containsString:@"紫"]) return 7;
    return 0;
}

static inline int map_c1_color_tag(int c1Tag) {
    // Capture One ZCOLORTAGINDEX: 1=Red, 2=Orange, 3=Yellow, 4=Green, 5=Blue, 6=Pink, 7=Purple
    switch (c1Tag) {
        case 1: return 1;
        case 2: return 2;
        case 3: return 3;
        case 4: return 4;
        case 5: return 6;
        case 6: return 7;
        case 7: return 7;
        default: return 0;
    }
}

static inline NSString* resolve_db_file(NSString* inputPath, NSString* __autoreleasing* outCatalogName) {
    NSFileManager* fm = NSFileManager.defaultManager;
    BOOL isDir = NO;
    if (![fm fileExistsAtPath:inputPath isDirectory:&isDir]) return nil;
    if (!isDir) {
        if (outCatalogName) *outCatalogName = inputPath.lastPathComponent.stringByDeletingPathExtension;
        return inputPath;
    }
    // Capture One .cocatalog bundle directory contains <Name>.cocatalogdb
    if (outCatalogName) *outCatalogName = inputPath.lastPathComponent.stringByDeletingPathExtension;
    NSArray<NSString*>* items = [fm contentsOfDirectoryAtPath:inputPath error:nil];
    for (NSString* name in items) {
        NSString* ext = name.pathExtension.lowercaseString;
        if ([ext isEqualToString:@"cocatalogdb"] || [ext isEqualToString:@"cosessiondb"] || [ext isEqualToString:@"lrcat"]) {
            return [inputPath stringByAppendingPathComponent:name];
        }
    }
    return nil;
}

static inline NSString* normalize_posix_path(NSString* p) {
    if (!p.length) return @"";
    NSString* s = [p stringByReplacingOccurrencesOfString:@"\\" withString:@"/"];
    // Strip Windows drive letter prefix like "C:/" or "D:/"
    if (s.length >= 2 && [s characterAtIndex:1] == ':') {
        s = [s substringFromIndex:2];
    }
    return s;
}

// Smart read-only fallback path locator for migrated/cross-volume/managed catalogs.
// Never modifies source database or filesystem; returns readable path or original standardized path.
static inline NSString* resolve_migrated_path(
    NSString* primaryPath,
    NSString* rootDir,
    NSString* relDir,
    NSString* filename,
    NSString* catalogBaseDir,
    bool* outRelocated
) {
    if (outRelocated) *outRelocated = false;
    NSFileManager* fm = NSFileManager.defaultManager;
    NSString* stdPrimary = primaryPath.length ? primaryPath.stringByStandardizingPath : @"";
    if (stdPrimary.length && [fm isReadableFileAtPath:stdPrimary]) return stdPrimary;

    NSString* normRoot = normalize_posix_path(rootDir);
    NSString* normRel  = normalize_posix_path(relDir);
    while ([normRel hasPrefix:@"/"]) normRel = [normRel substringFromIndex:1];
    NSString* rootLeaf = normRoot.lastPathComponent;
    if ([rootLeaf isEqualToString:@"/"] || [rootLeaf isEqualToString:@"."]) rootLeaf = @"";

    auto tryCandidate = [&](NSString* cand) -> NSString* {
        if (!cand.length) return nil;
        NSString* s = cand.stringByStandardizingPath;
        if ([fm isReadableFileAtPath:s]) {
            if (outRelocated) *outRelocated = true;
            return s;
        }
        return nil;
    };

    // 1. Catalog-relative & Capture One managed Originals/ fallbacks
    if (catalogBaseDir.length && filename.length) {
        if (normRel.length) {
            if (NSString* hit = tryCandidate([[catalogBaseDir stringByAppendingPathComponent:normRel] stringByAppendingPathComponent:filename])) return hit;
            if (NSString* hit = tryCandidate([[[catalogBaseDir stringByAppendingPathComponent:@"Originals"] stringByAppendingPathComponent:normRel] stringByAppendingPathComponent:filename])) return hit;
        }
        if (NSString* hit = tryCandidate([[catalogBaseDir stringByAppendingPathComponent:@"Originals"] stringByAppendingPathComponent:filename])) return hit;
        if (rootLeaf.length) {
            NSString* sub = [catalogBaseDir stringByAppendingPathComponent:rootLeaf];
            if (normRel.length) sub = [sub stringByAppendingPathComponent:normRel];
            if (NSString* hit = tryCandidate([sub stringByAppendingPathComponent:filename])) return hit;
        }
        // Also check parent of catalog folder (common when .lrcat sits inside a sibling folder of photos)
        NSString* parentDir = catalogBaseDir.stringByDeletingLastPathComponent;
        if (parentDir.length && rootLeaf.length) {
            NSString* sub = [parentDir stringByAppendingPathComponent:rootLeaf];
            if (normRel.length) sub = [sub stringByAppendingPathComponent:normRel];
            if (NSString* hit = tryCandidate([sub stringByAppendingPathComponent:filename])) return hit;
        }
    }

    // 2. Mounted external /Volumes/<Drive> tail match (e.g. drive renamed from /Volumes/OldSSD/... -> /Volumes/T7 Shield/...)
    if (filename.length && (rootLeaf.length || normRel.length)) {
        NSArray<NSString*>* vols = nil;
        {
            static std::mutex volMu;
            static NSArray<NSString*>* cachedVols = nil;
            static NSTimeInterval cachedVolTs = 0.0;
            std::lock_guard<std::mutex> lk(volMu);
            const NSTimeInterval now = NSDate.date.timeIntervalSinceReferenceDate;
            if (!cachedVols || (now - cachedVolTs) > 5.0) {
                cachedVols = [[fm contentsOfDirectoryAtPath:@"/Volumes" error:nil] copy] ?: @[];
                cachedVolTs = now;
            }
            vols = cachedVols;
        }
        // Extract tail after /Volumes/<OldVol>/ if primaryPath pointed to another volume
        NSString* volTail = nil;
        if ([normRoot hasPrefix:@"/Volumes/"]) {
            NSArray<NSString*>* parts = [normRoot componentsSeparatedByString:@"/"];
            if (parts.count > 3) {
                volTail = [[parts subarrayWithRange:NSMakeRange(3, parts.count - 3)] componentsJoinedByString:@"/"];
            }
        }
        for (NSString* vol in vols) {
            if ([vol hasPrefix:@"."]) continue;
            NSString* vbase = [@"/Volumes" stringByAppendingPathComponent:vol];
            if (volTail.length) {
                NSString* p = [vbase stringByAppendingPathComponent:volTail];
                if (normRel.length) p = [p stringByAppendingPathComponent:normRel];
                if (NSString* hit = tryCandidate([p stringByAppendingPathComponent:filename])) return hit;
            }
            if (rootLeaf.length) {
                NSString* p = [vbase stringByAppendingPathComponent:rootLeaf];
                if (normRel.length) p = [p stringByAppendingPathComponent:normRel];
                if (NSString* hit = tryCandidate([p stringByAppendingPathComponent:filename])) return hit;
            }
        }
    }

    return stdPrimary;
}

// Parse Lightroom Classic (.lrcat) strictly read-only
static NSDictionary* parse_lightroom(sqlite3* db, NSString* catalogName, NSSet<NSString*>* supportedExts, NSString* catalogBaseDir = nil) {
    NSFileManager* fm = NSFileManager.defaultManager;
    NSMutableArray<NSDictionary*>* entries = [NSMutableArray array];
    NSMutableDictionary<NSNumber*, NSString*>* imageIdToPath = [NSMutableDictionary dictionary];
    NSMutableSet<NSString*>* seenPaths = [NSMutableSet set];
    NSUInteger online = 0, offline = 0, relocated = 0;

    const char* sql =
        "SELECT i.id_local, rf.absolutePath, f.pathFromRoot, fl.baseName, fl.extension, "
        "       COALESCE(i.rating, 0), COALESCE(i.colorLabels, ''), COALESCE(i.pick, 0) "
        "FROM Adobe_images i "
        "JOIN AgLibraryFile fl ON i.rootFile = fl.id_local "
        "JOIN AgLibraryFolder f ON fl.folder = f.id_local "
        "JOIN AgLibraryRootFolder rf ON f.rootFolder = rf.id_local;";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK) {
        return @{@"ok": @NO, @"error": @"无法读取 Lightroom 目录照片表（版本结构不兼容）"};
    }
    while (sqlite3_step(st) == SQLITE_ROW) @autoreleasepool {
        int64_t imgId = sqlite3_column_int64(st, 0);
        NSString* absRoot = col_str(st, 1);
        NSString* relDir  = col_str(st, 2);
        NSString* base    = col_str(st, 3);
        NSString* ext     = col_str(st, 4);
        int rating = std::clamp(sqlite3_column_int(st, 5), 0, 5);
        int colorTag = map_lr_color_label(col_str(st, 6));
        BOOL favorite = (sqlite3_column_double(st, 7) >= 0.5);

        if (!absRoot.length || !base.length || !ext.length) continue;
        if (![supportedExts containsObject:ext.lowercaseString]) continue;

        NSString* filename = [NSString stringWithFormat:@"%@.%@", base, ext];
        NSString* normAbs = normalize_posix_path(absRoot);
        NSString* normRel = normalize_posix_path(relDir);
        NSString* full = normAbs;
        if (normRel.length) full = [full stringByAppendingPathComponent:normRel];
        full = [[full stringByAppendingPathComponent:filename] stringByStandardizingPath];
        bool wasRelocated = false;
        full = resolve_migrated_path(full, absRoot, relDir, filename, catalogBaseDir, &wasRelocated);
        imageIdToPath[@(imgId)] = full;

        if ([seenPaths containsObject:full]) continue;
        [seenPaths addObject:full];
        BOOL exists = [fm isReadableFileAtPath:full];
        if (exists) {
            online++;
            if (wasRelocated) relocated++;
            [entries addObject:@{
                @"path": full,
                @"rating": @(rating),
                @"colorTag": @(colorTag),
                @"favorite": @(favorite),
            }];
        } else {
            offline++;
        }
    }
    sqlite3_finalize(st);

    // Collections -> Koma Albums
    NSMutableArray<NSDictionary*>* collections = [NSMutableArray array];
    if (has_table(db, "AgLibraryCollection") && has_table(db, "AgLibraryCollectionImage")) {
        NSMutableDictionary<NSString*, NSMutableArray<NSString*>*>* byName = [NSMutableDictionary dictionary];
        const char* csql =
            "SELECT c.name, ci.image "
            "FROM AgLibraryCollection c "
            "JOIN AgLibraryCollectionImage ci ON c.id_local = ci.collection "
            "WHERE c.name IS NOT NULL AND length(c.name) > 0;";
        sqlite3_stmt* cst = nullptr;
        if (sqlite3_prepare_v2(db, csql, -1, &cst, nullptr) == SQLITE_OK) {
            while (sqlite3_step(cst) == SQLITE_ROW) {
                NSString* cname = col_str(cst, 0);
                int64_t imgId = sqlite3_column_int64(cst, 1);
                NSString* path = imageIdToPath[@(imgId)];
                if (!path.length || ![fm isReadableFileAtPath:path]) continue;
                NSMutableArray* arr = byName[cname];
                if (!arr) { arr = [NSMutableArray array]; byName[cname] = arr; }
                if (![arr containsObject:path]) [arr addObject:path];
            }
            sqlite3_finalize(cst);
        }
        for (NSString* name in [byName.allKeys sortedArrayUsingSelector:@selector(localizedStandardCompare:)]) {
            [collections addObject:@{@"name": name, @"paths": byName[name]}];
        }
    }

    return @{
        @"ok": @YES,
        @"kind": @"Lightroom Classic",
        @"name": catalogName ?: @"Lightroom",
        @"entries": entries,
        @"collections": collections,
        @"onlineCount": @(online),
        @"relocatedCount": @(relocated),
        @"offlineCount": @(offline),
    };
}

// Parse Capture One (.cocatalogdb / .cosessiondb) strictly read-only with schema introspection
static NSDictionary* parse_capture_one(sqlite3* db, NSString* catalogName, NSSet<NSString*>* supportedExts, NSString* catalogBaseDir) {
    NSFileManager* fm = NSFileManager.defaultManager;
    auto imgCols = table_columns(db, "ZIMAGE");
    auto pathCols = table_columns(db, "ZPATHLOCATION");
    if (imgCols.empty() || pathCols.empty()) {
        return @{@"ok": @NO, @"error": @"无法识别 Capture One 目录表结构"};
    }

    std::string fkCol = imgCols.count("ZIMAGELOCATION") ? "ZIMAGELOCATION"
                      : (imgCols.count("ZPATHLOCATION") ? "ZPATHLOCATION" : "");
    std::string fnCol = imgCols.count("ZIMAGEFILENAME") ? "ZIMAGEFILENAME"
                      : (imgCols.count("ZDISPLAYNAME") ? "ZDISPLAYNAME" : "");
    std::string rootCol = pathCols.count("ZMACROOT") ? "ZMACROOT"
                        : (pathCols.count("ZROOT") ? "ZROOT" : "");
    std::string relCol = pathCols.count("ZRELATIVEPATH") ? "ZRELATIVEPATH" : "";
    if (fkCol.empty() || fnCol.empty()) {
        return @{@"ok": @NO, @"error": @"Capture One 目录缺少路径字段"};
    }

    // Optional ratings & color tags from ZVARIANT
    NSMutableDictionary<NSNumber*, NSDictionary*>* variantMeta = [NSMutableDictionary dictionary];
    if (has_table(db, "ZVARIANT")) {
        auto vCols = table_columns(db, "ZVARIANT");
        if (vCols.count("ZIMAGE") && vCols.count("ZRATING")) {
            std::string ctExpr = vCols.count("ZCOLORTAGINDEX") ? "COALESCE(ZCOLORTAGINDEX, 0)" : "0";
            std::string vsql = "SELECT ZIMAGE, MAX(COALESCE(ZRATING, 0)), MAX(" + ctExpr + ") FROM ZVARIANT GROUP BY ZIMAGE;";
            sqlite3_stmt* vst = nullptr;
            if (sqlite3_prepare_v2(db, vsql.c_str(), -1, &vst, nullptr) == SQLITE_OK) {
                while (sqlite3_step(vst) == SQLITE_ROW) {
                    int64_t iid = sqlite3_column_int64(vst, 0);
                    int r = std::clamp(sqlite3_column_int(vst, 1), 0, 5);
                    int ct = map_c1_color_tag(sqlite3_column_int(vst, 2));
                    variantMeta[@(iid)] = @{@"rating": @(r), @"colorTag": @(ct)};
                }
                sqlite3_finalize(vst);
            }
        }
    }

    std::string sql = "SELECT i.Z_PK, i." + fnCol + ", " +
        (rootCol.empty() ? "''" : ("COALESCE(p." + rootCol + ", '')")) + ", " +
        (relCol.empty()  ? "''" : ("COALESCE(p." + relCol  + ", '')")) +
        " FROM ZIMAGE i LEFT JOIN ZPATHLOCATION p ON i." + fkCol + " = p.Z_PK;";

    NSMutableArray<NSDictionary*>* entries = [NSMutableArray array];
    NSMutableDictionary<NSNumber*, NSString*>* imgIdToPath = [NSMutableDictionary dictionary];
    NSMutableSet<NSString*>* seenPaths = [NSMutableSet set];
    NSUInteger online = 0, offline = 0, relocated = 0;

    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) {
        return @{@"ok": @NO, @"error": @"读取 Capture One ZIMAGE 表失败"};
    }
    while (sqlite3_step(st) == SQLITE_ROW) @autoreleasepool {
        int64_t iid = sqlite3_column_int64(st, 0);
        NSString* fname = col_str(st, 1);
        NSString* macRoot = col_str(st, 2);
        NSString* relPath = col_str(st, 3);
        if (!fname.length) continue;
        NSString* ext = fname.pathExtension.lowercaseString;
        if (![supportedExts containsObject:ext]) continue;

        NSString* full = nil;
        if ([relPath hasPrefix:@"/"]) {
            full = [relPath stringByAppendingPathComponent:fname];
        } else if (macRoot.length) {
            NSString* base = [macRoot hasPrefix:@"/"] ? macRoot : [@"/" stringByAppendingString:macRoot];
            if (relPath.length) base = [base stringByAppendingPathComponent:relPath];
            full = [base stringByAppendingPathComponent:fname];
        } else if (catalogBaseDir.length) {
            NSString* originals = [catalogBaseDir stringByAppendingPathComponent:@"Originals"];
            if (relPath.length) originals = [originals stringByAppendingPathComponent:relPath];
            full = [originals stringByAppendingPathComponent:fname];
        }
        if (!full.length) continue;
        bool wasRelocated = false;
        full = resolve_migrated_path(full, macRoot, relPath, fname, catalogBaseDir, &wasRelocated);
        imgIdToPath[@(iid)] = full;

        if ([seenPaths containsObject:full]) continue;
        [seenPaths addObject:full];
        BOOL exists = [fm isReadableFileAtPath:full];
        if (exists) {
            online++;
            if (wasRelocated) relocated++;
            NSDictionary* vm = variantMeta[@(iid)];
            [entries addObject:@{
                @"path": full,
                @"rating": vm[@"rating"] ?: @0,
                @"colorTag": vm[@"colorTag"] ?: @0,
                @"favorite": @([vm[@"rating"] intValue] >= 4),
            }];
        } else {
            offline++;
        }
    }
    sqlite3_finalize(st);

    // Optional Capture One albums / collections
    NSMutableArray<NSDictionary*>* collections = [NSMutableArray array];
    if (has_table(db, "ZCOLLECTION") && has_table(db, "ZCOLLECTIONIMAGE")) {
        auto cCols = table_columns(db, "ZCOLLECTION");
        auto ciCols = table_columns(db, "ZCOLLECTIONIMAGE");
        if (cCols.count("ZNAME") && ciCols.count("ZCOLLECTION") && ciCols.count("ZIMAGE")) {
            NSMutableDictionary<NSString*, NSMutableArray<NSString*>*>* byName = [NSMutableDictionary dictionary];
            const char* csql =
                "SELECT c.ZNAME, ci.ZIMAGE FROM ZCOLLECTION c "
                "JOIN ZCOLLECTIONIMAGE ci ON c.Z_PK = ci.ZCOLLECTION "
                "WHERE c.ZNAME IS NOT NULL AND length(c.ZNAME) > 0;";
            sqlite3_stmt* cst = nullptr;
            if (sqlite3_prepare_v2(db, csql, -1, &cst, nullptr) == SQLITE_OK) {
                while (sqlite3_step(cst) == SQLITE_ROW) {
                    NSString* cname = col_str(cst, 0);
                    int64_t iid = sqlite3_column_int64(cst, 1);
                    NSString* path = imgIdToPath[@(iid)];
                    if (!path.length || ![fm isReadableFileAtPath:path]) continue;
                    NSMutableArray* arr = byName[cname];
                    if (!arr) { arr = [NSMutableArray array]; byName[cname] = arr; }
                    if (![arr containsObject:path]) [arr addObject:path];
                }
                sqlite3_finalize(cst);
            }
            for (NSString* name in [byName.allKeys sortedArrayUsingSelector:@selector(localizedStandardCompare:)]) {
                [collections addObject:@{@"name": name, @"paths": byName[name]}];
            }
        }
    }

    return @{
        @"ok": @YES,
        @"kind": @"Capture One",
        @"name": catalogName ?: @"Capture One",
        @"entries": entries,
        @"collections": collections,
        @"onlineCount": @(online),
        @"relocatedCount": @(relocated),
        @"offlineCount": @(offline),
    };
}

// Inspect a Lightroom Classic (.lrcat) or Capture One (.cocatalog/.cocatalogdb/.cosessiondb)
// using a private read-only snapshot so the original catalog is NEVER touched or locked.
static NSDictionary* inspect_readonly(NSString* inputPath, NSSet<NSString*>* supportedExts) {
    if (!inputPath.length) return @{@"ok": @NO, @"error": @"未指定外部图库路径"};
    NSString* catalogName = nil;
    NSString* dbPath = resolve_db_file(inputPath, &catalogName);
    if (!dbPath.length) {
        return @{@"ok": @NO, @"error": @"未找到有效的 .lrcat、.cocatalogdb 或 .cosessiondb 文件"};
    }

    NSFileManager* fm = NSFileManager.defaultManager;
    NSString* stageDir = [NSTemporaryDirectory() stringByAppendingPathComponent:
        [@"koma-extcat-" stringByAppendingString:NSUUID.UUID.UUIDString]];
    if (![fm createDirectoryAtPath:stageDir withIntermediateDirectories:YES
                        attributes:@{NSFilePosixPermissions: @0700} error:nil]) {
        return @{@"ok": @NO, @"error": @"无法创建只读临时快照目录"};
    }

    NSString* copyPath = [stageDir stringByAppendingPathComponent:@"catalog.sqlite"];
    NSDictionary* result = nil;
    @try {
        if (![fm copyItemAtPath:dbPath toPath:copyPath error:nil]) {
            return @{@"ok": @NO, @"error": @"无法复制外部目录快照，请检查文件读取权限"};
        }
        // Ensure private snapshot copy is writable even if source .lrcat/.cocatalogdb is 0444 or on a read-only archive volume
        [fm setAttributes:@{NSFilePosixPermissions: @0600} ofItemAtPath:copyPath error:nil];
        // Copy WAL if present so uncommitted metadata in LR/C1 is also visible without touching source
        NSString* walSrc = [dbPath stringByAppendingString:@"-wal"];
        if ([fm fileExistsAtPath:walSrc]) {
            NSString* walCopy = [copyPath stringByAppendingString:@"-wal"];
            if ([fm copyItemAtPath:walSrc toPath:walCopy error:nil]) {
                [fm setAttributes:@{NSFilePosixPermissions: @0600} ofItemAtPath:walCopy error:nil];
            }
        }

        // Open private temporary copy with READWRITE + query_only=ON so SQLite can build the
        // temporary -shm WAL index when inspecting WAL-mode LR/C1 catalogs without touching the original.
        sqlite3* db = nullptr;
        if (sqlite3_open_v2(copyPath.fileSystemRepresentation, &db, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK) {
            if (db) sqlite3_close(db);
            return @{@"ok": @NO, @"error": @"该文件不是有效的 SQLite 目录数据库"};
        }
        sqlite3_exec(db, "PRAGMA trusted_schema=OFF; PRAGMA query_only=ON;", nullptr, nullptr, nullptr);

        NSString* baseDir = dbPath.stringByDeletingLastPathComponent;
        if (has_table(db, "Adobe_images") && has_table(db, "AgLibraryFile") && has_table(db, "AgLibraryRootFolder")) {
            result = parse_lightroom(db, catalogName, supportedExts, baseDir);
        } else if (has_table(db, "ZIMAGE") && has_table(db, "ZPATHLOCATION")) {
            result = parse_capture_one(db, catalogName, supportedExts, baseDir);
        } else {
            result = @{@"ok": @NO, @"error": @"未能识别为 Lightroom Classic (.lrcat) 或 Capture One (.cocatalogdb) 目录"};
        }
        sqlite3_close(db);
    } @finally {
        [fm removeItemAtPath:stageDir error:nil];
    }
    return result ?: @{@"ok": @NO, @"error": @"解析外部目录失败"};
}

} // namespace KomaExternalCatalog
