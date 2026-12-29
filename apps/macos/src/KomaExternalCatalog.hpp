#pragma once
#import <Foundation/Foundation.h>

namespace KomaExternalCatalog {

NSDictionary* inspect_readonly(NSString* inputPath, NSSet<NSString*>* supportedExts);
} // namespace KomaExternalCatalog
