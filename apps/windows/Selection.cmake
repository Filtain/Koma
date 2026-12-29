# Runtime and offline models have separate cache roots for air-gapped builds.
set(KOMA_ORT_DIR "" CACHE PATH "Extracted ONNX Runtime for the target architecture")
set(KOMA_MODEL_DIR "" CACHE PATH "Verified skyseg.onnx and u2netp.onnx")
if(NOT KOMA_ORT_DIR)
    if(NOT webview_arch STREQUAL "x64")
        message(FATAL_ERROR "Set KOMA_ORT_DIR for the matching Windows target or disable KOMA_WINDOWS_SELECTION")
    endif()
    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(koma_ort
        URL https://github.com/microsoft/onnxruntime/releases/download/v1.31.1/onnxruntime-win-x64-1.31.1.zip
        URL_HASH SHA256=5869e26bb25314375f2d5ef1877e3ea06b1543d6c710e6e4a1ec2f7177ab4b2c
        SOURCE_SUBDIR no_cmake)
    FetchContent_MakeAvailable(koma_ort)
    set(KOMA_ORT_DIR "${koma_ort_SOURCE_DIR}")
endif()
function(koma_selection_model file url sha)
    if(KOMA_MODEL_DIR)
        set(source "${KOMA_MODEL_DIR}/${file}")
    else()
        set(source "${CMAKE_BINARY_DIR}/_deps/selection/${file}")
        file(DOWNLOAD "${url}" "${source}" TLS_VERIFY ON EXPECTED_HASH SHA256=${sha} SHOW_PROGRESS)
    endif()
    file(SHA256 "${source}" actual)
    if(NOT actual STREQUAL sha)
        message(FATAL_ERROR "Unexpected contents of ${file}")
    endif()
    install(FILES "${source}" DESTINATION models)
endfunction()
koma_selection_model(skyseg.onnx
    "https://huggingface.co/JianyuanWang/skyseg/resolve/3ba8c6df1d9ba9ff26f637c7ba9568ac11a9aa7f/skyseg.onnx"
    ab9c34c64c3d821220a2886a4a06da4642ffa14d5b30e8d5339056a089aa1d39)
koma_selection_model(u2netp.onnx
    "https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2netp.onnx"
    309c8469258dda742793dce0ebea8e6dd393174f89934733ecc8b14c76f4ddd8)
target_include_directories(Koma SYSTEM PRIVATE "${KOMA_ORT_DIR}/include")
target_compile_definitions(Koma PRIVATE KOMA_WINDOWS_SELECTION)
install(FILES "${KOMA_ORT_DIR}/lib/onnxruntime.dll" "${KOMA_ORT_DIR}/lib/onnxruntime_providers_shared.dll" DESTINATION .)
install(FILES "${KOMA_ORT_DIR}/LICENSE" "${KOMA_ORT_DIR}/ThirdPartyNotices.txt" "${KOMA_ORT_DIR}/Privacy.md"
        DESTINATION Licenses/ONNXRuntime)
install(FILES "${koma_root}/vendor/skyseg/LICENSE" DESTINATION Licenses/Selection RENAME SkySeg-LICENSE.txt)
install(FILES "${koma_root}/vendor/selection/SOURCE.md"
    "${koma_root}/vendor/selection/U2Net-LICENSE.txt" "${koma_root}/vendor/selection/rembg-LICENSE.txt"
    DESTINATION Licenses/Selection)
