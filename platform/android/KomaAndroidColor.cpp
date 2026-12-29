#include "KomaAndroidColor.hpp"

#include <algorithm>
#include <cctype>
#if __has_include(<vulkan/vulkan_core.h>)
#include <vulkan/vulkan_core.h>
#endif

#ifdef __ANDROID__
#include <jni.h>
#endif

namespace koma {

#ifdef VK_EXT_swapchain_colorspace
// Validate the portable identifiers whenever the target SDK is present.
static_assert(uint32_t(AndroidVkColorSpace::SRGB_NONLINEAR_KHR) == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
static_assert(uint32_t(AndroidVkColorSpace::DISPLAY_P3_NONLINEAR_EXT) == VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT);
static_assert(uint32_t(AndroidVkColorSpace::EXTENDED_SRGB_LINEAR_EXT) == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT);
static_assert(uint32_t(AndroidVkFormat::R8G8B8A8_UNORM) == VK_FORMAT_R8G8B8A8_UNORM);
static_assert(uint32_t(AndroidVkFormat::A2B10G10R10_UNORM_PACK32) == VK_FORMAT_A2B10G10R10_UNORM_PACK32);
static_assert(uint32_t(AndroidVkFormat::R16G16B16A16_SFLOAT) == VK_FORMAT_R16G16B16A16_SFLOAT);
#endif

namespace {

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

bool is_oem_vivid_mode_prone_manufacturer(const std::string& manufacturer) {
    const std::string m = to_lower_ascii(manufacturer);
    return m.find("samsung") != std::string::npos ||
           m.find("xiaomi") != std::string::npos ||
           m.find("redmi") != std::string::npos ||
           m.find("poco") != std::string::npos ||
           m.find("oneplus") != std::string::npos ||
           m.find("oppo") != std::string::npos ||
           m.find("vivo") != std::string::npos ||
           m.find("realme") != std::string::npos;
}

AndroidDisplayStrategy resolve_android_display_strategy(const AndroidDisplayCaps& caps) {
    AndroidDisplayStrategy out{};
    out.showOemVividModeWarning = caps.oemVividModeSuspected;
    out.ultraHdrExportAvailable = (caps.apiLevel >= 34) && caps.ultraHdrGainMapSupported;

    const bool canUseWideP3 =
        caps.activityWideColorEnabled &&
        caps.displayIsWideColorGamut &&
        caps.vulkanSupportsDisplayP3;

    if (canUseWideP3) {
        out.vkColorSpace = AndroidVkColorSpace::DISPLAY_P3_NONLINEAR_EXT;
        if (caps.vulkanSupportsFp16Swapchain) {
            out.vkFormat = AndroidVkFormat::R16G16B16A16_SFLOAT;
        } else if (caps.vulkanSupports10BitSwapchain) {
            out.vkFormat = AndroidVkFormat::A2B10G10R10_UNORM_PACK32;
        } else {
            out.vkFormat = AndroidVkFormat::R8G8B8A8_UNORM;
        }
        out.displayMode = DisplayMode::WideGamutP3;
        out.engineTargetSpace = ColorSpace::DisplayP3;
        out.wideColorActive = true;
        out.useEngineSrgbGamutCompression = false;

        out.advisoryMessage = "Display P3 wide-gamut Vulkan swapchain active.";
        if (out.showOemVividModeWarning) {
            out.advisoryMessage +=
                " OEM Vivid display mode suspected — switch system Display Color Mode to 'Natural' / 'Original' / 'Pro' for accurate film tones.";
        }
        return out;
    }

    // Graceful fallback: VK_COLOR_SPACE_SRGB_NONLINEAR_KHR + engine constant-L/h sRGB gamut compression
    out.vkColorSpace = AndroidVkColorSpace::SRGB_NONLINEAR_KHR;
    out.vkFormat = caps.vulkanSupports10BitSwapchain
        ? AndroidVkFormat::A2B10G10R10_UNORM_PACK32
        : AndroidVkFormat::R8G8B8A8_UNORM;
    out.displayMode = DisplayMode::StandardSDR;
    out.engineTargetSpace = ColorSpace::SRGB;
    out.wideColorActive = false;
    out.useEngineSrgbGamutCompression = true;

    if (!caps.displayIsWideColorGamut) {
        out.advisoryMessage = "sRGB-only display hardware detected; using sRGB Vulkan swapchain with perceptual OkLab gamut compression.";
    } else if (!caps.activityWideColorEnabled) {
        out.advisoryMessage = "Activity Window.colorMode is not COLOR_MODE_WIDE_COLOR_GAMUT; falling back to perceptual sRGB compression.";
    } else {
        out.advisoryMessage = "Vulkan VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT unavailable on this driver; falling back to perceptual sRGB compression.";
    }

    if (out.showOemVividModeWarning) {
        out.advisoryMessage +=
            " OEM Vivid display mode suspected — switch system Display Color Mode to 'Natural' for accurate color proofing.";
    }
    return out;
}

} // namespace koma

#ifdef __ANDROID__
extern "C" JNIEXPORT jintArray JNICALL
Java_com_koma_platform_KomaWideColorSurface_nativeResolveDisplayStrategy(
    JNIEnv* env,
    jobject /*thiz*/,
    jint apiLevel,
    jboolean activityWideColor,
    jboolean displayWideColor,
    jboolean vkSupportsP3,
    jboolean vkSupportsFp16,
    jboolean vkSupports10Bit,
    jboolean dataSpaceP3,
    jboolean ultraHdrSupported,
    jboolean oemVividSuspected,
    jstring jManufacturer
) {
    koma::AndroidDisplayCaps caps{};
    caps.apiLevel = static_cast<int>(apiLevel);
    caps.activityWideColorEnabled = (activityWideColor == JNI_TRUE);
    caps.displayIsWideColorGamut = (displayWideColor == JNI_TRUE);
    caps.vulkanSupportsDisplayP3 = (vkSupportsP3 == JNI_TRUE);
    caps.vulkanSupportsFp16Swapchain = (vkSupportsFp16 == JNI_TRUE);
    caps.vulkanSupports10BitSwapchain = (vkSupports10Bit == JNI_TRUE);
    caps.dataSpaceDisplayP3Supported = (dataSpaceP3 == JNI_TRUE);
    caps.ultraHdrGainMapSupported = (ultraHdrSupported == JNI_TRUE);
    caps.oemVividModeSuspected = (oemVividSuspected == JNI_TRUE);

    if (jManufacturer) {
        const char* utf = env->GetStringUTFChars(jManufacturer, nullptr);
        if (utf) {
            caps.deviceManufacturer = utf;
            env->ReleaseStringUTFChars(jManufacturer, utf);
        }
    }

    const koma::AndroidDisplayStrategy strat = koma::resolve_android_display_strategy(caps);

    jint packed[6] = {
        static_cast<jint>(strat.vkColorSpace),
        static_cast<jint>(strat.vkFormat),
        static_cast<jint>(strat.engineTargetSpace),
        strat.wideColorActive ? 1 : 0,
        strat.showOemVividModeWarning ? 1 : 0,
        strat.ultraHdrExportAvailable ? 1 : 0,
    };

    jintArray arr = env->NewIntArray(6);
    if (arr) {
        env->SetIntArrayRegion(arr, 0, 6, packed);
    }
    return arr;
}
#endif // __ANDROID__
