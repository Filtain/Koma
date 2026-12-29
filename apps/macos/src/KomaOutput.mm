#import "KomaOutput.hpp"
#import <Cocoa/Cocoa.h>
#include "chromafilm_metal.h"
#include <algorithm>
#include <cmath>

namespace KomaOutput {
NSArray<NSString*>* spaces() {
    return @[@"sRGB",@"displayP3",@"adobeRGB",@"proPhotoRGB",@"rec2020"];
}
CFColorSpace engineColorSpace(NSString* space) {
    if ([space isEqual:@"displayP3"]) return CF_COLOR_SPACE_DISPLAY_P3;
    if ([space isEqual:@"adobeRGB"]) return CF_COLOR_SPACE_ADOBE_RGB;
    if ([space isEqual:@"proPhotoRGB"]) return CF_COLOR_SPACE_PROPHOTO_RGB;
    if ([space isEqual:@"rec2020"]) return CF_COLOR_SPACE_REC2020;
    return CF_COLOR_SPACE_SRGB;
}
CFStringRef cgColorSpaceName(CFColorSpace cs) {
    switch (cs) {
        case CF_COLOR_SPACE_DISPLAY_P3:         return kCGColorSpaceDisplayP3;
        case CF_COLOR_SPACE_ADOBE_RGB:          return kCGColorSpaceAdobeRGB1998;
        case CF_COLOR_SPACE_PROPHOTO_RGB:       return kCGColorSpaceROMMRGB;
        case CF_COLOR_SPACE_REC2020:            return kCGColorSpaceITUR_2020;
        case CF_COLOR_SPACE_EXTENDED_LINEAR_P3: return kCGColorSpaceExtendedLinearDisplayP3;
        case CF_COLOR_SPACE_SRGB:
        default:                                return kCGColorSpaceSRGB;
    }
}
CFStringRef cgColorSpaceName(NSString* space) {
    return cgColorSpaceName(engineColorSpace(space));
}
NSString* spaceName(CFColorSpace cs) {
    switch (cs) {
        case CF_COLOR_SPACE_DISPLAY_P3:   return @"displayP3";
        case CF_COLOR_SPACE_ADOBE_RGB:    return @"adobeRGB";
        case CF_COLOR_SPACE_PROPHOTO_RGB: return @"proPhotoRGB";
        case CF_COLOR_SPACE_REC2020: return @"rec2020";
        case CF_COLOR_SPACE_SRGB:
        default:                          return @"sRGB";
    }
}
bool colorSpaceMatches(CGImageRef image, CFStringRef targetName) {
    CGColorSpaceRef src = image ? CGImageGetColorSpace(image) : nullptr;
    if (!src) return targetName && CFEqual(targetName, kCGColorSpaceSRGB);
    if (!targetName) return false;
    CFStringRef srcName = CGColorSpaceGetName(src);
    if (srcName && CFEqual(srcName, targetName)) return true;
    CGColorSpaceRef dst = CGColorSpaceCreateWithName(targetName);
    bool eq = dst && CFEqual(src, dst);
    if (dst) CGColorSpaceRelease(dst);
    return eq;
}
bool valid(NSDictionary* settings) {
    if (!settings) return true;
    if (![settings isKindOfClass:NSDictionary.class]) return false;
    for (NSString* key in settings) {
        id v=settings[key];
        if ([key isEqual:@"colorSpace"]) {
            if (![spaces() containsObject:v]) return false;
        } else if ([key isEqual:@"allowUpscale"] || [key isEqual:@"keepMetadata"] || [key isEqual:@"stripGPS"] || [key isEqual:@"hdrGainMap"]) {
            if (CFGetTypeID((__bridge CFTypeRef)v)!=CFBooleanGetTypeID()) return false;
        } else {
            if (![@[@"width",@"height",@"longEdge",@"shortEdge",@"percent",@"jpegQuality"] containsObject:key]) return false;
            int hi=[key isEqual:@"percent"]?400:([key isEqual:@"jpegQuality"]?100:32768);
            if (![v isKindOfClass:NSNumber.class] || CFGetTypeID((__bridge CFTypeRef)v)==CFBooleanGetTypeID() ||
                !std::isfinite([v doubleValue]) || [v doubleValue]!=[v intValue] || [v intValue]<1 || [v intValue]>hi) return false;
        }
    }
    return int(settings[@"longEdge"]!=nil)+int(settings[@"shortEdge"]!=nil)+int(settings[@"percent"]!=nil)+
        int(settings[@"width"] || settings[@"height"])<=1;
}

// Size refers to the delivered file, including the optional mount. Two
// dimensions describe a bounding box. Never stretch or implicitly crop.
CGSize size(double w,double h,NSDictionary* s) {
    if (s[@"percent"]) { w=std::max(1.,round(w));h=std::max(1.,round(h)); }
    double scale=1.;
    if (s[@"longEdge"]) scale=[s[@"longEdge"] doubleValue]/std::max(w,h);
    else if (s[@"shortEdge"]) scale=[s[@"shortEdge"] doubleValue]/std::min(w,h);
    else if (s[@"percent"]) scale=[s[@"percent"] doubleValue]/100.;
    else if (s[@"width"] || s[@"height"]) {
        scale=std::min(s[@"width"]?[s[@"width"] doubleValue]/w:INFINITY,
                       s[@"height"]?[s[@"height"] doubleValue]/h:INFINITY);
    }
    if (![s[@"allowUpscale"] boolValue]) scale=std::min(1.,scale);
    return CGSizeMake(std::max(1.,round(w*scale)),std::max(1.,round(h*scale)));
}
bool exceedsLimit(CGSize target) {
    return target.width>65535 || target.height>65535 || target.width*target.height>160000000.;
}

CGImageRef convert(CGImageRef image,NSDictionary* settings,bool bits16,int& error,CGSize lockedCrop) {
    size_t w=CGImageGetWidth(image),h=CGImageGetHeight(image);
    // For an exact aspect lock, keep the fractional extent until the final
    // pixel rounding. Percent always scales the actual raster. A mount that
    // changes the canvas takes precedence over the inner photo's dimensions.
    bool useCrop=round(lockedCrop.width)==w && round(lockedCrop.height)==h;
    auto target=useCrop ? size(lockedCrop.width,lockedCrop.height,settings) : size(w,h,settings);
    NSString* space=settings[@"colorSpace"] ?: @"sRGB";
    CFStringRef name=cgColorSpaceName(space);
    const bool sameSpace=colorSpaceMatches(image,name);
    if (target.width==w && target.height==h && sameSpace) return CGImageRetain(image);
    if (exceedsLimit(target)) {
        error=EFBIG;return nullptr;
    }
    CGColorSpaceRef srcCS=CGImageGetColorSpace(image);
    CGColorSpaceRef cs=(sameSpace && srcCS) ? CGColorSpaceRetain(srcCS) : CGColorSpaceCreateWithName(name);
    if (!cs) {error=EINVAL;return nullptr;}
    CGBitmapInfo layout=bits16?kCGBitmapByteOrder16Host:kCGBitmapByteOrderDefault;
    CGContextRef ctx=CGBitmapContextCreate(nullptr,target.width,target.height,bits16?16:8,0,cs,
                                         layout|kCGImageAlphaNoneSkipLast);
    CGColorSpaceRelease(cs);
    if (!ctx) {error=ENOMEM;return nullptr;}
    // When resizing an already color-managed v8 image, draw in the SAME color
    // space with zero double conversion; for legacy sRGB inputs targeting a
    // wider output space, ColorSync converts sample values accurately.
    CGContextSetInterpolationQuality(ctx,kCGInterpolationHigh);
    CGContextSetRenderingIntent(ctx,kCGRenderingIntentRelativeColorimetric);
    CGContextDrawImage(ctx,CGRectMake(0,0,target.width,target.height),image);
    CGImageRef result=CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    if (!result) error=ENOMEM;
    return result;
}
bool isEnglishUI() {
    const char* env = getenv("KOMA_LANG");
    if (env && *env) return strncasecmp(env, "en", 2) == 0;
    NSString* saved = [NSUserDefaults.standardUserDefaults stringForKey:@"koma.lang"];
    return [saved isEqualToString:@"en"];
}
} // namespace KomaOutput
