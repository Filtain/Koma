#pragma once
#import <Foundation/Foundation.h>
#include <zlib.h>
#include "koma_mask_rules.hpp"

// Lossless, self-contained selection. No external files are needed when restoring a catalog.
struct KomaRaster {
    uint32_t width=0,height=0;
    NSData* pixels=nil;
};
static inline NSString* pack_selection(const uint8_t* pixels,uint32_t w,uint32_t h) {
    uLongf length=compressBound(w*h);
    NSMutableData* data=[NSMutableData dataWithLength:length+4];
    auto dst=static_cast<uint8_t*>(data.mutableBytes);
    dst[0]=w>>8;dst[1]=w;dst[2]=h>>8;dst[3]=h;
    if (compress2(dst+4,&length,pixels,w*h,6)!=Z_OK) return nil;
    data.length=length+4;
    return [data base64EncodedStringWithOptions:0];
}

static inline KomaRaster unpack_selection(NSString* value) {
    if (![value isKindOfClass:NSString.class] || value.length<12 || value.length>koma::edit::mask::maxEncodedBytes) return {};
    static NSCache<NSString*,NSData*>* cache=[]{
        auto c=[NSCache new];c.totalCostLimit=32*1024*1024;return c;
    }();
    NSData* buffer=[cache objectForKey:value];
    if (!buffer) {
        NSData* data=[[NSData alloc] initWithBase64EncodedString:value options:0];
        if (data.length<5) return {};
        auto src=static_cast<const uint8_t*>(data.bytes);
        uint32_t w=src[0]*256+src[1], h=src[2]*256+src[3];
        if (!w || !h || w>koma::edit::mask::maxExtent || h>koma::edit::mask::maxExtent) return {};
        uLongf size=w*h;
        NSMutableData* raw=[NSMutableData dataWithLength:size+4];
        auto dst=static_cast<uint8_t*>(raw.mutableBytes);
        memcpy(dst,src,4);
        if (uncompress(dst+4,&size,src+4,data.length-4)!=Z_OK || size!=w*h) return {};
        [cache setObject:raw forKey:value cost:raw.length];
        buffer=raw;
    }
    auto b=static_cast<const uint8_t*>(buffer.bytes);
    return {uint32_t(b[0]*256+b[1]),uint32_t(b[2]*256+b[3]),buffer};
}
