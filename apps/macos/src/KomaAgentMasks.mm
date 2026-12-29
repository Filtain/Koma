#import "KomaAgentMasks.hpp"
#import "KomaAgentSchema.hpp"
#import "KomaSelection.hpp"
#import "KomaMasks.hpp"

namespace KomaAgent {
NSDictionary* maskFields() {
    NSDictionary* coord=range(0,1);
    NSDictionary* stroke=object(@{
        @"points":array(array(coord,2,2,@"[x,y]"),1,16000,@"Top left is [0,0], bottom right [1,1]."),
        @"radius":range(.005,.3), @"softness":coord, @"flow":range(-1,1)
    },@[@"points",@"radius",@"softness",@"flow"]);
    return @{
        @"kind":choices(@[@0,@1,@2,@3,@4,@5,@6],@"0 brush, 1 linear start x,y to end u,v, 2 radial center x,y radii u,v, 3 luma, 4 color, 5 subject, 6 sky."),
        @"name":@{@"type":@"string",@"maxLength":@32},
        @"enabled":@{@"type":@"boolean"}, @"inverse":@{@"type":@"boolean"},
        @"opacity":coord, @"feather":coord, @"x":coord, @"y":coord, @"u":coord, @"v":coord,
        @"low":coord, @"high":coord, @"red":coord, @"green":coord, @"blue":coord, @"tolerance":range(.01,.5),
        @"ev":range(-4,4), @"contrast":range(-1,1), @"highlights":range(-1,1), @"shadows":range(-1,1),
        @"temp":range(-1,1), @"tint":range(-1,1), @"saturation":range(-1,1),
        @"strokes":array(stroke,0,16000,@"Signed flow adds or erases before inverse. Radius is a fraction of the short edge.")
    };
}

// Fill every field used by local.js and the Metal mask packer. Raster data
// never comes from an external request. Generate it on the oriented original.
NSArray* expandMasks(NSArray* list, NSData* (^original)(), NSString* root, NSString** error) {
    NSMutableDictionary* rasters=[NSMutableDictionary dictionary];
    NSMutableArray* result=[NSMutableArray array];
    for (NSDictionary* item in list) {
        NSNumber* kind=item[@"kind"];
        int k=kind.intValue;
        NSMutableDictionary* mask=[@{@"name":@[@"画笔",@"线性",@"径向",@"亮度",@"颜色",@"主体",@"天空"][k],
            @"enabled":@YES,@"inverse":@NO,@"opacity":@1,@"feather":@.65,
            @"x":@.5,@"y":@.5,@"u":@.27,@"v":@.34,@"low":@.55,@"high":@1,
            @"red":@.8,@"green":@.4,@"blue":@.18,@"tolerance":@.12,@"strokes":@[],
            @"ev":@0,@"contrast":@0,@"highlights":@0,@"shadows":@0,@"temp":@0,@"tint":@0,@"saturation":@0} mutableCopy];
        if (k==1) [mask addEntriesFromDictionary:@{@"y":@.18,@"u":@.5,@"v":@.72,@"feather":@1}];
        if (k>=5) mask[@"feather"]=@0;
        [mask addEntriesFromDictionary:item];
        if ((k==1 && [mask[@"x"] isEqual:mask[@"u"]] && [mask[@"y"] isEqual:mask[@"v"]]) ||
            (k==2 && (![mask[@"u"] doubleValue] || ![mask[@"v"] doubleValue])) ||
            (k==3 && [mask[@"low"] doubleValue]>[mask[@"high"] doubleValue])) {
            *error=@"Invalid linear endpoints, radial radii or luminance range.";
            return nil;
        }
        if (k>=5) {
            if (!rasters[kind]) {
                NSString* reason=nil;
                rasters[kind]=KomaSelection::generate(original(),k,root,&reason);
                if (!rasters[kind]) { *error=reason ?: @"Selection unavailable."; return nil; }
            }
            mask[@"raster"]=rasters[kind];
        }
        [result addObject:mask];
    }
    if (!valid_masks(result)) { *error=@"Limit: 12 masks and 16000 total stroke points."; return nil; }
    return result;
}
} // namespace KomaAgent
