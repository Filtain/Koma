#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace koma::catalog {

// All paths are UTF-8, absolute, and kept verbatim. The catalog never opens
// originals. Decoding, file availability and path selection belong to the host.
struct Photo {
    std::string id, path, folder, filename, ext, capturedAt, camera, lens, shutter;
    int width = 0, height = 0, iso = 0, rating = 0, colorTag = 0;
    double focalMm = 0, aperture = 0, formatMm = 0;
    bool raw = false, favorite = false, edited = false;
    int64_t importedAt = 0;
    std::string editJson; // Filled only for a single-photo lookup.
};

struct Filter {
    std::string scope, folder, album, format, search, sortBy, camera, lens;
    int minRating = 0, colorTag = 0, minIso = 0;
    double minFocal = 0, maxFocal = 0, maxAperture = 0;
};

struct Group {
    std::string id, name;
    int64_t count = 0;
};

struct Library {
    int64_t all = 0, recent = 0, favorites = 0, edited = 0;
    std::vector<Group> folders, albums, cameras, lenses;
    std::vector<Photo> photos;
};

// Paths must refer to members of this import. An optional legacy ID allows
// existing projects to reuse albums created by an older platform adapter.
struct ImportAlbum {
    std::string name;
    std::vector<std::string> paths;
    std::string legacyId;
};

struct Metadata {
    std::optional<int> rating, colorTag;
    std::optional<bool> favorite;
};

struct Variant {
    std::string id, name, json;
    int64_t created = 0, updated = 0;
};

using Ids = std::vector<std::string>;

} // namespace koma::catalog
