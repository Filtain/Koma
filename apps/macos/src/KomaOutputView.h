#pragma once
#import <Cocoa/Cocoa.h>

// One accessory for both macOS pickers. File preferences are session-local,
// never part of a photo edit, undo stack, or copied color recipe.
@interface KomaOutputView : NSView <NSTextFieldDelegate, NSOpenSavePanelDelegate>
@property(nonatomic,weak) NSSavePanel* panel;
@property(nonatomic) CGSize extent;
@property(nonatomic,strong) NSPopUpButton *preset,*format,*space,*sizeMode;
@property(nonatomic,strong) NSButton *savePreset,*delPreset;
@property(nonatomic,strong) NSSlider* quality;
@property(nonatomic,strong) NSTextField *percent,*dimension,*second,*separator,*unit,*notice;
@property(nonatomic,strong) NSButton *enlarge, *keepMetadata, *stripGPS, *hdrGainMap;
@property(nonatomic,strong) NSMutableArray<NSDictionary*>* customPresets;
@property(nonatomic) BOOL applyingPreset;
- (instancetype)initWithPanel:(NSSavePanel*)panel;
- (NSDictionary*)settings;
- (NSString*)tagName;
- (NSString*)fileExtension;
@end
