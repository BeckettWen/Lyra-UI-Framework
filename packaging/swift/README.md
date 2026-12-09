# Lyra for Swift (macOS)

This package is the arm64 macOS 13.0+ static build of Lyra. It exposes Lyra's
C++ headers as the `Lyra` Clang module, so Swift clients use Swift's C++
interoperability rather than an Objective-C wrapper.
Both blur paths are compiled in: the Metal in-app backdrop blur, and the
AppKit `NSVisualEffectView` window material used by `run-macos-blur.sh`.

## Xcode setup

1. Add `lib/libLyra.a` to **Link Binary With Libraries**.
2. Add `include` to **Header Search Paths**.
3. Enable C++ interoperability by adding
   `-cxx-interoperability-mode=default` to **Other Swift Flags**.
4. Link GLFW and FreeType, plus the AppKit, Metal, and QuartzCore frameworks.
   The build on this machine used Homebrew GLFW and FreeType.
5. Keep `share/LyraShaders.metallib` at this package path at runtime. The
   renderer currently uses its build-time absolute path.
6. The system window material is enabled when `MetalRenderer.init` creates a
   window. It relies on AppKit/macOS; it blurs the desktop behind the window,
   while the optional Metal blur covers Lyra widgets rendered earlier in-frame.

The public umbrella header selects the Metal renderer for this macOS build:

```swift
import Lyra

var panel = Rectangle()
panel.x = 24
panel.y = 32
panel.width = 240
panel.height = 120
```

Lyra's current public API is C++, so C++ interoperability must be enabled in
each Swift target that imports this module. This artifact is a static library,
not a self-contained `.framework`; GLFW and FreeType remain separate link-time
dependencies.
