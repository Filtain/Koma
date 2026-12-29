#pragma once
#import <Foundation/Foundation.h>

namespace KomaXmpSidecar {
struct SidecarMeta {
    bool found = false;
    int rating = -1;     // -1 = absent, 0..5 = valid rating
    int colorTag = -1;   // -1 = absent, 0..7 = Koma color tag
    int favorite = -1;   // -1 = absent, 0 = false, 1 = true
    bool rejected = false;
    NSString* recipeId = nil;
};


SidecarMeta read_sidecar(NSString* photoPath);
bool write_sidecar(NSString* photoPath, int rating, int colorTag, BOOL favorite, NSDictionary* edit, NSString* __autoreleasing* outPath = nil);
} // namespace KomaXmpSidecar
