#pragma once
#import "CFFilmFrame.hpp"
#include "chromafilm_metal.h"
#include <mutex>
#include <string>
#include <vector>

struct DecodedPreviewEntry {
    std::string photoId;
    std::string path;
    uint64_t size=0;
    double mtime=0;
    bool matches(NSString* file) const {
        NSDictionary* attrs=[NSFileManager.defaultManager attributesOfItemAtPath:file error:nil];
        return attrs && path==file.UTF8String && size==attrs.fileSize && mtime==attrs.fileModificationDate.timeIntervalSince1970;
    }
    std::vector<float> linearRgba;
    uint32_t width = 0;
    uint32_t height = 0;
    int isRaw = 0;
    float autoEv = 0.0f;
    float legacyAutoEv = 0.0f;
    float v8AutoEv = 0.0f;
    float v8Trim = 0.0f;
    float highlightTrim = 0.0f;
    float jpegStrength = 0.0f;
    float meteredEv(int version) const { return version == 1 ? legacyAutoEv : version < 9 ? v8AutoEv : autoEv; }
    float trimFor(int version) const { return version < 9 ? v8Trim : highlightTrim; }
    NSData* original(int version, NSDictionary* corrections=nil) const;
    NSData* analysisJpeg(int version=CF_RENDER_VERSION) const;
private:
    NSData* baseJpeg(int version, bool wide) const;
    mutable std::mutex compareMutex;
    mutable NSDictionary* compareSettings=nil;
    mutable NSData* compareJpeg=nil;
    mutable int compareVersion = 0;
    mutable NSData* narrowOriginal = nil;
    mutable NSData* wideOriginal = nil;
    mutable int narrowVersion = 0, wideVersion = 0;
};

// Crop mode (64) exposes the entire corrected plane for its handles. It
// never changes the saved crop, filmstrip thumbnail or exported image.
NSData* finish_preview(DecodedPreviewEntry& entry,int version,const CFFilmFrameOptions& frame,
                              const float* pixels,CFHistogramData& hist,CFFrameInset& inset,
                              NSData* __strong* original,bool cropMode=false);

struct RenderedFrameEntry {
    std::string cacheKey;
    NSData* frameJpeg = nil;
    NSDictionary* histogram = nil;
    CFFrameInset inset{};
    // Source identity survives eviction of the large linear preview.
    std::string path;
    uint64_t size;
    double mtime;
    uint32_t width, height;
};
