#pragma once
#import <Cocoa/Cocoa.h>
#include "chromafilm_metal.h"
#include <algorithm>
#include <cmath>

namespace KomaOutput {
static NSArray<NSString*>* spaces() {
    return @[@"sRGB",@"displayP3",@"adobeRGB",@"proPhotoRGB"];
}
static CFColorSpace engineColorSpace(NSString* space) {
    if ([space isEqual:@"displayP3"]) return CF_COLOR_SPACE_DISPLAY_P3;
    if ([space isEqual:@"adobeRGB"]) return CF_COLOR_SPACE_ADOBE_RGB;
    if ([space isEqual:@"proPhotoRGB"]) return CF_COLOR_SPACE_PROPHOTO_RGB;
    return CF_COLOR_SPACE_SRGB;
}
static CFStringRef cgColorSpaceName(CFColorSpace cs) {
    switch (cs) {
        case CF_COLOR_SPACE_DISPLAY_P3:         return kCGColorSpaceDisplayP3;
        case CF_COLOR_SPACE_ADOBE_RGB:          return kCGColorSpaceAdobeRGB1998;
        case CF_COLOR_SPACE_PROPHOTO_RGB:       return kCGColorSpaceROMMRGB;
        case CF_COLOR_SPACE_REC2020:            return kCGColorSpaceITUR_2020;
        case CF_COLOR_SPACE_EXTENDED_LINEAR_P3: return kCGColorSpaceExtendedLinearDisplayP3;
        case CF_COLOR_SPACE_SRGB:
        default:                                return kCGColorSpaceSRGB;
    }
}
static CFStringRef cgColorSpaceName(NSString* space) {
    return cgColorSpaceName(engineColorSpace(space));
}
[[maybe_unused]] static NSString* spaceName(CFColorSpace cs) {
    switch (cs) {
        case CF_COLOR_SPACE_DISPLAY_P3:   return @"displayP3";
        case CF_COLOR_SPACE_ADOBE_RGB:    return @"adobeRGB";
        case CF_COLOR_SPACE_PROPHOTO_RGB: return @"proPhotoRGB";
        case CF_COLOR_SPACE_SRGB:
        default:                          return @"sRGB";
    }
}
static bool colorSpaceMatches(CGImageRef image, CFStringRef targetName) {
    CGColorSpaceRef src = image ? CGImageGetColorSpace(image) : nullptr;
    if (!src) return targetName && CFEqual(targetName, kCGColorSpaceSRGB);
    if (!targetName) return false;
    CFStringRef srcName = CGColorSpaceGetName(src);
    if (srcName && CFEqual(srcName, targetName)) return true;
    CGColorSpaceRef dst = CGColorSpaceCreateWithName(targetName);
    bool eq = dst && CFEqual(src, dst);
    if (dst) CGColorSpaceRelease(dst);
    return eq;
}
static bool valid(NSDictionary* settings) {
    if (!settings) return true;
    if (![settings isKindOfClass:NSDictionary.class]) return false;
    for (NSString* key in settings) {
        id v=settings[key];
        if ([key isEqual:@"colorSpace"]) {
            if (![spaces() containsObject:v]) return false;
        } else if ([key isEqual:@"allowUpscale"] || [key isEqual:@"keepMetadata"] || [key isEqual:@"stripGPS"] || [key isEqual:@"hdrGainMap"]) {
            if (CFGetTypeID((__bridge CFTypeRef)v)!=CFBooleanGetTypeID()) return false;
        } else {
            if (![@[@"width",@"height",@"longEdge",@"shortEdge",@"percent",@"jpegQuality"] containsObject:key]) return false;
            int hi=[key isEqual:@"percent"]?400:([key isEqual:@"jpegQuality"]?100:32768);
            if (![v isKindOfClass:NSNumber.class] || CFGetTypeID((__bridge CFTypeRef)v)==CFBooleanGetTypeID() ||
                !std::isfinite([v doubleValue]) || [v doubleValue]!=[v intValue] || [v intValue]<1 || [v intValue]>hi) return false;
        }
    }
    return int(settings[@"longEdge"]!=nil)+int(settings[@"shortEdge"]!=nil)+int(settings[@"percent"]!=nil)+
        int(settings[@"width"] || settings[@"height"])<=1;
}

// Size refers to the delivered file, including the optional mount. Two
// dimensions describe a bounding box. Never stretch or implicitly crop.
static CGSize size(double w,double h,NSDictionary* s) {
    if (s[@"percent"]) { w=std::max(1.,round(w));h=std::max(1.,round(h)); }
    double scale=1.;
    if (s[@"longEdge"]) scale=[s[@"longEdge"] doubleValue]/std::max(w,h);
    else if (s[@"shortEdge"]) scale=[s[@"shortEdge"] doubleValue]/std::min(w,h);
    else if (s[@"percent"]) scale=[s[@"percent"] doubleValue]/100.;
    else if (s[@"width"] || s[@"height"]) {
        scale=std::min(s[@"width"]?[s[@"width"] doubleValue]/w:INFINITY,
                       s[@"height"]?[s[@"height"] doubleValue]/h:INFINITY);
    }
    if (![s[@"allowUpscale"] boolValue]) scale=std::min(1.,scale);
    return CGSizeMake(std::max(1.,round(w*scale)),std::max(1.,round(h*scale)));
}
static bool exceedsLimit(CGSize target) {
    return target.width>65535 || target.height>65535 || target.width*target.height>160000000.;
}

static CGImageRef convert(CGImageRef image,NSDictionary* settings,bool bits16,int& error,CGSize lockedCrop) {
    size_t w=CGImageGetWidth(image),h=CGImageGetHeight(image);
    // For an exact aspect lock, keep the fractional extent until the final
    // pixel rounding. Percent always scales the actual raster. A mount that
    // changes the canvas takes precedence over the inner photo's dimensions.
    bool useCrop=round(lockedCrop.width)==w && round(lockedCrop.height)==h;
    auto target=useCrop ? size(lockedCrop.width,lockedCrop.height,settings) : size(w,h,settings);
    NSString* space=settings[@"colorSpace"] ?: @"sRGB";
    CFStringRef name=cgColorSpaceName(space);
    const bool sameSpace=colorSpaceMatches(image,name);
    if (target.width==w && target.height==h && sameSpace) return CGImageRetain(image);
    if (exceedsLimit(target)) {
        error=EFBIG;return nullptr;
    }
    CGColorSpaceRef srcCS=CGImageGetColorSpace(image);
    CGColorSpaceRef cs=(sameSpace && srcCS) ? CGColorSpaceRetain(srcCS) : CGColorSpaceCreateWithName(name);
    if (!cs) {error=EINVAL;return nullptr;}
    CGBitmapInfo layout=bits16?kCGBitmapByteOrder16Host:kCGBitmapByteOrderDefault;
    CGContextRef ctx=CGBitmapContextCreate(nullptr,target.width,target.height,bits16?16:8,0,cs,
                                         layout|kCGImageAlphaNoneSkipLast);
    CGColorSpaceRelease(cs);
    if (!ctx) {error=ENOMEM;return nullptr;}
    // When resizing an already color-managed v8 image, draw in the SAME color
    // space with zero double conversion; for legacy sRGB inputs targeting a
    // wider output space, ColorSync converts sample values accurately.
    CGContextSetInterpolationQuality(ctx,kCGInterpolationHigh);
    CGContextSetRenderingIntent(ctx,kCGRenderingIntentRelativeColorimetric);
    CGContextDrawImage(ctx,CGRectMake(0,0,target.width,target.height),image);
    CGImageRef result=CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    if (!result) error=ENOMEM;
    return result;
}
static bool isEnglishUI() {
    const char* env = getenv("KOMA_LANG");
    if (env && *env) return strncasecmp(env, "en", 2) == 0;
    NSString* saved = [NSUserDefaults.standardUserDefaults stringForKey:@"koma.lang"];
    return [saved isEqualToString:@"en"];
}
} // namespace KomaOutput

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

@implementation KomaOutputView
static NSDictionary* lastOutputChoice=nil;
static NSArray<NSDictionary*>* builtinExportPresets(bool en) {
    return @[
        @{@"name": en ? @"Social · Display P3 2048px JPG" : @"社交媒体 · Display P3 2048px JPG",
          @"format": @0, @"space": @1, @"mode": @1, @"a": @2048, @"b": @2048, @"quality": @92,
          @"enlarge": @0, @"hdrGainMap": @0, @"keepMetadata": @1, @"stripGPS": @1},
        @{@"name": en ? @"XDR HDR · Display P3 Gain Map HEIC" : @"XDR 高光 · Display P3 HDR HEIC",
          @"format": @3, @"space": @1, @"mode": @0, @"a": @2048, @"b": @2048, @"quality": @92,
          @"enlarge": @0, @"hdrGainMap": @1, @"keepMetadata": @1, @"stripGPS": @1},
        @{@"name": en ? @"Archival Print · Adobe RGB 16-bit TIFF" : @"展览印刷 · Adobe RGB 16位 TIFF",
          @"format": @2, @"space": @2, @"mode": @0, @"a": @2048, @"b": @2048, @"quality": @100,
          @"enlarge": @0, @"hdrGainMap": @0, @"keepMetadata": @1, @"stripGPS": @1},
        @{@"name": en ? @"Web Share · sRGB 1920px JPG" : @"网页轻享 · sRGB 1920px JPG",
          @"format": @0, @"space": @0, @"mode": @1, @"a": @1920, @"b": @1920, @"quality": @88,
          @"enlarge": @0, @"hdrGainMap": @0, @"keepMetadata": @0, @"stripGPS": @1},
    ];
}
- (NSTextField*)label:(NSString*)title x:(CGFloat)x y:(CGFloat)y width:(CGFloat)w {
    NSTextField* f=[NSTextField labelWithString:title];
    f.frame=NSMakeRect(x,y,w,20); [self addSubview:f];
    return f;
}
- (NSPopUpButton*)popup:(NSArray*)names y:(CGFloat)y width:(CGFloat)w {
    NSPopUpButton* p=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(96,y-5,w,28) pullsDown:NO];
    [p addItemsWithTitles:names];p.target=self;p.action=@selector(changed:);[self addSubview:p];return p;
}
- (NSTextField*)field:(NSInteger)value x:(CGFloat)x {
    NSTextField* field=[[NSTextField alloc] initWithFrame:NSMakeRect(x,96,64,23)];
    // AppKit formats integerValue with grouping separators in some locales.
    // Keep pixel fields as plain digits when filling or restoring them.
    field.alignment=NSTextAlignmentRight;field.stringValue=@(value).stringValue;
    field.delegate=self;field.target=self;field.action=@selector(changed:);
    [self addSubview:field];return field;
}
- (instancetype)initWithPanel:(NSSavePanel*)panel {
    if (!(self=[super initWithFrame:NSMakeRect(0,0,440,296)])) return nil;
    _panel=panel;
    panel.delegate=self;
    const bool en = KomaOutput::isEnglishUI();
    NSArray* savedCustom = [NSUserDefaults.standardUserDefaults arrayForKey:@"koma.exportPresets"];
    _customPresets = [savedCustom isKindOfClass:NSArray.class] ? [savedCustom mutableCopy] : [NSMutableArray array];

    [self label:(en ? @"Preset" : @"导出配方") x:18 y:264 width:76];
    _preset=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(96,259,232,28) pullsDown:NO];
    _preset.target=self;_preset.action=@selector(applyPresetSelected:);[self addSubview:_preset];
    _savePreset=[NSButton buttonWithTitle:(en ? @"Save…" : @"存为…") target:self action:@selector(savePresetClicked:)];
    _savePreset.frame=NSMakeRect(332,259,54,28);[self addSubview:_savePreset];
    _delPreset=[NSButton buttonWithTitle:(en ? @"Del" : @"删") target:self action:@selector(deletePresetClicked:)];
    _delPreset.frame=NSMakeRect(388,259,34,28);[self addSubview:_delPreset];
    [self reloadPresetPopupSelectIndex:0];

    [self label:(en ? @"Format" : @"文件格式") x:18 y:228 width:76];
    _format=[self popup:(en ? @[@"JPEG · 8-bit",@"PNG · 8-bit Lossless",@"TIFF · 16-bit",@"HEIC · 10-bit Wide Gamut"]
                            : @[@"JPEG · 8 位",@"PNG · 8 位无损",@"TIFF · 16 位",@"HEIC · 10 位广色域"]) y:228 width:318];
    [self label:(en ? @"Color Space" : @"色彩空间") x:18 y:193 width:76];
    _space=[self popup:@[@"sRGB",@"Display P3",@"Adobe RGB (1998)",@"ProPhoto RGB (ROMM)"] y:193 width:318];
    [self label:(en ? @"Quality" : @"压缩质量") x:18 y:158 width:76];
    _quality=[NSSlider sliderWithValue:95 minValue:1 maxValue:100 target:self action:@selector(changed:)];
    _quality.frame=NSMakeRect(98,157,257,21);_quality.continuous=YES;[self addSubview:_quality];
    _percent=[self label:@"" x:357 y:158 width:52];_percent.alignment=NSTextAlignmentRight;
    [self label:(en ? @"Size" : @"输出尺寸") x:18 y:123 width:76];
    _sizeMode=[self popup:(en ? @[@"Original",@"Long Edge",@"Short Edge",@"Width",@"Height",@"Fit Box",@"Percent"]
                              : @[@"原始尺寸",@"长边",@"短边",@"宽度",@"高度",@"适合方框",@"百分比"]) y:123 width:126];
    _dimension=[self field:2048 x:228];_second=[self field:2048 x:316];
    _dimension.frameOrigin=NSMakePoint(228,122);_second.frameOrigin=NSMakePoint(316,122);
    _separator=[self label:@"×" x:299 y:123 width:16];_unit=[self label:@"px" x:386 y:123 width:32];
    _enlarge=[NSButton checkboxWithTitle:(en ? @"Allow upscaling" : @"允许放大小图") target:self action:@selector(changed:)];
    _enlarge.frame=NSMakeRect(97,91,300,22);[self addSubview:_enlarge];
    _hdrGainMap=[NSButton checkboxWithTitle:(en ? @"HDR Gain Map (XDR Highlights · HEIC/JPEG)" : @"嵌入 HDR Gain Map（XDR 高光 · HEIC/JPEG）") target:self action:@selector(changed:)];
    _hdrGainMap.frame=NSMakeRect(97,64,320,22);_hdrGainMap.state=NSControlStateValueOff;[self addSubview:_hdrGainMap];
    _keepMetadata=[NSButton checkboxWithTitle:(en ? @"Keep Metadata (EXIF)" : @"保留拍摄元数据 (EXIF)") target:self action:@selector(changed:)];
    _keepMetadata.frame=NSMakeRect(97,37,172,22);_keepMetadata.state=NSControlStateValueOn;[self addSubview:_keepMetadata];
    _stripGPS=[NSButton checkboxWithTitle:(en ? @"Strip GPS Location" : @"移除 GPS 位置") target:self action:@selector(changed:)];
    _stripGPS.frame=NSMakeRect(274,37,140,22);_stripGPS.state=NSControlStateValueOn;[self addSubview:_stripGPS];
    _notice=[self label:@"" x:18 y:7 width:416];_notice.font=[NSFont systemFontOfSize:11];
    _notice.textColor=NSColor.secondaryLabelColor;
    if (lastOutputChoice) {
        [self applyChoiceDict:lastOutputChoice];
    }
    [self changed:nil];
    return self;
}
- (void)applyChoiceDict:(NSDictionary*)d {
    if (![d isKindOfClass:NSDictionary.class]) return;
    [_format selectItemAtIndex:std::clamp<NSInteger>([d[@"format"] integerValue], 0, 3)];
    [_space selectItemAtIndex:std::clamp<NSInteger>([d[@"space"] integerValue], 0, 3)];
    [_sizeMode selectItemAtIndex:std::clamp<NSInteger>([d[@"mode"] integerValue], 0, 6)];
    if (d[@"a"]) _dimension.stringValue=[d[@"a"] stringValue];
    if (d[@"b"]) _second.stringValue=[d[@"b"] stringValue];
    if (d[@"quality"]) _quality.integerValue=[d[@"quality"] integerValue];
    if (d[@"enlarge"]) _enlarge.state=[d[@"enlarge"] integerValue] ? NSControlStateValueOn : NSControlStateValueOff;
    if (d[@"hdrGainMap"]) _hdrGainMap.state=[d[@"hdrGainMap"] integerValue] ? NSControlStateValueOn : NSControlStateValueOff;
    if (d[@"keepMetadata"]) _keepMetadata.state=[d[@"keepMetadata"] integerValue] ? NSControlStateValueOn : NSControlStateValueOff;
    if (d[@"stripGPS"]) _stripGPS.state=[d[@"stripGPS"] integerValue] ? NSControlStateValueOn : NSControlStateValueOff;
}
- (void)reloadPresetPopupSelectIndex:(NSInteger)idx {
    const bool en = KomaOutput::isEnglishUI();
    [_preset removeAllItems];
    [_preset addItemWithTitle:(en ? @"Custom" : @"自定义")];
    for (NSDictionary* p in builtinExportPresets(en)) {
        [_preset addItemWithTitle:p[@"name"]];
    }
    for (NSDictionary* p in _customPresets) {
        if ([p[@"name"] isKindOfClass:NSString.class]) {
            [_preset addItemWithTitle:[NSString stringWithFormat:@"★ %@", p[@"name"]]];
        }
    }
    NSInteger clamped = std::clamp<NSInteger>(idx, 0, _preset.numberOfItems - 1);
    [_preset selectItemAtIndex:clamped];
    _delPreset.enabled = (clamped > (NSInteger)builtinExportPresets(en).count);
}
- (void)applyPresetSelected:(id)sender {
    const bool en = KomaOutput::isEnglishUI();
    NSArray* builtins = builtinExportPresets(en);
    NSInteger idx = _preset.indexOfSelectedItem;
    _delPreset.enabled = (idx > (NSInteger)builtins.count);
    if (idx <= 0) return;
    NSDictionary* chosen = nil;
    if (idx <= (NSInteger)builtins.count) {
        chosen = builtins[idx - 1];
    } else {
        NSInteger ci = idx - 1 - (NSInteger)builtins.count;
        if (ci >= 0 && ci < (NSInteger)_customPresets.count) chosen = _customPresets[ci];
    }
    if (chosen) {
        _applyingPreset = YES;
        [self applyChoiceDict:chosen];
        [self changed:_format];
        _applyingPreset = NO;
    }
}
- (void)savePresetClicked:(id)sender {
    const bool en = KomaOutput::isEnglishUI();
    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = en ? @"Save Export Preset" : @"保存为导出配方";
    alert.informativeText = en ? @"Name this reusable delivery configuration:" : @"为当前格式、色彩空间、尺寸与 HDR 设置命名：";
    [alert addButtonWithTitle:en ? @"Save" : @"保存"];
    [alert addButtonWithTitle:en ? @"Cancel" : @"取消"];
    NSTextField* input = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 260, 24)];
    input.placeholderString = en ? @"e.g. Gallery P3 HEIC" : @"例如：画廊展陈 P3 HEIC";
    alert.accessoryView = input;
    if ([alert runModal] != NSAlertFirstButtonReturn) return;
    NSString* name = [input.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (!name.length) return;
    NSDictionary* entry = @{
        @"name": name,
        @"format": @(_format.indexOfSelectedItem),
        @"space": @(_space.indexOfSelectedItem),
        @"mode": @(_sizeMode.indexOfSelectedItem),
        @"quality": @(lround(_quality.doubleValue)),
        @"a": @(_dimension.integerValue),
        @"b": @(_second.integerValue),
        @"enlarge": @(_enlarge.state == NSControlStateValueOn ? 1 : 0),
        @"hdrGainMap": @(_hdrGainMap.state == NSControlStateValueOn ? 1 : 0),
        @"keepMetadata": @(_keepMetadata.state == NSControlStateValueOn ? 1 : 0),
        @"stripGPS": @(_stripGPS.state == NSControlStateValueOn ? 1 : 0),
    };
    NSUInteger existing = [_customPresets indexOfObjectPassingTest:^BOOL(NSDictionary* obj, NSUInteger i, BOOL* stop) {
        return [obj[@"name"] isEqualToString:name];
    }];
    if (existing != NSNotFound) _customPresets[existing] = entry;
    else [_customPresets addObject:entry];
    [NSUserDefaults.standardUserDefaults setObject:_customPresets forKey:@"koma.exportPresets"];
    NSInteger selIdx = 1 + (NSInteger)builtinExportPresets(en).count + (existing != NSNotFound ? (NSInteger)existing : (NSInteger)_customPresets.count - 1);
    [self reloadPresetPopupSelectIndex:selIdx];
}
- (void)deletePresetClicked:(id)sender {
    const bool en = KomaOutput::isEnglishUI();
    NSInteger idx = _preset.indexOfSelectedItem;
    NSInteger ci = idx - 1 - (NSInteger)builtinExportPresets(en).count;
    if (ci < 0 || ci >= (NSInteger)_customPresets.count) return;
    [_customPresets removeObjectAtIndex:ci];
    [NSUserDefaults.standardUserDefaults setObject:_customPresets forKey:@"koma.exportPresets"];
    [self reloadPresetPopupSelectIndex:0];
}
- (NSString*)tagName { return @[@"jpg",@"png",@"tiff16",@"heic"][_format.indexOfSelectedItem]; }
- (NSString*)fileExtension { return @[@"jpg",@"png",@"tif",@"heic"][_format.indexOfSelectedItem]; }
- (void)setExtent:(CGSize)size {
    _extent=size;
    [self validateDimensions];
}
- (NSDictionary*)currentOptions {
    NSInteger mode=_sizeMode.indexOfSelectedItem;
    NSMutableDictionary* s=[@{@"colorSpace":KomaOutput::spaces()[_space.indexOfSelectedItem],
        @"jpegQuality":@(lround(_quality.doubleValue)),
        @"allowUpscale":@(_enlarge.state==NSControlStateValueOn),
        @"hdrGainMap":@(_hdrGainMap.enabled && _hdrGainMap.state==NSControlStateValueOn),
        @"keepMetadata":@(_keepMetadata.state==NSControlStateValueOn),
        @"stripGPS":@(_stripGPS.state==NSControlStateValueOn)} mutableCopy];
    if (mode) s[@[@"",@"longEdge",@"shortEdge",@"width",@"height",@"width",@"percent"][mode]]=@(_dimension.integerValue);
    if (mode==5) s[@"height"]=@(_second.integerValue);
    return s;
}
- (void)changed:(id)sender {
    if (sender != nil && !_applyingPreset && _preset && _preset.indexOfSelectedItem > 0) {
        [_preset selectItemAtIndex:0];
        _delPreset.enabled = NO;
    }
    NSInteger mode=_sizeMode.indexOfSelectedItem;
    if (sender==_sizeMode) {
        if (mode==6) _dimension.stringValue=@"75";
        else if ([_unit.stringValue isEqual:@"%"]) _dimension.stringValue=@"2048";
    }
    if ((!sender || sender==_format) && _panel && ![_panel isKindOfClass:NSOpenPanel.class]) {
        NSString* base=_panel.nameFieldStringValue.stringByDeletingPathExtension;
        _panel.allowedContentTypes=@[@[UTTypeJPEG,UTTypePNG,UTTypeTIFF,UTTypeHEIC][_format.indexOfSelectedItem]];
        if (base.length) _panel.nameFieldStringValue=[base stringByAppendingPathExtension:self.fileExtension];
    }
    _quality.enabled=(_format.indexOfSelectedItem==0 || _format.indexOfSelectedItem==3);
    _hdrGainMap.enabled=_quality.enabled;
    _percent.stringValue=_quality.enabled ? [NSString stringWithFormat:@"%ld%%",(long)lround(_quality.doubleValue)] : (KomaOutput::isEnglishUI() ? @"Lossless" : @"无损");
    _dimension.hidden=_unit.hidden=mode==0;_enlarge.enabled=mode!=0;
    _stripGPS.enabled=(_keepMetadata.state==NSControlStateValueOn);
    _separator.hidden=_second.hidden=mode!=5;
    _unit.stringValue=mode==6?@"%":@"px";
    _unit.frameOrigin=NSMakePoint(mode==5?386:299,123);
    [self validateDimensions];
}
- (BOOL)validateDimensions {
    auto valid=[](NSTextField* field,int hi) {
        NSString* value=field.stringValue;
        return value.length && value.length<=5 && [value rangeOfCharacterFromSet:NSCharacterSet.decimalDigitCharacterSet.invertedSet].location==NSNotFound &&
            field.integerValue>=1 && field.integerValue<=hi;
    };
    NSInteger mode=_sizeMode.indexOfSelectedItem;
    const bool en = KomaOutput::isEnglishUI();
    BOOL ok=!mode || (valid(_dimension,mode==6?400:32768) && (mode!=5 || valid(_second,32768)));
    if (!ok) {
        _notice.stringValue=mode==6
            ? (en ? @"Enter an integer percentage from 1 to 400" : @"请输入 1 至 400 的整数百分比")
            : (en ? @"Enter an integer pixel dimension from 1 to 32768" : @"请输入 1 至 32768 的整数像素值");
    } else if (_extent.width>0 && _extent.height>0) {
        NSDictionary* settings=[self currentOptions];
        auto target=KomaOutput::size(_extent.width,_extent.height,settings);
        NSMutableDictionary* enlarged=[settings mutableCopy];enlarged[@"allowUpscale"]=@YES;
        auto requested=KomaOutput::size(_extent.width,_extent.height,enlarged);
        bool unchanged=target.width==round(_extent.width) && target.height==round(_extent.height);
        ok=!KomaOutput::exceedsLimit(target) || (unchanged && [settings[@"colorSpace"] isEqual:@"sRGB"]);
        NSString* hint=CGSizeEqualToSize(requested,target)
            ? (en ? @"Proportional to framed output" : @"按成片画幅等比输出")
            : (en ? @"Upscaling off · keeps original size" : @"未允许放大，保留原尺寸");
        _notice.stringValue=ok ? [NSString stringWithFormat:(en ? @"Est. %.0f × %.0f px  ·  %@" : @"预计 %.0f × %.0f px  ·  %@"),target.width,target.height,hint]
                                : (en ? @"Output exceeds pixel limit; reduce size or scale." : @"输出过大，请降低像素值或缩放比例。");
    } else {
        _notice.stringValue=mode==6 && _dimension.integerValue>100 && !_enlarge.state
            ? (en ? @"Upscaling off · keeps original size." : @"未允许放大，将保持原始尺寸。")
            : (en ? @"Scales proportionally per framed photo and embeds the selected ICC profile." : @"按每张成片含装裱的尺寸等比缩放，嵌入所选色彩配置。");
    }
    _notice.textColor=ok?NSColor.secondaryLabelColor:NSColor.systemRedColor;
    return ok;
}
- (void)controlTextDidChange:(NSNotification*)note {
    if (!_applyingPreset && _preset && _preset.indexOfSelectedItem > 0) {
        [_preset selectItemAtIndex:0];
        _delPreset.enabled = NO;
    }
    [self validateDimensions];
}
- (BOOL)panel:(id)sender validateURL:(NSURL*)url error:(NSError**)error {
    if ([self validateDimensions]) return YES;
    if (error) *error=[NSError errorWithDomain:@"Koma.Output" code:EINVAL
        userInfo:@{NSLocalizedDescriptionKey:_notice.stringValue}];
    return NO;
}
- (NSDictionary*)settings {
    if (![self validateDimensions]) return nil;
    NSInteger mode=_sizeMode.indexOfSelectedItem;
    NSInteger quality=lround(_quality.doubleValue);
    lastOutputChoice=@{@"format":@(_format.indexOfSelectedItem),@"space":@(_space.indexOfSelectedItem),
        @"mode":@(mode),@"quality":@(quality),@"a":@(_dimension.integerValue),@"b":@(_second.integerValue),
        @"enlarge":@(_enlarge.state),@"hdrGainMap":@(_hdrGainMap.state),
        @"keepMetadata":@(_keepMetadata.state),@"stripGPS":@(_stripGPS.state)};
    return [self currentOptions];
}
@end
