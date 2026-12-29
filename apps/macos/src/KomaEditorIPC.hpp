#pragma once
#import <Foundation/Foundation.h>

namespace KomaEditor {
using Reply=void (^)(NSDictionary*);
using Handler=void (^)(NSDictionary*,Reply);

NSDictionary* request(NSString* name, NSDictionary* arguments);
dispatch_source_t listenForEditor(Handler handler);
} // namespace KomaEditor
