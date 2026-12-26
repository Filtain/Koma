cmake_minimum_required(VERSION 3.20)
project(KomaAndroidNative VERSION 1.3.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Reuse Koma root core + 4-platform CMS targets when configured from Gradle externalNativeBuild.
if(NOT TARGET koma_platform_cms)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. ${CMAKE_CURRENT_BINARY_DIR}/koma_root EXCLUDE_FROM_ALL)
endif()

# Placeholder JNI interface target wiring Android NDK to Koma's C++17 colorimetry & display strategy.
# Replace with add_library(koma_android_jni SHARED src/main/cpp/koma_jni.cpp ...) when Gradle project lands.
add_library(koma_android_host_deps INTERFACE)
target_link_libraries(koma_android_host_deps INTERFACE koma_platform_cms)
if(ANDROID)
    target_link_libraries(koma_android_host_deps INTERFACE android log vulkan)
endif()
