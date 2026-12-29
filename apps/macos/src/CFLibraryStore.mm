#import "KomaRaw.hpp"
#include "koma_measurement.hpp"
#include "koma_catalog_store.hpp"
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
    koma::catalog::Store _store;
    sqlite3* _db; // Borrowed for platform metadata and thumbnails, protected by _mu.
    std::mutex _mu;
    NSString* _dbPath;
    NSString* _thumbDir;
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

    if (!_store.open(_dbPath.UTF8String)) {
        fprintf(stderr, "Cannot open catalog: %s\n", _store.error().c_str());
        return nil;
    }
    _db = _store.connection();

    return self;
}

- (NSString*)backupInDirectory:(NSString*)folder automatic:(BOOL)automatic {
    std::lock_guard<std::mutex> lock(_mu);
    if (!_db || !folder.length || !_store.retry()) return nil;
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
    if (automatic && [fm fileExistsAtPath:final]) {
        return _store.backupDaily(folder.UTF8String,stamp.UTF8String) ? @"" : nil;
    }
    NSString* stage=[folder stringByAppendingPathComponent:[@".pending-" stringByAppendingString:NSUUID.UUID.UUIDString]];
    if (![fm createDirectoryAtPath:stage withIntermediateDirectories:NO attributes:@{NSFilePosixPermissions:@0700} error:nil]) return nil;
    NSString* filePath=[stage stringByAppendingPathComponent:@"library.sqlite"];
    bool ok=_store.backupTo(filePath.UTF8String);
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
        _store.close();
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
    // Header and sidecar reads can be slow on removable media. Hold the
    // catalog lock only for the short all-or-nothing database operation.
    std::vector<koma::catalog::Photo> rows;
    rows.reserve(filePaths.count);
    for (NSString* p in filePaths) @autoreleasepool {
        auto& row=rows.emplace_back();
        NSString* ext=p.pathExtension.lowercaseString;
        row.path=p.UTF8String;
        row.folder=p.stringByDeletingLastPathComponent.UTF8String;
        row.filename=p.lastPathComponent.UTF8String;
        row.ext=ext.UTF8String;
        row.raw=[rawExts containsObject:ext];
        NSString *date=@"", *camera=@"", *lens=@"", *shutter=@"";
        [self extractHeaderMetaForPath:p width:&row.width height:&row.height capturedAt:&date camera:&camera
                                  lens:&lens focalMm:&row.focalMm aperture:&row.aperture iso:&row.iso shutter:&shutter];
        row.capturedAt=date.UTF8String ?: "";
        row.camera=camera.UTF8String ?: "";
        row.lens=lens.UTF8String ?: "";
        row.shutter=shutter.UTF8String ?: "";
        auto xmp=KomaXmpSidecar::read_sidecar(p);
        if (xmp.found) { row.rating=xmp.rating; row.colorTag=xmp.colorTag; row.favorite=xmp.favorite>0; }
    }
    koma::catalog::Ids ids;
    {
        std::lock_guard<std::mutex> lk(_mu);
        if (!_store.importPhotos(rows,batchId.UTF8String,ids))
            return @{@"importedCount":@0,@"error":@"图库写入失败，未提交本次导入。请检查可用空间和权限。"};
    }
    for (const auto& pid : ids) [photoIds addObject:@(pid.c_str())];
    return @{
        @"importedCount": @(ids.size()),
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
    NSSet<NSString*>* rawExts=cf_raw_extensions();
    std::vector<koma::catalog::Photo> rows;
    std::vector<koma::catalog::ImportAlbum> groups;
    rows.reserve(entries.count);
    for (NSDictionary* item in entries) @autoreleasepool {
        NSString* p=[item[@"path"] isKindOfClass:NSString.class] ? [item[@"path"] stringByStandardizingPath] : nil;
        if (!p.isAbsolutePath) return @{@"importedCount": @0, @"error": @"外部目录照片路径无效"};
        auto& row=rows.emplace_back();
        NSString* ext=p.pathExtension.lowercaseString;
        row.path=p.UTF8String;
        row.folder=p.stringByDeletingLastPathComponent.UTF8String;
        row.filename=p.lastPathComponent.UTF8String;
        row.ext=ext.UTF8String;
        row.raw=[rawExts containsObject:ext];
        NSString *date=@"", *camera=@"", *lens=@"", *shutter=@"";
        [self extractHeaderMetaForPath:p width:&row.width height:&row.height capturedAt:&date camera:&camera
                                  lens:&lens focalMm:&row.focalMm aperture:&row.aperture iso:&row.iso shutter:&shutter];
        row.capturedAt=date.UTF8String ?: "";
        row.camera=camera.UTF8String ?: "";
        row.lens=lens.UTF8String ?: "";
        row.shutter=shutter.UTF8String ?: "";
        row.rating=[item[@"rating"] intValue];
        row.colorTag=[item[@"colorTag"] intValue];
        row.favorite=[item[@"favorite"] boolValue];
    }
    for (NSDictionary* item in collections) @autoreleasepool {
        NSString* name=item[@"name"];
        if (!name.length || ![item[@"paths"] count]) continue;
        NSString* title=sourceName.length ? [NSString stringWithFormat:@"%@ · %@",sourceName,name] : name;
        auto& album=groups.emplace_back();
        album.name=title.UTF8String;
        album.legacyId=cf_sha256_id([@"ext_alb|" stringByAppendingString:title]).UTF8String;
        for (NSString* path in item[@"paths"]) album.paths.emplace_back(path.stringByStandardizingPath.UTF8String);
    }
    koma::catalog::Ids ids;
    auto batchId=koma::catalog::Store::newId();
    size_t created=0;
    {
        std::lock_guard<std::mutex> lk(_mu);
        if (!_store.importPhotos(rows,batchId,ids,groups,&created))
            return @{@"importedCount":@0,@"error":@"写入外部目录引用失败，未提交本次挂载"};
    }
    NSMutableArray* photoIds=[NSMutableArray arrayWithCapacity:ids.size()];
    for (auto& id:ids) [photoIds addObject:@(id.c_str())];
    return @{@"importedCount":@(ids.size()),@"albumsCreated":@(created),
             @"firstPhotoId":photoIds.firstObject ?: @"",@"photoIds":photoIds,@"batchId":@(batchId.c_str())};
}

static NSDictionary* photoDictionary(const koma::catalog::Photo& p, bool includeEdit) {
    NSString* path=@(p.path.c_str());
    BOOL exists=path.isAbsolutePath && [NSFileManager.defaultManager fileExistsAtPath:path];
    NSMutableDictionary* row=[@{
        @"id":@(p.id.c_str()), @"path":path, @"folder":@(p.folder.c_str()), @"filename":@(p.filename.c_str()),
        @"ext":@(p.ext.c_str()), @"isRaw":@(p.raw), @"width":@(p.width), @"height":@(p.height),
        @"capturedAt":@(p.capturedAt.c_str()), @"camera":@(p.camera.c_str()), @"importedAt":@(p.importedAt),
        @"rating":@(p.rating), @"colorTag":@(p.colorTag), @"favorite":@(p.favorite), @"edited":@(p.edited),
        @"exists":@(exists), @"lens":@(p.lens.c_str()), @"focalMm":@(p.focalMm), @"aperture":@(p.aperture),
        @"iso":@(p.iso), @"shutter":@(p.shutter.c_str())
    } mutableCopy];
    if (p.formatMm>=15 && p.formatMm<=130) row[@"formatMm"]=@(p.formatMm);
    if (includeEdit) row[@"editJson"]=@(p.editJson.c_str());
    return row;
}

- (NSDictionary*)queryLibrary:(NSDictionary*)filter {
    koma::catalog::Filter f;
    auto str=[&](NSString* key) -> std::string {
        return [filter[key] isKindOfClass:NSString.class] ? [filter[key] UTF8String] : "";
    };
    f.scope=str(@"scope"); f.folder=str(@"folderPath"); f.album=str(@"albumId"); f.format=str(@"format");
    f.search=str(@"search"); f.sortBy=str(@"sortBy"); f.camera=str(@"camera"); f.lens=str(@"lens");
    f.minRating=[filter[@"minRating"] intValue]; f.colorTag=[filter[@"colorTag"] intValue];
    f.minFocal=[filter[@"minFocal"] doubleValue]; f.maxFocal=[filter[@"maxFocal"] doubleValue];
    f.maxAperture=[filter[@"maxAperture"] doubleValue]; f.minIso=[filter[@"minIso"] intValue];
    koma::catalog::Library library;
    {
        std::lock_guard<std::mutex> lk(_mu);
        if (!_store.query(f,library))
            return @{@"counts":@{}, @"folders":@[], @"albums":@[], @"photos":@[], @"error":@"图库读取失败"};
    }
    auto groups=[](const std::vector<koma::catalog::Group>& input, NSString* idKey) -> NSArray* {
        NSMutableArray* out=[NSMutableArray arrayWithCapacity:input.size()];
        for (const auto& g : input) {
            NSMutableDictionary* item=[@{@"name":@(g.name.c_str()), @"count":@(g.count)} mutableCopy];
            if (idKey) item[idKey]=@(g.id.c_str());
            [out addObject:item];
        }
        return out;
    };
    NSMutableArray* photos=[NSMutableArray arrayWithCapacity:library.photos.size()];
    for (const auto& p : library.photos) {
        NSDictionary* row=photoDictionary(p,false);
        if (f.scope!="missing" || ![row[@"exists"] boolValue]) [photos addObject:row];
    }
    return @{
        @"counts":@{@"all":@(library.all), @"recent":@(library.recent),
                    @"favorites":@(library.favorites), @"edited":@(library.edited)},
        @"folders":groups(library.folders,@"path"), @"albums":groups(library.albums,@"id"),
        @"facets":@{@"cameras":groups(library.cameras,nil), @"lenses":groups(library.lenses,nil)},
        @"photos":photos
    };
}

- (NSDictionary*)photoById:(NSString*)photoId {
    if (!photoId.length) return nil;
    std::optional<koma::catalog::Photo> p;
    {
        std::lock_guard<std::mutex> lk(_mu);
        p=_store.photo(photoId.UTF8String);
    }
    return p ? photoDictionary(*p,true) : nil;
}

- (NSString*)idForPathLocked:(NSString*)path {
    auto pid=_store.idForPath(path.UTF8String ?: "");
    return pid.empty() ? nil : @(pid.c_str());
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
    auto original=_store.photo(pid.UTF8String);
    if (!original || original->path!=[row[@"path"] UTF8String]) return @"原记录已变更，请刷新图库。";
    koma::catalog::Photo target;
    target.path=path.UTF8String; target.ext=path.pathExtension.lowercaseString.UTF8String;
    target.filename=path.lastPathComponent.UTF8String; target.folder=path.stringByDeletingLastPathComponent.UTF8String;
    target.width=w; target.height=h; target.camera=camera.UTF8String ?: "";
    bool ok=_store.relink(*original,target);
    if (!ok) return @"图库写入失败，请检查磁盘空间和权限。";
    for (NSString* suffix in @[@"_orig.jpg",@"_graded.jpg"]) {
        [fm removeItemAtPath:[_thumbDir stringByAppendingPathComponent:[pid stringByAppendingString:suffix]] error:nil];
    }
    return nil;
}

- (BOOL)saveEditJSON:(NSString*)jsonStr forPhotoId:(NSString*)photoId
             variant:(NSString*)variant request:(NSString*)request queued:(BOOL*)queued {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || !photoId.length || !jsonStr.length) return NO;
    auto status = _store.submit({photoId.UTF8String, variant.UTF8String ?: "",
                                jsonStr.UTF8String, request.UTF8String ?: ""});
    if (queued) *queued = status == koma::catalog::Save::pending;
    return status == koma::catalog::Save::committed;
}

- (NSString*)pendingEditForPhoto:(NSString*)photoId {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_db || !photoId.length) return nil;
    auto json = _store.pendingJson(photoId.UTF8String);
    return json.empty() ? nil : [NSString stringWithUTF8String:json.c_str()];
}

- (BOOL)retryPendingWrites {
    std::lock_guard<std::mutex> lk(_mu);
    return _store.retry();
}

- (BOOL)hasPendingWrites {
    std::lock_guard<std::mutex> lk(_mu);
    return _store.pending();
}

- (BOOL)recoveryDurable {
    std::lock_guard<std::mutex> lk(_mu);
    return _store.durable();
}

- (NSInteger)recoveredEditCount {
    std::lock_guard<std::mutex> lk(_mu);
    return _store.recovered();
}

- (NSString*)activeCopyForPhoto:(NSString*)photoId {
    std::lock_guard<std::mutex> lk(_mu);
    if (!photoId.length || !_db) return nil;
    auto idStr = _store.activeCopy(photoId.UTF8String);
    if (idStr.empty() && _store.revision(photoId.UTF8String)==0) return nil;
    return [NSString stringWithUTF8String:idStr.c_str()];
}

- (int64_t)revisionForPhoto:(NSString*)photoId {
    std::lock_guard<std::mutex> lk(_mu);
    return photoId.length ? _store.revision(photoId.UTF8String) : -1;
}

// The caller holds _mu. Report success only after COMMIT. A busy database,
// full volume or a missing target must not leave a half-applied selection.
static koma::catalog::Ids photoKeys(NSArray<NSString*>* input) {
    koma::catalog::Ids result;
    result.reserve(input.count);
    for (NSString* key in input) {
        if (![key isKindOfClass:NSString.class] || !key.length) return {};
        result.emplace_back(key.UTF8String);
    }
    return result;
}

- (BOOL)saveEditBatch:(NSDictionary<NSString*,NSString*>*)edits {
    std::lock_guard<std::mutex> lock(_mu);
    std::vector<koma::catalog::Change> batch;
    batch.reserve(edits.count);
    for (NSString* pid in edits) {
        if (!pid.length || !edits[pid].length) return NO;
        batch.push_back({pid.UTF8String, {}, edits[pid].UTF8String, {}});
    }
    BOOL ok = _store.batch(batch);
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
    koma::catalog::Metadata change;
    if ([rating isKindOfClass:NSNumber.class]) change.rating=rating.intValue;
    if ([colorTag isKindOfClass:NSNumber.class]) change.colorTag=colorTag.intValue;
    if ([favorite isKindOfClass:NSNumber.class]) change.favorite=favorite.boolValue;
    return _store.updateMeta(photoKeys(photoIds),change);
}

- (NSDictionary*)createAlbumWithName:(NSString*)name {
    std::lock_guard<std::mutex> lk(_mu);
    auto aid=_store.createAlbum(name.UTF8String ?: "");
    return aid.empty() ? nil : @{@"id":@(aid.c_str()),@"name":name,@"count":@0};
}

- (BOOL)deleteAlbum:(NSString*)albumId {
    std::lock_guard<std::mutex> lk(_mu);
    return albumId.length && _store.deleteAlbum(albumId.UTF8String);
}

- (BOOL)addPhotoIds:(NSArray<NSString*>*)photoIds toAlbum:(NSString*)albumId {
    std::lock_guard<std::mutex> lk(_mu);
    return albumId.length && _store.membership(photoKeys(photoIds),albumId.UTF8String,true);
}

- (BOOL)removePhotoIds:(NSArray<NSString*>*)photoIds fromAlbum:(NSString*)albumId {
    std::lock_guard<std::mutex> lk(_mu);
    return albumId.length && _store.membership(photoKeys(photoIds),albumId.UTF8String,false);
}

- (BOOL)removePhotoIdsFromLibrary:(NSArray<NSString*>*)photoIds {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_store.removePhotos(photoKeys(photoIds))) return NO;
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
            const auto weights = koma::luma_weights(koma::ColorSpace::SRGB);
            auto srgb8 = [](float x) -> unsigned char {
                const float v = koma::oetf_channel(koma::ColorSpace::SRGB, koma::unit_sample(x));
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
                const float y = koma::dot(weights, {r, g, b});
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
    for (const auto& v : _store.variants(photoId.UTF8String)) {
        NSData* data=[NSData dataWithBytes:v.json.data() length:v.json.size()];
        id obj=data.length ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
        [list addObject:@{
            @"id":@(v.id.c_str()), @"photoId":photoId, @"name":@(v.name.c_str()),
            @"edit":valid_catalog_edit(obj) ? obj : @{},
            @"createdAt":@(v.created), @"updatedAt":@(v.updated)
        }];
    }
    return list;
}

- (NSDictionary*)createVariantForPhotoId:(NSString*)photoId name:(NSString*)name edit:(NSDictionary*)edit
                             currentEdit:(NSDictionary*)current primaryName:(NSString*)primaryName {
    if (!photoId.length || !valid_catalog_edit(edit) || (current && !valid_catalog_edit(current))) return nil;
    auto serialize = [](NSDictionary* value) -> NSString* {
        if (!value) return nil;
        NSData* data = [NSJSONSerialization dataWithJSONObject:value options:NSJSONWritingSortedKeys error:nil];
        return data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : nil;
    };
    auto clean = [](NSString* s, NSString* fallback) -> NSString* {
        NSString* v = [s isKindOfClass:NSString.class] ? [s stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] : nil;
        if (!v.length) return fallback;
        return v.length <= 32 ? v : [v substringWithRange:[v rangeOfComposedCharacterSequencesForRange:NSMakeRange(0,32)]];
    };
    NSString* primary = serialize(current);
    NSString* json = serialize(edit);
    if (!json.length || (current && !primary.length)) return nil;
    NSString* title=clean(name,@"虚拟副本");
    NSString* baseName=clean(primaryName,@"主方案");
    std::lock_guard<std::mutex> lk(_mu);
    auto vid = koma::catalog::Store::newId();
    if (!_store.createCopy({photoId.UTF8String,vid,json.UTF8String,{}},title.UTF8String,
                           baseName.UTF8String,primary.UTF8String ?: "")) return nil;
    return @{@"id":[NSString stringWithUTF8String:vid.c_str()], @"photoId":photoId, @"name":title};
}

- (BOOL)renameVariantId:(NSString*)variantId photoId:(NSString*)photoId toName:(NSString*)name {
    std::lock_guard<std::mutex> lk(_mu);
    NSString* trimmed=[name stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (!photoId.length || !variantId.length || !trimmed.length) return NO;
    if (trimmed.length>32) trimmed=[trimmed substringWithRange:[trimmed rangeOfComposedCharacterSequencesForRange:NSMakeRange(0,32)]];
    return _store.renameCopy(photoId.UTF8String,variantId.UTF8String,trimmed.UTF8String);
}

- (BOOL)deleteVariantId:(NSString*)variantId photoId:(NSString*)photoId {
    std::lock_guard<std::mutex> lk(_mu);
    return photoId.length && variantId.length && _store.deleteCopy(photoId.UTF8String,variantId.UTF8String);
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
        if (sqlite3_exec(_db, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr)!=SQLITE_OK) {
            for (NSDictionary* u in updates) [_exifBackfillVisited removeObject:u[@"id"]];
            return -1;
        }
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
                if (sqlite3_step(ust) != SQLITE_DONE || sqlite3_changes(_db)!=1) break;
                updated++;
            }
            sqlite3_finalize(ust);
        }
        if (updated!=(NSInteger)updates.count || sqlite3_exec(_db,"COMMIT",nullptr,nullptr,nullptr)!=SQLITE_OK) {
            sqlite3_exec(_db,"ROLLBACK",nullptr,nullptr,nullptr);
            for (NSDictionary* u in updates) [_exifBackfillVisited removeObject:u[@"id"]];
            return -1;
        }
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
