#pragma once

// Signals that invalidate renderer state or update the pointer state. Cursor
// movement is handled immediately; content/window changes request a redraw.
enum class RendererSignal {
    CursorMoved,
    CursorEntered,
    CursorLeft,
    ContentChanged,
    WindowExposed,
};
