#pragma once
#import <Foundation/Foundation.h>
#include "../../../core/optics/koma_lens_fallback.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#ifdef KOMA_USE_CORE_OPTICS
#include "koma_optics.hpp"
#include <mutex>
#endif

// Precision offline optical lens profile resolver:
//   Tier 1: Embedded RAW optical metadata (DNG OpcodeList3 WarpRectilinear/FixVignetteRadial,
//           Sony ARW SubIFD 0x7031-0x7037)
//   Tier 2: User-supplied .lcp profiles in ~/Library/Application Support/Koma/LensProfiles
//           (zero proprietary Adobe files bundled)
//   Tier 3: Clean-room Lensfun v2 XML calibration database (1,060+ cameras, 1,580+ lenses;
//           unmodified CC BY-SA 3.0 XML files read by Koma's optical geometry engine)
//   Tier 4: Built-in quick table & EXIF focal-length heuristic fallback
namespace KomaLensDB {

using koma::optics::fallback::round1;

static inline NSDictionary* match(NSString* camera,NSString* lens,double focalMm,double fNumber) {
    auto p=koma::optics::fallback::match(camera.UTF8String ?: "",lens.UTF8String ?: "",focalMm,fNumber);
    return @{@"matched":@(p.matched),@"source":@(p.source.c_str()),@"hasPrecisionModel":@NO,
             @"name":@(p.name.c_str()),@"distortion":@(p.distortion),@"lensVignette":@(p.vignette),
             @"caRed":@(p.red),@"caBlue":@(p.blue)};
}

#ifdef KOMA_USE_CORE_OPTICS

static inline const koma::optics::LensfunDatabase* sharedLensfunDatabase() {
    static koma::optics::LensfunDatabase db;
    static std::once_flag once;
    std::call_once(once, []() {
        NSFileManager* fm = NSFileManager.defaultManager;
        std::vector<NSString*> candidates;
        if (NSString* res = NSBundle.mainBundle.resourcePath) {
            candidates.push_back([res stringByAppendingPathComponent:@"lensdb"]);
        }
        // Fallback for command-line / dev builds running outside a .app bundle
        if (const char* envDir = getenv("KOMA_LENSDB_DIR")) {
            candidates.push_back([NSString stringWithUTF8String:envDir]);
        }
        NSString* cwd = fm.currentDirectoryPath;
        candidates.push_back([cwd stringByAppendingPathComponent:@"assets/lensdb"]);
        for (NSString* dir : candidates) {
            BOOL isDir = NO;
            if (dir.length && [fm fileExistsAtPath:dir isDirectory:&isDir] && isDir) {
                if (db.loadDirectory(dir.UTF8String)) break;
            }
        }
    });
    return db.empty() ? nullptr : &db;
}

static inline std::string userLcpDirectory() {
    NSArray<NSString*>* dirs = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
    if (!dirs.count) return {};
    NSString* path = [[dirs.firstObject stringByAppendingPathComponent:@"Koma"]
        stringByAppendingPathComponent:@"LensProfiles"];
    return path.UTF8String;
}

static inline NSDictionary* serializeOpticalProfile(const koma::optics::OpticalProfile& prof) {
    auto toArr = [](const std::vector<double>& v) -> NSArray* {
        NSMutableArray* a = [NSMutableArray arrayWithCapacity:v.size()];
        for (double x : v) [a addObject:@(x)];
        return a;
    };
    NSMutableDictionary* d = [NSMutableDictionary dictionary];
    d[@"source"] = [NSString stringWithUTF8String:prof.source.c_str()];
    d[@"name"] = [NSString stringWithUTF8String:prof.name.c_str()];
    d[@"cropScale"] = @(prof.cropScale);
    d[@"distModel"] = [NSString stringWithUTF8String:koma::optics::distortionModelName(prof.distortion.model)];
    if (!prof.distortion.params.empty()) d[@"distParams"] = toArr(prof.distortion.params);
    d[@"vigModel"] = [NSString stringWithUTF8String:koma::optics::vignetteModelName(prof.vignette.model)];
    if (!prof.vignette.params.empty()) d[@"vigParams"] = toArr(prof.vignette.params);
    d[@"tcaModel"] = [NSString stringWithUTF8String:koma::optics::tcaModelName(prof.tca.model)];
    if (!prof.tca.params.empty()) d[@"tcaParams"] = toArr(prof.tca.params);
    d[@"enableDistortion"] = @(prof.enableDistortion);
    d[@"enableVignette"] = @(prof.enableVignette);
    d[@"enableCa"] = @(prof.enableCa);
    d[@"strength"] = @(prof.strength);
    return d;
}

static inline bool deserializeOpticalProfile(NSDictionary* d, koma::optics::OpticalProfile& out) {
    out = koma::optics::OpticalProfile{};
    if (![d isKindOfClass:NSDictionary.class]) return false;

    auto readArr = [](id obj, size_t maxCount, std::vector<double>& dst) -> bool {
        if (!obj) return true;
        if (![obj isKindOfClass:NSArray.class]) return false;
        NSArray* arr = (NSArray*)obj;
        if (arr.count > maxCount) return false;
        dst.reserve(arr.count);
        for (id item in arr) {
            if (![item isKindOfClass:NSNumber.class] ||
                CFGetTypeID((__bridge CFTypeRef)item) == CFBooleanGetTypeID()) return false;
            double v = [item doubleValue];
            if (!std::isfinite(v) || std::fabs(v) > 1e6) return false;
            dst.push_back(v);
        }
        return true;
    };

    if ([d[@"source"] isKindOfClass:NSString.class]) out.source = [d[@"source"] UTF8String];
    if ([d[@"name"] isKindOfClass:NSString.class]) out.name = [d[@"name"] UTF8String];
    if ([d[@"cropScale"] isKindOfClass:NSNumber.class]) {
        out.cropScale = std::clamp([d[@"cropScale"] doubleValue], 0.1, 10.0);
    }
    if ([d[@"distModel"] isKindOfClass:NSString.class]) {
        out.distortion.model = koma::optics::parseDistortionModel([d[@"distModel"] UTF8String]);
    }
    if (!readArr(d[@"distParams"], 24, out.distortion.params)) return false;

    if ([d[@"vigModel"] isKindOfClass:NSString.class]) {
        out.vignette.model = koma::optics::parseVignetteModel([d[@"vigModel"] UTF8String]);
    }
    if (!readArr(d[@"vigParams"], 24, out.vignette.params)) return false;

    if ([d[@"tcaModel"] isKindOfClass:NSString.class]) {
        out.tca.model = koma::optics::parseTcaModel([d[@"tcaModel"] UTF8String]);
    }
    if (!readArr(d[@"tcaParams"], 36, out.tca.params)) return false;

    out.enableDistortion = d[@"enableDistortion"] ? [d[@"enableDistortion"] boolValue] : true;
    out.enableVignette   = d[@"enableVignette"]   ? [d[@"enableVignette"] boolValue]   : true;
    out.enableCa         = d[@"enableCa"]         ? [d[@"enableCa"] boolValue]         : true;
    out.strength = [d[@"strength"] isKindOfClass:NSNumber.class]
        ? std::clamp([d[@"strength"] doubleValue], 0.0, 1.5)
        : 1.0;
    out.matched = out.hasPrecisionModel();
    return true;
}

// Full 4-tier precision resolver: Embedded RAW -> User .lcp -> Lensfun XML DB -> Built-in/Focal fallback
static inline NSDictionary* resolve(NSString* filePath, NSString* camera, NSString* lens,
                             double focalMm, double fNumber, double distanceM = 1000.0) {
    koma::optics::ResolveContext ctx{sharedLensfunDatabase(), userLcpDirectory()};
    koma::optics::OpticalProfile prof;
    const std::string fStr = filePath.length ? filePath.UTF8String : "";
    const std::string cStr = camera.length ? camera.UTF8String : "";
    const std::string lStr = lens.length ? lens.UTF8String : "";

    if (koma::optics::resolveOpticalProfile(ctx, fStr, cStr, lStr, focalMm, fNumber, distanceM, prof) &&
        prof.hasPrecisionModel()) {
        return @{
            @"matched": @YES,
            @"source": [NSString stringWithUTF8String:prof.source.c_str()],
            @"hasPrecisionModel": @YES,
            @"hasDistortion": @(prof.distortion.active()),
            @"hasVignette": @(prof.vignette.active()),
            @"hasCa": @(prof.tca.active()),
            @"distModel": [NSString stringWithUTF8String:koma::optics::distortionModelName(prof.distortion.model)],
            @"vigModel": [NSString stringWithUTF8String:koma::optics::vignetteModelName(prof.vignette.model)],
            @"tcaModel": [NSString stringWithUTF8String:koma::optics::tcaModelName(prof.tca.model)],
            @"name": [NSString stringWithUTF8String:prof.name.c_str()],
            @"distortion": @(round1(prof.approxDistortion)),
            @"lensVignette": @(round1(prof.approxVignette)),
            @"caRed": @(round1(prof.approxCaRed)),
            @"caBlue": @(round1(prof.approxCaBlue)),
            @"opticalProfile": serializeOpticalProfile(prof),
        };
    }

    return match(camera, lens, focalMm, fNumber);
}

#else

static inline NSDictionary* resolve(NSString* filePath, NSString* camera, NSString* lens,
                             double focalMm, double fNumber, double distanceM = 1000.0) {
    (void)filePath; (void)distanceM;
    return match(camera, lens, focalMm, fNumber);
}

#endif

} // namespace KomaLensDB
