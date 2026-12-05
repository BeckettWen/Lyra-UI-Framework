#pragma once

// Stable renderer entry point. Platform selection is a build-time decision;
// the rectangle, text, animation, texture, and input APIs remain the same.
#if defined(LYRA_USE_METAL)
#include "lyra/renderers/MetalRenderer.hpp"
using Renderer = MetalRenderer;
#else
#include "lyra/renderers/VulkanRenderer.hpp"
using Renderer = VulkanRenderer;
#endif
