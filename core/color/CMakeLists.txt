add_library(koma_core_color STATIC
    koma_color_space.cpp
    koma_measurement.cpp
)
target_include_directories(koma_core_color PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)
if(MSVC)
    target_compile_options(koma_core_color PRIVATE /W4)
else()
    target_compile_options(koma_core_color PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(KOMA_USE_LCMS2)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LCMS2 REQUIRED IMPORTED_TARGET lcms2)
    target_compile_definitions(koma_core_color PUBLIC KOMA_USE_LCMS2=1)
    target_link_libraries(koma_core_color PUBLIC PkgConfig::LCMS2)
endif()
