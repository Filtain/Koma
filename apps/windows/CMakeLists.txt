cmake_minimum_required(VERSION 3.20)
project(KomaWindowsApp VERSION 1.3.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Reuse Koma root core + 4-platform CMS targets when configured standalone.
if(NOT TARGET koma_platform_cms)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. ${CMAKE_CURRENT_BINARY_DIR}/koma_root EXCLUDE_FROM_ALL)
endif()

# Placeholder interface target documenting the Windows Desktop host dependencies.
# Replace with add_executable(KomaWin WIN32 src/WinMain.cpp ...) when WebView2 + WebGPU host lands.
add_library(koma_windows_host_deps INTERFACE)
target_link_libraries(koma_windows_host_deps INTERFACE koma_platform_cms)
if(WIN32)
    target_link_libraries(koma_windows_host_deps INTERFACE d3d12 dxgi mscms user32 gdi32 ole32)
endif()
