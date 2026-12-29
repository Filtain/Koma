#import "KomaPreview.hpp"
#import "KomaPhoto.hpp"
#import "KomaImageCodec.hpp"

// Accessed by both the decode and render queues. Cache at most one original
// per output gamut and one projected comparison, even when versions change.
NSData* DecodedPreviewEntry::baseJpeg(int version, bool wide) const {
    NSData* __strong& jpeg = wide ? wideOriginal : narrowOriginal;
    int& cachedVersion = wide ? wideVersion : narrowVersion;
    if (jpeg && cachedVersion == version) return jpeg;
    if (linearRgba.empty()) return nil;
    jpeg = encode_original_jpeg(linearRgba.data(),width,height,isRaw,meteredEv(version),version,.88f,nullptr,wide);
    cachedVersion = version;
    return jpeg;
}

NSData* DecodedPreviewEntry::analysisJpeg(int version) const {
    std::lock_guard<std::mutex> lock(compareMutex);
    return baseJpeg(version, false);
}

NSData* DecodedPreviewEntry::original(int version, NSDictionary* corrections) const {
    std::lock_guard<std::mutex> lock(compareMutex);
    const bool wideGamut = version >= 8;
    if (!corrections.count) return baseJpeg(version, wideGamut);
    NSMutableDictionary* geometry=[corrections mutableCopy];
    [geometry removeObjectsForKeys:@[@"spots",@"caRed",@"caBlue"]];
    if (compareVersion==version && [compareSettings isEqual:geometry] && compareJpeg) return compareJpeg;
    KomaPhoto::Plane plane(width,height,geometry);
    if (plane.identity()) return baseJpeg(version, wideGamut);
    compareVersion=version;
    compareSettings=geometry;
    compareJpeg=encode_original_jpeg(linearRgba.data(),width,height,isRaw,meteredEv(version),version,.88f,&plane,wideGamut);
    return compareJpeg;
}

// Crop mode (64) exposes the entire corrected plane for its handles. It
// never changes the saved crop, filmstrip thumbnail or exported image.
NSData* finish_preview(DecodedPreviewEntry& entry,int version,const CFFilmFrameOptions& frame,
                              const float* pixels,CFHistogramData& hist,CFFrameInset& inset,
                              NSData* __strong* original,bool cropMode) {
    const bool wideGamut = version >= 8;
    CFFilmFrameOptions visible=frame;
    if (cropMode) {
        NSMutableDictionary* c=[frame.corrections mutableCopy];
        [c removeObjectsForKeys:@[@"crop",@"aspect"]];
        visible=CFFilmFrameOptions{};
        visible.corrections=c;
    }
    KomaPhoto::Plane plane(entry.width,entry.height,visible.corrections);
    std::unique_ptr<float,decltype(&free)> mapped(nullptr,&free);
    if (!plane.identity()) {
        mapped.reset(KomaPhoto::project(pixels,plane));
        if (!mapped) return nil;
        pixels=mapped.get();
        KomaPhoto::histogram(pixels,plane.width,plane.height,hist,wideGamut ? koma::ColorSpace::DisplayP3 : koma::ColorSpace::SRGB);
    }
    if (original) *original=entry.original(version,visible.corrections);
    return encode_float_srgb_framed_to_jpeg(pixels,plane.width,plane.height,visible,.91f,&inset,
                                            wideGamut ? kCGColorSpaceDisplayP3 : kCGColorSpaceSRGB);
}
