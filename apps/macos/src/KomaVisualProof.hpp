#pragma once
#import <Cocoa/Cocoa.h>
namespace KomaReferenceMatch { struct ImageStats; }

namespace KomaVisualProof {
CGImageRef resize_if_needed(CGImageRef src, size_t maxEdge);
CGImageRef render_crop(CGImageRef src, NSArray* roi, size_t maxEdge = 1600);
CGImageRef render_side_by_side(CGImageRef leftImg, CGImageRef rightImg,
                                      NSString* leftLabel, NSString* rightLabel,
                                      size_t maxTotalWidth = 1600);
CGImageRef render_with_scopes_hud(CGImageRef mainImg, const KomaReferenceMatch::ImageStats& st,
                                         double shadowClipPct, double highlightClipPct,
                                         size_t maxEdge = 1600);
} // namespace KomaVisualProof
