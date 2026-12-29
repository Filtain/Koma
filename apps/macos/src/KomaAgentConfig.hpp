#pragma once
#import <Foundation/Foundation.h>

NSData* agentConfig(NSURL* source, NSURL* output, BOOL images, BOOL editor,
                           NSString* client=@"generic", NSString* toolset=@"all",
                           uint16_t httpPort=47219, NSString* httpToken=nil);
