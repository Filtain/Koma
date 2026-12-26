#import "CFFilmFrame.hpp"

#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

enum class StockEdgeKind {
    KodakC41,
    FujiC41,
    CinemaECN2,
    SlideE6,
    Kodachrome,
    KodakBW,
    IlfordBW,
    FujiBW,
    AltC41,
};

struct StockEdgeSpec {
    std::string top_stamp;      // Primary manufacturer edge imprint
    std::string bottom_stamp;   // Secondary code / emulsion / Keykode prefix
    std::string sheet_stamp;    // 4x5 sheet film rebate stamp
    StockEdgeKind kind;
    bool is_bw;
    bool is_positive;
    int notch_pattern;          // 0=Kodak V-V-U, 1=Fuji Sq-V, 2=Ilford U-U, 3=Kodak Tri-V, 4=Fuji Double-V
};

static const std::unordered_map<std::string, StockEdgeSpec>& stock_edge_table() {
    static const std::unordered_map<std::string, StockEdgeSpec> kTable = {
        // Kodak C-41 Color Negative
        {"portra400_documentary", {"KODAK 400 PORTRA",        "400 PORTRA  EP  7041",    "KODAK PORTRA 400  4×5",       StockEdgeKind::KodakC41,   false, false, 0}},
        {"portra160_portrait",    {"KODAK 160 PORTRA",        "160 PORTRA  EP  7012",    "KODAK PORTRA 160  4×5",       StockEdgeKind::KodakC41,   false, false, 0}},
        {"portra800_warm",        {"KODAK 800 PORTRA",        "800 PORTRA  EP  7083",    "KODAK PORTRA 800  4×5",       StockEdgeKind::KodakC41,   false, false, 0}},
        {"gold200_vintage",       {"KODAK 200-7",             "KODAK GOLD 200  GB 200",  "KODAK GOLD 200  4×5",         StockEdgeKind::KodakC41,   false, false, 0}},
        {"ektar100_vivid",        {"KODAK EKTAR 100",         "EKTAR 100  EF  5018",     "KODAK EKTAR 100  4×5",        StockEdgeKind::KodakC41,   false, false, 3}},
        {"ultramax400_street",    {"KODAK GC 400-8",          "KODAK ULTRAMAX 400",      "KODAK ULTRAMAX 400  4×5",     StockEdgeKind::KodakC41,   false, false, 0}},
        {"colorplus200_retro",    {"KODAK 200-6",             "COLORPLUS 200  VR 200",   "KODAK COLORPLUS 200  4×5",    StockEdgeKind::KodakC41,   false, false, 0}},
        {"proimage100_sunny",     {"KODAK PROIMAGE 100",      "PRO IMAGE 100  100-4",    "KODAK PRO IMAGE 100  4×5",    StockEdgeKind::KodakC41,   false, false, 0}},

        // Fujifilm C-41 Color Negative
        {"pro400h_airy",          {"FUJI PRO 400H",           "FUJICOLOR PRO 400H  CH",  "FUJI PRO 400H  4×5",          StockEdgeKind::FujiC41,    false, false, 1}},
        {"superia_xtra400",       {"FUJI 400-8  CH",          "SUPERIA X-TRA 400",       "FUJI SUPERIA 400  4×5",       StockEdgeKind::FujiC41,    false, false, 1}},
        {"fujicolor_c200",        {"FUJI 200  CA",            "FUJICOLOR C200  CA-24",   "FUJICOLOR C200  4×5",         StockEdgeKind::FujiC41,    false, false, 1}},
        {"superia_premium400",    {"FUJI SUPERIA PREMIUM",    "FUJI 400  CN  JAPAN",     "FUJI PREMIUM 400  4×5",       StockEdgeKind::FujiC41,    false, false, 1}},
        {"natura1600_night",      {"FUJI NATURA 1600",        "FUJI 1600  CU  NP",       "FUJI NATURA 1600  4×5",       StockEdgeKind::FujiC41,    false, false, 4}},

        // Alternative C-41
        {"harman_phoenix200",     {"HARMAN PHOENIX 200",      "PHOENIX 200  MOBBERLEY",  "HARMAN PHOENIX 200  4×5",     StockEdgeKind::AltC41,     false, false, 2}},
        {"agfa_vista200",         {"AGFA VISTA 200",          "AGFAPHOTO VISTA PLUS",    "AGFA VISTA 200  4×5",         StockEdgeKind::AltC41,     false, false, 2}},
        {"lomo_metropolis",       {"LOMO METROPOLIS",         "LOMOGRAPHY XR 100-400",   "LOMO METROPOLIS  4×5",        StockEdgeKind::AltC41,     false, false, 2}},

        // Cinema ECN-2 & CineStill
        {"vision3_500t",          {"KODAK 5219  500T",        "KJ 24 8814  1204+08",     "KODAK VISION3 500T  4×5",     StockEdgeKind::CinemaECN2, false, false, 3}},
        {"vision3_250d",          {"KODAK 5207  250D",        "KJ 18 4429  0842+12",     "KODAK VISION3 250D  4×5",     StockEdgeKind::CinemaECN2, false, false, 3}},
        {"vision3_50d",           {"KODAK 5203  50D",         "KJ 09 2217  0416+04",     "KODAK VISION3 50D  4×5",      StockEdgeKind::CinemaECN2, false, false, 3}},
        {"cinestill800t_cinema",  {"CINESTILL 800T",          "800T  5219-R  C-41",      "CINESTILL 800T  4×5",         StockEdgeKind::CinemaECN2, false, false, 3}},
        {"cinestill400d_cinema",  {"CINESTILL 400D",          "400D  DYNAMIC  C-41",     "CINESTILL 400D  4×5",         StockEdgeKind::CinemaECN2, false, false, 3}},
        {"cinestill50d_cinema",   {"CINESTILL 50D",           "50D  5203-R  C-41",       "CINESTILL 50D  4×5",          StockEdgeKind::CinemaECN2, false, false, 3}},
        {"eterna250d_cinema",     {"FUJI 8563  ETERNA",       "FJ 63 3108  0914+06",     "FUJI ETERNA 250D  4×5",       StockEdgeKind::CinemaECN2, false, false, 4}},

        // Slide / Reversal (E-6 & K-14)
        {"velvia50_slide",        {"FUJI RVP 50",             "FUJICHROME VELVIA 50",    "FUJI VELVIA 50  RVP 4×5",     StockEdgeKind::SlideE6,    false, true,  4}},
        {"provia100f_slide",      {"FUJI RDP III",            "FUJICHROME PROVIA 100F",  "FUJI PROVIA 100F  RDP 4×5",   StockEdgeKind::SlideE6,    false, true,  1}},
        {"ektachrome_e100",       {"KODAK E100",              "EKTACHROME E100  E-6",    "KODAK EKTACHROME E100  4×5",  StockEdgeKind::SlideE6,    false, true,  3}},
        {"kodachrome64_slide",    {"KODACHROME 64",           "KR 135  SAFETY FILM",     "KODACHROME 64  4×5",          StockEdgeKind::Kodachrome, false, true,  3}},

        // Black & White
        {"trix400_bw",            {"KODAK 400TX",             "KODAK SAFETY FILM 5063",  "KODAK TRI-X 320  4×5",        StockEdgeKind::KodakBW,    true,  false, 3}},
        {"hp5plus400_bw",         {"ILFORD HP5 PLUS",         "ILFORD HP5 PLUS 400",     "ILFORD HP5 PLUS  4×5",        StockEdgeKind::IlfordBW,   true,  false, 2}},
        {"fp4plus125_bw",         {"ILFORD FP4 PLUS",         "ILFORD FP4 PLUS 125",     "ILFORD FP4 PLUS  4×5",        StockEdgeKind::IlfordBW,   true,  false, 2}},
        {"acros100ii_bw",         {"FUJI 100 ACROS II",       "NEOPAN 100 ACROS II",     "FUJI ACROS 100 II  4×5",      StockEdgeKind::FujiBW,     true,  false, 1}},
        {"doublex5222_bw",        {"EASTMAN 5222",            "KODAK DOUBLE-X  5222",    "KODAK DOUBLE-X 5222  4×5",    StockEdgeKind::KodakBW,    true,  false, 3}},
        {"tmax400_bw",            {"KODAK 400TMY-2",          "KODAK T-MAX 400",         "KODAK T-MAX 400  4×5",        StockEdgeKind::KodakBW,    true,  false, 0}},
        {"delta3200_bw",          {"ILFORD DELTA 3200",       "DELTA 3200 PROFESSIONAL", "ILFORD DELTA 3200  4×5",      StockEdgeKind::IlfordBW,   true,  false, 2}},
        {"xp2super400_bw",        {"ILFORD XP2 SUPER",        "ILFORD XP2 SUPER 400",    "ILFORD XP2 SUPER  4×5",       StockEdgeKind::IlfordBW,   true,  false, 2}},
    };
    return kTable;
}

static StockEdgeSpec lookup_stock_spec(const std::string& recipeId, const std::string& fallbackCode) {
    const auto& tbl = stock_edge_table();
    auto it = tbl.find(recipeId);
    if (it != tbl.end()) return it->second;
    StockEdgeSpec def{};
    def.top_stamp = fallbackCode.empty() ? "KOMA 400" : fallbackCode;
    def.bottom_stamp = "SAFETY FILM  DX";
    def.sheet_stamp = "KOMA  4×5";
    def.kind = StockEdgeKind::KodakC41;
    def.is_bw = false;
    def.is_positive = false;
    def.notch_pattern = 0;
    return def;
}

static uint32_t fnv1a_32(const std::string& s) {
    uint32_t h = 2166136261U;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619U;
    }
    return h;
}

static void parse_ymd_digits(const std::string& s, int& y, int& m, int& d, bool& ok) {
    ok = false;
    std::vector<int> nums;
    int cur = -1;
    for (char c : s) {
        if (c >= '0' && c <= '9') {
            cur = (cur < 0) ? (c - '0') : (cur * 10 + (c - '0'));
        } else if (cur >= 0) {
            nums.push_back(cur);
            cur = -1;
            if (nums.size() >= 3) break;
        }
    }
    if (cur >= 0 && nums.size() < 3) nums.push_back(cur);
    if (nums.size() >= 3 && nums[0] >= 1970 && nums[0] <= 2099 &&
        nums[1] >= 1 && nums[1] <= 12 && nums[2] >= 1 && nums[2] <= 31) {
        y = nums[0];
        m = nums[1];
        d = nums[2];
        ok = true;
    }
}

// ---------------------------------------------------------------------------
// Authentic Chamfered 7-Segment LED Vector Renderer (Quartz Date Back)
// ---------------------------------------------------------------------------

// Segments: 0=A(top), 1=B(top-right), 2=C(bot-right), 3=D(bot), 4=E(bot-left), 5=F(top-left), 6=G(mid)
static uint8_t seven_seg_mask(char ch) {
    switch (ch) {
        case '0': return 0b0111111;
        case '1': return 0b0000110;
        case '2': return 0b1011011;
        case '3': return 0b1001111;
        case '4': return 0b1100110;
        case '5': return 0b1101101;
        case '6': return 0b1111101;
        case '7': return 0b0000111;
        case '8': return 0b1111111;
        case '9': return 0b1101111;
        case '-': return 0b1000000;
        default:  return 0;
    }
}

static void add_hex_segment_h(CGMutablePathRef path, CGFloat x0, CGFloat x1, CGFloat cy, CGFloat t, CGFloat slant, CGFloat baseY) {
    CGFloat ht = t * 0.50;
    CGFloat tip = ht * 0.92;
    auto sx = [&](CGFloat x, CGFloat y) { return x + (y - baseY) * slant; };
    CGPathMoveToPoint(path, nullptr, sx(x0, cy), cy);
    CGPathAddLineToPoint(path, nullptr, sx(x0 + tip, cy + ht), cy + ht);
    CGPathAddLineToPoint(path, nullptr, sx(x1 - tip, cy + ht), cy + ht);
    CGPathAddLineToPoint(path, nullptr, sx(x1, cy), cy);
    CGPathAddLineToPoint(path, nullptr, sx(x1 - tip, cy - ht), cy - ht);
    CGPathAddLineToPoint(path, nullptr, sx(x0 + tip, cy - ht), cy - ht);
    CGPathCloseSubpath(path);
}

static void add_hex_segment_v(CGMutablePathRef path, CGFloat cx, CGFloat y0, CGFloat y1, CGFloat t, CGFloat slant, CGFloat baseY) {
    CGFloat ht = t * 0.50;
    CGFloat tip = ht * 0.92;
    auto sx = [&](CGFloat x, CGFloat y) { return x + (y - baseY) * slant; };
    CGPathMoveToPoint(path, nullptr, sx(cx, y0), y0);
    CGPathAddLineToPoint(path, nullptr, sx(cx + ht, y0 + tip), y0 + tip);
    CGPathAddLineToPoint(path, nullptr, sx(cx + ht, y1 - tip), y1 - tip);
    CGPathAddLineToPoint(path, nullptr, sx(cx, y1), y1);
    CGPathAddLineToPoint(path, nullptr, sx(cx - ht, y1 - tip), y1 - tip);
    CGPathAddLineToPoint(path, nullptr, sx(cx - ht, y0 + tip), y0 + tip);
    CGPathCloseSubpath(path);
}

static CGPathRef build_quartz_date_path(const std::string& text,
                                        CGFloat digitH,
                                        CGFloat& outTotalWidth) {
    CGMutablePathRef path = CGPathCreateMutable();
    const CGFloat digitW   = digitH * 0.56;
    const CGFloat thick    = digitH * 0.125;
    const CGFloat gap      = digitH * 0.042;
    const CGFloat advance  = digitW + digitH * 0.22;
    const CGFloat slant    = 0.085; // Authentic slight rightward lean of LED digits
    const CGFloat midY     = digitH * 0.50;

    CGFloat cursorX = 0.0;
    for (size_t i = 0; i < text.size(); ++i) {
        char ch = text[i];
        if (ch == ' ') {
            cursorX += digitH * 0.36;
            continue;
        }
        if (ch == '\'') {
            // Classic slanted quartz apostrophe in upper-left
            CGFloat ax = cursorX + digitH * 0.08;
            add_hex_segment_v(path, ax, digitH * 0.68, digitH * 0.98, thick * 0.92, slant, 0.0);
            cursorX += digitH * 0.25;
            continue;
        }
        if (ch == '.' || ch == ':') {
            CGFloat rx = cursorX + digitH * 0.09;
            CGFloat r  = thick * 0.62;
            CGPathAddEllipseInRect(path, nullptr, CGRectMake(rx - r, thick * 0.15, r * 2.0, r * 2.0));
            if (ch == ':') {
                CGPathAddEllipseInRect(path, nullptr, CGRectMake(rx - r + midY * slant, midY + digitH * 0.12, r * 2.0, r * 2.0));
            }
            cursorX += digitH * 0.24;
            continue;
        }
        if (ch == '/') {
            CGFloat x0 = cursorX + digitH * 0.06;
            CGFloat x1 = cursorX + digitH * 0.34;
            CGFloat ht = thick * 0.45;
            CGPathMoveToPoint(path, nullptr, x0 - ht, 0.0);
            CGPathAddLineToPoint(path, nullptr, x0 + ht, 0.0);
            CGPathAddLineToPoint(path, nullptr, x1 + ht, digitH);
            CGPathAddLineToPoint(path, nullptr, x1 - ht, digitH);
            CGPathCloseSubpath(path);
            cursorX += digitH * 0.42;
            continue;
        }

        uint8_t mask = seven_seg_mask(ch);
        if (mask == 0) {
            cursorX += digitH * 0.30;
            continue;
        }

        CGFloat xL = cursorX + thick * 0.5;
        CGFloat xR = cursorX + digitW - thick * 0.5;
        CGFloat yB = thick * 0.5;
        CGFloat yT = digitH - thick * 0.5;

        // Horizontal segments: A(top), G(mid), D(bot)
        if (mask & (1 << 0)) add_hex_segment_h(path, xL + gap, xR - gap, yT,   thick, slant, 0.0);
        if (mask & (1 << 6)) add_hex_segment_h(path, xL + gap, xR - gap, midY, thick, slant, 0.0);
        if (mask & (1 << 3)) add_hex_segment_h(path, xL + gap, xR - gap, yB,   thick, slant, 0.0);

        // Vertical segments: F(top-left), B(top-right), E(bot-left), C(bot-right)
        if (mask & (1 << 5)) add_hex_segment_v(path, xL, midY + gap, yT - gap, thick, slant, 0.0);
        if (mask & (1 << 1)) add_hex_segment_v(path, xR, midY + gap, yT - gap, thick, slant, 0.0);
        if (mask & (1 << 4)) add_hex_segment_v(path, xL, yB + gap, midY - gap, thick, slant, 0.0);
        if (mask & (1 << 2)) add_hex_segment_v(path, xR, yB + gap, midY - gap, thick, slant, 0.0);

        cursorX += advance;
    }

    outTotalWidth = std::max<CGFloat>(cursorX - digitH * 0.16, 1.0);
    return path;
}

static void draw_quartz_date_back(CGContextRef ctx,
                                  CGRect photoRect,
                                  const std::string& dateStr,
                                  bool isBW) {
    if (dateStr.empty()) return;
    CGFloat shortEdge = std::min(photoRect.size.width, photoRect.size.height);
    CGFloat digitH    = std::clamp(shortEdge * 0.0315, 11.0, 260.0);

    CGFloat totalW = 0.0;
    CGPathRef path = build_quartz_date_path(dateStr, digitH, totalW);
    if (!path) return;

    CGFloat marginR = std::max<CGFloat>(photoRect.size.width * 0.048, digitH * 0.9);
    CGFloat marginB = std::max<CGFloat>(photoRect.size.height * 0.052, digitH * 0.95);
    CGFloat tx = photoRect.origin.x + photoRect.size.width - marginR - totalW;
    CGFloat ty = photoRect.origin.y + marginB;

    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);

    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, tx, ty);

    // Physical back-imprint optical halation: 4 layered optical passes!
    if (isBW) {
        // Silver-halide B&W emulsion glow (cool silver-white)
        CGFloat cOuter[4] = {0.92, 0.93, 0.96, 0.42};
        CGFloat cInner[4] = {0.98, 0.98, 0.99, 0.72};
        CGColorRef glowOuter = CGColorCreate(cs, cOuter);
        CGColorRef glowInner = CGColorCreate(cs, cInner);

        // Pass 1: Wide soft silver halo
        CGContextSaveGState(ctx);
        CGContextSetBlendMode(ctx, kCGBlendModeScreen);
        CGContextSetShadowWithColor(ctx, CGSizeZero, digitH * 0.34, glowOuter);
        cf_set_srgb_fill(ctx, 0.90, 0.91, 0.94, 0.35);
        CGContextAddPath(ctx, path);
        CGContextFillPath(ctx);
        CGContextRestoreGState(ctx);

        // Pass 2: Crisp glowing core
        CGContextSaveGState(ctx);
        CGContextSetBlendMode(ctx, kCGBlendModeScreen);
        CGContextSetShadowWithColor(ctx, CGSizeZero, digitH * 0.12, glowInner);
        cf_set_srgb_fill(ctx, 0.97, 0.97, 0.95, 0.92);
        CGContextAddPath(ctx, path);
        CGContextFillPath(ctx);
        CGContextRestoreGState(ctx);

        CGColorRelease(glowOuter);
        CGColorRelease(glowInner);
    } else {
        // Authentic red-amber LED exposure through film base -> crimson halation + amber bloom + warm gold core
        CGFloat cHalation[4] = {1.00, 0.10, 0.00, 0.80};
        CGFloat cBloom[4]    = {1.00, 0.38, 0.04, 0.90};
        CGFloat cCoreGlow[4] = {1.00, 0.68, 0.18, 0.85};
        CGColorRef colHalation = CGColorCreate(cs, cHalation);
        CGColorRef colBloom    = CGColorCreate(cs, cBloom);
        CGColorRef colCoreGlow = CGColorCreate(cs, cCoreGlow);

        // Pass 1: Wide deep crimson-red antihalation scatter (screen blend)
        CGContextSaveGState(ctx);
        CGContextSetBlendMode(ctx, kCGBlendModeScreen);
        CGContextSetShadowWithColor(ctx, CGSizeZero, digitH * 0.42, colHalation);
        cf_set_srgb_fill(ctx, 1.00, 0.18, 0.02, 0.55);
        CGContextAddPath(ctx, path);
        CGContextFillPath(ctx);
        CGContextRestoreGState(ctx);

        // Pass 2: Medium orange-red optical bloom (screen blend)
        CGContextSaveGState(ctx);
        CGContextSetBlendMode(ctx, kCGBlendModeScreen);
        CGContextSetShadowWithColor(ctx, CGSizeZero, digitH * 0.18, colBloom);
        cf_set_srgb_fill(ctx, 1.00, 0.44, 0.08, 0.82);
        CGContextAddPath(ctx, path);
        CGContextFillPath(ctx);
        CGContextRestoreGState(ctx);

        // Pass 3: Slightly darkened normal-blend readability anchor (ensures crisp Contax-T2 legibility even on bright sunlit concrete/sky!)
        CGContextSaveGState(ctx);
        CGContextSetBlendMode(ctx, kCGBlendModeNormal);
        CGContextSetShadowWithColor(ctx, CGSizeZero, digitH * 0.10, colBloom);
        cf_set_srgb_fill(ctx, 0.98, 0.36, 0.05, 0.90);
        CGContextAddPath(ctx, path);
        CGContextFillPath(ctx);
        CGContextRestoreGState(ctx);

        // Pass 4: Luminous warm amber-gold inner filament core
        CGContextSaveGState(ctx);
        CGContextSetBlendMode(ctx, kCGBlendModeScreen);
        CGContextSetShadowWithColor(ctx, CGSizeZero, digitH * 0.06, colCoreGlow);
        cf_set_srgb_fill(ctx, 1.00, 0.84, 0.42, 0.88);
        CGContextAddPath(ctx, path);
        CGContextFillPath(ctx);
        CGContextRestoreGState(ctx);

        CGColorRelease(colHalation);
        CGColorRelease(colBloom);
        CGColorRelease(colCoreGlow);
    }

    CGContextRestoreGState(ctx);
    CGColorSpaceRelease(cs);
    CGPathRelease(path);
}

// ---------------------------------------------------------------------------
// Authentic Film Edge Typography, DX Optical Barcode, Sprockets & 4x5 Notches
// ---------------------------------------------------------------------------

static NSColor* edge_ink_color(StockEdgeKind kind) {
    switch (kind) {
        case StockEdgeKind::KodakC41:   return [NSColor colorWithSRGBRed:0.93 green:0.64 blue:0.22 alpha:0.90];
        case StockEdgeKind::FujiC41:    return [NSColor colorWithSRGBRed:0.62 green:0.84 blue:0.46 alpha:0.88];
        case StockEdgeKind::CinemaECN2: return [NSColor colorWithSRGBRed:0.94 green:0.56 blue:0.20 alpha:0.90];
        case StockEdgeKind::SlideE6:    return [NSColor colorWithSRGBRed:0.86 green:0.87 blue:0.82 alpha:0.88];
        case StockEdgeKind::Kodachrome: return [NSColor colorWithSRGBRed:0.94 green:0.78 blue:0.44 alpha:0.90];
        case StockEdgeKind::KodakBW:    return [NSColor colorWithSRGBRed:0.84 green:0.84 blue:0.81 alpha:0.85];
        case StockEdgeKind::IlfordBW:   return [NSColor colorWithSRGBRed:0.86 green:0.86 blue:0.85 alpha:0.86];
        case StockEdgeKind::FujiBW:     return [NSColor colorWithSRGBRed:0.82 green:0.86 blue:0.83 alpha:0.85];
        case StockEdgeKind::AltC41:     return [NSColor colorWithSRGBRed:0.92 green:0.66 blue:0.34 alpha:0.88];
    }
    return [NSColor colorWithSRGBRed:0.90 green:0.68 blue:0.28 alpha:0.88];
}

static void draw_rounded_rect_path(CGContextRef ctx, CGRect r, CGFloat radius) {
    CGFloat rad = std::min(radius, std::min(r.size.width, r.size.height) * 0.5);
    CGPathRef p = CGPathCreateWithRoundedRect(r, rad, rad, nullptr);
    CGContextAddPath(ctx, p);
    CGPathRelease(p);
}

static void draw_sprocket_hole(CGContextRef ctx, CGRect r, CGFloat radius) {
    // Punch-through light-table archival off-white with subtle dark film-base bevel
    CGContextSaveGState(ctx);
    draw_rounded_rect_path(ctx, r, radius);
    cf_set_srgb_fill(ctx, 0.945, 0.938, 0.918, 1.0);
    CGContextFillPath(ctx);

    // Subtle physical cut-edge rim inside sprocket hole
    draw_rounded_rect_path(ctx, CGRectInset(r, 0.5, 0.5), std::max<CGFloat>(radius - 0.5, 0.5));
    cf_set_srgb_stroke(ctx, 0.16, 0.15, 0.14, 0.42);
    CGContextSetLineWidth(ctx, std::max<CGFloat>(1.0, std::min(r.size.width, r.size.height) * 0.032));
    CGContextStrokePath(ctx);
    CGContextRestoreGState(ctx);
}

static void draw_dx_barcode_strip(CGContextRef ctx,
                                  CGFloat x0,
                                  CGFloat yCenter,
                                  CGFloat width,
                                  CGFloat barH,
                                  uint32_t seed,
                                  NSColor* inkColor) {
    // Real 35mm optical DX edge barcode (clock track + data track)
    CGFloat r = 0.9, g = 0.65, b = 0.25, a = 0.72;
    [[inkColor colorUsingColorSpace:[NSColorSpace sRGBColorSpace]] getRed:&r green:&g blue:&b alpha:&a];

    const int nBits = 18;
    CGFloat step = width / static_cast<CGFloat>(nBits);
    CGFloat barW = step * 0.56;
    CGFloat trackH = barH * 0.42;
    CGFloat gapY = barH * 0.14;

    CGContextSaveGState(ctx);
    cf_set_srgb_fill(ctx, r, g, b, a * 0.78);
    for (int i = 0; i < nBits; ++i) {
        CGFloat bx = x0 + i * step;
        // Clock track (alternating solid bars)
        if ((i % 2) == 0 || i == 0 || i == nBits - 1) {
            CGContextFillRect(ctx, CGRectMake(bx, yCenter + gapY * 0.5, barW, trackH));
        }
        // Data track (deterministic per-stock DX bit pattern)
        bool bit = ((seed >> (i % 24)) & 1U) != 0 || (i == 0) || (i == nBits - 1);
        if (bit) {
            CGContextFillRect(ctx, CGRectMake(bx, yCenter - gapY * 0.5 - trackH, barW, trackH));
        }
    }
    CGContextRestoreGState(ctx);
}

static void draw_edge_text_with_glow(CGContextRef ctx,
                                     NSString* text,
                                     CGPoint pt,
                                     CGFloat fontSize,
                                     NSColor* inkColor,
                                     bool bold,
                                     CGFloat kernFactor = 0.12) {
    if (!text || text.length == 0) return;

    NSFont* font = [NSFont monospacedSystemFontOfSize:fontSize
                                               weight:(bold ? NSFontWeightBold : NSFontWeightSemibold)];
    CGFloat r = 0.9, g = 0.65, b = 0.25, a = 0.88;
    [[inkColor colorUsingColorSpace:[NSColorSpace sRGBColorSpace]] getRed:&r green:&g blue:&b alpha:&a];

    // Subtle film-emulsion latent-imprint softness via tiny shadow glow
    NSShadow* glow = [[NSShadow alloc] init];
    glow.shadowColor = [NSColor colorWithSRGBRed:r green:g blue:b alpha:0.42];
    glow.shadowBlurRadius = std::max<CGFloat>(fontSize * 0.18, 1.2);
    glow.shadowOffset = NSZeroSize;

    NSDictionary* attrs = @{
        NSFontAttributeName: font,
        NSForegroundColorAttributeName: inkColor,
        NSKernAttributeName: @(fontSize * kernFactor),
        NSShadowAttributeName: glow,
    };

    NSGraphicsContext* nsCtx = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:nsCtx];
    [text drawAtPoint:pt withAttributes:attrs];
    [NSGraphicsContext restoreGraphicsState];
}

// Draw authentic 4x5 Sheet Film Manufacturer Code Notches punched into the top-right film edge
static void draw_sheet_film_notches(CGContextRef ctx,
                                    CGFloat canvasW,
                                    CGFloat canvasH,
                                    CGFloat rebateThick,
                                    int pattern) {
    // Cut crisp light-table notches along the right edge near the top-right corner
    // (real 4x5 holders orient code notches in the upper-right when emulsion faces you!)
    CGFloat notchDepth = rebateThick * 0.42;
    CGFloat notchStep  = rebateThick * 0.52;
    CGFloat startY     = canvasH - rebateThick * 1.15;

    auto drawVNotch = [&](CGFloat cy, CGFloat halfH) {
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, canvasW + 1.0, cy + halfH);
        CGContextAddLineToPoint(ctx, canvasW - notchDepth, cy);
        CGContextAddLineToPoint(ctx, canvasW + 1.0, cy - halfH);
        CGContextClosePath(ctx);
        CGContextFillPath(ctx);
    };
    auto drawUNotch = [&](CGFloat cy, CGFloat halfH) {
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, canvasW + 1.0, cy + halfH);
        CGContextAddLineToPoint(ctx, canvasW - notchDepth * 0.65, cy + halfH);
        CGContextAddArc(ctx, canvasW - notchDepth * 0.65, cy, halfH, M_PI_2, -M_PI_2, 0);
        CGContextAddLineToPoint(ctx, canvasW + 1.0, cy - halfH);
        CGContextClosePath(ctx);
        CGContextFillPath(ctx);
    };
    auto drawSqNotch = [&](CGFloat cy, CGFloat halfH) {
        CGRect r = CGRectMake(canvasW - notchDepth * 0.85, cy - halfH, notchDepth + 2.0, halfH * 2.0);
        draw_rounded_rect_path(ctx, r, halfH * 0.28);
        CGContextFillPath(ctx);
    };

    CGContextSaveGState(ctx);
    cf_set_srgb_fill(ctx, 0.945, 0.938, 0.918, 1.0);
    CGFloat hh = notchStep * 0.34;
    if (pattern == 0) {
        // Kodak Portra / T-Max style: V - V - U
        drawVNotch(startY, hh);
        drawVNotch(startY - notchStep * 1.05, hh);
        drawUNotch(startY - notchStep * 2.25, hh * 1.05);
    } else if (pattern == 1) {
        // Fujifilm Acros / Pro / Provia style: Square - V
        drawSqNotch(startY, hh * 1.10);
        drawVNotch(startY - notchStep * 1.25, hh);
    } else if (pattern == 2) {
        // Ilford HP5 / FP4 / Delta style: U - U - V
        drawUNotch(startY, hh * 1.05);
        drawUNotch(startY - notchStep * 1.15, hh * 1.05);
        drawVNotch(startY - notchStep * 2.30, hh);
    } else if (pattern == 3) {
        // Kodak Tri-X / Ektar / Ektachrome style: V - V - V
        drawVNotch(startY, hh);
        drawVNotch(startY - notchStep * 1.0, hh);
        drawVNotch(startY - notchStep * 2.0, hh);
    } else {
        // Fujifilm Velvia / Natura style: V - Sq - V
        drawVNotch(startY, hh);
        drawSqNotch(startY - notchStep * 1.15, hh * 1.05);
        drawVNotch(startY - notchStep * 2.35, hh);
    }
    CGContextRestoreGState(ctx);
}

static void draw_film_base_background(CGContextRef ctx, CGFloat cw, CGFloat ch, StockEdgeKind kind) {
    // Deep, realistic scanned film base density (never flat digital #000000!)
    CGFloat r = 0.042, g = 0.039, b = 0.037;
    if (kind == StockEdgeKind::SlideE6 || kind == StockEdgeKind::Kodachrome) {
        r = 0.032; g = 0.033; b = 0.036;
    } else if (kind == StockEdgeKind::KodakBW || kind == StockEdgeKind::IlfordBW || kind == StockEdgeKind::FujiBW) {
        r = 0.044; g = 0.044; b = 0.045;
    } else if (kind == StockEdgeKind::FujiC41) {
        r = 0.038; g = 0.041; b = 0.039;
    }
    cf_set_srgb_fill(ctx, r, g, b, 1.0);
    CGContextFillRect(ctx, CGRectMake(0, 0, cw, ch));

    // Ultra-subtle film-base specular gradient across the strip so the rebate feels tactile
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGFloat cols[8] = {
        r + 0.022, g + 0.021, b + 0.020, 0.55,
        r,         g,         b,         0.0,
    };
    CGFloat locs[2] = {0.0, 1.0};
    CGGradientRef grad = CGGradientCreateWithColorComponents(cs, cols, locs, 2);
    CGContextDrawLinearGradient(ctx, grad, CGPointMake(0, ch), CGPointMake(cw * 0.35, ch * 0.55), 0);
    CGGradientRelease(grad);
    CGColorSpaceRelease(cs);
}

static void draw_photo_in_gate(CGContextRef ctx, CGImageRef photo, CGRect photoRect) {
    CGFloat shortEdge = std::min(photoRect.size.width, photoRect.size.height);
    CGFloat cornerR   = std::clamp(shortEdge * 0.0042, 1.5, 18.0);

    // Subtle film-gate rabbet hairline around exposed frame
    CGContextSaveGState(ctx);
    draw_rounded_rect_path(ctx, CGRectInset(photoRect, -1.2, -1.2), cornerR + 1.0);
    cf_set_srgb_stroke(ctx, 0.14, 0.13, 0.12, 0.55);
    CGContextSetLineWidth(ctx, std::max<CGFloat>(1.2, shortEdge * 0.0014));
    CGContextStrokePath(ctx);
    CGContextRestoreGState(ctx);

    // Clip to authentic slightly rounded mechanical camera film gate
    CGContextSaveGState(ctx);
    draw_rounded_rect_path(ctx, photoRect, cornerR);
    CGContextClip(ctx);
    CGContextDrawImage(ctx, photoRect, photo);
    CGContextRestoreGState(ctx);
}

struct FilmLayout {
    size_t width,height;
    CGFloat band,gap;
};

static FilmLayout film_layout(size_t w,size_t h,float format) {
    CGFloat edge=std::min(w,h);
    if (format>75) {
        CGFloat side=std::max(std::round(edge*.056),24.);
        CGFloat bottom=std::max(std::round(edge*.070),30.);
        return {size_t(w+2*side),size_t(h+side+bottom),side,bottom};
    }
    bool medium=format>42;
    CGFloat band=std::max(std::round(edge*(medium ? .072 : .148)),medium?26.:44.);
    CGFloat gap=std::max(std::round(edge*(medium ? .026 : .028)),10.);
    return {size_t(w+2*(h>w?band:gap)),size_t(h+2*(h>w?gap:band)),band,gap};
}

// Render 135 (35mm) or Half-Frame (18mm) film border onto a landscape-oriented strip
// (For portrait images, we build a temporary rotated context or directly lay out vertical sprockets cleanly!)
static CGImageRef render_35mm_or_half_border(CGImageRef photo,
                                             const CFFilmFrameOptions& opt,
                                             const StockEdgeSpec& spec,
                                             bool isHalfFrame,
                                             bool bits16,
                                             CFFrameInset* outInset) {
    const size_t W = CGImageGetWidth(photo);
    const size_t H = CGImageGetHeight(photo);
    const bool portrait = (H > W);

    // Compute physical strip dimensions along the long axis (real 35mm strip is 35mm wide for a 24mm frame -> ~22.9% rebate each side;
    // visually refined to ~14.2% each side so the photo stays commanding while sprockets & edge text remain 100% authentic & crisp!)
    const CGFloat shortEdge   = static_cast<CGFloat>(std::min(W, H));
    const CGFloat longEdge    = static_cast<CGFloat>(std::max(W, H));
    auto [cw,ch,rebateBand,interGap]=film_layout(W,H,opt.format_width_mm);

    const CGRect photoRect = portrait
        ? CGRectMake(rebateBand, interGap, W, H)
        : CGRectMake(interGap, rebateBand, W, H);

    if (outInset) {
        outInset->left   = static_cast<float>(photoRect.origin.x / cw);
        outInset->right  = static_cast<float>((cw - CGRectGetMaxX(photoRect)) / cw);
        outInset->bottom = static_cast<float>(photoRect.origin.y / ch);
        outInset->top    = static_cast<float>((ch - CGRectGetMaxY(photoRect)) / ch);
    }

    CGContextRef ctx = cf_create_canvas_context(cw, ch, bits16, photo);
    if (!ctx) return CGImageRetain(photo);

    draw_film_base_background(ctx, cw, ch, spec.kind);
    draw_photo_in_gate(ctx, photo, photoRect);

    // Draw sprockets & authentic edge markings in strip-local coordinates:
    // Strip runs horizontally along [0..stripLen], with bottom rebate [0..rebateBand] and top rebate [stripH - rebateBand .. stripH].
    CGContextSaveGState(ctx);
    CGFloat stripLen = static_cast<CGFloat>(cw);
    CGFloat stripH   = static_cast<CGFloat>(ch);
    if (portrait) {
        // Rotate 90° CCW so the vertical strip becomes horizontal in strip-local coords!
        CGContextTranslateCTM(ctx, cw, 0.0);
        CGContextRotateCTM(ctx, M_PI_2);
        stripLen = static_cast<CGFloat>(ch);
        stripH   = static_cast<CGFloat>(cw);
    }

    // Authentic KS-1870 / BH-1866 sprocket perforations positioned toward the outer film strip edge,
    // leaving a generous, real-world inner channel for manufacturer markings & optical DX barcode!
    const int nHoles = isHalfFrame ? 5 : 8;
    const CGFloat pitch = stripLen / static_cast<CGFloat>(nHoles);
    const CGFloat holeW = pitch * (spec.kind == StockEdgeKind::CinemaECN2 ? 0.54 : 0.42);
    const CGFloat holeH = rebateBand * (spec.kind == StockEdgeKind::CinemaECN2 ? 0.40 : 0.46);
    const CGFloat holeR = holeW * (spec.kind == StockEdgeKind::CinemaECN2 ? 0.28 : 0.22);
    const CGFloat outerCenterOffset = rebateBand * 0.36;
    const CGFloat topHoleY = stripH - outerCenterOffset - holeH * 0.5;
    const CGFloat botHoleY = outerCenterOffset - holeH * 0.5;

    for (int i = 0; i < nHoles; ++i) {
        CGFloat cx = (i + 0.5) * pitch;
        draw_sprocket_hole(ctx, CGRectMake(cx - holeW * 0.5, topHoleY, holeW, holeH), holeR);
        draw_sprocket_hole(ctx, CGRectMake(cx - holeW * 0.5, botHoleY, holeW, holeH), holeR);
    }

    // Subtle adjacent-frame edge hint lines at extreme left/right ends
    CGContextSaveGState(ctx);
    cf_set_srgb_stroke(ctx, 0.14, 0.13, 0.12, 0.35);
    CGContextSetLineWidth(ctx, std::max<CGFloat>(1.0, shortEdge * 0.001));
    CGContextMoveToPoint(ctx, 1.0, rebateBand);
    CGContextAddLineToPoint(ctx, 1.0, stripH - rebateBand);
    CGContextMoveToPoint(ctx, stripLen - 1.0, rebateBand);
    CGContextAddLineToPoint(ctx, stripLen - 1.0, stripH - rebateBand);
    CGContextStrokePath(ctx);
    CGContextRestoreGState(ctx);

    // Edge imprint typography centered cleanly inside the inner channel between photo gate & sprocket holes!
    NSColor* ink = edge_ink_color(spec.kind);
    const CGFloat innerChannel = rebateBand - (outerCenterOffset + holeH * 0.5);
    const CGFloat fontSize = std::clamp(innerChannel * 0.42, 8.0, 84.0);
    const CGFloat topTextY = stripH - rebateBand + (innerChannel - fontSize * 1.15) * 0.50;
    const CGFloat botTextY = rebateBand - innerChannel + (innerChannel - fontSize * 1.15) * 0.50;

    int fnum = std::clamp(opt.frame_number, 1, 36);
    NSString* topLeft  = isHalfFrame
        ? [NSString stringWithFormat:@"▲ %d    %dA ▲", fnum, fnum]
        : [NSString stringWithFormat:@"▲ %d", fnum];
    NSString* topMid   = [NSString stringWithUTF8String:spec.top_stamp.c_str()];
    NSString* topRight = isHalfFrame
        ? @"HALF FRAME"
        : [NSString stringWithFormat:@"%dA ▲", fnum];

    NSString* botLeft  = [NSString stringWithUTF8String:spec.bottom_stamp.c_str()];
    NSString* botRight = (spec.kind == StockEdgeKind::CinemaECN2)
        ? [NSString stringWithFormat:@"▪ %02d+08", fnum]
        : [NSString stringWithFormat:@"%d", fnum];

    draw_edge_text_with_glow(ctx, topLeft,  CGPointMake(interGap + longEdge * 0.04, topTextY), fontSize, ink, true,  0.10);
    draw_edge_text_with_glow(ctx, topMid,   CGPointMake(interGap + longEdge * 0.36, topTextY), fontSize, ink, true,  0.14);
    draw_edge_text_with_glow(ctx, topRight, CGPointMake(interGap + longEdge * 0.84, topTextY), fontSize, ink, true,  0.10);

    draw_edge_text_with_glow(ctx, botLeft,  CGPointMake(interGap + longEdge * 0.04, botTextY), fontSize * 0.94, ink, false, 0.12);
    draw_edge_text_with_glow(ctx, botRight, CGPointMake(interGap + longEdge * 0.87, botTextY), fontSize * 0.94, ink, true,  0.10);

    // Authentic Optical DX Barcode strip on the bottom edge!
    uint32_t dxSeed = fnv1a_32(opt.recipe_id) ^ static_cast<uint32_t>(fnum * 2654435761U);
    draw_dx_barcode_strip(ctx,
                          interGap + longEdge * 0.56,
                          botTextY + fontSize * 0.56,
                          longEdge * 0.22,
                          fontSize * 0.92,
                          dxSeed,
                          ink);

    CGContextRestoreGState(ctx);

    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out;
}

// Render 120 Medium Format unperforated film rebate
static CGImageRef render_120_border(CGImageRef photo,
                                    const CFFilmFrameOptions& opt,
                                    const StockEdgeSpec& spec,
                                    bool bits16,
                                    CFFrameInset* outInset) {
    const size_t W = CGImageGetWidth(photo);
    const size_t H = CGImageGetHeight(photo);
    const bool portrait = (H > W);

    const CGFloat longEdge   = static_cast<CGFloat>(std::max(W, H));
    auto [cw,ch,rebateBand,interGap]=film_layout(W,H,opt.format_width_mm);

    const CGRect photoRect = portrait
        ? CGRectMake(rebateBand, interGap, W, H)
        : CGRectMake(interGap, rebateBand, W, H);

    if (outInset) {
        outInset->left   = static_cast<float>(photoRect.origin.x / cw);
        outInset->right  = static_cast<float>((cw - CGRectGetMaxX(photoRect)) / cw);
        outInset->bottom = static_cast<float>(photoRect.origin.y / ch);
        outInset->top    = static_cast<float>((ch - CGRectGetMaxY(photoRect)) / ch);
    }

    CGContextRef ctx = cf_create_canvas_context(cw, ch, bits16, photo);
    if (!ctx) return CGImageRetain(photo);

    draw_film_base_background(ctx, cw, ch, spec.kind);
    draw_photo_in_gate(ctx, photo, photoRect);

    CGContextSaveGState(ctx);
    CGFloat stripH = static_cast<CGFloat>(ch);
    if (portrait) {
        CGContextTranslateCTM(ctx, cw, 0.0);
        CGContextRotateCTM(ctx, M_PI_2);
        stripH = static_cast<CGFloat>(cw);
    }

    NSColor* ink = edge_ink_color(spec.kind);
    const CGFloat fontSize = std::clamp(rebateBand * 0.34, 9.0, 96.0);
    const CGFloat topTextY = stripH - rebateBand * 0.50 - fontSize * 0.58;
    const CGFloat botTextY = rebateBand * 0.50 - fontSize * 0.58;

    int fnum120 = ((std::max(opt.frame_number, 1) - 1) % 12) + 1;
    NSString* topLeft  = [NSString stringWithFormat:@"%s   120", spec.top_stamp.c_str()];
    NSString* topRight = [NSString stringWithFormat:@"► %d ◄", fnum120];
    NSString* botLeft  = [NSString stringWithUTF8String:spec.bottom_stamp.c_str()];
    NSString* botRight = @"SAFETY FILM";

    draw_edge_text_with_glow(ctx, topLeft,  CGPointMake(interGap + longEdge * 0.05, topTextY), fontSize, ink, true, 0.16);
    draw_edge_text_with_glow(ctx, topRight, CGPointMake(interGap + longEdge * 0.83, topTextY), fontSize, ink, true, 0.12);
    draw_edge_text_with_glow(ctx, botLeft,  CGPointMake(interGap + longEdge * 0.05, botTextY), fontSize * 0.90, ink, false, 0.14);
    draw_edge_text_with_glow(ctx, botRight, CGPointMake(interGap + longEdge * 0.76, botTextY), fontSize * 0.86, ink, false, 0.16);

    // Subtle 120 edge exposure guideline dot
    CGFloat r = 0.9, g = 0.65, b = 0.25, a = 0.75;
    [[ink colorUsingColorSpace:[NSColorSpace sRGBColorSpace]] getRed:&r green:&g blue:&b alpha:&a];
    cf_set_srgb_fill(ctx, r, g, b, a * 0.75);
    CGFloat dotR = fontSize * 0.22;
    CGContextFillEllipseInRect(ctx, CGRectMake(interGap + longEdge * 0.50 - dotR, stripH - rebateBand * 0.50 - dotR, dotR * 2, dotR * 2));

    CGContextRestoreGState(ctx);

    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out;
}

// Render 4x5 Large Format Sheet Film border with authentic film-holder rabbet + manufacturer code notches
static CGImageRef render_4x5_sheet_border(CGImageRef photo,
                                          const CFFilmFrameOptions& opt,
                                          const StockEdgeSpec& spec,
                                          bool bits16,
                                          CFFrameInset* outInset) {
    const size_t W = CGImageGetWidth(photo);
    const size_t H = CGImageGetHeight(photo);

    const CGFloat shortEdge   = static_cast<CGFloat>(std::min(W, H));
    auto [cw,ch,sideRebate,botRebate]=film_layout(W,H,opt.format_width_mm);
    const CGRect photoRect = CGRectMake(sideRebate, botRebate, W, H);

    if (outInset) {
        outInset->left   = static_cast<float>(photoRect.origin.x / cw);
        outInset->right  = static_cast<float>((cw - CGRectGetMaxX(photoRect)) / cw);
        outInset->bottom = static_cast<float>(photoRect.origin.y / ch);
        outInset->top    = static_cast<float>((ch - CGRectGetMaxY(photoRect)) / ch);
    }

    CGContextRef ctx = cf_create_canvas_context(cw, ch, bits16, photo);
    if (!ctx) return CGImageRetain(photo);

    draw_film_base_background(ctx, cw, ch, spec.kind);

    // Subtle film-holder rabbet frame step around the sheet perimeter
    CGContextSaveGState(ctx);
    cf_set_srgb_stroke(ctx, 0.14, 0.13, 0.12, 0.45);
    CGContextSetLineWidth(ctx, std::max<CGFloat>(1.2, shortEdge * 0.0014));
    CGContextStrokeRect(ctx, CGRectInset(photoRect, -sideRebate * 0.18, -sideRebate * 0.18));
    CGContextRestoreGState(ctx);

    draw_photo_in_gate(ctx, photo, photoRect);

    // Authentic 4x5 loading-flap registration indent on the bottom inner edge
    CGContextSaveGState(ctx);
    CGFloat flapW = std::min<CGFloat>(W * 0.10, shortEdge * 0.12);
    CGFloat flapH = botRebate * 0.16;
    CGRect flapR = CGRectMake(sideRebate + (W - flapW) * 0.5, botRebate - flapH * 0.35, flapW, flapH);
    draw_rounded_rect_path(ctx, flapR, flapH * 0.4);
    cf_set_srgb_fill(ctx, 0.035, 0.033, 0.032, 1.0);
    CGContextFillPath(ctx);
    CGContextRestoreGState(ctx);

    // Authentic manufacturer code notches punched into upper-right edge!
    draw_sheet_film_notches(ctx, cw, ch, sideRebate, spec.notch_pattern);

    // Subtle embossed sheet film identification in bottom rebate
    NSColor* ink = edge_ink_color(spec.kind);
    const CGFloat fontSize = std::clamp(botRebate * 0.28, 9.0, 80.0);
    const CGFloat textY = botRebate * 0.46 - fontSize * 0.58;
    NSString* stampL = [NSString stringWithUTF8String:spec.sheet_stamp.c_str()];
    NSString* stampR = [NSString stringWithFormat:@"SHEET #%02d", std::clamp(opt.frame_number, 1, 99)];
    draw_edge_text_with_glow(ctx, stampL, CGPointMake(sideRebate + W * 0.02, textY), fontSize, ink, true, 0.15);
    draw_edge_text_with_glow(ctx, stampR, CGPointMake(sideRebate + W * 0.80, textY), fontSize * 0.90, ink, false, 0.12);

    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out;
}

} // namespace

std::string cf_extract_photo_date_ymd(NSString* filePath, NSString* capturedAt) {
    if (capturedAt.length >= 8) {
        int y = 0, m = 0, d = 0;
        bool ok = false;
        parse_ymd_digits(capturedAt.UTF8String, y, m, d, ok);
        if (ok) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
            return buf;
        }
    }
    if (filePath.length > 0) {
        NSURL* url = [NSURL fileURLWithPath:filePath];
        CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
        if (src) {
            NSDictionary* props = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(src, 0, nullptr));
            CFRelease(src);
            NSDictionary* exif = props[(__bridge NSString*)kCGImagePropertyExifDictionary];
            NSDictionary* tiff = props[(__bridge NSString*)kCGImagePropertyTIFFDictionary];
            NSString* dt = exif[(__bridge NSString*)kCGImagePropertyExifDateTimeOriginal]
                        ?: exif[(__bridge NSString*)kCGImagePropertyExifDateTimeDigitized]
                        ?: tiff[(__bridge NSString*)kCGImagePropertyTIFFDateTime];
            if ([dt isKindOfClass:[NSString class]] && dt.length >= 8) {
                int y = 0, m = 0, d = 0;
                bool ok = false;
                parse_ymd_digits(dt.UTF8String, y, m, d, ok);
                if (ok) {
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
                    return buf;
                }
            }
        }
        NSDictionary* attrs = [[NSFileManager defaultManager] attributesOfItemAtPath:filePath error:nil];
        NSDate* mdate = attrs[NSFileModificationDate];
        if (mdate) {
            NSCalendar* cal = [NSCalendar currentCalendar];
            NSDateComponents* comp = [cal components:(NSCalendarUnitYear | NSCalendarUnitMonth | NSCalendarUnitDay) fromDate:mdate];
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%04ld-%02ld-%02ld", (long)comp.year, (long)comp.month, (long)comp.day);
            return buf;
        }
    }
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
    localtime_r(&now, &tmBuf);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday);
    return buf;
}

std::string cf_format_quartz_date(const std::string& rawDate, int dateStyle) {
    int y = 0, m = 0, d = 0;
    bool ok = false;
    parse_ymd_digits(rawDate, y, m, d, ok);
    if (!ok) {
        // If user entered a custom formatted string (e.g. "'98 07 14"), respect it verbatim!
        if (!rawDate.empty()) return rawDate;
        std::time_t now = std::time(nullptr);
        std::tm tmBuf{};
        localtime_r(&now, &tmBuf);
        y = tmBuf.tm_year + 1900;
        m = tmBuf.tm_mon + 1;
        d = tmBuf.tm_mday;
    }
    char buf[32];
    int yy = y % 100;
    if (dateStyle == 1) {
        std::snprintf(buf, sizeof(buf), "%04d.%02d.%02d", y, m, d);
    } else if (dateStyle == 2) {
        std::snprintf(buf, sizeof(buf), "%02d %02d '%02d", m, d, yy);
    } else {
        std::snprintf(buf, sizeof(buf), "'%02d %02d %02d", yy, m, d);
    }
    return buf;
}

void cf_parse_film_frame_options(NSDictionary* dict,
                                 NSString* fallbackCapturedAt,
                                 NSString* photoIdOrName,
                                 CFFilmFrameOptions* out, NSDictionary* metadata) {
    if (!out) return;
    *out = CFFilmFrameOptions{};
    out->metadata = metadata;
    if ([dict isKindOfClass:[NSDictionary class]]) {
        out->corrections = dict[@"corrections"];
        out->enable_film_border = [dict[@"filmBorder"] intValue] != 0;
        NSDictionary* mount = dict[@"mount"];
        if ([mount isKindOfClass:NSDictionary.class]) {
            NSString* style = mount[@"style"];
            if ([@[@"blur", @"gallery", @"gear", @"palette", @"instant", @"film"] containsObject:style ?: @""]) {
                out->mount = mount;
                out->enable_film_border = [style isEqual:@"film"];
            } else if ([style isEqual:@"none"]) out->enable_film_border = false;
        }
        out->enable_date_back   = [dict[@"dateBack"] intValue] != 0;
        out->format_width_mm    = dict[@"formatMm"] ? [dict[@"formatMm"] floatValue] : 36.0f;
        out->date_style         = dict[@"dateStyle"] ? [dict[@"dateStyle"] intValue] : 0;
        if ([dict[@"dateText"] isKindOfClass:[NSString class]]) {
            out->date_text = [(NSString*)dict[@"dateText"] UTF8String];
        }
        if ([dict[@"recipeId"] isKindOfClass:[NSString class]]) {
            out->recipe_id = [(NSString*)dict[@"recipeId"] UTF8String];
        }
        if ([dict[@"filmCode"] isKindOfClass:[NSString class]]) {
            out->film_code = [(NSString*)dict[@"filmCode"] UTF8String];
        }
        if ([dict[@"filmDisabled"] boolValue]) out->film_code="ORIGINAL";
        if (dict[@"frameNumber"] && [dict[@"frameNumber"] intValue] > 0) {
            out->frame_number = [dict[@"frameNumber"] intValue];
        } else {
            uint32_t h = fnv1a_32(photoIdOrName.length > 0 ? photoIdOrName.UTF8String : out->recipe_id);
            out->frame_number = static_cast<int>((h % 34U) + 2U); // Authentic roll frame 2..35
        }
    }
    if (fallbackCapturedAt.length > 0) {
        out->captured_at = fallbackCapturedAt.UTF8String;
    }
}

CGSize cf_frame_extent(CGSize input,const CFFilmFrameOptions& opt) {
    if (opt.enable_film_border) {
        auto strip=film_layout(input.width,input.height,opt.format_width_mm);
        input=CGSizeMake(strip.width,strip.height);
    }
    return opt.mount ? cf_mount_extent(input,opt) : input;
}

CGImageRef cf_apply_film_frame(CGImageRef srcPhoto,
                               const CFFilmFrameOptions& opt,
                               bool bits16,
                               CFFrameInset* outInset) {
    if (!srcPhoto) return nullptr;
    if (outInset) *outInset = CFFrameInset{};
    if (!opt.mount && !opt.enable_film_border && !opt.enable_date_back) {
        return CGImageRetain(srcPhoto);
    }

    const StockEdgeSpec spec = lookup_stock_spec(opt.recipe_id, opt.film_code);

    // Step 1: If Quartz Date Back is enabled, expose glowing 7-segment LED date directly onto the photo emulsion!
    CGImageRef photoWithDate = nullptr;
    if (opt.enable_date_back) {
        const size_t W = CGImageGetWidth(srcPhoto);
        const size_t H = CGImageGetHeight(srcPhoto);
        CGContextRef ctx = cf_create_canvas_context(W, H, bits16, srcPhoto);
        if (ctx) {
            CGRect r = CGRectMake(0, 0, W, H);
            CGContextDrawImage(ctx, r, srcPhoto);
            std::string rawDate = !opt.date_text.empty() ? opt.date_text : opt.captured_at;
            std::string formatted = cf_format_quartz_date(rawDate, opt.date_style);
            draw_quartz_date_back(ctx, r, formatted, spec.is_bw);
            photoWithDate = CGBitmapContextCreateImage(ctx);
            CGContextRelease(ctx);
        }
    }
    if (!photoWithDate) photoWithDate = CGImageRetain(srcPhoto);

    // Step 2: If Physical Film Border is enabled, mount the exposed frame inside the format-accurate film rebate!
    if (!opt.enable_film_border) {
        if (!opt.mount) return photoWithDate;
        CGImageRef result = cf_mount_photo(photoWithDate, opt, bits16, outInset);
        CGImageRelease(photoWithDate);
        return result;
    }

    CGImageRef framed = nullptr;
    if (opt.format_width_mm <= 20.0f) {
        framed = render_35mm_or_half_border(photoWithDate, opt, spec, true, bits16, outInset);
    } else if (opt.format_width_mm <= 42.0f) {
        framed = render_35mm_or_half_border(photoWithDate, opt, spec, false, bits16, outInset);
    } else if (opt.format_width_mm <= 75.0f) {
        framed = render_120_border(photoWithDate, opt, spec, bits16, outInset);
    } else {
        framed = render_4x5_sheet_border(photoWithDate, opt, spec, bits16, outInset);
    }
    CGImageRelease(photoWithDate);
    if (framed && opt.mount) {
        CGImageRef result = cf_mount_photo(framed, opt, bits16, outInset);
        CGImageRelease(framed);
        return result;
    }
    return framed ? framed : CGImageRetain(srcPhoto);
}

// ---------------------------------------------------------------------------
// Half-Frame Diptych Compositor (Two 18x24mm Exposures in One 36x24mm Frame)
// ---------------------------------------------------------------------------

static CGImageRef center_crop_to_aspect(CGImageRef img, double targetAspect) {
    if (!img) return nullptr;
    const size_t w = CGImageGetWidth(img);
    const size_t h = CGImageGetHeight(img);
    if (!w || !h || targetAspect <= 0.0) return CGImageRetain(img);
    const double curAspect = double(w) / double(h);
    if (std::fabs(curAspect - targetAspect) < 0.01) return CGImageRetain(img);
    CGRect cropRect;
    if (curAspect > targetAspect) {
        double nw = std::max(1.0, std::round(double(h) * targetAspect));
        double x0 = std::floor((double(w) - nw) * 0.5);
        cropRect = CGRectMake(x0, 0, nw, double(h));
    } else {
        double nh = std::max(1.0, std::round(double(w) / targetAspect));
        double y0 = std::floor((double(h) - nh) * 0.5);
        cropRect = CGRectMake(0, y0, double(w), nh);
    }
    CGImageRef cropped = CGImageCreateWithImageInRect(img, cropRect);
    return cropped ? cropped : CGImageRetain(img);
}

CGImageRef cf_compose_half_frame_diptych(CGImageRef leftPhoto,
                                         CGImageRef rightPhoto,
                                         const CFFilmFrameOptions& opt,
                                         bool bits16,
                                         double septumPct,
                                         int style,
                                         bool crop34) {
    if (!leftPhoto || !rightPhoto) return nullptr;
    CGImageRef leftSrc = crop34 ? center_crop_to_aspect(leftPhoto, 0.75) : CGImageRetain(leftPhoto);
    CGImageRef rightSrc = crop34 ? center_crop_to_aspect(rightPhoto, 0.75) : CGImageRetain(rightPhoto);
    if (!leftSrc || !rightSrc) {
        if (leftSrc) CGImageRelease(leftSrc);
        if (rightSrc) CGImageRelease(rightSrc);
        return nullptr;
    }

    const double wL0 = double(CGImageGetWidth(leftSrc));
    const double hL0 = double(CGImageGetHeight(leftSrc));
    const double wR0 = double(CGImageGetWidth(rightSrc));
    const double hR0 = double(CGImageGetHeight(rightSrc));

    // Match both half-frames to a shared crisp height (capped to 4200px to keep memory safe)
    const size_t targetH = static_cast<size_t>(std::clamp(std::max(hL0, hR0), 320.0, 4200.0));
    const size_t wL = std::max<size_t>(1, static_cast<size_t>(std::lround(targetH * (wL0 / std::max(1.0, hL0)))));
    const size_t wR = std::max<size_t>(1, static_cast<size_t>(std::lround(targetH * (wR0 / std::max(1.0, hR0)))));
    const double clampedSeptum = std::clamp(septumPct, 0.006, 0.06);
    const size_t septumPx = std::max<size_t>(4, static_cast<size_t>(std::lround((wL + wR) * clampedSeptum)));

    const size_t innerW = wL + septumPx + wR;
    const size_t innerH = targetH;

    // Step 1: Composite side-by-side inner gate with authentic emulsion septum
    CGContextRef innerCtx = cf_create_canvas_context(innerW, innerH, bits16, leftSrc);
    if (!innerCtx) {
        CGImageRelease(leftSrc);
        CGImageRelease(rightSrc);
        return nullptr;
    }
    CGContextSetInterpolationQuality(innerCtx, kCGInterpolationHigh);
    if (style == 2) {
        // Archival warm white paper septum
        cf_set_srgb_fill(innerCtx, 248.0 / 255.0, 247.0 / 255.0, 244.0 / 255.0, 1.0);
    } else {
        // Deep matte film emulsion septum
        cf_set_srgb_fill(innerCtx, 0.035, 0.032, 0.030, 1.0);
    }
    CGContextFillRect(innerCtx, CGRectMake(0, 0, innerW, innerH));

    CGRect leftRect = CGRectMake(0, 0, wL, innerH);
    CGRect rightRect = CGRectMake(wL + septumPx, 0, wR, innerH);
    CGContextDrawImage(innerCtx, leftRect, leftSrc);
    CGContextDrawImage(innerCtx, rightRect, rightSrc);

    // Subtle organic gate edge shadow along septum for film/darkroom styles
    if (style != 2) {
        CGFloat edgeW = std::max<CGFloat>(1.5, septumPx * 0.14);
        cf_set_srgb_fill(innerCtx, 0.01, 0.01, 0.01, 0.45);
        CGContextFillRect(innerCtx, CGRectMake(wL - edgeW * 0.5, 0, edgeW, innerH));
        CGContextFillRect(innerCtx, CGRectMake(wL + septumPx - edgeW * 0.5, 0, edgeW, innerH));
    }

    CGImageRef joined = CGBitmapContextCreateImage(innerCtx);
    CGContextRelease(innerCtx);
    CGImageRelease(leftSrc);
    CGImageRelease(rightSrc);
    if (!joined) return nullptr;

    // Style 0: Classic 135 sprocket border wrapping the 36x24mm half-frame pair!
    if (style == 0) {
        CFFilmFrameOptions fopt = opt;
        fopt.enable_film_border = true;
        fopt.enable_date_back = false; // Individual frames already carry their own date backs if enabled
        fopt.mount = nil;
        fopt.format_width_mm = 36.0f;  // Two 18mm half-frames fill one standard 36mm 135 frame
        CGImageRef framed = cf_apply_film_frame(joined, fopt, bits16, nullptr);
        CGImageRelease(joined);
        return framed;
    }

    // Style 1 (Darkroom Matte) or Style 2 (Archival Gallery White)
    const size_t shortSide = std::min(innerW, innerH);
    const size_t padSide = std::max<size_t>(24, static_cast<size_t>(std::lround(shortSide * 0.07)));
    const size_t padTop = padSide;
    const size_t padBot = padSide + std::max<size_t>(30, static_cast<size_t>(std::lround(shortSide * 0.055)));
    const size_t cw = innerW + padSide * 2;
    const size_t ch = innerH + padTop + padBot;

    CGContextRef ctx = cf_create_canvas_context(cw, ch, bits16, joined);
    if (!ctx) return joined;

    const bool light = (style == 2);
    if (light) {
        cf_set_srgb_fill(ctx, 248.0 / 255.0, 247.0 / 255.0, 244.0 / 255.0, 1.0);
    } else {
        cf_set_srgb_fill(ctx, 20.0 / 255.0, 19.0 / 255.0, 18.0 / 255.0, 1.0);
    }
    CGContextFillRect(ctx, CGRectMake(0, 0, cw, ch));

    CGRect photoBox = CGRectMake(padSide, padBot, innerW, innerH);
    CGContextDrawImage(ctx, photoBox, joined);
    CGImageRelease(joined);

    if (light) {
        cf_set_srgb_stroke(ctx, 215.0 / 255.0, 212.0 / 255.0, 205.0 / 255.0, 1.0);
        CGContextSetLineWidth(ctx, std::max<CGFloat>(1.0, shortSide * 0.0012));
        CGContextStrokeRect(ctx, CGRectMake(padSide, padBot, wL, innerH));
        CGContextStrokeRect(ctx, CGRectMake(padSide + wL + septumPx, padBot, wR, innerH));
    }

    // Bottom darkroom/gallery caption
    NSGraphicsContext* nsCtx = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:nsCtx];

    CGFloat fontSize = std::max<CGFloat>(shortSide * 0.020, 13.0);
    NSString* leftCap = opt.film_code.empty() ? @"KOMA HALF-FRAME" : [NSString stringWithUTF8String:opt.film_code.c_str()];
    NSString* rightCap = [NSString stringWithFormat:@"HALF-FRAME DIPTYCH · %02d / %02dA", opt.frame_number, opt.frame_number];
    NSColor* primaryInk = light
        ? [NSColor colorWithSRGBRed:48/255.0 green:46/255.0 blue:43/255.0 alpha:1.0]
        : [NSColor colorWithSRGBRed:228/255.0 green:185/255.0 blue:118/255.0 alpha:0.92];
    NSColor* secondaryInk = light
        ? [NSColor colorWithSRGBRed:132/255.0 green:128/255.0 blue:121/255.0 alpha:1.0]
        : [NSColor colorWithSRGBRed:166/255.0 green:160/255.0 blue:152/255.0 alpha:0.78];

    NSDictionary* attrL = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:fontSize weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName: primaryInk,
        NSKernAttributeName: @(fontSize * 0.08),
    };
    NSDictionary* attrR = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:fontSize * 0.86 weight:NSFontWeightRegular],
        NSForegroundColorAttributeName: secondaryInk,
        NSKernAttributeName: @(fontSize * 0.06),
    };
    NSSize szL = [leftCap sizeWithAttributes:attrL];
    NSSize szR = [rightCap sizeWithAttributes:attrR];
    CGFloat textY = (padBot - szL.height) * 0.50;
    [leftCap drawAtPoint:NSMakePoint(padSide, textY) withAttributes:attrL];
    [rightCap drawAtPoint:NSMakePoint(padSide + innerW - szR.width, textY) withAttributes:attrR];

    [NSGraphicsContext restoreGraphicsState];
    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out;
}

// ---------------------------------------------------------------------------
// Physical-Scale Light Table / Contact Sheet Exporter
// ---------------------------------------------------------------------------

static void physical_gate_mm(float formatMm, double imgAspect, double& outWmm, double& outHmm) {
    double a = std::clamp(imgAspect, 0.35, 3.0);
    if (formatMm <= 20.0f) {
        // Half-frame: 18x24mm (short side 18mm, long side 24mm)
        if (a <= 1.0) { outWmm = 18.0; outHmm = 18.0 / a; }
        else { outHmm = 18.0; outWmm = 18.0 * a; }
    } else if (formatMm <= 42.0f) {
        // 135 film: 36x24mm
        if (a >= 1.0) { outWmm = 36.0; outHmm = 36.0 / a; }
        else { outHmm = 36.0; outWmm = 36.0 * a; }
    } else if (formatMm <= 75.0f) {
        // 120 medium format: 56mm roll height (6x4.5, 6x6, 6x7)
        if (a >= 1.0) { outHmm = 56.0; outWmm = std::clamp(56.0 * a, 42.0, 84.0); }
        else { outWmm = 56.0; outHmm = std::clamp(56.0 / a, 42.0, 84.0); }
    } else {
        // 4x5 large format sheet: ~100x125mm
        if (a >= 1.0) { outHmm = 100.0; outWmm = std::clamp(100.0 * a, 90.0, 140.0); }
        else { outWmm = 100.0; outHmm = std::clamp(100.0 / a, 90.0, 140.0); }
    }
}

CGImageRef cf_render_contact_sheet(NSArray<NSDictionary*>* items,
                                   NSString* title,
                                   int theme,
                                   bool bits16) {
    if (!items.count) return nullptr;
    CGImageRef firstImg = (__bridge CGImageRef)items.firstObject[@"image"];
    if (!firstImg) return nullptr;

    // 240mm physical sheet width mapped to 3000px (12.5 px/mm)
    const double sheetWmm = 240.0;
    const double marginMm = 14.0;
    const double gapMm = 8.0;
    const double headerMm = 18.0;
    const double footerMm = 14.0;
    const double rebateMm = 2.6;
    const double captionMm = 5.0;
    const double usableWmm = sheetWmm - 2.0 * marginMm;

    struct PlacedTile {
        CGImageRef img;
        double xMm, yMm, wMm, hMm;
        int frameNum;
        float formatMm;
        NSString* label;
    };

    // Shelf-pack items in order using true relative millimeter dimensions
    std::vector<PlacedTile> placed;
    placed.reserve(items.count);
    double curX = marginMm;
    double curY = marginMm + headerMm;
    double rowH = 0.0;

    for (NSUInteger i = 0; i < items.count; ++i) {
        NSDictionary* it = items[i];
        CGImageRef img = (__bridge CGImageRef)it[@"image"];
        if (!img) continue;
        float fmt = it[@"formatMm"] ? [it[@"formatMm"] floatValue] : 36.0f;
        int fnum = it[@"frameNum"] ? [it[@"frameNum"] intValue] : int(i + 1);
        NSString* lbl = [it[@"label"] isKindOfClass:NSString.class] ? it[@"label"] : @"";
        double aspect = double(CGImageGetWidth(img)) / std::max(1.0, double(CGImageGetHeight(img)));
        double wMm = 36.0, hMm = 24.0;
        physical_gate_mm(fmt, aspect, wMm, hMm);

        double boxW = wMm + rebateMm * 2.0;
        double boxH = hMm + rebateMm * 2.0 + captionMm;
        if (boxW > usableWmm) {
            double sc = usableWmm / boxW;
            wMm *= sc; hMm *= sc;
            boxW = wMm + rebateMm * 2.0;
            boxH = hMm + rebateMm * 2.0 + captionMm;
        }
        if (curX > marginMm && curX + boxW > sheetWmm - marginMm + 0.01) {
            curX = marginMm;
            curY += rowH + gapMm;
            rowH = 0.0;
        }
        placed.push_back({img, curX, curY, wMm, hMm, fnum, fmt, lbl});
        curX += boxW + gapMm;
        rowH = std::max(rowH, boxH);
    }
    if (placed.empty()) return nullptr;

    const double totalHmm = std::max(160.0, curY + rowH + footerMm + marginMm);
    const double pxPerMm = std::min(12.5, 4200.0 / std::max(sheetWmm, totalHmm));
    const size_t cw = static_cast<size_t>(std::lround(sheetWmm * pxPerMm));
    const size_t ch = static_cast<size_t>(std::lround(totalHmm * pxPerMm));

    CGContextRef ctx = cf_create_canvas_context(cw, ch, bits16, firstImg);
    if (!ctx) return nullptr;
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);

    // Background theme: 0=5000K Light Table, 1=3200K Warm Light Table, 2=Darkroom Contact Paper
    const bool isDark = (theme == 2);
    if (theme == 1) {
        cf_set_srgb_fill(ctx, 246.0/255.0, 238.0/255.0, 224.0/255.0, 1.0);
    } else if (theme == 2) {
        cf_set_srgb_fill(ctx, 18.0/255.0, 18.0/255.0, 20.0/255.0, 1.0);
    } else {
        cf_set_srgb_fill(ctx, 244.0/255.0, 245.0/255.0, 247.0/255.0, 1.0);
    }
    CGContextFillRect(ctx, CGRectMake(0, 0, cw, ch));

    // Subtle millimeter ruler marks along top border
    cf_set_srgb_stroke(ctx, isDark ? 0.35 : 0.72, isDark ? 0.35 : 0.72, isDark ? 0.38 : 0.75, 0.55);
    CGContextSetLineWidth(ctx, 1.0);
    const double ruleY = double(ch) - (marginMm * 0.55) * pxPerMm;
    for (int mm = int(marginMm); mm <= int(sheetWmm - marginMm); mm += 5) {
        double rx = mm * pxPerMm;
        double tickH = (mm % 10 == 0) ? 3.0 * pxPerMm : 1.5 * pxPerMm;
        CGContextMoveToPoint(ctx, rx, ruleY);
        CGContextAddLineToPoint(ctx, rx, ruleY - tickH);
    }
    CGContextStrokePath(ctx);

    NSGraphicsContext* nsCtx = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:nsCtx];

    NSColor* titleInk = isDark
        ? [NSColor colorWithSRGBRed:232/255.0 green:228/255.0 blue:220/255.0 alpha:0.92]
        : [NSColor colorWithSRGBRed:34/255.0 green:34/255.0 blue:36/255.0 alpha:0.92];
    NSColor* subInk = isDark
        ? [NSColor colorWithSRGBRed:164/255.0 green:160/255.0 blue:154/255.0 alpha:0.80]
        : [NSColor colorWithSRGBRed:110/255.0 green:110/255.0 blue:116/255.0 alpha:0.85];

    CGFloat headerFont = static_cast<CGFloat>(4.0 * pxPerMm);
    NSString* headerText = title.length ? title : @"KOMA LIGHT TABLE · CONTACT SHEET";
    NSString* metaRight = [NSString stringWithFormat:@"%zu FRAMES · TRUE PHYSICAL MM SCALE (1:1)", placed.size()];
    NSDictionary* hAttr = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:headerFont weight:NSFontWeightBold],
        NSForegroundColorAttributeName: titleInk,
        NSKernAttributeName: @(headerFont * 0.08),
    };
    NSDictionary* sAttr = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:headerFont * 0.68 weight:NSFontWeightRegular],
        NSForegroundColorAttributeName: subInk,
        NSKernAttributeName: @(headerFont * 0.05),
    };
    CGFloat headerY = static_cast<CGFloat>(double(ch) - (marginMm + headerMm * 0.68) * pxPerMm);
    [headerText drawAtPoint:NSMakePoint(marginMm * pxPerMm, headerY) withAttributes:hAttr];
    NSSize rSz = [metaRight sizeWithAttributes:sAttr];
    [metaRight drawAtPoint:NSMakePoint((sheetWmm - marginMm) * pxPerMm - rSz.width, headerY + headerFont * 0.14) withAttributes:sAttr];

    // Draw each tile with authentic film rebate frame and millimeter-accurate proportions
    CGFloat capFont = static_cast<CGFloat>(2.4 * pxPerMm);
    NSDictionary* capAttr = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:capFont weight:NSFontWeightMedium],
        NSForegroundColorAttributeName: subInk,
    };

    for (const auto& t : placed) {
        double bx = t.xMm * pxPerMm;
        double bw = (t.wMm + rebateMm * 2.0) * pxPerMm;
        double bh = (t.hMm + rebateMm * 2.0) * pxPerMm;
        // Convert top-down mm coordinate to CoreGraphics bottom-up Y
        double by = double(ch) - (t.yMm * pxPerMm) - bh;

        // Soft backlit drop shadow on light table themes
        if (!isDark) {
            CGContextSaveGState(ctx);
            CGColorRef sh = cf_create_srgb_color(0, 0, 0, 0.16);
            CGContextSetShadowWithColor(ctx, CGSizeMake(0, -1.2 * pxPerMm), 2.8 * pxPerMm, sh);
            CGColorRelease(sh);
            cf_set_srgb_fill(ctx, 0.06, 0.06, 0.06, 1.0);
            CGContextFillRect(ctx, CGRectMake(bx, by, bw, bh));
            CGContextRestoreGState(ctx);
        } else {
            cf_set_srgb_fill(ctx, 0.03, 0.03, 0.03, 1.0);
            CGContextFillRect(ctx, CGRectMake(bx, by, bw, bh));
            cf_set_srgb_stroke(ctx, 0.24, 0.24, 0.26, 0.6);
            CGContextSetLineWidth(ctx, 1.0);
            CGContextStrokeRect(ctx, CGRectMake(bx, by, bw, bh));
        }

        CGRect imgRect = CGRectMake(bx + rebateMm * pxPerMm, by + rebateMm * pxPerMm,
                                    t.wMm * pxPerMm, t.hMm * pxPerMm);
        CGContextDrawImage(ctx, imgRect, t.img);

        NSString* fmtStr = t.formatMm <= 20.f ? @"HALF" : (t.formatMm <= 42.f ? @"135" : (t.formatMm <= 75.f ? @"120" : @"4×5"));
        NSString* cap = t.label.length
            ? [NSString stringWithFormat:@"%02d · %@ · %@", t.frameNum, fmtStr, t.label]
            : [NSString stringWithFormat:@"%02d · %@ (%.0f×%.0fmm)", t.frameNum, fmtStr, t.wMm, t.hMm];
        NSMutableParagraphStyle* pStyle = [NSMutableParagraphStyle new];
        pStyle.lineBreakMode = NSLineBreakByTruncatingTail;
        NSMutableDictionary* tileCapAttr = [capAttr mutableCopy];
        tileCapAttr[NSParagraphStyleAttributeName] = pStyle;
        CGRect capRect = CGRectMake(bx, by - captionMm * 0.92 * pxPerMm, bw, captionMm * 0.90 * pxPerMm);
        [cap drawWithRect:capRect options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingTruncatesLastVisibleLine attributes:tileCapAttr];
    }

    // Bottom scale bar (50 mm physical reference)
    double barY = marginMm * 0.65 * pxPerMm;
    double barX = marginMm * pxPerMm;
    double barW = 50.0 * pxPerMm;
    cf_set_srgb_stroke(ctx, isDark ? 0.55 : 0.35, isDark ? 0.55 : 0.35, isDark ? 0.58 : 0.38, 0.85);
    CGContextSetLineWidth(ctx, 1.5);
    CGContextMoveToPoint(ctx, barX, barY);
    CGContextAddLineToPoint(ctx, barX + barW, barY);
    CGContextMoveToPoint(ctx, barX, barY - 2.0 * pxPerMm);
    CGContextAddLineToPoint(ctx, barX, barY + 2.0 * pxPerMm);
    CGContextMoveToPoint(ctx, barX + barW, barY - 2.0 * pxPerMm);
    CGContextAddLineToPoint(ctx, barX + barW, barY + 2.0 * pxPerMm);
    CGContextStrokePath(ctx);
    [@"50 mm SCALE" drawAtPoint:NSMakePoint(barX + barW + 3.0 * pxPerMm, barY - capFont * 0.55) withAttributes:capAttr];

    [NSGraphicsContext restoreGraphicsState];
    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out;
}
