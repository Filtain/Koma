#include "KomaWinDisplayCMS.hpp"

#include <filesystem>
#include <fstream>
#include <utility>

#ifdef _WIN32
#include <icm.h>
#include <wingdi.h>
#ifdef _MSC_VER
#pragma comment(lib, "mscms.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#endif
#endif

namespace koma {

#ifdef _WIN32
// Keep the portable strategy's numeric values safe for direct DXGI interop.
static_assert(uint32_t(WinDxgiColorSpace::RGB_FULL_G10_NONE_P709) == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
static_assert(uint32_t(WinDxgiColorSpace::RGB_FULL_G22_NONE_P709) == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
static_assert(uint32_t(WinDxgiFormat::R16G16B16A16_FLOAT) == DXGI_FORMAT_R16G16B16A16_FLOAT);
static_assert(uint32_t(WinDxgiFormat::R10G10B10A2_UNORM) == DXGI_FORMAT_R10G10B10A2_UNORM);
static_assert(uint32_t(WinDxgiFormat::R8G8B8A8_UNORM) == DXGI_FORMAT_R8G8B8A8_UNORM);
#endif

WindowsDisplayStrategy resolve_windows_display_strategy(const WinMonitorState& state) {
    WindowsDisplayStrategy out{};

    // Case 1: Windows 11 Automatic Color Management (ACM) or HDR/WCG is enabled.
    // DWM owns the monitor calibration & gamut mapping from scRGB FP16 -> monitor native.
    // Applying an app-side monitor ICC LUT here would cause catastrophic Double CMS!
    if (state.advancedColorEnabled) {
        out.mode = WindowsSwapChainMode::ScRgbFp16;
        out.dxgiFormat = WinDxgiFormat::R16G16B16A16_FLOAT;
        out.dxgiColorSpace = WinDxgiColorSpace::RGB_FULL_G10_NONE_P709;
        out.displayMode = DisplayMode::ScRgbFp16;
        out.engineTargetSpace = ColorSpace::SRGB; // linear scRGB (Rec.709 primaries, extended range)
        out.enableAppMonitorIccLut = false;
        out.applySrgbGamutCompression = false;
        out.doubleCmsPrevented = state.hasMonitorIccProfile;
        out.reason = state.hasMonitorIccProfile
            ? "Windows ACM/WCG active: using scRGB FP16 swapchain and disabling app-side monitor ICC LUT to prevent Double CMS."
            : "Windows ACM/WCG active: using scRGB FP16 swapchain (DWM manages wide-gamut display transform).";
        return out;
    }

    // Case 2: Legacy SDR desktop with a valid monitor ICC profile.
    // App bakes Working -> Monitor ICC into a 33^3 Display 3D LUT with constant-L/h gamut compression.
    if (state.hasMonitorIccProfile && state.iccProfileIsValid) {
        out.mode = WindowsSwapChainMode::SdrWithMonitorIccLut;
        out.dxgiFormat = state.prefer10BitSdr ? WinDxgiFormat::R10G10B10A2_UNORM : WinDxgiFormat::R8G8B8A8_UNORM;
        out.dxgiColorSpace = WinDxgiColorSpace::RGB_FULL_G22_NONE_P709;
        out.displayMode = DisplayMode::MonitorIccLut;
        out.engineTargetSpace = ColorSpace::Rec2020; // fed into 33^3 Display LUT
        out.enableAppMonitorIccLut = true;
        out.applySrgbGamutCompression = false; // gamut mapping targets exact monitor ICC gamut inside LUT
        out.doubleCmsPrevented = false;
        out.reason = state.prefer10BitSdr
            ? "Legacy SDR desktop with valid monitor ICC: using 10-bit swapchain + app-side 33^3 Monitor ICC 3D LUT."
            : "Legacy SDR desktop with valid monitor ICC: using 8-bit swapchain + app-side 33^3 Monitor ICC 3D LUT.";
        return out;
    }

    // Case 3: Legacy SDR desktop without a valid monitor ICC profile.
    // Never send raw unclamped wide-gamut values to an unmanaged SDR surface — compress smoothly to sRGB.
    out.mode = WindowsSwapChainMode::SdrFallbackSrgb;
    out.dxgiFormat = state.prefer10BitSdr ? WinDxgiFormat::R10G10B10A2_UNORM : WinDxgiFormat::R8G8B8A8_UNORM;
    out.dxgiColorSpace = WinDxgiColorSpace::RGB_FULL_G22_NONE_P709;
    out.displayMode = DisplayMode::StandardSDR;
    out.engineTargetSpace = ColorSpace::SRGB;
    out.enableAppMonitorIccLut = false;
    out.applySrgbGamutCompression = true;
    out.doubleCmsPrevented = false;
    out.reason = state.hasMonitorIccProfile
        ? "Legacy SDR desktop with unreadable/invalid ICC profile: falling back to safe sRGB perceptual gamut compression."
        : "Legacy SDR desktop without monitor ICC profile: falling back to safe sRGB perceptual gamut compression.";
    return out;
}

void WinDisplayCmsController::on_display_change() {
    cache_.clear();
    ++generation_;
}

bool WinDisplayCmsController::CachedMonitorEntry::matches(
    const WinMonitorState& current, ColorSpace workingSpace, bool workingIsLinear
) const {
    return state.advancedColorEnabled == current.advancedColorEnabled &&
           state.hasMonitorIccProfile == current.hasMonitorIccProfile &&
           state.iccProfilePath == current.iccProfilePath &&
           state.prefer10BitSdr == current.prefer10BitSdr &&
           state.sdrWhiteLevelNits == current.sdrWhiteLevelNits &&
           (!strategy.enableAppMonitorIccLut ||
            (displayLut.valid && displayLut.inputSpace == workingSpace &&
             displayLut.inputIsLinear == workingIsLinear));
}

const WinDisplayCmsController::CachedMonitorEntry& WinDisplayCmsController::configure_monitor(
    const std::string& monitorKey,
    WinMonitorState state,
    const uint8_t* iccBytes,
    size_t iccSize,
    ColorSpace workingSpace,
    bool workingIsLinear
) {
    // Each 33^3 table occupies about 421 KiB. Construct it in the map to avoid
    // stacking it with the ICC parser on a Windows UI thread.
    auto& entry = cache_[monitorKey];
    entry.generation = generation_;
    entry.iccProfile = {};
    entry.displayLut.valid = false;
    state.iccProfileIsValid = false;
    if (iccBytes && iccSize > 0) {
        state.hasMonitorIccProfile = true;
        state.iccProfileIsValid = parse_icc_matrix_trc(iccBytes, iccSize, entry.iccProfile);
    }

    entry.state = std::move(state);
    entry.strategy = resolve_windows_display_strategy(entry.state);

    if (entry.strategy.enableAppMonitorIccLut && entry.iccProfile.valid) {
        entry.strategy.engineTargetSpace = workingSpace;
        if (!bake_display_lut_33(entry.iccProfile, workingSpace, entry.displayLut, workingIsLinear)) {
            // If baking fails (e.g. unsupported LUT-based ICC without LCMS2), safely degrade to sRGB fallback
            entry.state.iccProfileIsValid = false;
            entry.strategy = resolve_windows_display_strategy(entry.state);
        }
    }

    return entry;
}

const WinDisplayCmsController::CachedMonitorEntry* WinDisplayCmsController::find_cached(
    const std::string& monitorKey
) const {
    auto it = cache_.find(monitorKey);
    return (it != cache_.end()) ? &it->second : nullptr;
}

#ifdef _WIN32

namespace {

std::string wide_to_utf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::wstring query_monitor_icc_path_w(const MONITORINFOEXW& mi) {
    // A device ICC uses CPST_NONE. CPST_RGB_WORKING_SPACE selects a global
    // editing space, which cannot describe the monitor's calibration.
    WCHAR profileName[MAX_PATH] = {};
    DWORD cbProfile = sizeof(profileName);
    if (WcsGetDefaultColorProfile(
            WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER,
            mi.szDevice,
            CPT_ICC,
            CPST_NONE,
            0,
            cbProfile,
            profileName) && profileName[0] != L'\0') {
        if (std::filesystem::path(profileName).is_absolute()) return profileName;
        WCHAR colorDir[MAX_PATH] = {};
        DWORD cbDir = sizeof(colorDir);
        if (GetColorDirectoryW(nullptr, colorDir, &cbDir)) {
            std::wstring full = std::wstring(colorDir) + L"\\" + profileName;
            return full;
        }
        return std::wstring(profileName);
    }

    // Fall back to GDI GetICMProfileW on the monitor's display DC
    HDC hdc = CreateDCW(L"DISPLAY", mi.szDevice, nullptr, nullptr);
    if (hdc) {
        WCHAR icmPath[MAX_PATH] = {};
        DWORD cch = MAX_PATH;
        BOOL ok = GetICMProfileW(hdc, &cch, icmPath);
        DeleteDC(hdc);
        if (ok && icmPath[0] != L'\0') {
            return std::wstring(icmPath);
        }
    }
    return {};
}

} // namespace

WinMonitorState WinDisplayCmsController::query_monitor_state(HWND hwnd) const {
    WinMonitorState state{};

    HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hmon, &mi)) {
        return state;
    }
    state.monitorDeviceName = wide_to_utf8(mi.szDevice);

    // Query DisplayConfig paths to find the exact target matching mi.szDevice
    UINT32 numPaths = 0, numModes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) == ERROR_SUCCESS && numPaths > 0) {
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) == ERROR_SUCCESS) {
            for (UINT32 i = 0; i < numPaths; ++i) {
                DISPLAYCONFIG_SOURCE_DEVICE_NAME srcName{};
                srcName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                srcName.header.size = sizeof(srcName);
                srcName.header.adapterId = paths[i].sourceInfo.adapterId;
                srcName.header.id = paths[i].sourceInfo.id;
                if (DisplayConfigGetDeviceInfo(&srcName.header) != ERROR_SUCCESS) continue;
                if (wcscmp(srcName.viewGdiDeviceName, mi.szDevice) != 0) continue;

                // Query Advanced Color Info (Win10 HDR / Win11 ACM)
                DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO advInfo{};
                advInfo.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
                advInfo.header.size = sizeof(advInfo);
                advInfo.header.adapterId = paths[i].targetInfo.adapterId;
                advInfo.header.id = paths[i].targetInfo.id;
                if (DisplayConfigGetDeviceInfo(&advInfo.header) == ERROR_SUCCESS) {
                    state.advancedColorSupported = (advInfo.advancedColorSupported != 0);
                    state.advancedColorEnabled = (advInfo.advancedColorEnabled != 0);
                    state.wideColorEnforced = (advInfo.wideColorEnforced != 0);
                }

                // Query SDR white level (in units of 80 nits * SDRWhiteLevel / 1000)
                DISPLAYCONFIG_SDR_WHITE_LEVEL sdrWhite{};
                sdrWhite.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
                sdrWhite.header.size = sizeof(sdrWhite);
                sdrWhite.header.adapterId = paths[i].targetInfo.adapterId;
                sdrWhite.header.id = paths[i].targetInfo.id;
                if (DisplayConfigGetDeviceInfo(&sdrWhite.header) == ERROR_SUCCESS && sdrWhite.SDRWhiteLevel > 0) {
                    state.sdrWhiteLevelNits = 80.0f * (static_cast<float>(sdrWhite.SDRWhiteLevel) / 1000.0f);
                }
                break;
            }
        }
    }

    // Query default monitor ICC profile
    std::wstring iccPathW = query_monitor_icc_path_w(mi);
    if (!iccPathW.empty()) {
        state.hasMonitorIccProfile = true;
        state.iccProfilePath = wide_to_utf8(iccPathW);
    }
    return state;
}

const WinDisplayCmsController::CachedMonitorEntry& WinDisplayCmsController::update_for_window(
    HWND hwnd,
    ColorSpace workingSpace,
    bool workingIsLinear
) {
    WinMonitorState state = query_monitor_state(hwnd);
    const std::string key = state.monitorDeviceName.empty() ? "PRIMARY" : state.monitorDeviceName;

    if (const auto* existing = find_cached(key)) {
        if (existing->matches(state, workingSpace, workingIsLinear)) return *existing;
    }

    std::vector<uint8_t> iccBytes;
    if (!state.advancedColorEnabled && state.hasMonitorIccProfile && !state.iccProfilePath.empty()) {
        // Convert UTF-8 path back to UTF-16 so non-ASCII Windows paths open reliably under MSVC.
        std::filesystem::path iccFsPath(utf8_to_wide(state.iccProfilePath));
        std::ifstream ifs(iccFsPath, std::ios::binary | std::ios::ate);
        if (ifs) {
            const std::streamsize sz = ifs.tellg();
            if (sz >= 132 && sz <= 64 * 1024 * 1024) {
                ifs.seekg(0, std::ios::beg);
                iccBytes.resize(static_cast<size_t>(sz));
                if (!ifs.read(reinterpret_cast<char*>(iccBytes.data()), sz)) {
                    iccBytes.clear();
                }
            }
        }
    }

    return configure_monitor(
        key,
        std::move(state),
        iccBytes.empty() ? nullptr : iccBytes.data(),
        iccBytes.size(),
        workingSpace,
        workingIsLinear
    );
}

bool WinDisplayCmsController::configure_dxgi_swapchain(
    IDXGISwapChain3* swapChain,
    const WindowsDisplayStrategy& strategy
) {
    if (!swapChain) return false;
    const DXGI_COLOR_SPACE_TYPE cs = (strategy.dxgiColorSpace == WinDxgiColorSpace::RGB_FULL_G10_NONE_P709)
        ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709
        : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;

    UINT support = 0;
    if (FAILED(swapChain->CheckColorSpaceSupport(cs, &support)) ||
        (support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) == 0) {
        return false;
    }
    return SUCCEEDED(swapChain->SetColorSpace1(cs));
}

#endif // _WIN32

} // namespace koma
