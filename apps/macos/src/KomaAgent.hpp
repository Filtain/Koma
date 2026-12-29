#pragma once
#import "KomaAgentProtocol.hpp"
#import "KomaAgentMasks.hpp"

namespace KomaAgent {
constexpr int maxColorSamples=8;

NSArray* makeTools(bool images, bool editor=false, NSString* toolset=@"all");
NSString* validate(id value, NSDictionary* schema, NSString* path);
NSString* validateEdit(NSDictionary* edit, NSDictionary* profile, bool patch=false);
bool filename(NSString* name);
bool photo(NSURL* folder, NSString* name);
NSDictionary* photos(NSURL* folder, NSUInteger offset);
} // namespace KomaAgent
