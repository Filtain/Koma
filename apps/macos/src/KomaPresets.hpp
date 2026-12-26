#pragma once
#import "KomaCatalog.hpp"

// Preserve the original item, including archived state, when importing a name
// collision. Repeating the same import must not create another numbered copy.
static NSArray* merge_presets(NSArray* current, NSArray* incoming, NSString* field) {
    if (![current isKindOfClass:NSArray.class] || ![incoming isKindOfClass:NSArray.class]) return nil;
    NSMutableDictionary* names=[NSMutableDictionary dictionary];
    NSMutableArray* result=[current mutableCopy];
    for (NSArray* items in @[current,incoming]) {
        for (NSDictionary* item in items) {
            if (![item isKindOfClass:NSDictionary.class] ||
                ![item[@"name"] isKindOfClass:NSString.class] || ![item[@"name"] length] ||
                ![item[field] isKindOfClass:NSDictionary.class] ||
                ![NSJSONSerialization isValidJSONObject:item] || !valid_catalog_edit(item,true)) return nil;
            if ([field isEqual:@"mount"] &&
                ![@[@"gallery",@"blur",@"gear",@"palette",@"instant",@"film"] containsObject:item[field][@"style"] ?: @""]) return nil;
            NSString* name=item[@"name"];
            if (items==current) { names[name]=item; continue; }
            NSString* candidate=name;
            NSUInteger suffix=2;
            while (names[candidate] && ![names[candidate][field] isEqual:item[field]])
                candidate=[NSString stringWithFormat:@"%@ (%lu)",name,(unsigned long)suffix++];
            if (names[candidate]) continue;
            NSMutableDictionary* copy=[item mutableCopy];
            copy[@"name"]=candidate;
            names[candidate]=copy;
            [result addObject:copy];
        }
    }
    return result;
}
