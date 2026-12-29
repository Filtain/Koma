#pragma once

#include "koma_color_space.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi1_4.h>
#endif

namespace koma {

// ---------------------------------------------------------------------------
// Cross-Platform Windows Display Strategy & Double-CMS Prevention Model
// (Compiles and unit-tests cleanly on macOS, Linux, and Windows)
// ---------------------------------------------------------------------------

enum class WindowsSwapChainMode : uint32_t {
    ScRgbFp16           = 0, // Win11 ACM / HDR / WCG active -> FP16 scRGB, OS DWM handles ICC
    SdrWithMonitorIccLut = 1, // Legacy SDR desktop with valid monitor ICC -> app 33^3 LUT
    SdrFallbackSrgb     = 2, // Legacy SDR desktop without valid ICC -> safe sRGB gamut compression
};

// Mirrors DXGI_FORMAT numeric values so the decision engine is testable without Windows headers.
enum class WinDxgiFormat : uint32_t {
    R16G16B16A16_FLOAT = 10,
    R10G10B10A2_UNORM  = 24,
    R8G8B8A8_UNORM     = 28,
};

// Mirrors DXGI_COLOR_SPACE_TYPE numeric values.
enum class WinDxgiColorSpace : uint32_t {
    RGB_FULL_G22_NONE_P709 = 0,  // Standard SDR sRGB/Rec.709 gamma 2.2
    RGB_FULL_G10_NONE_P709 = 1, // Linear scRGB (FP16) for Win11 ACM / HDR / WCG
};

struct WinMonitorState {
    bool advancedColorSupported = false;
    bool advancedColorEnabled   = false; // True when Win11 ACM or HDR/WCG is active on this monitor
    bool wideColorEnforced      = false;
    bool hasMonitorIccProfile   = false;
    bool iccProfileIsValid      = false;
    bool prefer10BitSdr         = true;
    float sdrWhiteLevelNits     = 80.0f; // 80 nits == scRGB 1.0 reference white
    std::string monitorDeviceName;
    std::string iccProfilePath;
};

struct WindowsDisplayStrategy {
    WindowsSwapChainMode mode      = WindowsSwapChainMode::SdrFallbackSrgb;
    WinDxgiFormat dxgiFormat       = WinDxgiFormat::R8G8B8A8_UNORM;
    WinDxgiColorSpace dxgiColorSpace = WinDxgiColorSpace::RGB_FULL_G22_NONE_P709;
    DisplayMode displayMode        = DisplayMode::StandardSDR;
    ColorSpace engineTargetSpace   = ColorSpace::SRGB;
    bool enableAppMonitorIccLut    = false; // MUST be false when advancedColorEnabled == true!
    bool applySrgbGamutCompression = true;  // True in legacy SDR fallback without ICC
    bool doubleCmsPrevented        = false; // True when ACM is active and monitor ICC was intentionally bypassed
    std::string reason;
};

/// Pure deterministic Windows display color-management resolver with Double-CMS prevention.
WindowsDisplayStrategy resolve_windows_display_strategy(const WinMonitorState& state);

/// Per-monitor CMS cache & Display 3D LUT manager.
class WinDisplayCmsController {
public:
    struct CachedMonitorEntry {
        WinMonitorState state;
        WindowsDisplayStrategy strategy;
        IccMatrixTrcProfile iccProfile;
        DisplayLut33 displayLut;
        uint64_t generation = 0;

        bool matches(const WinMonitorState& current, ColorSpace workingSpace, bool workingIsLinear) const;
    };

    /// Invalidate all cached monitor entries & baked LUTs (call on WM_DISPLAYCHANGE or monitor move).
    void on_display_change();

    /// Configure and cache a monitor entry from an explicit state + optional ICC byte payload
    /// (cross-platform entry point used by both Win32 loader and macOS/CI unit tests).
    const CachedMonitorEntry& configure_monitor(
        const std::string& monitorKey,
        WinMonitorState state,
        const uint8_t* iccBytes = nullptr,
        size_t iccSize = 0,
        ColorSpace workingSpace = ColorSpace::Rec2020,
        bool workingIsLinear = false
    );

    /// Retrieve cached entry for a monitor key, or nullptr if invalidated / absent.
    const CachedMonitorEntry* find_cached(const std::string& monitorKey) const;

    uint64_t generation() const { return generation_; }

#ifdef _WIN32
    /// Query live Windows display ACM state + default monitor ICC profile for the monitor hosting `hwnd`.
    WinMonitorState query_monitor_state(HWND hwnd) const;

    /// Query + resolve + bake (if needed) for the window's active monitor.
    const CachedMonitorEntry& update_for_window(
        HWND hwnd,
        ColorSpace workingSpace = ColorSpace::Rec2020,
        bool workingIsLinear = false
    );

    /// Apply DXGI_COLOR_SPACE_TYPE to an IDXGISwapChain3 matching the resolved strategy.
    static bool configure_dxgi_swapchain(IDXGISwapChain3* swapChain, const WindowsDisplayStrategy& strategy);
#endif

private:
    uint64_t generation_ = 1;
    std::unordered_map<std::string, CachedMonitorEntry> cache_;
};

} // namespace koma
