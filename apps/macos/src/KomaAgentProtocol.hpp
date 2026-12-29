#pragma once
#import <Foundation/Foundation.h>

namespace KomaAgent {
using Handler = NSDictionary* (^)(NSString*, NSDictionary*, NSData* __autoreleasing*);
enum class Phase { New, Initializing, Ready };

NSDictionary* failure(NSString* code, NSString* message);
bool number(id value);
NSDictionary* route(id request, bool mcp, Phase& phase, NSArray* tools, Handler handler, bool editor = false, bool images = true);
int serve(bool mcp, NSArray* tools, Handler handler, bool editor = false, bool images = true);
} // namespace KomaAgent
