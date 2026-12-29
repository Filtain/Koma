#pragma once
#import <Foundation/Foundation.h>
#include "chromafilm_metal.h"
#include "KomaRaster.hpp"
#include "koma_mask_rules.hpp"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

static inline bool valid_masks(NSArray* masks,bool preset=false) {
    if (!masks) return true;
    if (![masks isKindOfClass:NSArray.class] || masks.count>koma::edit::mask::maxLayers) return false;
    auto number=[](id v){return [v isKindOfClass:NSNumber.class] && std::isfinite([v floatValue]);};
    size_t total=0;
    for (NSDictionary* m in masks) {
        if (![m isKindOfClass:NSDictionary.class] || !number(m[@"kind"]) ||
            CFGetTypeID((__bridge CFTypeRef)m[@"kind"])==CFBooleanGetTypeID() ||
            (m[@"name"] && ![m[@"name"] isKindOfClass:NSString.class]) ||
            (m[@"strokes"] && ![m[@"strokes"] isKindOfClass:NSArray.class]) ||
            !koma::edit::mask::validLayout([m[@"kind"] doubleValue],m[@"raster"]!=nil,
                                          m[@"name"]!=nil,m[@"strokes"]!=nil,preset)) return false;
        if (m[@"raster"] && !unpack_selection(m[@"raster"]).pixels) return false;
        for (NSString* key in m)
            if (![key isEqual:@"raster"] && ![key isEqual:@"name"] && ![key isEqual:@"strokes"] && !number(m[key])) return false;
        for (NSDictionary* s in m[@"strokes"]) {
            if (![s isKindOfClass:NSDictionary.class] || !number(s[@"radius"]) || !number(s[@"flow"]) ||
                !number(s[@"softness"]) || ![s[@"points"] isKindOfClass:NSArray.class]) return false;
            NSArray* points=s[@"points"];
            total+=points.count;
            if (!points.count || total>koma::edit::mask::maxPoints) return false;
            for (NSArray* p in points) if (![p isKindOfClass:NSArray.class] || p.count!=2 ||
                !number(p[0]) || !number(p[1])) return false;
        }
    }
    return true;
}

#include "koma_edit.hpp"

using KomaGradeOptions = koma::edit::GradeOptions;
