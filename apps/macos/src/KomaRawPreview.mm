#import "KomaImageCodec.hpp"
#import "KomaRaw.hpp"
#import "CFLibraryStore.hpp"
#include <atomic>
#include <chrono>

// Evict least-recently-used RAW preview cache files when total disk usage exceeds cap (default 2 GiB).
static void prune_raw_preview_cache(NSString* dir, uint64_t maxBytes = 2ULL * 1024ULL * 1024ULL * 1024ULL) {
    if (!dir.length) return;
    static std::atomic<bool> pruning{false};
    bool expected = false;
    if (!pruning.compare_exchange_strong(expected, true)) return;
    struct Guard { std::atomic<bool>& f; ~Guard() { f.store(false); } } guard{pruning};
    NSFileManager* fm = NSFileManager.defaultManager;
    NSURL* dirURL = [NSURL fileURLWithPath:dir isDirectory:YES];
    NSArray<NSURL*>* files = [fm contentsOfDirectoryAtURL:dirURL
                               includingPropertiesForKeys:@[NSURLFileSizeKey, NSURLContentModificationDateKey]
                                                  options:NSDirectoryEnumerationSkipsHiddenFiles
                                                    error:nil];
    if (!files.count) return;
    struct CacheFile { NSURL* url; uint64_t size; NSTimeInterval mtime; };
    std::vector<CacheFile> entries;
    uint64_t total = 0;
    entries.reserve(files.count);
    for (NSURL* u in files) {
        if (![u.pathExtension isEqualToString:@"cfprev"]) continue;
        NSNumber* sz = nil; NSDate* dt = nil;
        [u getResourceValue:&sz forKey:NSURLFileSizeKey error:nil];
        [u getResourceValue:&dt forKey:NSURLContentModificationDateKey error:nil];
        uint64_t b = sz ? sz.unsignedLongLongValue : 0;
        total += b;
        entries.push_back({u, b, dt ? dt.timeIntervalSince1970 : 0.0});
    }
    if (total <= maxBytes) return;
    std::sort(entries.begin(), entries.end(), [](const CacheFile& a, const CacheFile& b) {
        return a.mtime < b.mtime;
    });
    const uint64_t target = (maxBytes * 3ULL) / 4ULL;
    for (const auto& e : entries) {
        if (total <= target) break;
        if ([fm removeItemAtURL:e.url error:nil]) {
            total = (total > e.size) ? (total - e.size) : 0;
        }
    }
}

// A cache hit must match the same source size and modification time.
int raw_preview(NSString* path, NSString* cache, bool readOnly,
                       float** pixels, uint32_t* width, uint32_t* height) {
    auto fm = NSFileManager.defaultManager;
    NSDictionary* attrs = [fm attributesOfItemAtPath:path error:nil];
    if (!attrs) return -1;
    struct Header {
        uint64_t size;
        double modified;
        uint32_t w, h;
    } info{attrs.fileSize,attrs.fileModificationDate.timeIntervalSince1970,0,0};
    if (readOnly) {
        if (!cache.length) return -1;
        NSData* file = [NSData dataWithContentsOfFile:cache options:NSDataReadingMappedIfSafe error:nil];
        if (file.length<sizeof info) return -1;
        Header saved{};
        [file getBytes:&saved length:sizeof saved];
        if (saved.size!=info.size || saved.modified!=info.modified ||
            !saved.w || !saved.h || saved.w>1600 || saved.h>1600) return -1;
        size_t bytes = saved.w*saved.h*4*sizeof(float);
        if (file.length!=sizeof saved+bytes) return -1;
        auto* buf = static_cast<float*>(malloc(bytes));
        if (!buf) return -1;
        memcpy(buf,static_cast<const char*>(file.bytes)+sizeof saved,bytes);
        // Touch mtime on cache hit so disk eviction behaves as true LRU.
        utimes(cache.fileSystemRepresentation, nullptr);
        *pixels=buf; *width=saved.w; *height=saved.h;
        return 0;
    }
    if (koma_raw(path,1600,pixels,width,height)) return -1;
    if (cache.length) {
        info.w=*width; info.h=*height;
        NSString* dir = cache.stringByDeletingLastPathComponent;
        [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        NSMutableData* data=[NSMutableData dataWithBytes:&info length:sizeof info];
        [data appendBytes:*pixels length:info.w*info.h*4*sizeof(float)];
        if ([data writeToFile:cache atomically:YES]) {
            static std::atomic<uint32_t> writeCounter{0};
            if ((writeCounter.fetch_add(1) & 15u) == 0u) {
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_BACKGROUND, 0), ^{
                    prune_raw_preview_cache(dir);
                });
            }
        }
    }
    return 0;
}
