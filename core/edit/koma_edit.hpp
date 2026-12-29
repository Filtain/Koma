#pragma once
#include "koma_develop.hpp"
#include "koma_defaults.gen.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace koma::edit {

inline constexpr char originalProfile[] = "@original";

// Platform adapters unpack their native dictionary. Only the core interprets
// versions, applies defaults, or maps controls to renderer parameters.
struct Numbers {
    std::map<std::string, float, std::less<>> values;
    bool has(std::string_view key) const { return values.find(key) != values.end(); }
    float number(std::string_view key, float fallback = 0) const;
    int integer(std::string_view key, int fallback = 0) const;
};

using Points = std::vector<std::pair<float, float>>;
struct Stroke {
    float radius, softness, flow;
    Points points;
};

struct Layer : Numbers {
    std::vector<Stroke> strokes;
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> raster;
};

struct Grade : Numbers {
    std::set<std::string, std::less<>> muted;
    std::map<std::string, std::vector<float>, std::less<>> vectors;
    std::map<std::string, Points, std::less<>> curves;
    std::vector<Layer> layers;
};

struct Film : Numbers {
    bool saved = false;
    std::string recipe = recipes::defaultRecipe;
    std::string calibration = "original";
    std::string scanner;
    std::vector<double> card;

    int version() const;
    bool jpegDisabled() const;
    std::string profile() const;
    DevelopOptions develop(float baseEv) const;
    CFDarkroomOptions darkroom() const;
};

// Render tasks retain these buffers across asynchronous copies. CFMaskSet
// contains non-owning views and must never point into a temporary UI message.
struct MaskStorage {
    std::vector<CFMask> layers;
    std::vector<CFSegment> segments;
    std::vector<uint32_t> grid;
    CFMaskSet data{};
    uint64_t hash = 14695981039346656037ULL;
};
struct GradeOptions : CFGradingOptions {
    std::shared_ptr<const MaskStorage> owner;
};

bool validCard(const std::vector<double>& sample);
int version(bool saved, int value);
CFSoftProofMode softProof(std::string_view name);
void grading(Grade controls, GradeOptions& result);

} // namespace koma::edit
