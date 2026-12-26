#pragma once
#import <Foundation/Foundation.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// Built-in offline optical lens profile database for automatic distortion,
// linear illumination falloff (vignette), and lateral chromatic aberration correction.
// Zero external dependencies; works identically for Core Image RAW and LibRaw inputs.
namespace KomaLensDB {

struct LensProfileEntry {
    const char* token1;       // Required case-insensitive substring in EXIF lens/camera
    const char* token2;       // Optional second substring ("" = unused)
    const char* displayName;
    double minFocalMm;
    double maxFocalMm;
    double distWide;          // KomaPhoto distortion (-100..+100; negative corrects barrel, positive corrects pincushion)
    double distTele;
    double vigWideOpen;       // KomaPhoto lensVignette (+0..100 compensates corner light falloff)
    double vigStoppedDown;
    double maxAperture;       // f-number of wide-open aperture (e.g. 1.4, 2.0, 2.8)
    double caRed;             // per-mille radial shift (-10..+10)
    double caBlue;
};

static const std::vector<LensProfileEntry>& entries() {
    static const std::vector<LensProfileEntry> kDB = {
        // Sony E / FE
        {"fe 24mm f1.4",        "gm",     "Sony FE 24mm F1.4 GM",             24, 24,  -6.5,  -6.5, 42, 16, 1.4,  0.2, -0.3},
        {"fe 35mm f1.4",        "gm",     "Sony FE 35mm F1.4 GM",             35, 35,  -4.2,  -4.2, 36, 12, 1.4,  0.1, -0.2},
        {"fe 35mm f1.8",        "",       "Sony FE 35mm F1.8",                35, 35,  -5.5,  -5.5, 34, 14, 1.8,  0.2, -0.3},
        {"fe 50mm f1.2",        "gm",     "Sony FE 50mm F1.2 GM",             50, 50,   1.8,   1.8, 38, 12, 1.2,  0.1, -0.1},
        {"fe 50mm f1.4",        "gm",     "Sony FE 50mm F1.4 GM",             50, 50,   2.2,   2.2, 34, 10, 1.4,  0.1, -0.1},
        {"fe 55mm f1.8",        "za",     "Sony Sonnar T* FE 55mm F1.8 ZA",   55, 55,   3.0,   3.0, 32, 12, 1.8,  0.2, -0.2},
        {"fe 85mm f1.4",        "gm",     "Sony FE 85mm F1.4 GM",             85, 85,   3.6,   3.6, 30, 10, 1.4,  0.1, -0.2},
        {"fe 85mm f1.8",        "",       "Sony FE 85mm F1.8",                85, 85,   4.0,   4.0, 28, 10, 1.8,  0.2, -0.2},
        {"fe 24-70mm f2.8",     "gm",     "Sony FE 24-70mm F2.8 GM",          24, 70, -14.0,   6.5, 36, 14, 2.8,  0.3, -0.4},
        {"fe 28-70mm f3.5",     "",       "Sony FE 28-70mm F3.5-5.6 OSS",     28, 70, -16.0,   7.5, 32, 14, 3.5,  0.4, -0.5},
        {"fe 20-70mm f4",       "",       "Sony FE 20-70mm F4 G",             20, 70, -24.0,   5.5, 40, 18, 4.0,  0.3, -0.4},
        {"fe 16-35mm f2.8",     "gm",     "Sony FE 16-35mm F2.8 GM",          16, 35, -18.0,   3.5, 38, 16, 2.8,  0.4, -0.5},
        {"fe 70-200mm f2.8",    "gm",     "Sony FE 70-200mm F2.8 GM",         70,200,  -3.0,   5.5, 26, 10, 2.8,  0.1, -0.2},
        {"fe 40mm f2.5",        "",       "Sony FE 40mm F2.5 G",              40, 40,  -4.5,  -4.5, 34, 14, 2.5,  0.1, -0.2},

        // Fujifilm X / GFX / X100
        {"xf18mmf1.4",          "",       "Fujifilm XF 18mm F1.4 R LM WR",    18, 18,  -8.0,  -8.0, 34, 14, 1.4,  0.2, -0.2},
        {"xf23mmf1.4",          "",       "Fujifilm XF 23mm F1.4 R",          23, 23,  -5.5,  -5.5, 32, 12, 1.4,  0.2, -0.3},
        {"xf23mmf2",            "",       "Fujifilm XF 23mm F2 R WR",         23, 23, -12.0, -12.0, 34, 14, 2.0,  0.3, -0.3},
        {"xf27mmf2.8",          "",       "Fujifilm XF 27mm F2.8 R WR",       27, 27,  -7.5,  -7.5, 30, 12, 2.8,  0.2, -0.2},
        {"xf33mmf1.4",          "",       "Fujifilm XF 33mm F1.4 R LM WR",    33, 33,  -2.5,  -2.5, 28, 10, 1.4,  0.1, -0.1},
        {"xf35mmf1.4",          "",       "Fujifilm XF 35mm F1.4 R",          35, 35,  -3.5,  -3.5, 30, 10, 1.4,  0.2, -0.3},
        {"xf35mmf2",            "",       "Fujifilm XF 35mm F2 R WR",         35, 35,  -5.0,  -5.0, 26, 10, 2.0,  0.2, -0.2},
        {"xf56mmf1.2",          "",       "Fujifilm XF 56mm F1.2 R",          56, 56,   2.8,   2.8, 32, 10, 1.2,  0.1, -0.2},
        {"xf16-55mmf2.8",       "",       "Fujifilm XF 16-55mm F2.8 R LM WR", 16, 55, -14.0,   5.0, 32, 12, 2.8,  0.3, -0.3},
        {"xf18-55mmf2.8",       "",       "Fujifilm XF 18-55mm F2.8-4",       18, 55, -15.0,   4.5, 30, 12, 2.8,  0.3, -0.4},
        {"x100",                "",       "Fujifilm X100 23mm F2",            23, 23,  -7.0,  -7.0, 30, 12, 2.0,  0.2, -0.2},
        {"gf55mmf1.7",          "",       "Fujifilm GF 55mm F1.7 R WR",       55, 55,  -3.0,  -3.0, 30, 10, 1.7,  0.1, -0.1},

        // Leica M / Q / SL
        {"summilux",            "28",     "Leica Summilux 28mm f/1.7 (Q)",    28, 28, -11.5, -11.5, 38, 14, 1.7,  0.2, -0.2},
        {"summilux",            "35",     "Leica Summilux-M 35mm f/1.4",      35, 35,  -4.0,  -4.0, 36, 14, 1.4,  0.1, -0.2},
        {"summicron",           "35",     "Leica Summicron-M 35mm f/2",       35, 35,  -3.2,  -3.2, 30, 12, 2.0,  0.1, -0.1},
        {"summilux",            "50",     "Leica Summilux-M 50mm f/1.4",      50, 50,   1.5,   1.5, 34, 10, 1.4,  0.1, -0.1},
        {"summicron",           "50",     "Leica Summicron-M 50mm f/2",       50, 50,   1.0,   1.0, 26,  8, 2.0,  0.0, -0.1},
        {"leica q",             "",       "Leica Q Summilux 28mm f/1.7",      28, 28, -11.5, -11.5, 38, 14, 1.7,  0.2, -0.2},

        // Ricoh GR
        {"gr iii",              "x",      "Ricoh GR IIIx (26.1mm f/2.8)",     26, 26,  -3.8,  -3.8, 32, 12, 2.8,  0.1, -0.2},
        {"gr iii",              "",       "Ricoh GR III (18.3mm f/2.8)",      18, 18,  -6.5,  -6.5, 36, 14, 2.8,  0.2, -0.2},

        // Canon RF / EF
        {"rf28-70mm f2",        "",       "Canon RF 28-70mm F2L USM",         28, 70, -12.0,   5.5, 36, 14, 2.0,  0.2, -0.3},
        {"rf24-70mm f2.8",      "",       "Canon RF 24-70mm F2.8L IS USM",    24, 70, -15.0,   6.0, 36, 14, 2.8,  0.3, -0.3},
        {"rf35mm f1.8",         "",       "Canon RF 35mm F1.8 Macro IS",      35, 35, -10.5, -10.5, 38, 16, 1.8,  0.3, -0.4},
        {"rf50mm f1.2",         "",       "Canon RF 50mm F1.2L USM",          50, 50,   2.0,   2.0, 38, 12, 1.2,  0.1, -0.1},
        {"rf50mm f1.8",         "",       "Canon RF 50mm F1.8 STM",           50, 50,  -4.5,  -4.5, 36, 14, 1.8,  0.2, -0.3},
        {"rf85mm f1.2",         "",       "Canon RF 85mm F1.2L USM",          85, 85,   3.0,   3.0, 32, 10, 1.2,  0.1, -0.1},

        // Nikon Z
        {"nikkor z 24-70mm",    "2.8",    "Nikon NIKKOR Z 24-70mm f/2.8 S",   24, 70, -11.0,   5.0, 34, 12, 2.8,  0.2, -0.3},
        {"nikkor z 35mm",       "1.8",    "Nikon NIKKOR Z 35mm f/1.8 S",      35, 35,  -4.0,  -4.0, 30, 12, 1.8,  0.1, -0.2},
        {"nikkor z 40mm",       "2",      "Nikon NIKKOR Z 40mm f/2",          40, 40,  -5.0,  -5.0, 34, 14, 2.0,  0.2, -0.2},
        {"nikkor z 50mm",       "1.8",    "Nikon NIKKOR Z 50mm f/1.8 S",      50, 50,   1.2,   1.2, 26,  8, 1.8,  0.1, -0.1},
        {"nikkor z 85mm",       "1.8",    "Nikon NIKKOR Z 85mm f/1.8 S",      85, 85,   3.2,   3.2, 26,  8, 1.8,  0.1, -0.1},

        // Sigma / Tamron / Zeiss / Voigtlander
        {"sigma",               "35mm",   "Sigma 35mm F1.4 DG DN Art",        35, 35,  -6.0,  -6.0, 38, 14, 1.4,  0.2, -0.3},
        {"sigma",               "50mm",   "Sigma 50mm F1.4 DG DN Art",        50, 50,   3.5,   3.5, 36, 12, 1.4,  0.2, -0.2},
        {"sigma",               "24-70",  "Sigma 24-70mm F2.8 DG DN Art",     24, 70, -15.5,   6.0, 38, 16, 2.8,  0.3, -0.4},
        {"sigma",               "28-70",  "Sigma 28-70mm F2.8 DG DN C",       28, 70, -14.5,   6.5, 36, 16, 2.8,  0.3, -0.4},
        {"tamron",              "28-75",  "Tamron 28-75mm F/2.8 Di III",      28, 75, -14.0,   6.5, 34, 14, 2.8,  0.3, -0.4},
        {"voigtlander",         "35",     "Voigtlander 35mm F1.4 / F2",       35, 35,  -4.5,  -4.5, 42, 16, 1.4,  0.2, -0.3},
        {"voigtlander",         "40",     "Voigtlander Nokton 40mm F1.2",     40, 40,  -3.0,  -3.0, 44, 16, 1.2,  0.2, -0.3},
        {"zeiss",               "35",     "Zeiss 35mm",                       35, 35,  -4.0,  -4.0, 34, 12, 2.0,  0.1, -0.2},
        {"zeiss",               "50",     "Zeiss 50mm",                       50, 50,   1.5,   1.5, 30, 10, 1.4,  0.1, -0.1},

        // iPhone / Mobile ProRAW
        {"iphone",              "main",   "iPhone Main Wide Camera",          24, 26,  -3.0,  -3.0, 16, 10, 1.78, 0.0,  0.0},
        {"iphone",              "ultra",  "iPhone Ultra Wide Camera",         13, 14,  -8.0,  -8.0, 24, 16, 2.2,  0.2, -0.2},
    };
    return kDB;
}

static inline std::string to_lower_ascii(const std::string& s) {
    std::string out = s;
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return out;
}

static inline double round1(double v) { return std::round(v * 10.0) / 10.0; }

// Match an EXIF camera + lens + focal length + aperture to an optical correction profile.
// Always returns a dictionary (matched=YES for database hit, or matched=NO with focal heuristic when focalMm > 0).
static NSDictionary* match(NSString* camera, NSString* lens, double focalMm, double fNumber) {
    std::string camL = to_lower_ascii(camera ? camera.UTF8String : "");
    std::string lensL = to_lower_ascii(lens ? lens.UTF8String : "");
    std::string hay = lensL + " " + camL;

    const LensProfileEntry* best = nullptr;
    for (const auto& e : entries()) {
        if (hay.find(e.token1) == std::string::npos) continue;
        if (e.token2[0] != '\0' && hay.find(e.token2) == std::string::npos) continue;
        best = &e;
        break;
    }

    auto apertureFactor = [](double f, double fOpen) -> double {
        if (f <= 0.0 || fOpen <= 0.0) return 0.55;
        // 0 = wide open, 1 = stopped down >= 2.5 stops
        double stops = std::max(0.0, 2.0 * std::log2(std::max(f, fOpen) / fOpen));
        return std::clamp(stops / 2.5, 0.0, 1.0);
    };

    if (best) {
        double tF = 0.0;
        if (best->maxFocalMm > best->minFocalMm && focalMm > 0.0) {
            tF = std::clamp((focalMm - best->minFocalMm) / (best->maxFocalMm - best->minFocalMm), 0.0, 1.0);
        }
        double dist = best->distWide + (best->distTele - best->distWide) * tF;
        double tA = apertureFactor(fNumber, best->maxAperture);
        double vig = best->vigWideOpen + (best->vigStoppedDown - best->vigWideOpen) * tA;
        return @{
            @"matched": @YES,
            @"source": @"database",
            @"name": [NSString stringWithUTF8String:best->displayName],
            @"distortion": @(round1(dist)),
            @"lensVignette": @(round1(vig)),
            @"caRed": @(round1(best->caRed)),
            @"caBlue": @(round1(best->caBlue)),
        };
    }

    // Fallback optical heuristic based on EXIF focal length & aperture when lens is not in DB
    if (focalMm > 0.0) {
        double dist = 0.0;
        if (focalMm <= 20.0) dist = -12.0;
        else if (focalMm <= 28.0) dist = -7.5;
        else if (focalMm <= 38.0) dist = -4.0;
        else if (focalMm >= 75.0) dist = 3.0;
        double vig = (fNumber > 0.0 && fNumber <= 2.2) ? 28.0 : (focalMm <= 28.0 ? 22.0 : 14.0);
        NSString* label = lens.length
            ? [NSString stringWithFormat:@"%@（按 %.0fmm 焦段估算）", lens, focalMm]
            : [NSString stringWithFormat:@"通用 %.0fmm 光学估算", focalMm];
        return @{
            @"matched": @YES,
            @"source": @"focal_estimate",
            @"name": label,
            @"distortion": @(round1(dist)),
            @"lensVignette": @(round1(vig)),
            @"caRed": @(focalMm <= 28.0 ? 0.2 : 0.1),
            @"caBlue": @(focalMm <= 28.0 ? -0.3 : -0.1),
        };
    }

    return @{
        @"matched": @NO,
        @"source": @"none",
        @"name": lens.length ? lens : @"未检测到镜头 EXIF",
        @"distortion": @0,
        @"lensVignette": @0,
        @"caRed": @0,
        @"caBlue": @0,
    };
}

} // namespace KomaLensDB
