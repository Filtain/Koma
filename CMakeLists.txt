cmake_minimum_required(VERSION 3.20)

if(APPLE)
    project(Koma VERSION 1.3.2 LANGUAGES CXX OBJCXX)
else()
    project(Koma VERSION 1.3.2 LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The platform-neutral sources and test fixtures include UTF-8 paths and UI strings.
if(MSVC)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
endif()

option(KOMA_USE_LCMS2 "Enable LittleCMS2 fallback for LUT-based (A2B0/B2A0) ICC profiles" OFF)
option(KOMA_BUILD_TESTS "Build Koma cross-platform core & CMS unit tests" ON)

# ---------------------------------------------------------------------------
# 1. Core Platform-Agnostic C++17 Colorimetry & ICC Module (Zero OS SDK deps)
# ---------------------------------------------------------------------------
add_subdirectory(core/color)

# ---------------------------------------------------------------------------
# 1b. Core Platform-Agnostic C++17 Precision Optics Engine (Zero OS SDK deps)
# ---------------------------------------------------------------------------
add_library(koma_core_optics STATIC
    core/optics/koma_optics.cpp
)
target_include_directories(koma_core_optics PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/core/optics
)
if(MSVC)
    target_compile_options(koma_core_optics PRIVATE /W4)
else()
    target_compile_options(koma_core_optics PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# 1c. Portable image analysis, grade optimization and RAW processing
# ---------------------------------------------------------------------------
option(KOMA_BUILD_WINDOWS "Build the Windows WebView2 desktop application" OFF)
option(KOMA_BUILD_RAW_HELPER "Build the RAW5 decoder" ${KOMA_BUILD_WINDOWS})
option(KOMA_BUNDLED_LIBRAW "Build the pinned LibRaw shared library" ${KOMA_BUILD_WINDOWS})
option(KOMA_USE_NATIVE_RESIZE "Use the native image scaler where available" ON)
add_library(koma_core_raw STATIC core/raw/koma_raw_light.cpp core/raw/koma_resize.cpp)
target_include_directories(koma_core_raw PUBLIC core/raw)
target_link_libraries(koma_core_raw PUBLIC koma_core_color)
if(APPLE AND NOT IOS AND KOMA_USE_NATIVE_RESIZE)
    target_sources(koma_core_raw PRIVATE platform/macos/KomaRawResize.cpp)
    target_compile_definitions(koma_core_raw PRIVATE KOMA_NATIVE_RESIZE=1)
    target_link_libraries(koma_core_raw PRIVATE "-framework Accelerate")
endif()
if(KOMA_BUILD_RAW_HELPER)
    add_executable(koma-raw core/raw/main.cpp)
    if(KOMA_BUNDLED_LIBRAW)
        include(core/raw/LibRaw.cmake)
        target_link_libraries(koma-raw PRIVATE koma_core_raw raw-koma)
    else()
        find_path(LIBRAW_INCLUDE_DIR libraw/libraw.h REQUIRED)
        find_library(LIBRAW_LIBRARY NAMES raw raw_r libraw libraw_r raw-koma REQUIRED)
        target_include_directories(koma-raw PRIVATE ${LIBRAW_INCLUDE_DIR})
        target_link_libraries(koma-raw PRIVATE koma_core_raw ${LIBRAW_LIBRARY})
    endif()
    if(MINGW)
        target_link_options(koma-raw PRIVATE -municode)
    endif()
endif()

add_library(koma_core_recipes INTERFACE)
target_include_directories(koma_core_recipes INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/core/recipes)
target_compile_features(koma_core_recipes INTERFACE cxx_std_17)
if(MSVC)
    target_compile_options(koma_core_recipes INTERFACE /utf-8)
endif()

find_package(Threads REQUIRED)
add_library(koma_core_tasks STATIC core/tasks/koma_tasks.cpp)
target_include_directories(koma_core_tasks PUBLIC core/tasks)
target_link_libraries(koma_core_tasks PUBLIC Threads::Threads)

add_library(koma_core_edit STATIC core/edit/koma_edit.cpp)
target_include_directories(koma_core_edit PUBLIC core/edit engine/include)
target_link_libraries(koma_core_edit PUBLIC koma_core_recipes koma_core_raw)

add_library(koma_core_grading STATIC
    core/grading/koma_reference.cpp
    core/grading/koma_auto_grade.cpp
)
target_include_directories(koma_core_grading PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/core/grading
)
target_link_libraries(koma_core_grading PUBLIC koma_core_color koma_core_recipes)
if(NOT MSVC)
    target_compile_options(koma_core_grading PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Shared transactional catalog. OS shells can opt out for a display-only SDK.
option(KOMA_BUILD_CATALOG "Build the SQLite-backed catalog and recovery services" ON)
set(KOMA_SQLITE_DIR "" CACHE PATH "SQLite amalgamation with sqlite3.c and sqlite3.h")
if(KOMA_BUILD_CATALOG)
    if(NOT KOMA_SQLITE_DIR AND NOT WIN32 AND NOT ANDROID)
        find_package(SQLite3 3.38 QUIET)
    endif()
    if(NOT TARGET SQLite::SQLite3)
        if(NOT KOMA_SQLITE_DIR)
            include(FetchContent)
            if(POLICY CMP0135)
                cmake_policy(SET CMP0135 NEW)
            endif()
            FetchContent_Declare(koma_sqlite_source
                URL https://sqlite.org/2026/sqlite-amalgamation-3550000.zip
                URL_HASH SHA256=c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782)
            FetchContent_MakeAvailable(koma_sqlite_source)
            set(KOMA_SQLITE_DIR "${koma_sqlite_source_SOURCE_DIR}")
        endif()
        enable_language(C)
        add_library(koma_sqlite STATIC "${KOMA_SQLITE_DIR}/sqlite3.c")
        target_include_directories(koma_sqlite PUBLIC "${KOMA_SQLITE_DIR}")
        target_compile_definitions(koma_sqlite PRIVATE SQLITE_OMIT_LOAD_EXTENSION SQLITE_THREADSAFE=1)
        add_library(SQLite::SQLite3 ALIAS koma_sqlite)
    endif()
    add_library(koma_core_catalog STATIC
        platform/desktop/koma_catalog_files.cpp
        core/catalog/koma_catalog_schema.cpp
        core/catalog/koma_catalog_store.cpp
        core/catalog/koma_library.cpp
        core/catalog/koma_external.cpp
        core/catalog/koma_xmp.cpp
        vendor/pugixml/pugixml.cpp
    )
    if(MSVC)
        target_compile_options(koma_core_catalog PRIVATE /utf-8)
    endif()
    target_include_directories(koma_core_catalog PUBLIC core/catalog)
    target_link_libraries(koma_core_catalog PUBLIC SQLite::SQLite3)
    target_compile_features(koma_core_catalog PUBLIC cxx_std_17)
endif()

option(KOMA_BUILD_OPENCL "Build the portable desktop OpenCL renderer" ${KOMA_BUILD_WINDOWS})
option(KOMA_BUILD_STUDIO "Build the portable Studio document adapter" ${KOMA_BUILD_CATALOG})
if(KOMA_BUILD_OPENCL OR (KOMA_BUILD_CATALOG AND KOMA_BUILD_STUDIO))
    include(core/studio/Compression.cmake)
endif()
if(KOMA_BUILD_CATALOG AND KOMA_BUILD_STUDIO)
    add_library(koma_studio STATIC core/studio/koma_document.cpp core/studio/koma_analysis.cpp
        core/studio/koma_match.cpp)
    target_include_directories(koma_studio PUBLIC core/studio vendor)
    target_link_libraries(koma_studio PUBLIC koma_core_catalog koma_core_edit koma_core_optics koma_core_grading ZLIB::ZLIB)
    if(MSVC)
        target_compile_options(koma_studio PUBLIC /utf-8 /bigobj)
    endif()
endif()
if(KOMA_BUILD_OPENCL)
    add_subdirectory(engine/backends/opencl)
endif()

# 2. Platform display management and native surface adapters
add_subdirectory(platform)
if(KOMA_BUILD_WINDOWS AND NOT KOMA_WINDOWS_STANDALONE)
    add_subdirectory(apps/windows)
endif()

# ---------------------------------------------------------------------------
# 3. Cross-Platform Unit Tests (CTest — runs on macOS, Windows, Linux)
# ---------------------------------------------------------------------------
if(KOMA_BUILD_TESTS)
    enable_testing()
    if(KOMA_BUILD_CATALOG)
        add_executable(test_catalog_store tests/core/test_catalog_store.cpp)
        target_link_libraries(test_catalog_store PRIVATE koma_core_catalog)
        add_test(NAME test_catalog_store COMMAND test_catalog_store)
    endif()
    if(TARGET koma_studio)
        add_executable(test_document tests/core/test_document.cpp)
        target_link_libraries(test_document PRIVATE koma_studio)
        add_test(NAME test_document COMMAND test_document)
        if(APPLE AND NOT IOS AND CMAKE_SYSTEM_NAME STREQUAL "Darwin")
            add_executable(test_agent_parity tests/core/test_agent_parity.mm
                apps/macos/src/KomaReferenceMatch.mm apps/macos/src/KomaAutoGrade.mm)
            target_include_directories(test_agent_parity PRIVATE apps/macos/src)
            target_compile_options(test_agent_parity PRIVATE -fobjc-arc)
            target_link_libraries(test_agent_parity PRIVATE koma_studio "-framework Cocoa" "-framework ImageIO")
            add_test(NAME test_agent_parity COMMAND test_agent_parity)
        endif()
        add_executable(test_catalog_exchange tests/core/test_catalog_exchange.cpp)
        target_link_libraries(test_catalog_exchange PRIVATE koma_studio)
        if(APPLE AND NOT IOS)
            target_sources(test_catalog_exchange PRIVATE tests/macos/catalog_preflight.mm)
            target_include_directories(test_catalog_exchange PRIVATE apps/macos/src)
            target_compile_definitions(test_catalog_exchange PRIVATE KOMA_MAC_CATALOG_PREFLIGHT)
            target_compile_options(test_catalog_exchange PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
            set_target_properties(test_catalog_exchange PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED ON)
            target_link_libraries(test_catalog_exchange PRIVATE "-framework Foundation" "-framework CoreGraphics")
        endif()
        add_test(NAME test_catalog_exchange COMMAND test_catalog_exchange)
    endif()
    add_executable(test_edit_tasks tests/core/test_edit_tasks.cpp)
    target_link_libraries(test_edit_tasks PRIVATE koma_core_tasks koma_core_edit)
    add_test(NAME test_edit_tasks COMMAND test_edit_tasks)
    add_executable(test_platform_cms
        tests/core/test_platform_cms.cpp
    )
    target_link_libraries(test_platform_cms PRIVATE koma_platform_cms)
    if(APPLE AND NOT IOS)
        # Ensure macOS KomaMetalCanvas.mm compiles & links cleanly alongside core tests
        target_link_libraries(test_platform_cms PRIVATE koma_macos_canvas)
    endif()
    add_test(NAME test_platform_cms COMMAND test_platform_cms)

    add_executable(output_reference tests/core/output_reference.cpp)
    target_link_libraries(output_reference PRIVATE koma_core_color)
    if(APPLE AND NOT IOS)
        add_executable(test_canvas_shaders tests/macos/test_canvas_shaders.mm)
        target_compile_options(test_canvas_shaders PRIVATE -fobjc-arc)
        target_link_libraries(test_canvas_shaders PRIVATE "-framework Metal" "-framework Foundation")
        add_test(NAME test_canvas_shaders COMMAND test_canvas_shaders)
        set_tests_properties(test_canvas_shaders PROPERTIES SKIP_RETURN_CODE 77)

        add_executable(output_metal tests/macos/output_probe.mm)
        target_compile_options(output_metal PRIVATE -fobjc-arc)
        target_link_libraries(output_metal PRIVATE koma_core_color "-framework Metal" "-framework Foundation")
    endif()

    add_executable(test_color_pipeline tests/core/test_color_pipeline.cpp)
    target_include_directories(test_color_pipeline PRIVATE engine/include)
    target_link_libraries(test_color_pipeline PRIVATE koma_core_raw)
    add_test(NAME test_color_pipeline COMMAND test_color_pipeline)

    add_executable(test_core_grading tests/core/test_core_grading.cpp)
    target_link_libraries(test_core_grading PRIVATE koma_core_grading)
    add_test(NAME test_core_grading COMMAND test_core_grading)

    add_executable(test_core_optics
        tests/core/test_core_optics.cpp
    )
    target_link_libraries(test_core_optics PRIVATE koma_core_optics)
    target_compile_definitions(test_core_optics PRIVATE
        KOMA_LENSDB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/lensdb"
    )
    add_test(NAME test_core_optics COMMAND test_core_optics)
endif()
