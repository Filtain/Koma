#import "KomaAgentSession.hpp"
#import "KomaImageCodec.hpp"

// Accept old explicit IDs only when they render exactly the selected look.
NSDictionary* agentProfileForId(NSDictionary* profiles, NSString* rid) {
    if (!rid) return nil;
    if (profiles[rid]) return profiles[rid];
    NSDictionary* profile=profiles[@(frame_stock_id(rid.UTF8String).c_str())];
    if (!profile) return nil;
    NSDictionary* edit=@{@"recipeId":profile[@"baseRecipeId"], @"stockCalibration":profile[@"stockCalibration"],
                         @"renderVersion":@(CF_RENDER_VERSION)};
    return [rid isEqual:@(profile_for_edit(edit).c_str())] ? profile : nil;
}

@implementation ChromaFilmAppDelegate (AgentProfiles)

- (NSDictionary*)agentProfiles {
    NSString* path=[self.resourceRoot stringByAppendingPathComponent:@"recipes/v1/manifest.json"];
    NSData* data=[NSData dataWithContentsOfFile:path];
    NSDictionary* manifest=data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
    NSMutableDictionary* profiles=[NSMutableDictionary dictionary];
    for (NSDictionary* row in manifest[@"recipes"]) {
        NSString* rid=row[@"recipe_id"];
        profiles[rid]=@{@"name":row[@"display_name_en"], @"mood":row[@"short_mood_zh"],
            @"colorScan":@(![row[@"is_positive"] boolValue] && ![row[@"is_bw"] boolValue] && ![row[@"cinema_print"] boolValue]),
            @"baseRecipeId":rid, @"stockCalibration":row[@"default_calibration"] ?: @"original"};
    }
    return profiles;
}

@end
