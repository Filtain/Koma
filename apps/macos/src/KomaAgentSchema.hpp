#pragma once
#import <Foundation/Foundation.h>

namespace KomaAgent {
// Only emit the JSON Schema subset validated below. Discovery and rendering
// share this contract, including for clients that skip tools/list.
inline NSDictionary* object(NSDictionary* properties, NSArray* required=@[]) {
    return @{@"type":@"object", @"properties":properties, @"required":required, @"additionalProperties":@NO};
}
inline NSDictionary* range(double lo, double hi) {
    return @{@"type":@"number", @"minimum":@(lo), @"maximum":@(hi)};
}
inline NSDictionary* array(NSDictionary* items, int lo, int hi, NSString* description) {
    return @{@"type":@"array", @"items":items, @"minItems":@(lo), @"maxItems":@(hi), @"description":description};
}
inline NSDictionary* choices(NSArray* values, NSString* description) {
    return @{@"type":[values.firstObject isKindOfClass:NSString.class] ? @"string" : @"number",
             @"enum":values, @"description":description};
}

} // namespace KomaAgent
