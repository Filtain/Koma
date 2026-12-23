package com.koma.platform

import android.app.Activity
import android.content.pm.ActivityInfo
import android.graphics.ColorSpace
import android.hardware.DataSpace
import android.os.Build
import android.provider.Settings
import android.view.Display
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView

/**
 * Snapshot of Android display & color-management capabilities collected from Activity / Window / Display
 * and forwarded over JNI to Koma's C++ Vulkan SwapChain resolver (`KomaAndroidColor.cpp`).
 */
data class KomaAndroidDisplayCaps(
    val apiLevel: Int,
    val activityWideColorEnabled: Boolean,
    val displayIsWideColorGamut: Boolean,
    val dataSpaceDisplayP3Supported: Boolean,
    val ultraHdrGainMapSupported: Boolean,
    val oemVividModeSuspected: Boolean,
    val deviceManufacturer: String,
    val displayName: String,
)

/**
 * Resolved Vulkan swapchain parameters returned from `nativeResolveDisplayStrategy`.
 */
data class KomaResolvedVulkanDisplay(
    val vkColorSpace: Int,
    val vkFormat: Int,
    val engineTargetColorSpace: Int,
    val wideColorActive: Boolean,
    val showOemVividModeWarning: Boolean,
    val ultraHdrExportAvailable: Boolean,
)

/**
 * Android Wide-Color Surface & Window Color Management Helper.
 *
 * Responsibilities:
 *  1. Requests `ActivityInfo.COLOR_MODE_WIDE_COLOR_GAMUT` on the host Activity window (API 26+).
 *  2. Queries `Display.isWideColorGamut` & `Configuration.isScreenWideColorGamut`.
 *  3. Checks `DataSpace.DATASPACE_DISPLAY_P3` (API 33+) and Android 14+ Ultra HDR GainMap capability.
 *  4. Detects OEM "Vivid" color modes where SurfaceFlinger may over-saturate sRGB/P3 output.
 *  5. Bridges `Surface` lifecycle + capabilities cleanly to Koma's native Vulkan engine via JNI.
 */
class KomaWideColorSurface(
    private val activity: Activity,
    private val surfaceView: SurfaceView,
) : SurfaceHolder.Callback {

    var lastCaps: KomaAndroidDisplayCaps? = null
        private set

    var lastResolved: KomaResolvedVulkanDisplay? = null
        private set

    /**
     * Must be invoked in `Activity.onCreate` before inflating/rendering the canvas so
     * SurfaceFlinger allocates a wide-gamut composition surface when supported.
     */
    fun enableWideColorWindow(): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) {
            return false
        }
        val isWideScreen = activity.resources.configuration.isScreenWideColorGamut
        if (isWideScreen) {
            activity.window.colorMode = ActivityInfo.COLOR_MODE_WIDE_COLOR_GAMUT
        }
        return activity.window.colorMode == ActivityInfo.COLOR_MODE_WIDE_COLOR_GAMUT
    }

    /**
     * Attach surface lifecycle callbacks and emit initial display capabilities.
     */
    fun attach() {
        enableWideColorWindow()
        surfaceView.holder.addCallback(this)
    }

    fun detach() {
        surfaceView.holder.removeCallback(this)
    }

    fun queryDisplayCaps(): KomaAndroidDisplayCaps {
        val display: Display? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            activity.display
        } else {
            @Suppress("DEPRECATION")
            activity.windowManager.defaultDisplay
        }

        val configWide = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            activity.resources.configuration.isScreenWideColorGamut
        } else {
            false
        }
        val displayWide = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && display != null) {
            display.isWideColorGamut
        } else {
            false
        }
        val windowWideActive = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            activity.window.colorMode == ActivityInfo.COLOR_MODE_WIDE_COLOR_GAMUT
        } else {
            false
        }

        // API 33+ DataSpace.DATASPACE_DISPLAY_P3 check
        val dataSpaceP3 = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            val preferredWideCs = display?.preferredWideGamutColorSpace
            preferredWideCs == ColorSpace.get(ColorSpace.Named.DISPLAY_P3) &&
                DataSpace.DATASPACE_DISPLAY_P3 != DataSpace.DATASPACE_UNKNOWN
        } else {
            displayWide
        }

        // API 34+ (Android 14) Ultra HDR GainMap & HDR/SDR headroom awareness
        val ultraHdrSupported = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            display?.isHdrSdrRatioAvailable == true
        } else {
            false
        }

        val manufacturer = Build.MANUFACTURER ?: "unknown"
        val oemVividSuspected = detectOemVividModeSuspected(manufacturer)

        return KomaAndroidDisplayCaps(
            apiLevel = Build.VERSION.SDK_INT,
            activityWideColorEnabled = windowWideActive,
            displayIsWideColorGamut = displayWide && configWide,
            dataSpaceDisplayP3Supported = dataSpaceP3,
            ultraHdrGainMapSupported = ultraHdrSupported,
            oemVividModeSuspected = oemVividSuspected,
            deviceManufacturer = manufacturer,
            displayName = display?.name ?: "DefaultDisplay",
        ).also { lastCaps = it }
    }

    /**
     * Resolve Vulkan SwapChain color space through Koma's native C++ strategy engine.
     */
    fun resolveWithVulkanDriverCaps(
        vkSupportsDisplayP3: Boolean,
        vkSupportsFp16: Boolean,
        vkSupports10Bit: Boolean,
    ): KomaResolvedVulkanDisplay {
        val caps = queryDisplayCaps()
        val raw = nativeResolveDisplayStrategy(
            caps.apiLevel,
            caps.activityWideColorEnabled,
            caps.displayIsWideColorGamut,
            vkSupportsDisplayP3,
            vkSupportsFp16,
            vkSupports10Bit,
            caps.dataSpaceDisplayP3Supported,
            caps.ultraHdrGainMapSupported,
            caps.oemVividModeSuspected,
            caps.deviceManufacturer,
        )
        return KomaResolvedVulkanDisplay(
            vkColorSpace = raw[0],
            vkFormat = raw[1],
            engineTargetColorSpace = raw[2],
            wideColorActive = raw[3] != 0,
            showOemVividModeWarning = raw[4] != 0,
            ultraHdrExportAvailable = raw[5] != 0,
        ).also { lastResolved = it }
    }

    // -----------------------------------------------------------------------
    // SurfaceHolder.Callback -> Native Vulkan Surface Bridge
    // -----------------------------------------------------------------------

    override fun surfaceCreated(holder: SurfaceHolder) {
        val caps = queryDisplayCaps()
        nativeOnSurfaceReady(
            holder.surface,
            caps.activityWideColorEnabled,
            caps.displayIsWideColorGamut,
            caps.dataSpaceDisplayP3Supported,
            caps.ultraHdrGainMapSupported,
            caps.oemVividModeSuspected,
        )
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        nativeOnSurfaceResized(holder.surface, width, height)
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        nativeOnSurfaceDestroyed()
    }

    // -----------------------------------------------------------------------
    // Heuristic OEM Vivid-Mode Detection
    // -----------------------------------------------------------------------

    private fun detectOemVividModeSuspected(manufacturer: String): Boolean {
        val lower = manufacturer.lowercase()
        // Check known Samsung system setting (`screen_mode_setting`: 4 = Vivid, 3 = Natural)
        if (lower.contains("samsung")) {
            val mode = runCatching {
                Settings.System.getInt(activity.contentResolver, "screen_mode_setting", 4)
            }.getOrDefault(4)
            return mode != 3
        }
        // Check Xiaomi / MIUI / HyperOS display color scheme (`screen_optimize_mode`: 1 = Vivid, 3 = Original)
        if (lower.contains("xiaomi") || lower.contains("redmi") || lower.contains("poco")) {
            val mode = runCatching {
                Settings.System.getInt(activity.contentResolver, "screen_optimize_mode", 1)
            }.getOrDefault(1)
            return mode == 1
        }
        return lower.contains("oneplus") || lower.contains("oppo") || lower.contains("vivo")
    }

    // -----------------------------------------------------------------------
    // JNI Entry Points (implemented in KomaAndroidColor.cpp / Vulkan viewport)
    // -----------------------------------------------------------------------

    private external fun nativeResolveDisplayStrategy(
        apiLevel: Int,
        activityWideColor: Boolean,
        displayWideColor: Boolean,
        vkSupportsP3: Boolean,
        vkSupportsFp16: Boolean,
        vkSupports10Bit: Boolean,
        dataSpaceP3: Boolean,
        ultraHdrSupported: Boolean,
        oemVividSuspected: Boolean,
        manufacturer: String,
    ): IntArray

    private external fun nativeOnSurfaceReady(
        surface: Surface,
        activityWideColor: Boolean,
        displayWideColor: Boolean,
        dataSpaceP3: Boolean,
        ultraHdrSupported: Boolean,
        oemVividSuspected: Boolean,
    )

    private external fun nativeOnSurfaceResized(surface: Surface, width: Int, height: Int)
    private external fun nativeOnSurfaceDestroyed()

    companion object {
        init {
            runCatching { System.loadLibrary("koma_platform_cms") }
        }
    }
}
