#pragma once

// Swift's macOS Clang module can be imported without CMake target definitions.
#if defined(__APPLE__) && !defined(LYRA_USE_METAL) && !defined(LYRA_USE_VULKAN)
#define LYRA_USE_METAL 1
#elif !defined(LYRA_USE_METAL) && !defined(LYRA_USE_VULKAN)
#define LYRA_USE_VULKAN 1
#endif

#include "lyra/core/API_Portal.hpp"
