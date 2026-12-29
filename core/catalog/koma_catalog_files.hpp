#pragma once
#include <cstdint>
#include <filesystem>

// Minimal filesystem contract supplied by the host or the desktop adapter.
// Copies are staged on the destination filesystem by the calling operation.
namespace koma::catalog::files {
std::intptr_t claim(const std::filesystem::path& database);
void release(std::intptr_t owner) noexcept;
bool localFile(const std::filesystem::path& path);
void sync(const std::filesystem::path& stagedFile);
void publish(const std::filesystem::path& stagedFile,const std::filesystem::path& destination,bool replace);
} // namespace koma::catalog::files
