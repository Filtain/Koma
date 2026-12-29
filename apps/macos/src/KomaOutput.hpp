#pragma once
#import <Cocoa/Cocoa.h>
#include "chromafilm_metal.h"

namespace KomaOutput {

NSArray<NSString*>* spaces();
CFColorSpace engineColorSpace(NSString* space);
CFStringRef cgColorSpaceName(CFColorSpace cs);
CFStringRef cgColorSpaceName(NSString* space);
NSString* spaceName(CFColorSpace cs);
bool colorSpaceMatches(CGImageRef image, CFStringRef targetName);
bool valid(NSDictionary* settings);
CGSize size(double w,double h,NSDictionary* s);
bool exceedsLimit(CGSize target);
CGImageRef convert(CGImageRef image,NSDictionary* settings,bool bits16,int& error,CGSize lockedCrop);
bool isEnglishUI();
} // namespace KomaOutput
