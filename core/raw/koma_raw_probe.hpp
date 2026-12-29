#pragma once
#include <cstdint>
#include <type_traits>

namespace koma::raw {
// Local, fixed-width wire format for a header-only LibRaw probe. stdout is
// binary just as for RAW5. Both processes must agree on the size and version.
struct Probe {
    uint32_t magic=0x3149524b; // KRI1
    uint32_t width=0,height=0;
    float iso=0,shutter=0,aperture=0,focal=0;
    char camera[128]{},lens[128]{},capture[32]{};
};
static_assert(std::is_trivially_copyable_v<Probe> && sizeof(Probe)==316);
} // namespace koma::raw
