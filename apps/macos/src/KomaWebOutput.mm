#import "KomaWebCommands.hpp"
#include "../../../core/recipes/koma_defaults.gen.hpp"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "KomaCatalog.hpp"
#import "KomaImageCodec.hpp"
#import "KomaOutput.hpp"
#import "KomaOutputView.h"
#import "KomaLutExport.hpp"
#import "KomaExport.hpp"

@implementation ChromaFilmAppDelegate (WebOutput)

- (BOOL)dispatchOutputAction:(NSString*)action body:(NSDictionary*)body {
    if ([action isEqualToString:@"exportFile"]) { [self web_exportFile:body]; return YES; }
    if ([action isEqualToString:@"batchExport"]) { [self web_batchExport:body]; return YES; }
    if ([action isEqualToString:@"cancelBatchExport"]) { [self web_cancelBatchExport:body]; return YES; }
    if ([action isEqualToString:@"previewDiptych"]) { [self web_previewDiptych:body]; return YES; }
    if ([action isEqualToString:@"exportDiptych"]) { [self web_exportDiptych:body]; return YES; }
    if ([action isEqualToString:@"exportContactSheet"]) { [self web_exportContactSheet:body]; return YES; }
    if ([action isEqualToString:@"exportCubeLut"]) { [self web_exportCubeLut:body]; return YES; }
    return NO;
}

- (void)web_exportFile:(NSDictionary*)body {
    if (!self.currentPhotoPath) return;
    if (body[@"photoId"] && ![self.currentPhotoId isEqual:body[@"photoId"]]) {
        [self.bridge callJS:@"onToast" withDict:@{@"message":@"照片已切换，请重新选择导出。"}];
        return;
    }
    [self presentExportDialogWithParams:body];
}

- (void)web_batchExport:(NSDictionary*)body {
    NSArray* pids = body[@"photoIds"];
    NSDictionary* fallbackParams = [body[@"fallbackParams"] isKindOfClass:[NSDictionary class]] ? body[@"fallbackParams"] : @{};
    if ([pids isKindOfClass:[NSArray class]] && pids.count > 0) {
        [self presentBatchExportDialogForPhotoIds:pids fallbackParams:fallbackParams];
    }
}

- (void)web_cancelBatchExport:(NSDictionary*)body {
    _exports.batchCancelRequested.store(true);
}

- (void)web_previewDiptych:(NSDictionary*)body {
    NSString* leftId = [body[@"leftPhotoId"] isKindOfClass:NSString.class] ? body[@"leftPhotoId"] : nil;
    NSString* rightId = [body[@"rightPhotoId"] isKindOfClass:NSString.class] ? body[@"rightPhotoId"] : nil;
    int style = [body[@"style"] intValue];
    double septum = body[@"septum"] ? [body[@"septum"] doubleValue] : 0.022;
    BOOL crop34 = body[@"crop34"] ? [body[@"crop34"] boolValue] : YES;
    if (!leftId.length || !rightId.length) return;
    _exports.submit(^{
        float fmtL = 18.f, fmtR = 18.f;
        std::string ridL, codeL;
        CGImageRef imgL = [self renderPhotoImageForId:leftId fullRes:NO bits16:NO outFormatMm:&fmtL outRecipeId:&ridL outFilmCode:&codeL];
        CGImageRef imgR = [self renderPhotoImageForId:rightId fullRes:NO bits16:NO outFormatMm:&fmtR outRecipeId:nullptr outFilmCode:nullptr];
        if (!imgL || !imgR) {
            if (imgL) CGImageRelease(imgL);
            if (imgR) CGImageRelease(imgR);
            [self.bridge callJS:@"onDiptychPreview" withDict:@{@"ok": @NO, @"message": @"无法渲染半格双联预览"}];
            return;
        }
        CFFilmFrameOptions fopt{};
        fopt.recipe_id = ridL.empty() ? koma::recipes::defaultRecipe : ridL;
        fopt.film_code = codeL.empty() ? "KOMA HALF-FRAME" : codeL;
        fopt.frame_number = 24;
        CGImageRef composed = cf_compose_half_frame_diptych(imgL, imgR, fopt, false, septum, style, crop34);
        CGImageRelease(imgL);
        CGImageRelease(imgR);
        NSData* jpg = composed ? encode_cgimage_to_jpeg(composed, 0.88f) : nil;
        if (composed) CGImageRelease(composed);
        if (!jpg.length) {
            [self.bridge callJS:@"onDiptychPreview" withDict:@{@"ok": @NO, @"message": @"双联预览编码失败"}];
            return;
        }
        NSString* dataUrl = [@"data:image/jpeg;base64," stringByAppendingString:[jpg base64EncodedStringWithOptions:0]];
        [self.bridge callJS:@"onDiptychPreview" withDict:@{@"ok": @YES, @"dataUrl": dataUrl}];
    });
}

- (void)web_exportDiptych:(NSDictionary*)body {
    if (_exports.singleActive || _exports.batchActive || self.catalog.switching || self.catalog.migrating) {
        [self.bridge callJS:@"onToast" withDict:@{@"message": @"请等待当前导出任务完成"}];
        return;
    }
    NSString* leftId = [body[@"leftPhotoId"] isKindOfClass:NSString.class] ? body[@"leftPhotoId"] : nil;
    NSString* rightId = [body[@"rightPhotoId"] isKindOfClass:NSString.class] ? body[@"rightPhotoId"] : nil;
    int style = [body[@"style"] intValue];
    double septum = body[@"septum"] ? [body[@"septum"] doubleValue] : 0.022;
    BOOL crop34 = body[@"crop34"] ? [body[@"crop34"] boolValue] : YES;
    if (!leftId.length || !rightId.length) return;
    NSSavePanel* panel = [NSSavePanel savePanel];
    panel.title = @"导出半格双联拼图";
    panel.nameFieldStringValue = @"Koma_HalfFrame_Diptych.jpg";
    panel.allowedContentTypes = @[UTTypeJPEG, UTTypePNG, UTTypeTIFF];
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSModalResponseOK || !panel.URL) return;
        NSURL* targetURL = panel.URL;
        NSString* ext = targetURL.pathExtension.lowercaseString;
        NSString* fmtTag = [ext isEqualToString:@"png"] ? @"png"
                         : (([ext isEqualToString:@"tif"] || [ext isEqualToString:@"tiff"]) ? @"tiff16" : @"jpg");
        BOOL bits16 = [fmtTag isEqualToString:@"tiff16"];
        self->_exports.singleActive = true;
        [self.bridge callJS:@"onToast" withDict:@{@"message": @"正在高分辨率冲印半格双联…"}];
        _exports.submit(^{
            std::string ridL, codeL;
            CGImageRef imgL = [self renderPhotoImageForId:leftId fullRes:YES bits16:bits16 outFormatMm:nullptr outRecipeId:&ridL outFilmCode:&codeL];
            CGImageRef imgR = [self renderPhotoImageForId:rightId fullRes:YES bits16:bits16 outFormatMm:nullptr outRecipeId:nullptr outFilmCode:nullptr];
            if (!imgL || !imgR) {
                if (imgL) CGImageRelease(imgL);
                if (imgR) CGImageRelease(imgR);
                dispatch_async(dispatch_get_main_queue(), ^{ self->_exports.singleActive = false; });
                [self.bridge callJS:@"onToast" withDict:@{@"message": @"半格双联渲染失败，请检查原片是否在线"}];
                return;
            }
            CFFilmFrameOptions fopt{};
            fopt.recipe_id = ridL.empty() ? koma::recipes::defaultRecipe : ridL;
            fopt.film_code = codeL.empty() ? "KOMA HALF-FRAME" : codeL;
            fopt.frame_number = 24;
            CGImageRef composed = cf_compose_half_frame_diptych(imgL, imgR, fopt, bits16, septum, style, crop34);
            CGImageRelease(imgL);
            CGImageRelease(imgR);
            NSURL* saved = nil;
            ExportDestination dest(targetURL.URLByDeletingLastPathComponent);
            bool ok = composed && save_cgimage_to_url(composed, targetURL, fmtTag, &saved, &dest, 0.95);
            if (composed) CGImageRelease(composed);
            dispatch_async(dispatch_get_main_queue(), ^{ self->_exports.singleActive = false; });
            [self.bridge callJS:@"onToast" withDict:@{@"message": ok
                ? [NSString stringWithFormat:@"已导出半格双联：%@", saved.lastPathComponent]
                : dest.message()}];
        });
    }];
}

- (void)web_exportContactSheet:(NSDictionary*)body {
    if (_exports.singleActive || _exports.batchActive || self.catalog.switching || self.catalog.migrating) {
        [self.bridge callJS:@"onToast" withDict:@{@"message": @"请等待当前导出任务完成"}];
        return;
    }
    NSArray* pids = [body[@"photoIds"] isKindOfClass:NSArray.class] ? body[@"photoIds"] : nil;
    NSString* title = [body[@"title"] isKindOfClass:NSString.class] ? body[@"title"] : @"KOMA LIGHT TABLE · CONTACT SHEET";
    int theme = [body[@"theme"] intValue];
    if (!pids.count) return;
    NSSavePanel* panel = [NSSavePanel savePanel];
    panel.title = @"导出物理比例灯箱接触印相表";
    panel.nameFieldStringValue = @"Koma_ContactSheet.jpg";
    panel.allowedContentTypes = @[UTTypeJPEG, UTTypePNG, UTTypeTIFF];
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSModalResponseOK || !panel.URL) return;
        NSURL* targetURL = panel.URL;
        NSString* ext = targetURL.pathExtension.lowercaseString;
        NSString* fmtTag = [ext isEqualToString:@"png"] ? @"png"
                         : (([ext isEqualToString:@"tif"] || [ext isEqualToString:@"tiff"]) ? @"tiff16" : @"jpg");
        BOOL bits16 = [fmtTag isEqualToString:@"tiff16"];
        NSArray* capped = pids.count > 48 ? [pids subarrayWithRange:NSMakeRange(0, 48)] : pids;
        self->_exports.singleActive = true;
        self->_exports.batchCancelRequested.store(false);
        [self.bridge callJS:@"onToast" withDict:@{@"message": [NSString stringWithFormat:@"正在冲印 %lu 张接触印相表…", (unsigned long)capped.count]}];
        _exports.submit(^{
            NSMutableArray* items = [NSMutableArray arrayWithCapacity:capped.count];
            std::vector<CGImageRef> owned;
            owned.reserve(capped.count);
            for (NSUInteger i = 0; i < capped.count; ++i) @autoreleasepool {
                if (self->_exports.batchCancelRequested.load()) break;
                NSString* pid = capped[i];
                if (![pid isKindOfClass:NSString.class]) continue;
                float fmtMm = 36.f;
                std::string code;
                CGImageRef img = [self renderPhotoImageForId:pid fullRes:NO bits16:bits16 outFormatMm:&fmtMm outRecipeId:nullptr outFilmCode:&code];
                if (!img) continue;
                owned.push_back(img);
                [items addObject:@{
                    @"image": (__bridge id)img,
                    @"formatMm": @(fmtMm),
                    @"frameNum": @(i + 1),
                    @"label": code.empty() ? @"KOMA" : [NSString stringWithUTF8String:code.c_str()],
                }];
            }
            CGImageRef sheet = (!self->_exports.batchCancelRequested.load() && items.count)
                ? cf_render_contact_sheet(items, title, theme, bits16) : nullptr;
            for (CGImageRef r : owned) CGImageRelease(r);
            NSURL* saved = nil;
            ExportDestination dest(targetURL.URLByDeletingLastPathComponent);
            bool ok = sheet && save_cgimage_to_url(sheet, targetURL, fmtTag, &saved, &dest, 0.95);
            if (sheet) CGImageRelease(sheet);
            dispatch_async(dispatch_get_main_queue(), ^{ self->_exports.singleActive = false; });
            [self.bridge callJS:@"onToast" withDict:@{@"message": ok
                ? [NSString stringWithFormat:@"已导出灯箱接触印相表：%@", saved.lastPathComponent]
                : (self->_exports.batchCancelRequested.load() ? @"已取消接触印相表导出" : dest.message())}];
        });
    }];
}

- (void)web_exportCubeLut:(NSDictionary*)body {
    NSDictionary* editDict = [body[@"edit"] isKindOfClass:NSDictionary.class] ? body[@"edit"] : nil;
    if (!editDict || _exports.singleActive || _exports.batchActive || self.catalog.switching || self.catalog.migrating) return;
    const BOOL en = [[self activeLanguage] isEqualToString:@"en"];
    NSString* filmCode = [editDict[@"filmCode"] isKindOfClass:NSString.class] ? editDict[@"filmCode"] : @"Koma_Look";
    NSMutableCharacterSet* bad = [NSMutableCharacterSet characterSetWithCharactersInString:@"/\\:*?\"<>| "];
    NSString* stem = [[filmCode componentsSeparatedByCharactersInSet:bad] componentsJoinedByString:@"_"];
    if (!stem.length) stem = @"Koma_Look";

    NSSavePanel* panel = [NSSavePanel savePanel];
    panel.title = en ? @"Export 3D LUT (.cube)" : @"导出 3D LUT (.cube)";
    panel.nameFieldStringValue = [NSString stringWithFormat:@"%@.cube", stem];
    panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"cube"] ?: UTTypePlainText];

    NSView* acc = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 360, 68)];
    NSTextField* l1 = [NSTextField labelWithString:(en ? @"Grid Size" : @"网格精度")];
    l1.frame = NSMakeRect(12, 38, 80, 20);
    [acc addSubview:l1];
    NSPopUpButton* sizePop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(96, 33, 248, 28) pullsDown:NO];
    [sizePop addItemsWithTitles:(en ? @[@"33³ Standard (Camera / DaVinci)", @"65³ High Precision (Cinema)"]
                                    : @[@"33³ 标准（相机机身 / 达芬奇通用）", @"65³ 高精度（电影后期）"])];
    [acc addSubview:sizePop];

    NSTextField* l2 = [NSTextField labelWithString:(en ? @"Color Space" : @"色彩空间")];
    l2.frame = NSMakeRect(12, 8, 80, 20);
    [acc addSubview:l2];
    NSPopUpButton* csPop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(96, 3, 248, 28) pullsDown:NO];
    [csPop addItemsWithTitles:@[@"sRGB / Rec.709", @"Display P3"]];
    [acc addSubview:csPop];
    panel.accessoryView = acc;

    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse resp) {
        if (resp != NSModalResponseOK || !panel.URL) return;
        NSURL* targetURL = panel.URL;
        int lutSize = (sizePop.indexOfSelectedItem == 1) ? 65 : 33;
        NSString* csName = (csPop.indexOfSelectedItem == 1) ? @"displayP3" : @"sRGB";
        self->_exports.singleActive = true;
        _exports.submit(^{
            char initError[256]{};
            NSString* errMsg = nil;
            NSData* cubeData = nil;
            auto& session = self->_exports.session;
            if (session.open(self.resourceRoot, initError, sizeof(initError))) {
                cubeData = KomaLutExport::bake_cube_lut(session.engine, session.loadedRecipeId, editDict, lutSize, csName, filmCode, &errMsg);
            }
            BOOL ok = cubeData.length > 0 && [cubeData writeToURL:targetURL atomically:YES];
            dispatch_async(dispatch_get_main_queue(), ^{ self->_exports.singleActive = false; });
            [self.bridge callJS:@"onToast" withDict:@{@"message": ok
                ? [NSString stringWithFormat:(en ? @"Exported %d³ 3D LUT: %@" : @"已导出 %d³ 3D LUT：%@"), lutSize, targetURL.lastPathComponent]
                : (errMsg ?: (en ? @"Failed to export .cube LUT" : @"导出 .cube LUT 失败"))}];
        });
    }];
}

@end
