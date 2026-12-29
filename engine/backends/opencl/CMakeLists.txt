# Optional desktop GPU backend. The application never ships a separate copy
# of the graphics driver or loads a vendor DLL from the catalog directory.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(KOMA_CL_HEADERS "" CACHE PATH "OpenCL headers root containing CL/cl.h")
set(KOMA_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(KOMA_ROOT "${KOMA_ENGINE_DIR}/..")
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
if(WIN32)
    enable_language(C)
    if(NOT KOMA_CL_HEADERS)
        FetchContent_Declare(koma_cl_headers_src
            URL https://codeload.github.com/KhronosGroup/OpenCL-Headers/zip/refs/tags/v2025.07.22
            URL_HASH SHA256=ef9ba8d4231110bb369becb20cb98259d94a448fc8232ede96551c26d110840f
            SOURCE_SUBDIR no_cmake)
        FetchContent_MakeAvailable(koma_cl_headers_src)
        set(KOMA_CL_HEADERS "${koma_cl_headers_src_SOURCE_DIR}")
    endif()
else()
    find_package(OpenCL REQUIRED)
endif()

add_library(koma_film_data STATIC "${KOMA_ENGINE_DIR}/recipes/cf_recipe.cpp" "${KOMA_ENGINE_DIR}/recipes/cf_meter.cpp")
target_include_directories(koma_film_data PUBLIC "${KOMA_ENGINE_DIR}/recipes" "${KOMA_ENGINE_DIR}/include")
target_link_libraries(koma_film_data PUBLIC koma_core_color koma_core_recipes ZLIB::ZLIB)

set(KOMA_CL_SHADER "${CMAKE_BINARY_DIR}/koma.cl")
add_custom_command(OUTPUT "${KOMA_CL_SHADER}"
    COMMAND "${Python3_EXECUTABLE}" -B "${KOMA_ROOT}/scripts/gen_opencl.py" "${KOMA_CL_SHADER}"
    DEPENDS "${KOMA_ROOT}/scripts/gen_opencl.py" "${KOMA_ENGINE_DIR}/shaders/metal/chromafilm_kernels.metal"
    VERBATIM)
add_custom_target(koma_opencl_shader DEPENDS "${KOMA_CL_SHADER}")

add_library(koma_opencl STATIC koma_cl.cpp koma_negative.cpp koma_output.cpp koma_api.cpp koma_cl_tiles.cpp
    "${KOMA_ENGINE_DIR}/render/koma_tiles.cpp")
add_dependencies(koma_opencl koma_opencl_shader)
target_include_directories(koma_opencl PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(koma_opencl PUBLIC koma_film_data koma_core_edit)
if(WIN32)
    set_property(TARGET koma_opencl PROPERTY KOMA_LICENSE "${KOMA_CL_HEADERS}/LICENSE")
    target_include_directories(koma_opencl SYSTEM PUBLIC "${KOMA_CL_HEADERS}")
    target_compile_definitions(koma_opencl PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    target_link_libraries(koma_opencl PUBLIC OpenCL::OpenCL)
endif()
if(KOMA_BUILD_TESTS)
    add_executable(test_compute "${KOMA_ROOT}/tests/core/test_compute.cpp")
    target_link_libraries(test_compute PRIVATE koma_opencl)
    add_executable(film_probe_cl "${KOMA_ROOT}/tests/macos/film_probe.cpp")
    target_compile_definitions(film_probe_cl PRIVATE KOMA_PROBE_OPENCL)
    target_link_libraries(film_probe_cl PRIVATE koma_opencl)
endif()
