#pragma once

#include "../common/koma_color_space.hpp"

#include <cstdint>
#include <string>

namespace koma {

// ---------------------------------------------------------------------------
// Cross-Platform Android Vulkan SwapChain Color Space Selector
// (Compiles and unit-tests cleanly on macOS, Linux, Windows, and Android NDK)
// ---------------------------------------------------------------------------

// Mirrors VkColorSpaceKHR numeric values (no Vulkan SDK header required for unit tests).
enum class AndroidVkColorSpace : uint32_t {
    SRGB_NONLINEAR_KHR       = 0,
    DISPLAY_P3_NONLINEAR_EXT = 1000104001,
    EXTENDED_SRGB_LINEAR_EXT = 1000104002,
};

// Mirrors VkFormat numeric values.
enum class AndroidVkFormat : uint32_t {
    R8G8B8A8_UNORM           = 37,
    A2B10G10R10_UNORM_PACK32 = 64,
    R16G16B16A16_SFLOAT      = 97,
};

struct AndroidDisplayCaps {
    int apiLevel                     = 33;
    bool activityWideColorEnabled    = false; // Window.colorMode == COLOR_MODE_WIDE_COLOR_GAMUT
    bool displayIsWideColorGamut     = false; // Display.isWideColorGamut && Configuration.isScreenWideColorGamut
    bool vulkanSupportsDisplayP3     = false; // VK_EXT_swapchain_colorspace + VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT
    bool vulkanSupportsFp16Swapchain = false; // VK_FORMAT_R16G16B16A16_SFLOAT surface format supported
    bool vulkanSupports10BitSwapchain = false; // VK_FORMAT_A2B10G10R10_UNORM_PACK32 surface format supported
    bool dataSpaceDisplayP3Supported = false; // API 33+ DataSpace.DATASPACE_DISPLAY_P3
    bool ultraHdrGainMapSupported    = false; // API 34+ Ultra HDR Gainmap support
    bool oemVividModeSuspected       = false; // OEM "Vivid"/"Saturated" display profile heuristic
    std::string deviceManufacturer;
    std::string displayName;
};

struct AndroidDisplayStrategy {
    AndroidVkColorSpace vkColorSpace = AndroidVkColorSpace::SRGB_NONLINEAR_KHR;
    AndroidVkFormat vkFormat         = AndroidVkFormat::R8G8B8A8_UNORM;
    DisplayMode displayMode          = DisplayMode::StandardSDR;
    ColorSpace engineTargetSpace     = ColorSpace::SRGB;
    bool wideColorActive             = false;
    bool useEngineSrgbGamutCompression = true;
    bool showOemVividModeWarning     = false;
    bool ultraHdrExportAvailable     = false;
    std::string advisoryMessage;
};

/// Pure deterministic Android Vulkan wide-gamut swapchain selector.
AndroidDisplayStrategy resolve_android_display_strategy(const AndroidDisplayCaps& caps);

/// Convenience heuristic to check whether a manufacturer commonly ships with
/// an over-saturated "Vivid" color mode by default (informs user advisory).
bool is_oem_vivid_mode_prone_manufacturer(const std::string& manufacturer);

} // namespace koma
