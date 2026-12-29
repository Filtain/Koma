#pragma once
#import <Cocoa/Cocoa.h>
#import "CFFilmFrame.hpp"
#import "KomaDevelopOptions.hpp"
#import "KomaMasks.hpp"
#include <string>
#include <vector>

struct ExportDestination;
namespace KomaPhoto { struct Plane; }
using koma::edit::originalProfile;


struct KomaSceneHdrMap {
    std::vector<float> headroom; // per-pixel scene-referred linear highlight boost [1.0 .. 3.2]
    uint32_t width = 0;
    uint32_t height = 0;
    float maxHeadroom = 2.4f;
    CFFrameInset inset{};        // normalized inner photo rect inside mounted/framed output
    bool valid() const { return width > 0 && height > 0 && headroom.size() == size_t(width) * height; }
};


bool valid_grade_presets(NSArray* list);
NSArray* read_grade_presets(NSString* root);
int render_grade_to_srgb(CFEngineRef eng, int version, const CFGradingOptions* grade,
                                float* out_srgb, CFHistogramData* out_hist, double* out_grade_ms);
int render_grade_to_display(CFEngineRef eng, int version, const CFGradingOptions* grade,
                                   CFSoftProofMode softProof,
                                   float* out_rgba, CFHistogramData* out_hist, double* out_grade_ms);
CFSoftProofMode parse_soft_proof_mode(NSString* mode);
void parse_grading_options(NSDictionary* gdict, KomaGradeOptions* out);
NSDictionary* histogram_to_dict(const CFHistogramData& h);
NSData* encode_float_srgb_to_jpeg(const float* rgba, uint32_t w, uint32_t h,
                                         float quality = 0.92f, CFStringRef colorSpaceName = kCGColorSpaceSRGB);
NSData* encode_original_jpeg(
    const float* lin_rgba,
    uint32_t w,
    uint32_t h,
    int is_raw,
    float auto_ev,
    int version,
    float quality = 0.88f,
    const KomaPhoto::Plane* projection = nullptr,
    bool wideGamut = false
);
NSData* encode_cgimage_to_jpeg(CGImageRef cg, float quality = 0.92f);
NSDictionary* frame_inset_to_dict(const CFFrameInset& ins);
int render_version(NSDictionary* edit);
bool jpeg_disabled(NSDictionary* edit);
NSString* stock_calibration(NSString* rid, bool autoGrade);
NSDictionary* default_film_edit(bool disabled);
std::string profile_for_edit(NSDictionary* edit);
std::string frame_stock_id(const std::string& profile);
KomaDevelopOptions develop_options(NSDictionary* params, float baseEv);
CFDarkroomOptions darkroom_options(NSDictionary* edit);
std::string make_frame_cache_key(const std::string& pid,
                                        const std::string& recipeId,
                                        const KomaDevelopOptions& dev,
                                        const CFDarkroomOptions& dark,
                                        const KomaGradeOptions& g,
                                        const CFFilmFrameOptions& fopt,
                                        int renderVersion, bool jpegDisabled,
                                        CFSoftProofMode softProof = CF_SOFT_PROOF_NONE,
                                        uint32_t frameW = 0, uint32_t frameH = 0);
CGImageRef create_cgimage_from_srgb_float(const float* rgba, uint32_t w, uint32_t h, bool bits16,
                                                 CFStringRef colorSpaceName = kCGColorSpaceSRGB);
NSData* encode_float_srgb_framed_to_jpeg(const float* rgba,
                                                uint32_t w,
                                                uint32_t h,
                                                const CFFilmFrameOptions& fopt,
                                                float quality,
                                                CFFrameInset* outInset,
                                                CFStringRef colorSpaceName = kCGColorSpaceSRGB);
std::pair<size_t,size_t> legacy_mat_padding(size_t shortEdge);
CGImageRef create_matted_cgimage(
    CGImageRef photo,
    NSString* filmCode,
    NSString* rightCaption,
    bool bits16
);
KomaSceneHdrMap build_scene_hdr_headroom_map(const float* linRgba, uint32_t w, uint32_t h,
                                                    float totalEv, const KomaPhoto::Plane& plane, int version);
bool save_cgimage_to_url(CGImageRef img, NSURL* url, NSString* formatTag, NSURL* __strong* saved = nullptr, ExportDestination* expected=nullptr, double quality=.95, NSString* sourcePath = nil, BOOL keepMetadata = YES, BOOL stripGPS = YES, BOOL hdrGainMap = NO, const KomaSceneHdrMap* sceneHdr = nullptr);
int raw_preview(NSString* path, NSString* cache, bool readOnly,
                       float** pixels, uint32_t* width, uint32_t* height);
