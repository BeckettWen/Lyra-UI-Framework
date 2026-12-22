#pragma once

#if defined(LYRA_USE_VULKAN)
#ifndef GLFW_INCLUDE_VULKAN
#define GLFW_INCLUDE_VULKAN
#endif
#else
#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#endif
#include <GLFW/glfw3.h>

#include <functional>
#include <string>

// Thin wrapper around a GLFW window created with no client API. The selected
// platform renderer owns its graphics API; Window tracks window/framebuffer size
// (logical vs framebuffer, for high-DPI) plus cursor input.
class Window {
public:
    Window();
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // Create a resizable GLFW window with GLFW_CLIENT_API = GLFW_NO_API.
    bool create(int width, int height, const char* title);
    void destroy();

    GLFWwindow* handle() const { return m_window; }

    int width() const  { return m_width;  }   // logical window size
    int height() const { return m_height; }
    int fbWidth() const  { return m_fbWidth;  }   // framebuffer size (pixels)
    int fbHeight() const { return m_fbHeight; }

    bool framebufferResized() const { return m_resized; }
    void resetResizeFlag() { m_resized = false; }

    void pollEvents();
    void waitEvents();
    void waitEventsTimeout(double timeoutSeconds);
    bool shouldClose() const;

    // Cursor position in screen/logical coordinates (top-left origin).
    void cursorPos(double& x, double& y) const;

    using ResizeCallback = std::function<void(int fbWidth, int fbHeight,
                                              int winWidth, int winHeight)>;
    void setResizeCallback(ResizeCallback cb);

    // Mouse positions are delivered in logical window pixels with a top-left
    // origin, matching cursorPos() and Rectangle::contains().
    using MouseButtonCallback =
        std::function<void(int button, int action, int mods, double x, double y)>;
    void setMouseButtonCallback(MouseButtonCallback cb);
    using CursorPositionCallback = std::function<void(double x, double y)>;
    void setCursorPositionCallback(CursorPositionCallback cb);
    using CursorEnterCallback = std::function<void(bool entered)>;
    void setCursorEnterCallback(CursorEnterCallback cb);

    // Printable Unicode input and editing keys.
    using CharCallback = std::function<void(unsigned int codepoint)>;
    void setCharCallback(CharCallback cb);
    using KeyCallback =
        std::function<void(int key, int scancode, int action, int mods)>;
    void setKeyCallback(KeyCallback cb);
    using RefreshCallback = std::function<void()>;
    void setRefreshCallback(RefreshCallback cb);

private:
    void handleResize(GLFWwindow* win);
    static void onFramebufferResize(GLFWwindow* win, int w, int h);
    static void onWindowResize(GLFWwindow* win, int w, int h);
    static void onMouseButton(GLFWwindow* win, int button, int action, int mods);
    static void onCursorPosition(GLFWwindow* win, double x, double y);
    static void onCursorEnter(GLFWwindow* win, int entered);
    static void onChar(GLFWwindow* win, unsigned int codepoint);
    static void onKey(GLFWwindow* win, int key, int scancode,
                      int action, int mods);
    static void onRefresh(GLFWwindow* win);

    GLFWwindow* m_window = nullptr;
    int m_width = 0, m_height = 0;
    int m_fbWidth = 0, m_fbHeight = 0;
    bool m_resized = false;
    ResizeCallback m_resizeCb;
    MouseButtonCallback m_mouseButtonCb;
    CursorPositionCallback m_cursorPositionCb;
    CursorEnterCallback m_cursorEnterCb;
    CharCallback m_charCb;
    KeyCallback m_keyCb;
    RefreshCallback m_refreshCb;
};
