#pragma once
#import <Foundation/Foundation.h>


int koma_raw_ex(NSString* path, uint32_t edge, int librawHighlight, float** rgba, uint32_t* width, uint32_t* height);
int koma_raw(NSString* path, uint32_t edge, float** rgba, uint32_t* width, uint32_t* height);
