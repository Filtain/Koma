#pragma once
// Backend-agnostic umbrella header for the Koma Film Optical Engine ABI.
// Currently backed by Metal 3 (macOS/iOS); future WebGPU/Vulkan backends
// (Windows/Android) implement the exact same C ABI surface.
#include "chromafilm_metal.h"
