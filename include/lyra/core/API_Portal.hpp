#pragma once

#include "lyra/core/Version.hpp"

// X-19 (Lyra) public API portal — platform-selected Metal or Vulkan backend.
//
// Public surface:
//   - Window        : GLFW native window + size/cursor/input dispatch
//   - Renderer      : Swift/Metal on macOS; Vulkan on other platforms
//   - Rectangle     : widget with top-left origin, color, click response,
//                     linear/cubic-Bezier animation, and optional backdrop blur
//   - ViewSpace     : non-overlapping horizontal/vertical component containers
//   - TextLabel      : baseline-positioned label rendered from the dedicated
//                     FreeType glyph texture array; optional backdrop blur
//   - Menu          : scalable vertical text-row menu with click callbacks
//
// Include this umbrella header for the framework's public API.

#include "lyra/core/Window.hpp"
#include "lyra/components/Rectangle.hpp"
#include "lyra/components/Text.hpp"
#include "lyra/core/View.hpp"
#include "lyra/core/Renderer.hpp"
#include "lyra/components/TextBox.hpp"
#include "lyra/components/Menu.hpp"
#include "lyra/components/Tab.hpp"
