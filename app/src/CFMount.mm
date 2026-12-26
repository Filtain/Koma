#import "CFFilmFrame.hpp"
#import "KomaLensDB.hpp"
#import <Cocoa/Cocoa.h>
#import <CoreImage/CoreImage.h>
#import <ImageIO/ImageIO.h>
#include <algorithm>
#include <array>
#include <cmath>

static NSString* clean(id raw) {
    if (![raw isKindOfClass:NSString.class]) return @"";
    NSString* text = [raw stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    return [[text componentsSeparatedByCharactersInSet:NSCharacterSet.controlCharacterSet] componentsJoinedByString:@" "];
}

NSDictionary* cf_photo_metadata(NSString* path) {
    if (!path.length) return @{};
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:path], nullptr);
    if (!src) return @{};
    NSDictionary* p = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(src, 0, nullptr));
    CFRelease(src);
    NSDictionary* t = p[(__bridge NSString*)kCGImagePropertyTIFFDictionary];
    NSDictionary* e = p[(__bridge NSString*)kCGImagePropertyExifDictionary];
    NSDictionary* aux = p[(__bridge NSString*)kCGImagePropertyExifAuxDictionary];
    NSMutableDictionary* data = [NSMutableDictionary dictionary];
    NSString* make = clean(t[@"Make"]), *model = clean(t[@"Model"]);
    if (make.length && ![model.lowercaseString hasPrefix:make.lowercaseString])
        model = clean([NSString stringWithFormat:@"%@ %@", make, model]);
    if (model.length) data[@"camera"] = model;
    NSString* lens = clean(e[@"LensModel"]);
    if (!lens.length) lens = clean(aux[(__bridge NSString*)kCGImagePropertyExifAuxLensModel]);
    if (lens.length) data[@"lens"] = lens;
    double mm = [e[@"FocalLength"] doubleValue], f = [e[@"FNumber"] doubleValue];
    double time = [e[@"ExposureTime"] doubleValue];
    id iso = e[@"ISOSpeedRatings"] ?: e[@"PhotographicSensitivity"];
    if ([iso isKindOfClass:NSArray.class]) iso = [iso firstObject];
    if (mm > 0) {
        data[@"focal"] = [NSString stringWithFormat:@"%.4gmm", mm];
        data[@"focalMm"] = @(mm);
    }
    if (f > 0) {
        data[@"aperture"] = [NSString stringWithFormat:@"f/%.1f", f];
        data[@"fNumber"] = @(f);
    }
    data[@"lensProfile"] = KomaLensDB::match(data[@"camera"], data[@"lens"], mm, f);
    if (time > 0) data[@"shutter"] = time <= .25 && fabs(1/time-round(1/time)) < .05
        ? [NSString stringWithFormat:@"1/%.0fs", 1/time] : [NSString stringWithFormat:@"%.3gs", time];
    if ([iso integerValue] > 0) data[@"iso"] = [NSString stringWithFormat:@"ISO %ld", (long)[iso integerValue]];
    // Never substitute the file's modification time for a capture date.
    NSString* date = clean(e[@"DateTimeOriginal"]);
    if (!date.length) date = clean(e[@"DateTimeDigitized"]);
    if (date.length >= 10 && [date intValue] > 0)
        data[@"date"] = [[date substringToIndex:10] stringByReplacingOccurrencesOfString:@":" withString:@"."];
    return data;
}

namespace {
using RGB = std::array<double,3>;
double luma(RGB x) { return .2126*x[0]+.7152*x[1]+.0722*x[2]; }
double distance2(RGB x, RGB y) {
    double a=x[0]-y[0], b=x[1]-y[1], c=x[2]-y[2];
    return a*a+b*b+c*c;
}

// Cluster the finished print, before adding the paper or lettering.
std::array<RGB,5> palette(CGImageRef image) {
    constexpr int N = 64;
    uint8_t bytes[N*N*4]{};
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef thumb = CGBitmapContextCreate(bytes,N,N,8,N*4,space,kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    if (!thumb) return {};
    CGContextSetInterpolationQuality(thumb,kCGInterpolationHigh);
    CGContextDrawImage(thumb,CGRectMake(0,0,N,N),image);
    CGContextRelease(thumb);
    std::array<RGB,N*N> samples;
    for (int i=0;i<N*N;i++) for (int j=0;j<3;j++) samples[i][j]=bytes[4*i+j]/255.;
    auto darker=[](RGB a,RGB b){return luma(a)<luma(b);};
    std::sort(samples.begin(),samples.end(),darker);
    std::array<RGB,5> colors{};
    for (int i=0;i<5;i++) colors[i]=samples[(2*i+1)*N*N/10];
    for (int pass=0;pass<10;pass++) {
        std::array<RGB,5> sum{};
        int count[5]{};
        for (RGB pixel:samples) {
            int k=0;
            for (int i=1;i<5;i++) if (distance2(pixel,colors[i])<distance2(pixel,colors[k])) k=i;
            count[k]++;
            for (int j=0;j<3;j++) sum[k][j]+=pixel[j];
        }
        for (int i=0;i<5;i++) if (count[i]) for (int j=0;j<3;j++) colors[i][j]=sum[i][j]/count[i];
    }
    std::sort(colors.begin(),colors.end(),darker);
    return colors;
}

// Blur at a bounded working size. Clamp edges so dark seams cannot bleed into the mat.
void backdrop(CGContextRef ctx, CGImageRef image, CGRect canvas, double radius,
              CGColorSpaceRef canvasSpace, bool bits16) {
    static CIContext* ci = [CIContext contextWithOptions:@{kCIContextCacheIntermediates:@NO}];
    CIImage* src = [CIImage imageWithCGImage:image];
    double w=canvas.size.width, h=canvas.size.height;
    double scale=std::min(1.,900./std::max(w,h));
    double zoom=std::max(w/src.extent.size.width,h/src.extent.size.height)*scale;
    src=[src imageByApplyingTransform:CGAffineTransformMakeScale(zoom,zoom)];
    CGRect area=CGRectMake((src.extent.size.width-w*scale)*.5,(src.extent.size.height-h*scale)*.5,w*scale,h*scale);
    CIImage* blur=[[src imageByClampingToExtent] imageByApplyingGaussianBlurWithSigma:radius*scale];
    CGImageRef bg=[ci createCGImage:blur
                           fromRect:area
                             format:(bits16 ? kCIFormatRGBA16 : kCIFormatRGBA8)
                         colorSpace:canvasSpace];
    if (bg) {
        CGContextDrawImage(ctx,canvas,bg);
        CGImageRelease(bg);
    }
    cf_set_srgb_fill(ctx,.025,.03,.05,.19);
    CGContextFillRect(ctx,canvas);
}

NSArray<NSString*>* caption(const CFFilmFrameOptions& opt) {
    NSDictionary* m=opt.mount;
    NSString* mode=m[@"mode"] ?: @"off";
    if ([mode isEqual:@"off"]) return @[];
    NSDictionary* overrides=m[@"values"];
    auto value = [&](NSString* key) -> NSString* {
        if ([mode isEqual:@"custom"] && ![m[@"fields"] containsObject:key]) return @"";
        if ([mode isEqual:@"compact"] && ![@[@"camera",@"focal"] containsObject:key]) return @"";
        if ([mode isEqual:@"full"] && [@[@"date",@"signature"] containsObject:key]) return @"";
        if ([key isEqual:@"recipe"]) return [mode isEqual:@"custom"] ? @(opt.film_code.c_str()) : @"";
        NSString* manual=clean(overrides[key]);
        return manual.length ? manual : clean(opt.metadata[key]);
    };
    auto joined = [&](NSArray* keys,NSString* separator) {
        NSMutableArray* parts=[NSMutableArray array];
        for (NSString* key in keys) {
            NSString* v=value(key);
            if (v.length) [parts addObject:v];
        }
        return [parts componentsJoinedByString:separator];
    };
    if ([mode isEqual:@"compact"]) {
        NSString* line=joined(@[@"camera",@"focal"],@"   ·   ");
        return line.length ? @[line] : @[];
    }
    NSMutableArray* rows=[NSMutableArray array];
    for (NSString* line in @[value(@"camera"),value(@"lens"),
            joined(@[@"focal",@"aperture",@"shutter",@"iso"],@"   "),
            joined(@[@"date",@"recipe",@"signature"],@"   ·   ")]) {
        if (line.length) [rows addObject:line];
    }
    return rows;
}

void label(NSString* text,CGRect box,double size,NSColor* ink,NSString* font,NSString* align,bool title) {
    NSFont* face=nil;
    if ([font isEqual:@"serif"]) face=[NSFont fontWithName:title?@"Georgia-Bold":@"Georgia" size:size];
    else if ([font isEqual:@"script"]) face=[NSFont fontWithName:@"SnellRoundhand" size:size];
    else if ([font isEqual:@"mono"]) face=[NSFont monospacedSystemFontOfSize:size weight:NSFontWeightMedium];
    if (!face) face=[NSFont systemFontOfSize:size weight:title?NSFontWeightSemibold:NSFontWeightRegular];
    NSDictionary* attr=@{NSFontAttributeName:face,NSForegroundColorAttributeName:ink};
    NSSize measured=[text sizeWithAttributes:attr];
    double scale=std::min({1.,box.size.width/std::max(1.,measured.width),box.size.height/std::max(1.,measured.height)});
    double offset=[align isEqual:@"left"]?0:([align isEqual:@"right"]?1:.5);
    CGContextRef ctx=NSGraphicsContext.currentContext.CGContext;
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx,box.origin.x+(box.size.width-measured.width*scale)*offset,
                          CGRectGetMidY(box)-measured.height*scale*.5);
    CGContextScaleCTM(ctx,scale,scale);
    [text drawAtPoint:NSZeroPoint withAttributes:attr];
    CGContextRestoreGState(ctx);
}
double mount_setting(NSDictionary* m,NSString* key,double fallback,double low,double high) {
    return m[key] ? std::clamp([m[key] doubleValue],low,high) : fallback;
}

struct MountLayout {
    bool blur,film,gear,instant,chips,split;
    NSArray<NSString*>* rows;
    double unit,pad,size,lineHeight,textHeight,swatches,bottom,cw,ch;
};

MountLayout mount_layout(double w,double h,const CFFilmFrameOptions& opt) {
    NSDictionary* m=opt.mount;
    NSString* style=m[@"style"];
    bool blur=[style isEqual:@"blur"], film=[style isEqual:@"film"], gear=[style isEqual:@"gear"];
    bool instant=[style isEqual:@"instant"], chips=[style isEqual:@"palette"];
    NSArray<NSString*>* rows=caption(opt);
    bool split=gear && rows.count>1 && [m[@"align"] ?: @"auto" isEqual:@"auto"];
    double unit=std::min(w,h)/100.;
    double pad=film?0:round(unit*mount_setting(m,@"width",blur?15:gear?0:instant?6:chips?5:8,0,30));
    double size=unit*mount_setting(m,@"size",100,65,155)/100.;
    double lineHeight=4.6*size;
    double textHeight=rows.count ? (rows.count-split)*lineHeight+4.2*unit : 0;
    double swatches=chips?10*unit:0;
    double bottom=std::max(instant?22*unit:pad, textHeight+swatches+(blur && rows.count?4*unit:0));
    if (chips) bottom=swatches+std::max(pad,textHeight);
    if (gear && !rows.count && !pad) pad=bottom=round(unit*2);
    double cw=w+2*pad, ch=h+pad+ceil(bottom);
    double ratio=[@{@"1:1":@1,@"3:4":@.75,@"4:5":@.8,@"9:16":@.5625,@"original":@(w/h)}[m[@"ratio"] ?: @""] doubleValue];
    if (ratio>0) {
        if (cw/ch>ratio) ch=round(cw/ratio);
        else cw=round(ch*ratio);
    }
    return {blur,film,gear,instant,chips,split,rows,unit,pad,size,lineHeight,textHeight,swatches,bottom,cw,ch};
}
} // namespace

CGSize cf_mount_extent(CGSize input,const CFFilmFrameOptions& opt) {
    auto layout=mount_layout(input.width,input.height,opt);
    return CGSizeMake(layout.cw,layout.ch);
}

CGImageRef cf_mount_photo(CGImageRef photo,const CFFilmFrameOptions& opt,bool bits16,CFFrameInset* inset) {
    NSDictionary* m=opt.mount;
    double w=CGImageGetWidth(photo), h=CGImageGetHeight(photo);
    auto [blur,film,gear,instant,chips,split,rows,unit,pad,size,lineHeight,textHeight,swatches,bottom,cw,ch]=mount_layout(w,h,opt);
    if (cw==w && ch==h) return CGImageRetain(photo);
    // Keep the original photo at native resolution. Only the surrounding canvas grows.
    double x=floor((cw-w)/2), top=floor((ch-h+pad-ceil(bottom))/2);
    CGRect inner=CGRectMake(x,ch-h-top,w,h), canvas=CGRectMake(0,0,cw,ch);
    CGColorSpaceRef cs=nullptr;
    CGContextRef ctx=cf_create_canvas_context(size_t(cw),size_t(ch),bits16,photo,&cs);
    if (!ctx) return nullptr;
    unsigned hex=film?0x161513:gear?0x191a1b:instant?0xf9f6ed:chips?0xeff1f3:0xffffff;
    NSString* color=clean(m[@"color"]);
    if (!blur && !film && color.length==7 && [color hasPrefix:@"#"])
        [[NSScanner scannerWithString:[color substringFromIndex:1]] scanHexInt:&hex];
    RGB rgb={((hex>>16)&255)/255.,((hex>>8)&255)/255.,(hex&255)/255.};
    cf_set_srgb_fill(ctx,rgb[0],rgb[1],rgb[2],1);
    CGContextFillRect(ctx,canvas);
    if (blur) {
        backdrop(ctx,photo,canvas,mount_setting(m,@"blur",4,.5,12)*unit,cs,bits16);
        if (rows.count) {
            CGFloat stops[]={0,1};
            CGFloat fade[]={0,0,0,.52, 0,0,0,0};
            CGGradientRef gradient=CGGradientCreateWithColorComponents(cs,fade,stops,2);
            CGContextDrawLinearGradient(ctx,gradient,CGPointZero,CGPointMake(0,inner.origin.y+unit*10),0);
            CGGradientRelease(gradient);
        }
    }
    double radius=film?0:mount_setting(m,@"radius",blur?1.6:0,0,12)*unit;
    double opacity=film?0:mount_setting(m,@"shadow",blur?50:0,0,90)/100.;
    CGPathRef outline=CGPathCreateWithRoundedRect(inner,radius,radius,nullptr);
    if (opacity>0) {
        CGContextSaveGState(ctx);
        CGColorRef shade=cf_create_srgb_color(0,0,0,opacity);
        CGContextSetShadowWithColor(ctx,CGSizeMake(0,-unit),3.6*unit,shade);
        CGColorRelease(shade);
        cf_set_srgb_fill(ctx,0,0,0,1);
        CGContextAddPath(ctx,outline);
        CGContextFillPath(ctx);
        CGContextRestoreGState(ctx);
    }
    CGContextSaveGState(ctx);
    CGContextAddPath(ctx,outline);
    CGContextClip(ctx);
    CGPathRelease(outline);
    CGContextDrawImage(ctx,inner,photo);
    CGContextRestoreGState(ctx);
    if (chips) {
        auto colors=palette(photo);
        for (int i=0;i<5;i++) {
            RGB c=colors[i];
            cf_set_srgb_fill(ctx,c[0],c[1],c[2],1);
            double a=round(i*w/5.), b=round((i+1)*w/5.);
            CGContextFillRect(ctx,CGRectMake(x+a,inner.origin.y-swatches,b-a,6.5*unit));
        }
    }
    if (rows.count) {
        CGContextSaveGState(ctx);
        [NSGraphicsContext saveGraphicsState];
        [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO]];
        NSColor* ink=film?[NSColor colorWithSRGBRed:.94 green:.68 blue:.32 alpha:1]:
            (blur || luma(rgb)<.53
                ? [NSColor colorWithSRGBRed:1 green:1 blue:1 alpha:1]
                : [NSColor colorWithSRGBRed:.12 green:.12 blue:.12 alpha:1]);
        if (blur) {
            CGColorRef shade=cf_create_srgb_color(0,0,0,.68);
            CGContextSetShadowWithColor(ctx,CGSizeMake(0,-unit*.12),unit*.46,shade);
            CGColorRelease(shade);
        }
        NSString* align=m[@"align"] ?: @"auto", *font=m[@"font"] ?: @"auto";
        double mid=inner.origin.y-swatches-(bottom-swatches)/2.;
        double margin=gear?4*unit:2*unit;
        double left=x+margin, span=w-2*margin;
        if (split) {
            label(rows[0],CGRectMake(left,mid-4*size,.4*span,8*size),4.8*size,ink,
                  [font isEqual:@"auto"]?@"sans":font,@"left",true);
            CGContextSetFillColorWithColor(ctx,[ink colorWithAlphaComponent:.5].CGColor);
            CGContextFillRect(ctx,CGRectMake(left+.43*span,mid-textHeight*.3,std::max(1.,.12*unit),textHeight*.6));
            left+=.46*span;
            span*=.54;
            align=@"left";
        }
        for (NSUInteger i=split;i<rows.count;i++) {
            double y=mid+((rows.count+split-1)*.5-i)*lineHeight;
            bool title=i==0;
            NSString* face=font;
            if ([font isEqual:@"auto"]) face=title && blur?@"serif":title && instant?@"script":
                (blur || film || chips)?@"mono":@"sans";
            label(rows[i],CGRectMake(left,y-lineHeight*.5,span,lineHeight),
                  (title?(instant?4.7:3.55):gear?2.35:2.86)*size,ink,face,align,title);
        }
        [NSGraphicsContext restoreGraphicsState];
        CGContextRestoreGState(ctx);
    }
    if (inset) {
        CFFrameInset prior=*inset;
        inset->left=(x+w*prior.left)/cw;
        inset->right=(cw-w-x+w*prior.right)/cw;
        inset->top=(top+h*prior.top)/ch;
        inset->bottom=(inner.origin.y+h*prior.bottom)/ch;
    }
    CGImageRef result=CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    return result;
}
