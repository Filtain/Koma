#import "KomaExternalCatalog.hpp"
#include "koma_external.hpp"

namespace KomaExternalCatalog {
namespace fs=std::filesystem;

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

NSDictionary* inspect_readonly(NSString* inputPath, NSSet<NSString*>* supportedExts) {
    if (!inputPath.length) return @{@"ok": @NO, @"error": @"未指定外部图库路径"};
    NSString* name=nil;
    NSString* file=resolve_db_file(inputPath,&name);
    if (!file.length) return @{@"ok": @NO, @"error": @"未找到 Lightroom 或 Capture One 目录"};
    try {
        std::vector<fs::path> mounts;
        for (NSString* volume in [NSFileManager.defaultManager contentsOfDirectoryAtPath:@"/Volumes" error:nil]) {
            if (![volume hasPrefix:@"."]) mounts.push_back(fs::path("/Volumes")/volume.UTF8String);
        }
        auto result=koma::catalog::external::inspect(fs::u8path(file.UTF8String),[&](const std::string& ext) {
            NSString* type=[NSString stringWithUTF8String:ext.c_str()];
            return type && [supportedExts containsObject:type];
        },mounts);
        NSMutableArray* entries=[NSMutableArray arrayWithCapacity:result.entries.size()];
        for (auto& p:result.entries) @autoreleasepool {
            [entries addObject:@{@"path":@(p.path.c_str()),@"rating":@(p.rating),@"colorTag":@(p.colorTag),
                                 @"favorite":@(p.favorite)}];
        }
        NSMutableArray* collections=[NSMutableArray array];
        for (auto& album:result.collections) @autoreleasepool {
            NSMutableArray* paths=[NSMutableArray arrayWithCapacity:album.paths.size()];
            for (auto& path:album.paths) [paths addObject:@(path.c_str())];
            NSString* label=[NSString stringWithUTF8String:album.name.c_str()];
            if (label.length) [collections addObject:@{@"name":label,@"paths":paths}];
        }
        return @{@"ok":@YES,@"kind":@(result.kind.c_str()),@"name":name ?: @(result.name.c_str()),
                 @"entries":entries,@"collections":collections,@"onlineCount":@(entries.count),
                 @"relocatedCount":@(result.relocated),@"offlineCount":@(result.offline)};
    } catch (const std::exception& error) {
        NSString* detail=[NSString stringWithUTF8String:error.what()];
        return @{@"ok":@NO,@"error":[NSString stringWithFormat:@"外部目录读取失败，请关闭来源应用后重试。%@",
                                     detail ?: @""]};
    }
}
} // namespace KomaExternalCatalog
