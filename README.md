# Lyra

### Current release: Wildwood

**Lyra 1.3.0 — Wildwood**<br>
Structure design by Beckett Wen; implementation by MAI Code 2 Flash.

Experimental UI framework with a platform-native rendering backend: Swift/Metal
on macOS and Vulkan on other platforms. The framework retains the same
rectangle, texture, text, animation, and input model across backends. Phase 1
implemented the graphics foundation and rectangle/click vertical slice. Phase 2
adds runtime texture loading and text rendered through independent image and
glyph texture arrays.
The animation design adds position animation presets, repeat counts, modified-
batch detection, and mouse event dispatch.
The effect design adds optional Gaussian backdrop blur for widgets/text and an
optional macOS system window backdrop.

**Version:** `1.3.0` — **Wildwood**

**macOS backend: Swift + Metal. Other platforms: Vulkan.** OpenGL/GLEW are not
part of the active build.

## Implemented

### Phase 1 (rectangle + click, retained)
- GLFW window configured without an OpenGL context; the selected platform
  renderer owns graphics API setup.
- Vulkan instance, surface, physical/logical device, graphics+present queue,
  swapchain, image views, graphics pipeline, command resources, synchronization,
  orderly teardown.
- Visible filled rectangles (top-left-origin position/size convention).
- Rectangle widgets with click callbacks.
- Pointer hit-testing using actual window/framebuffer dimensions, with
  resize handling and GLFW top-left-origin cursor coordinates.
- Deterministic overlap rule: latest-added / topmost first.
- Batching: contiguous rectangles with the same texture layer share an indexed
  draw while preserving painter's order.
- Callback semantics: fires once per click inside a rectangle; not for
  outside clicks, cursor motion, or unrelated rectangles.
- Clean shutdown on window close.

### Phase 2 (texture engine, newly added)
- **Texture API:** `TextureRecord` + `TextureManager`; renderer-owned texture
  collection with stable layer indices; `addTexture()` returns a layer index.
- **Image input:** PPM P6 (binary) self-contained loader, no external
  dependencies. Validates dimensions, channel count, byte count, file
  open/read results, and overflow before allocating/uploading.
- **Vulkan upload:** staging buffer, `VkImage` (`VK_IMAGE_VIEW_TYPE_2D_ARRAY`),
  image view, sampler, layout transitions (UNDEFINED → TRANSFER_DST →
  SHADER_READ_ONLY), transfer-to-fragment synchronization.
- **Descriptors:** descriptor set layout, pool, set with a combined image
  sampler binding for the texture array.
- **Batch geometry:** vertices extended with UV coordinates (`vec2`) and the
  texture layer is passed via push constants (`int`, -1 = solid color).
- **Shaders:** `textured.vert` / `textured.frag` (GLSL source + compiled
  SPIR-V in `Shaders/`).
- **Solid-color path:** preserved via `textureLayer = -1` (no texture sample,
  vertex color output directly).
- **Demo:** solid and textured rectangles, multiple array layers proven by
  rendering different images on different rectangles.
- **Text rendering:** `TextLabel` text is rasterized from SF Pro with
  FreeType and rendered from a separate glyph texture array, descriptor set,
  graphics pipeline, and vertex/index batch. Text is drawn after rectangles.
- **Font weight:** the default system font is
  `/System/Library/Fonts/SFNS.ttf`; FreeType selects its Regular face
  (or SemiBold if Regular is unavailable). Set `LYRA_FONT_FILE` at CMake
  configure time to use another Regular/SemiBold TTF, OTF, or TTC. The system
  font is referenced in place and is not copied into the repository.
- **Glyph data:** printable ASCII glyphs are stored in padded `R8_UNORM` array
  layers; text quads carry their own UV and glyph-layer data. Spaces advance
  the baseline without drawing a quad.
- **Text layout:** label `x` and `baselineY` use top-left-origin logical window
  pixels. Scale `1.0` corresponds to the 48-pixel glyph rasterization size.

### Backdrop effects
- `Rectangle::backdropBlurEnabled` blurs the already-rendered scene within the
  rectangle's bounds before drawing the rectangle. The rectangle itself stays
  sharp; translucency in its tint or texture reveals the blurred backdrop.
- `TextLabel::backdropBlurEnabled` blurs the measured glyph bounds before
  drawing the label, so the glyphs remain sharp.
- The in-app effect uses a separable, 9-tap Gaussian blur (horizontal then
  vertical). `backdropBlurRadius` is per-component and measured in logical
  window pixels. Painter's order determines which earlier UI is behind a
  component; text renders after rectangles.
- macOS uses a Swift/Metal renderer. It can optionally place an AppKit
  `NSVisualEffectView` behind Metal content and extend it beneath a transparent
  native title bar, giving the title bar and window content one continuous
  system-managed desktop blur. Metal's per-widget Gaussian pass blurs
  only the previously rendered backdrop inside each opted-in component, then
  draws the component sharply over it. A final full-scene blur is intentionally
  not used because that would blur foreground widgets and text; Metal also
  cannot sample the desktop behind the window.
- Metal devices, textures, pipelines, command buffers, blur passes, and
  presentation are implemented in Swift using Metal. The small Objective-C++
  layer only adapts Lyra's established C++ widget API and GLFW's Cocoa window;
  no Vulkan/MoltenVK renderer is used on macOS. The renderer reuses
  triple-buffered GPU buffers and batches adjacent non-blurred rectangles to
  reduce allocation and draw-call overhead.
- Other platforms do not capture the desktop or other apps; they can use only
  the in-app effect on Lyra content rendered earlier in the frame.

### Animation and input
- Rectangles support linear position animation and cubic Bezier paths with two
  control points.
- Each animation accepts a total play count; `0` means repeat indefinitely.
- The renderer advances animations once per frame. Vulkan compares rectangle
  batch inputs with a cached snapshot; Metal rebuilds its lightweight CPU frame
  buffers before submitting the Swift/Metal draw calls.
- GLFW mouse-button events are captured by `Window` and dispatched to the
  topmost enabled rectangle under the cursor. A left-button press invokes its
  `onClick` response once; other buttons/actions and outside clicks are ignored.
- The demo animates a blue rectangle with a repeating cubic Bezier path.

### On-demand rendering
- The application waits for GLFW events while the UI is idle and redraws only
  after a renderer signal marks the frame dirty. Active animations continue to
  request timed frames.
- Cursor movement is hit-tested when a pointer signal requests a redraw, not on
  every rendered frame. Geometry changes and animation movement refresh hover
  state under a stationary cursor.
- If an application changes a registered component directly (including calling
  component mutation methods outside Lyra's input callbacks), call
  `renderer.signal(RendererSignal::ContentChanged)` so Lyra can refresh hover
  state and redraw.

### Views (Phase 6)
- `ViewSpace` creates horizontal (row) and vertical (column) containers.
- On macOS, Swift owns the view-space map and performs overlap checks and
  child layout; the C++ API bridge reports failures as
  `std::unexpected(ViewError::Overlap)`. Other platforms use the C++ fallback.
  Touching view edges are allowed.
- Views can add/remove `Rectangle` and `TextLabel` components. Rectangles use
  their own dimensions; text labels provide layout dimensions in logical
  pixels. Components are placed in insertion order and rejected if they do not
  fit.
- The view/layout API is shared. On macOS, Swift computes positions and the
  existing Swift/Metal renderer draws the resulting rectangle and text.

### Text boxes (Phase 7)
- `TextBox` provides a focused text-entry widget with a four-rectangle outline
  and a shared text label.
- The four outline rectangles are registered in the existing rectangle batch.
- Mouse clicks focus the topmost text box under the cursor.
- GLFW character and key callbacks feed printable text input and backspace editing
  to the focused text box.
- `get_textbox_value()` returns the live `std::vector<char>` value.

```cpp
TextBox textBox(280.0f, 55.0f, 260.0f, 44.0f);
textBox.setMaxCharacters(64);
renderer.addTextBox(&textBox);

window.setCharCallback([&renderer](unsigned int codepoint) {
    renderer.dispatchChar(codepoint);
});
window.setKeyCallback([&renderer](int key, int scancode,
                                 int action, int mods) {
    renderer.dispatchKey(key, scancode, action, mods);
});
```

### Menu (Phase 8)
- `Menu` creates a scalable vertical list of text-only menu items.
- `MenuColorPalette` controls the menu independently from the window's
  background, including normal, hover, selected, disabled, separator, text, and
  disabled-text colors. `setColorPalette()` propagates the palette to submenus.
- Each item has a full-row rectangle and an independent `onClick` callback.
- Items support dynamic add, remove, text, callback, enable, and visibility updates.
- `setLineSpacing(float)` adjusts vertical gaps between rows. Each gap is
  registered in the existing rectangle render array as a solid spacer.
- `Renderer::addMenu()` and `Renderer::removeMenu()` register or unregister a
  menu's rectangle and text components across the Metal and Vulkan backends.
- Rows under the pointer blend their background toward gray by `hoverGrayMix`;
  alpha is unchanged. Keyboard selection uses the same highlight.
- `createSubmenu(index)` creates a menu owned by its parent. Hover a row to
  show its submenu temporarily, or click its right arrow to keep it open. Use
  the submenu's back row to return. Nested submenus are supported.
- Click a menu to focus it. Up/Down select enabled, visible rows, Enter activates
  a row, Right opens its submenu, and Left returns to the parent. Focused text
  boxes retain their editing keys.

```cpp
Menu menu(40.0f, 40.0f, 180.0f, 40.0f);
menu.addItem("Open");
Menu* submenu = menu.createSubmenu(0);
submenu->addItem("Recent", [] { /* open a recent item */ });
renderer.addMenu(&menu);

window.setCursorPositionCallback(
    [&renderer](double x, double y) { renderer.dispatchMouseMove(x, y); });
window.setCursorEnterCallback(
    [&renderer](bool entered) { if (!entered) renderer.dispatchMouseLeave(); });
```

```cpp
menu.setColorPalette({
    .background = {0.08f, 0.18f, 0.28f, 0.96f},
    .hover = {0.18f, 0.27f, 0.36f, 0.96f},
    .selected = {0.24f, 0.34f, 0.45f, 1.0f},
    .disabled = {0.07f, 0.12f, 0.18f, 0.90f},
    .separator = {0.04f, 0.09f, 0.14f, 1.0f},
    .text = {0.94f, 0.97f, 1.0f, 1.0f},
    .disabledText = {0.48f, 0.56f, 0.64f, 1.0f},
});
```

### Menu animation (Phase 9)
- `Menu::animateTo()` and `Menu::animateBezierTo()` animate the menu origin
  and all owned item backgrounds, spacers, and text labels.
- Menu animations use the existing linear and cubic Bezier `Animation`
  library, including repeat counts and cancellation.
- `advanceAnimation()` moves every menu component by the animation frame
  result; registered renderers synchronize it through `syncMenus()`.

### Tabs
- `Tab` derives from `Rectangle` and adds a text label and a non-interactive
  indicator. `TabLayout` arranges tabs horizontally or vertically and shows
  the selected tab's rectangle and text content. The first tab is selected
  initially. Horizontal tabs have a bottom underline; vertical tabs have a
  left or right indicator.
- `setUnderlineFractions(thickness, inset)` configures the indicator thickness
  as a fraction of tab height (horizontal) or width (vertical), and the inset
  at each end as a fraction of its length (both default to 5%).
  `setTabEnabled()` disables a tab; if it was
  selected, the first enabled tab is selected instead.
- `attach(renderer)` registers the layout using the existing Metal or Vulkan
  rectangle and text APIs. `detach()` unregisters it and restores the content's
  original visibility and enabled state. Direct layout changes signal a redraw.
- The renderer and panel components are non-owning: they must outlive the
  layout, or the layout must be detached before the renderer is destroyed.
  Do not register panel components separately. Content visibility and enabled
  state are captured when added; don't modify those properties while managed
  by the layout. Only rectangles and text labels are supported as panel
  content; composite widgets such as `TextBox` are not yet supported.

```cpp
TextLabel overviewText{"Overview content", 40.0f, 120.0f, 0.32f};
TextLabel settingsText{"Settings content", 40.0f, 120.0f, 0.32f};
TabLayout tabs(30.0f, 40.0f, 120.0f, 40.0f);
const auto overview = tabs.addTab("Overview");
const auto settings = tabs.addTab("Settings");
tabs.addContent(overview, overviewText);
tabs.addContent(settings, settingsText);
tabs.attach(renderer);

// Before destroying the renderer, or if the content stops being managed:
tabs.detach();
```

For vertical tabs, pass an orientation and optionally a side (left by default):

```cpp
TabLayout sidebar(30.0f, 40.0f, 120.0f, 40.0f,
                  TabOrientation::Vertical, TabIndicatorSide::Right);
sidebar.addTab("Overview");
sidebar.addTab("Settings");
sidebar.setIndicatorSide(TabIndicatorSide::Left); // May also change at runtime.
```

## Repository layout

```
include/lyra/
  core/                         # framework engine and public API
    Animation.hpp               # linear and cubic Bezier position animation
    Window.hpp                  # GLFW native window, input and resize events
    Texture.hpp                 # shared PPM loader; Vulkan-side texture manager
    View.hpp                    # horizontal/vertical view containers and layout
    Renderer.hpp                # platform-selected renderer entry point
    RendererSignal.hpp          # unified pointer/content/redraw signals
    Version.hpp.in              # CMake template for generated lyra/core/Version.hpp
    API_Portal.hpp              # public API entry point
  components/                   # standard, user-facing UI components
    Rectangle.hpp               # rectangle widget, UVs, textures, and click
    Text.hpp                    # FreeType glyph rasterizer + TextLabel API
    TextBox.hpp                 # text-entry outline, focus, and live value
    Menu.hpp                    # scalable vertical text-row menu
  renderers/                    # platform backend interfaces
    MetalRenderer.hpp
    VulkanRenderer.hpp
src/
  core/                         # engine implementation and Swift layout engine
  components/                   # Rectangle, Text, TextBox, and Menu implementations
  renderers/                    # Metal (ObjC++/Swift) and Vulkan implementations
app/main.cpp                    # demo application
Shaders/                        # GLSL and Metal shader sources
Assets/                         # sample PPM textures
tests/                          # component, engine, and renderer tests
VERSION                         # canonical project name, version, and codename
CMakeLists.txt                  # Metal/Swift on macOS; Vulkan elsewhere
README.md                       # this file
```

## Version metadata

`VERSION` at the repository root is the single source of truth for the project name, semantic
version, and codename. CMake reads `VERSION` to configure the package version, generates
`lyra/core/Version.hpp` from `include/lyra/core/Version.hpp.in` into the build/install include
tree, and fails configuration if the file or required fields are missing. The executable includes
and uses `lyra/core/Version.hpp` for startup/window metadata; the Vulkan backend also uses it for
Vulkan application metadata. The current values are **Lyra**, version **1.3.1**, codename
**Wildwood**. Update `VERSION` to change the version; do not duplicate the version number in CMake
or application source.

Legacy OpenGL sources under `Dependencies/` and `OptionalLibs/` remain on disk
but are **not** part of the active CMake build.

## Prerequisites

- **Vulkan SDK** (loader + headers + `glslc` shader compiler) on non-macOS
  platforms. On this machine it is provided locally at:

      /Users/beckett/VulkanSDK/1.4.350.1

- **GLFW 3.4** — installed via Homebrew on this machine.
- **macOS only:** Xcode with the Metal toolchain, plus CMake's Swift and
  Objective-C++ language support. No Vulkan SDK or MoltenVK is used by the
  macOS application build.
- **FreeType** — required for glyph rasterization; CMake uses an already
  available installation (`find_package(Freetype REQUIRED)`). No package is
  installed by the project.
- A Regular or SemiBold font face. On macOS the default is the installed
  SF Pro system font; override it with `-DLYRA_FONT_FILE=/path/to/font`
  when configuring CMake on another system.
- **CMake 3.15+** and a C++23 compiler (clang/g++).

No packages are downloaded or installed by the build. On non-macOS platforms,
provide the Vulkan SDK path to CMake (see below).

## Build

On macOS, configure the native Swift/Metal renderer with Xcode:

```bash
cmake -G Xcode -S . -B build-metal \
  -DLYRA_ENABLE_BACKDROP_BLUR=ON \
  -DLYRA_ENABLE_MACOS_WINDOW_BLUR=OFF
cmake --build build-metal --config Debug --target x19
ctest --test-dir build-metal -C Debug --output-on-failure
```

The macOS executable is placed in `build-metal/Debug/x19`. If Xcode reports
that the Metal Toolchain is missing, Xcode can install its optional component;
the project itself never downloads or installs it.

On other platforms, build the Vulkan backend with:

```bash
cmake -S . -B build -DVulkan_ROOT=/path/to/VulkanSDK
cmake --build build
ctest --test-dir build --output-on-failure
```

In-app widget/text blur is enabled by default. Disable it with
`-DLYRA_ENABLE_BACKDROP_BLUR=OFF`. The optional macOS AppKit desktop backdrop
is off by default; enable it with Xcode or Ninja:

```bash
cmake -G Xcode -S . -B build-macos \
  -DLYRA_ENABLE_MACOS_WINDOW_BLUR=ON
cmake --build build-macos --config Debug --target x19
```

The Metal widget/text blur and AppKit desktop backdrop are independent effects.

## Run (from the project root, so `Shaders/` and `Assets/` are found)

```bash
./run.sh
```

Visual launch examples:

```bash
./run.sh --textboxes
./run-macos-blur.sh --textboxes
```

`--textboxes` shows two interactive text-box examples. `--blur-demo` highlights
the existing translucent rectangle and text backdrop-blur showcase. The macOS
blur launcher enables `--blur-demo` and `--static-menu` automatically and
forwards the text-box
option when supplied.

On macOS, `run.sh` configures and builds the Metal backend in `build-metal`,
then launches it. On other platforms it launches `build/x19`.

To configure/build both optional macOS window effects and launch their test,
run `./run-macos-blur.sh`. It uses a separate `build-macos-blur` Xcode directory
and reports whether AppKit attached its effect view before opening the window.
This test uses Metal and does not require MoltenVK.

You should see a window with solid-color and textured rectangles. The
translucent checkerboard rectangle blurs the checkerboard behind it, and the
`CHECKER` label blurs its measured background area while its letters remain
sharp. Clicking
inside a rectangle prints its callback to the console; clicking outside prints
nothing. The animated blue rectangle uses the repeating Bezier preset.

## Migration status

| Feature | Status |
|---|---|
| Native macOS Swift/Metal renderer | ✅ Implemented |
| Vulkan renderer on non-macOS platforms | ✅ Implemented |
| Solid-color rectangle (top-left origin) | ✅ Implemented |
| Rectangle click callbacks | ✅ Implemented |
| Hit-testing after resize / hi-DPI | ✅ Implemented |
| Topmost-first click overlap | ✅ Implemented |
| Painter-order draws (Vulkan batches compatible runs) | ✅ Implemented |
| Clean native renderer/GLFW shutdown | ✅ Implemented |
| Texture loading (PPM P6) | ✅ Implemented (Phase 2) |
| Vulkan 2D-array texture upload | ✅ Implemented (Phase 2) |
| Texture sampling in fragment shader | ✅ Implemented (Phase 2) |
| Multiple texture layers | ✅ Implemented (Phase 2) |
| Text rendering (FreeType; printable ASCII) | ✅ Implemented (separate glyph array and batch) |
| Linear / cubic Bezier rectangle animation | ✅ Implemented |
| Per-animation repeat count (`0` = infinite) | ✅ Implemented |
| Batch-input modification detection and rebuild | ✅ Implemented |
| GLFW mouse capture and rectangle click dispatch | ✅ Implemented |
| Optional in-app Gaussian backdrop blur for rectangles and text | ✅ Implemented |
| Optional macOS system window backdrop blur | ✅ Implemented (opt-in build) |
| Horizontal / vertical views with collision-safe layout | ✅ Implemented (Phase 6) |
| Text boxes with keyboard input and live value | ✅ Implemented (Phase 7) |
| Vertical text-only menus with per-item callbacks | ✅ Implemented (Phase 8) |
| Borders / advanced styling | ⏳ Deferred |
| PNG/JPEG decoding | ⏳ Deferred (PPM P6 only) |
| Multi-window / multithreading | ⏳ Deferred |
| Legacy OpenGL sources | ⏳ Superseded (retained on disk, not built) |

## Supported texture format

- **PPM P6 (binary):** `P6\nwidth height\n255\n<RGB bytes>`
  - RGB (3 channels) or RGBA (4 channels)
  - Max value must be 255
  - Dimensions must match across all textures in the same array
  - All textures in one array share width/height/channel count

## Text rendering

Create a label with its text, logical-pixel origin/baseline, scale, and RGBA
color, then register it with `Renderer::addText()`. Keep registered
labels alive while the renderer uses them. The demo shows the API in `app/main.cpp`.

The default `/System/Library/Fonts/SFNS.ttf` (SF Pro) is rasterized by FreeType
at 48 pixels, selecting Regular first and SemiBold as a fallback. Printable
ASCII is supported; other bytes use the `?` fallback. Newline and tab are
supported. UTF-8 shaping, kerning, and advanced typography are not implemented.
Text uses an independent one-layer-per-glyph `R8` texture array and geometry
buffer on both backends. Glyph bitmap rows and screen coordinates use a top-left
origin. Text remains bounded to 4096 glyph quads; labels are submitted in order
so labels with backdrop blur can sample the previously rendered scene.

## Draw-call behavior

The Vulkan backend groups adjacent non-blurred rectangles with the same texture
layer. The Metal backend submits widgets in painter's order through Swift/Metal.
Blur-enabled components trigger two Gaussian passes and composite only their
bounds; unrelated screen areas are not blurred.

## Known limitations

- macOS builds require Xcode's Metal Toolchain component and a generator with
  Swift support (Xcode or Ninja).
- Vulkan validation layers are not auto-loaded on non-macOS platforms.
- A graphical display/window server is needed to open a window.
- Batch is bounded to 64 rectangles (`MAX_RECTANGLES`).
- Text batch is bounded to 4096 visible glyph quads (`MAX_TEXT_GLYPHS`).
- Text rasterization requires an existing FreeType installation and a Regular
  or SemiBold font face; it supports printable ASCII, newline, and tab only.
- Texture records are copied into the selected renderer's resource set during
  upload; callers can release the original records afterward.
- Bezier animations use explicit control points; repeat count `0` is infinite.
  Finite repeats restart from the animation's starting position.

## Verification performed

- CMake configures the macOS Swift/Metal target without finding or linking
  Vulkan/MoltenVK.
- Swift renderer source and C++ macOS backend pass syntax/type checks.
- The full Metal build still requires Xcode's Metal Toolchain component; this
  environment reported it missing, so no interactive Metal run was claimed.
- Text-atlas, animation, and Vulkan mouse-dispatch tests remain available in
  their respective platform builds.
