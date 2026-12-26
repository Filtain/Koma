cmake_minimum_required(VERSION 3.20)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(APPLE)
        project(KomaPlatform VERSION 1.0.0 LANGUAGES CXX OBJCXX)
    else()
        project(KomaPlatform VERSION 1.0.0 LANGUAGES CXX)
    endif()
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(KOMA_PLATFORM_STANDALONE ON)
else()
    set(KOMA_PLATFORM_STANDALONE OFF)
endif()

option(KOMA_USE_LCMS2 "Enable LittleCMS2 fallback for LUT-based (A2B0/B2A0) ICC profiles" OFF)
option(KOMA_PLATFORM_BUILD_TESTS "Build Koma platform CMS unit tests when configuring platform/ standalone" ON)

# Support standalone `cmake -S platform` in addition to root `CMakeLists.txt`.
if(NOT TARGET koma_core_color)
    add_library(koma_core_color STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/../core/color/koma_color_space.cpp
    )
    target_include_directories(koma_core_color PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/../core/color
    )
    if(MSVC)
        target_compile_options(koma_core_color PRIVATE /W4)
    else()
        target_compile_options(koma_core_color PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(KOMA_USE_LCMS2)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(LCMS2 REQUIRED lcms2)
        target_compile_definitions(koma_core_color PUBLIC KOMA_USE_LCMS2=1)
        target_include_directories(koma_core_color PRIVATE ${LCMS2_INCLUDE_DIRS})
        target_link_libraries(koma_core_color PUBLIC ${LCMS2_LIBRARIES})
    endif()
endif()

# ---------------------------------------------------------------------------
# Cross-Platform Display Strategy Library (Windows + Android CMS controllers)
# ---------------------------------------------------------------------------
add_library(koma_platform_cms STATIC
    windows/KomaWinDisplayCMS.cpp
    android/KomaAndroidColor.cpp
)

target_link_libraries(koma_platform_cms PUBLIC koma_core_color)

target_include_directories(koma_platform_cms PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/windows
    ${CMAKE_CURRENT_SOURCE_DIR}/android
)

if(MSVC)
    target_compile_options(koma_platform_cms PRIVATE /W4)
else()
    target_compile_options(koma_platform_cms PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(WIN32)
    target_link_libraries(koma_platform_cms PUBLIC mscms dxgi user32 gdi32)
endif()

# ---------------------------------------------------------------------------
# macOS Native Wide-Gamut CAMetalLayer Canvas (Objective-C++ with ARC)
# ---------------------------------------------------------------------------
if(APPLE AND NOT IOS)
    add_library(koma_macos_canvas STATIC
        macos/KomaMetalCanvas.mm
    )
    target_include_directories(koma_macos_canvas PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/macos
    )
    target_compile_options(koma_macos_canvas PRIVATE
        -fobjc-arc
        -Wall
        -Wextra
    )
    target_link_libraries(koma_macos_canvas PUBLIC
        "-framework AppKit"
        "-framework Metal"
        "-framework QuartzCore"
        "-framework CoreGraphics"
    )
endif()

# ---------------------------------------------------------------------------
# iOS Native Wide-Gamut CAMetalLayer Canvas & Photo Ingest (when cross-compiling for iOS)
# ---------------------------------------------------------------------------
if(APPLE AND IOS)
    add_library(koma_ios_platform STATIC
        ios/KomaIOSCanvasView.mm
        ios/KomaIOSPhotoIngest.mm
    )
    target_include_directories(koma_ios_platform PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/ios
    )
    target_compile_options(koma_ios_platform PRIVATE
        -fobjc-arc
        -Wall
        -Wextra
    )
    target_link_libraries(koma_ios_platform PUBLIC
        "-framework UIKit"
        "-framework Metal"
        "-framework QuartzCore"
        "-framework CoreGraphics"
        "-framework CoreImage"
        "-framework Photos"
    )
endif()

# ---------------------------------------------------------------------------
# Standalone Unit Tests (when invoked directly via `cmake -S platform`)
# ---------------------------------------------------------------------------
if(KOMA_PLATFORM_STANDALONE AND KOMA_PLATFORM_BUILD_TESTS)
    enable_testing()
    add_executable(test_platform_cms
        ${CMAKE_CURRENT_SOURCE_DIR}/../tests/core/test_platform_cms.cpp
    )
    target_link_libraries(test_platform_cms PRIVATE koma_platform_cms)
    if(APPLE AND NOT IOS)
        target_link_libraries(test_platform_cms PRIVATE koma_macos_canvas)
    endif()
    add_test(NAME test_platform_cms COMMAND test_platform_cms)
endif()
