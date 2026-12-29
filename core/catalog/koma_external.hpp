#pragma once
#include "koma_library.hpp"
#include <filesystem>
#include <functional>

namespace koma::catalog::external {
struct Catalog {
    std::string kind, name;
    std::vector<Photo> entries;
    std::vector<ImportAlbum> collections;
    size_t offline=0,relocated=0;
};
using Supported=std::function<bool(const std::string& extension)>;

// Only copy the supplied DB + WAL. SQLite is never opened on the original.
// The platform supplies supported formats and any additional local mount points.
Catalog inspect(const std::filesystem::path& database,const Supported& supported,
                const std::vector<std::filesystem::path>& mounts={});
} // namespace koma::catalog::external
