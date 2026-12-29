#pragma once
#import <Foundation/Foundation.h>
#import <sqlite3.h>
#include "chromafilm_metal.h"
#include <math.h>
#include "KomaMasks.hpp"
#include "KomaPhoto.hpp"
#include "koma_catalog_store.hpp"
#include "koma_snapshot.hpp"

// Linear RGB values measured on an 18% card. Empty means automatic metering.
static bool valid_raw_gray(id sample) {
    if (!sample) return true;
    if (![sample isKindOfClass:NSArray.class]) return false;
    if (![sample count]) return true;
    if ([sample count] != 3) return false;
    std::vector<double> values;
    for (id v in sample) {
        if (![v isKindOfClass:NSNumber.class] || CFGetTypeID((__bridge CFTypeRef)v)==CFBooleanGetTypeID())
            return false;
        values.push_back([v doubleValue]);
    }
    return koma::edit::validCard(values);
}

// Reject malformed persisted types before any native renderer reads them.
static bool valid_catalog_edit(id obj,bool preset=false) {
    if (![obj isKindOfClass:NSDictionary.class]) return false;
    NSDictionary* edit=obj;
    for (NSString* key in @[@"renderVersion",@"userExposureEv",@"pushStops",@"formatMm",@"enableGrain",
        @"grainAmount",@"halationAmount",
        @"outputMode",@"printExposureEv",@"userWarmth",@"jpegDisabled",@"filmDisabled",@"withMat",@"filmBorder",
        @"dateBack",@"dateStyle",@"frameNumber",@"rawTemp",@"rawTint",@"rawHighlightMode"]) {
        id value=edit[key];
        if (!value || [value isKindOfClass:NSNumber.class]) continue;
        // v1 could serialize the output tab as a string.
        if (![value isKindOfClass:NSString.class]) return false;
        NSScanner* scanner=[NSScanner scannerWithString:value];
        float number=0;
        if (![scanner scanFloat:&number] || !scanner.isAtEnd || !isfinite(number)) return false;
    }
    if ([edit[@"renderVersion"] intValue]>CF_RENDER_VERSION || !valid_raw_gray(edit[@"rawGray"])) return false;
    for (NSString* key in @[@"filmCode",@"filmMood",@"recipeId"])
        if (edit[key] && ![edit[key] isKindOfClass:NSString.class]) return false;
    if ([edit[@"recipeId"] containsString:@"/"]) return false;
    if (!KomaPhoto::valid(edit[@"corrections"])) return false;
    NSDictionary* mount=edit[@"mount"];
    if (mount && (![mount isKindOfClass:NSDictionary.class] ||
        (mount[@"fields"] && ![mount[@"fields"] isKindOfClass:NSArray.class]) ||
        (mount[@"values"] && ![mount[@"values"] isKindOfClass:NSDictionary.class]))) return false;
    NSDictionary* grade=edit[@"grading"];
    if (grade && ![grade isKindOfClass:NSDictionary.class]) return false;
    if (!valid_masks(grade[@"masks"],preset)) return false;
    if (grade[@"muted"] && ![grade[@"muted"] isKindOfClass:NSArray.class]) return false;
    for (id item in grade[@"muted"]) if (![item isKindOfClass:NSString.class]) return false;
    for (NSString* key in @[@"wheelGlobal",@"curveLight",@"wheelShadows",@"wheelMidtones",@"wheelHighlights",@"hslHue",@"hslSat",@"hslLum",
        @"curveLuma",@"curveR",@"curveG",@"curveB"]) {
        if (!grade[key]) continue;
        if (![grade[key] isKindOfClass:NSArray.class]) return false;
        for (id item in grade[key]) {
            if (![key hasPrefix:@"curve"]) {
                if (![item isKindOfClass:NSNumber.class]) return false;
            } else if (![item isKindOfClass:NSArray.class] || [item count]!=2 ||
                ![item[0] isKindOfClass:NSNumber.class] || ![item[1] isKindOfClass:NSNumber.class]) return false;
        }
    }
    return true;
}

// Only inspect a private, closed copy. A checkpoint can modify the file.
static NSDictionary* inspect_catalog_copy(NSString* dest, bool checkFiles) {
    NSFileManager* fm=NSFileManager.defaultManager;
    NSString* walPath=[dest stringByAppendingString:@"-wal"];
    uint64_t walBytes=[fm attributesOfItemAtPath:walPath error:nil].fileSize;
    sqlite3* db=nullptr;
    if (sqlite3_open_v2(dest.fileSystemRepresentation,&db,SQLITE_OPEN_READWRITE,nullptr)!=SQLITE_OK) {
        sqlite3_close(db); return nil;
    }
    auto scalar = [&](const char* sql) -> int64_t {
        sqlite3_stmt* st=nullptr;
        int64_t n=-1;
        if (sqlite3_prepare_v2(db,sql,-1,&st,nullptr)==SQLITE_OK && sqlite3_step(st)==SQLITE_ROW)
            n=sqlite3_column_int64(st,0);
        sqlite3_finalize(st);
        return n;
    };
    sqlite3_exec(db,"PRAGMA trusted_schema=OFF; PRAGMA query_only=ON;",nullptr,nullptr,nullptr);
    bool ok=koma::catalog::Store::schemaReadable(db) && scalar("SELECT count(*) FROM pragma_integrity_check WHERE integrity_check!='ok'")==0 &&
        scalar("SELECT count(*) FROM pragma_foreign_key_check")==0 &&
        scalar("SELECT count(*) FROM sqlite_master WHERE type IN ('trigger','view') OR (type='table' AND name NOT IN ('photos','albums','album_photos','variants','koma_meta','edit_history'))")==0 &&
        (scalar("SELECT count(*) FROM pragma_table_info('photos')")>=17 && scalar("SELECT count(*) FROM pragma_table_info('photos')")<=22) &&
        scalar("SELECT count(*) FROM albums WHERE id IS NULL OR length(id)!=16 OR id GLOB '*[^a-f0-9]*' OR name IS NULL OR created_at IS NULL")==0 &&
        scalar("SELECT count(*) FROM album_photos WHERE added_at IS NULL OR album_id NOT IN (SELECT id FROM albums) OR photo_id NOT IN (SELECT id FROM photos)")==0 &&
        scalar("SELECT count(*) FROM photos WHERE id IS NULL OR length(id)!=16 OR id GLOB '*[^a-f0-9]*' OR path IS NULL OR (path NOT LIKE '/%' AND path NOT GLOB '[a-zA-Z]:[\\/]*') OR rating NOT BETWEEN 0 AND 5")==0;
    if (ok && scalar("SELECT count(*) FROM sqlite_master WHERE type='table' AND name='variants'")==1) {
        ok=scalar("SELECT count(*) FROM pragma_table_info('variants')")==6 &&
            scalar("SELECT count(*) FROM variants WHERE id IS NULL OR length(id)!=16 OR id GLOB '*[^a-f0-9]*' OR photo_id IS NULL OR photo_id NOT IN (SELECT id FROM photos) OR name IS NULL OR created_at IS NULL OR updated_at IS NULL")==0;
        sqlite3_stmt* vst=nullptr;
        if (ok && sqlite3_prepare_v2(db,"SELECT edit_json FROM variants",-1,&vst,nullptr)==SQLITE_OK) {
            while (ok) @autoreleasepool {
                int rc=sqlite3_step(vst);
                if (rc==SQLITE_DONE) break;
                if (rc!=SQLITE_ROW) { ok=false; break; }
                if (sqlite3_column_bytes(vst,0)) {
                    NSData* data=[NSData dataWithBytes:sqlite3_column_blob(vst,0) length:sqlite3_column_bytes(vst,0)];
                    id edit=[NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
                    if (!valid_catalog_edit(edit)) { ok=false; break; }
                }
            }
            sqlite3_finalize(vst);
        } else if (ok) {
            ok=false;
        }
    }
    int64_t albums=scalar("SELECT count(*) FROM albums");
    sqlite3_stmt* st=nullptr;
    const char* sql="SELECT path,edited,edit_json,folder,filename,ext,is_raw,width,height,captured_at,camera,imported_at,import_batch,color_tag,favorite FROM photos";
    NSUInteger photos=0,edited=0,missing=0;
    if (!ok || sqlite3_prepare_v2(db,sql,-1,&st,nullptr)!=SQLITE_OK) ok=false;
    while (ok) @autoreleasepool {
        int rc=sqlite3_step(st);
        if (rc==SQLITE_DONE) break;
        if (rc!=SQLITE_ROW || !sqlite3_column_text(st,0)) { ok=false; break; }
        NSString* path=[NSString stringWithUTF8String:(const char*)sqlite3_column_text(st,0)];
        if (!path.length) { ok=false; break; }
        if (sqlite3_column_bytes(st,2)) {
            NSData* data=[NSData dataWithBytes:sqlite3_column_blob(st,2) length:sqlite3_column_bytes(st,2)];
            id edit=[NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
            if (!valid_catalog_edit(edit)) { ok=false; break; }
        }
        photos++;
        if (sqlite3_column_int(st,1)) edited++;
        if (checkFiles && ![fm isReadableFileAtPath:path]) missing++;
    }
    sqlite3_finalize(st);
    // SQLite recovery may silently ignore a partial or damaged WAL tail.
    // Check the recovered frame count before accepting this private snapshot.
    if (ok && walBytes) {
        try { koma::catalog::snapshot::checkpoint(db,walBytes); }
        catch (...) { ok=false; }
    }
    sqlite3_close(db);
    if (!ok || albums<0) return nil;
    return @{@"photos":@(photos),@"edited":@(edited),@"albums":@(albums),@"missing":@(missing)};
}

// Preflight works on a private copy. SQLite may rebuild a WAL index or perform
// a checkpoint when opening a database, so never open the original with SQLite.
static inline NSDictionary* snapshot_catalog(NSString* original, NSString* stage) {
    NSFileManager* fm=NSFileManager.defaultManager;
    if ([fm fileExistsAtPath:stage] || ![fm createDirectoryAtPath:stage withIntermediateDirectories:NO
        attributes:@{NSFilePosixPermissions:@0700} error:nil]) return nil;
    NSString* dest=[stage stringByAppendingPathComponent:@"library.sqlite"];
    try { koma::catalog::Store::restoreCopy(original.UTF8String,dest.UTF8String); }
    catch (...) { return nil; }
    NSDictionary* info=inspect_catalog_copy(dest,true);
    return info;
}
