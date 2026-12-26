cmake_minimum_required(VERSION 3.20)

if(APPLE)
    project(Koma VERSION 1.3.1 LANGUAGES CXX OBJCXX)
else()
    project(Koma VERSION 1.3.1 LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(KOMA_USE_LCMS2 "Enable LittleCMS2 fallback for LUT-based (A2B0/B2A0) ICC profiles" OFF)
option(KOMA_BUILD_TESTS "Build Koma cross-platform core & CMS unit tests" ON)

# ---------------------------------------------------------------------------
# 1. Core Platform-Agnostic C++17 Colorimetry & ICC Module (Zero OS SDK deps)
# ---------------------------------------------------------------------------
add_library(koma_core_color STATIC
    core/color/koma_color_space.cpp
)
target_include_directories(koma_core_color PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/core/color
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

# ---------------------------------------------------------------------------
# 2. 4-Platform Display Management & Native Surface Adapters
# ---------------------------------------------------------------------------
add_subdirectory(platform)

# ---------------------------------------------------------------------------
# 3. Cross-Platform Unit Tests (CTest — runs on macOS, Windows, Linux)
# ---------------------------------------------------------------------------
if(KOMA_BUILD_TESTS)
    enable_testing()
    add_executable(test_platform_cms
        tests/core/test_platform_cms.cpp
    )
    target_link_libraries(test_platform_cms PRIVATE koma_platform_cms)
    if(APPLE AND NOT IOS)
        # Ensure macOS KomaMetalCanvas.mm compiles & links cleanly alongside core tests
        target_link_libraries(test_platform_cms PRIVATE koma_macos_canvas)
    endif()
    add_test(NAME test_platform_cms COMMAND test_platform_cms)
endif()
