#pragma once
#import <Foundation/Foundation.h>
#include "chromafilm_metal.h"
#include "KomaRaster.hpp"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

static bool valid_masks(NSArray* masks,bool preset=false) {
    if (!masks) return true;
    if (![masks isKindOfClass:NSArray.class] || masks.count>12) return false;
    auto number=[](id v){return [v isKindOfClass:NSNumber.class] && std::isfinite([v floatValue]);};
    size_t total=0;
    for (NSDictionary* m in masks) {
        if (![m isKindOfClass:NSDictionary.class] || ![m[@"name"] isKindOfClass:NSString.class] ||
            !number(m[@"kind"]) || [m[@"kind"] intValue]<0 || [m[@"kind"] intValue]>6 ||
            [m[@"kind"] doubleValue]!=[m[@"kind"] intValue] ||
            ![m[@"strokes"] isKindOfClass:NSArray.class]) return false;
        if ([m[@"kind"] intValue]>=5) {
            if (m[@"raster"] ? !unpack_selection(m[@"raster"]).pixels : !preset) return false;
        } else if (m[@"raster"]) return false;
        for (NSString* key in m)
            if (![key isEqual:@"raster"] && ![key isEqual:@"name"] && ![key isEqual:@"strokes"] && !number(m[key])) return false;
        for (NSDictionary* s in m[@"strokes"]) {
            if (![s isKindOfClass:NSDictionary.class] || !number(s[@"radius"]) || !number(s[@"flow"]) ||
                !number(s[@"softness"]) || ![s[@"points"] isKindOfClass:NSArray.class]) return false;
            NSArray* points=s[@"points"];
            total+=points.count;
            if (!points.count || total>16000) return false;
            for (NSArray* p in points) if (![p isKindOfClass:NSArray.class] || p.count!=2 ||
                !number(p[0]) || !number(p[1])) return false;
        }
    }
    return true;
}

// A render request can outlive the UI message and be copied into dispatch blocks.
struct MaskStorage {
    std::vector<CFMask> layers;
    std::vector<CFSegment> segments;
    std::vector<uint32_t> grid;
    CFMaskSet data{};
    uint64_t hash=14695981039346656037ULL;
};
struct KomaGradeOptions : CFGradingOptions {
    std::shared_ptr<MaskStorage> owner;
};

static inline void attach_masks(NSArray* masks,KomaGradeOptions* out) {
    if (!valid_masks(masks) || !masks.count) return;
    auto store=std::make_shared<MaskStorage>();
    std::vector<std::vector<uint32_t>> cells(256*masks.count);
    uint32_t stroke=0;
    for (NSDictionary* m in masks) {
        auto val=[&](NSString* key,float def=0,float lo=0,float hi=1){
            return m[key] ? std::clamp([m[key] floatValue],lo,hi) : def;
        };
        CFMask layer{val(@"kind",0,0,6),val(@"inverse"),val(@"opacity",1),val(@"feather",.5),
            val(@"x"),val(@"y"),val(@"u"),val(@"v"),val(@"low"),val(@"high",1),
            val(@"red"),val(@"green"),val(@"blue"),val(@"tolerance",.1,.01,.5),
            val(@"ev",0,-4,4),val(@"contrast",0,-1),val(@"highlights",0,-1),val(@"shadows",0,-1),
            val(@"temp",0,-1),val(@"tint",0,-1),val(@"saturation",0,-1),uint32_t(val(@"enabled",1)),0,0,0};
        size_t base=store->layers.size()*256;
        store->layers.push_back(layer);
        for (NSDictionary* s in m[@"strokes"]) {
            ++stroke;
            float r=std::clamp([s[@"radius"] floatValue],.001f,.5f);
            NSArray* points=s[@"points"];
            auto cell=[](float t){return int(std::clamp(t*16,0.f,15.f));};
            // Segment bounds inflated by a short-side radius conservatively cover every aspect ratio.
            for (size_t i=points.count>1 ? 1 : 0;i<points.count;++i) {
                NSArray *p=points[i ? i-1 : 0], *q=points[i];
                CFSegment b{[p[0] floatValue],[p[1] floatValue],[q[0] floatValue],[q[1] floatValue],r,
                    std::clamp([s[@"softness"] floatValue],0.f,1.f),std::clamp([s[@"flow"] floatValue],-1.f,1.f),stroke};
                for(int y=cell(std::min(b.y,b.v)-r);y<=cell(std::max(b.y,b.v)+r);++y)
                    for(int x=cell(std::min(b.x,b.u)-r);x<=cell(std::max(b.x,b.u)+r);++x)
                        cells[base+y*16+x].push_back(store->segments.size());
                store->segments.push_back(b);
            }
        }
    }
    auto& grid=store->grid;
    grid.resize(cells.size()+1);
    for(size_t i=0;i<cells.size();++i) {
        grid[i]=grid.size();
        grid.insert(grid.end(),cells[i].begin(),cells[i].end());
    }
    grid[cells.size()]=grid.size();
    // The last cell ends before the byte-packed rasters. Offsets are in uint32_t words.
    for(size_t i=0;i<masks.count;++i) {
        auto& layer=store->layers[i];
        if (layer.kind<5) continue;
        auto r=unpack_selection(masks[i][@"raster"]);
        layer.raster_offset=grid.size();
        layer.raster_width=r.width;
        layer.raster_height=r.height;
        size_t bytes=size_t(r.width)*r.height;
        grid.resize(grid.size()+(bytes+3)/4);
        memcpy(grid.data()+layer.raster_offset,(const uint8_t*)r.pixels.bytes+4,bytes);
    }
    store->data={store->layers.data(),store->segments.data(),grid.data(),uint32_t(masks.count),
        uint32_t(store->segments.size()),uint32_t(grid.size())};
    auto mix=[&](auto& v) {
        auto p=reinterpret_cast<const unsigned char*>(v.data());
        for(size_t i=0;i<v.size()*sizeof(v[0]);++i) store->hash=(store->hash^p[i])*1099511628211ULL;
    };
    mix(store->layers); mix(store->segments); mix(grid);
    out->owner=store;
    out->masks=&store->data;
}
