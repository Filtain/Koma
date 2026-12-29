#import "KomaXmpSidecar.hpp"
#include "koma_engine.h"
#include "koma_xmp.hpp"

namespace KomaXmpSidecar {
namespace xmp=koma::catalog::xmp;

SidecarMeta read_sidecar(NSString* photoPath) {
    xmp::Data data;
    SidecarMeta meta;
    if (!xmp::read(photoPath.UTF8String ?: "",data)) return meta;
    meta.found=true;
    meta.rating=data.rating;
    meta.colorTag=data.colorTag;
    meta.favorite=data.favorite;
    meta.rejected=data.rejected;
    if (!data.recipe.empty()) meta.recipeId=[NSString stringWithUTF8String:data.recipe.c_str()];
    return meta;
}

bool write_sidecar(NSString* photoPath,int rating,int colorTag,BOOL favorite,NSDictionary* edit,
                   NSString* __autoreleasing* outPath) {
    xmp::Data data;
    data.rating=rating;
    data.colorTag=colorTag;
    data.favorite=favorite?1:0;
    if ([edit[@"recipeId"] isKindOfClass:NSString.class]) data.recipe=[edit[@"recipeId"] UTF8String] ?: "";
    if ([edit[@"filmCode"] isKindOfClass:NSString.class]) data.film=[edit[@"filmCode"] UTF8String] ?: "";
    data.version=[edit[@"renderVersion"] respondsToSelector:@selector(intValue)]?
        [edit[@"renderVersion"] intValue]:CF_RENDER_VERSION;
    std::string name;
    if (!xmp::write(photoPath.UTF8String ?: "",data,&name)) return false;
    if (outPath) *outPath=[NSString stringWithUTF8String:name.c_str()];
    return true;
}
} // namespace KomaXmpSidecar
