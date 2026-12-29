#pragma once
#import <Foundation/Foundation.h>

namespace KomaAgent {
NSDictionary* maskFields();
NSArray* expandMasks(NSArray* list, NSData* (^original)(), NSString* root, NSString** error);
} // namespace KomaAgent
