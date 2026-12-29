#pragma once
#include <string>
#import <Foundation/Foundation.h>
#include "chromafilm_metal.h"

namespace KomaLutExport {

NSData* bake_cube_lut(CFEngineRef engine,
                             std::string& loadedRecipeId,
                             NSDictionary* edit,
                             int size,
                             NSString* colorSpaceName,
                             NSString* title,
                             NSString* __autoreleasing* outError);
} // namespace KomaLutExport
