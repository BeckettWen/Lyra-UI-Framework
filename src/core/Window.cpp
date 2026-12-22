#include "lyra/core/Window.hpp"
#include <iostream>

Window::Window() = default;

Window::~Window() { destroy(); }

bool Window::create(int width, int height, const char* title) {
    if (m_window) destroy();

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
#if defined(LYRA_ENABLE_MACOS_WINDOW_BLUR)
    glfwWindowHint(GLFW_TRANSPARENT_FRAMEBUFFER, GLFW_TRUE);
#endif

    m_window = glfwCreateWindow(width, height, title ? title : "", nullptr, nullptr);
    if (!m_window) {
        std::cerr << "Window: failed to create GLFW window.\n";
        return false;
    }

    glfwSetWindowUserPointer(m_window, this);
    glfwSetFramebufferSizeCallback(m_window, onFramebufferResize);
    glfwSetWindowSizeCallback(m_window, onWindowResize);
    glfwSetMouseButtonCallback(m_window, onMouseButton);
    glfwSetCursorPosCallback(m_window, onCursorPosition);
    glfwSetCursorEnterCallback(m_window, onCursorEnter);
    glfwSetCharCallback(m_window, onChar);
    glfwSetKeyCallback(m_window, onKey);
    glfwSetWindowRefreshCallback(m_window, onRefresh);

    glfwGetWindowSize(m_window, &m_width, &m_height);
    glfwGetFramebufferSize(m_window, &m_fbWidth, &m_fbHeight);
    m_resized = false;
    return true;
}

void Window::destroy() {
    if (m_window) {
        glfwSetWindowUserPointer(m_window, nullptr);
        glfwDestroyWindow(m_window);
        m_window = nullptr;
    }
    m_width = 0;
    m_height = 0;
    m_fbWidth = 0;
    m_fbHeight = 0;
    m_resized = false;
}

void Window::pollEvents() { glfwPollEvents(); }
void Window::waitEvents() { glfwWaitEvents(); }
void Window::waitEventsTimeout(double timeoutSeconds) {
    glfwWaitEventsTimeout(timeoutSeconds);
}

bool Window::shouldClose() const {
    return !m_window || glfwWindowShouldClose(m_window);
}

void Window::cursorPos(double& x, double& y) const {
    if (m_window) glfwGetCursorPos(m_window, &x, &y);
    else { x = 0.0; y = 0.0; }
}

void Window::setResizeCallback(ResizeCallback cb) {
    m_resizeCb = std::move(cb);
}

void Window::setMouseButtonCallback(MouseButtonCallback cb) {
    m_mouseButtonCb = std::move(cb);
}

void Window::setCursorPositionCallback(CursorPositionCallback cb) {
    m_cursorPositionCb = std::move(cb);
}

void Window::setCursorEnterCallback(CursorEnterCallback cb) {
    m_cursorEnterCb = std::move(cb);
}

void Window::setCharCallback(CharCallback cb) {
    m_charCb = std::move(cb);
}

void Window::setKeyCallback(KeyCallback cb) {
    m_keyCb = std::move(cb);
}

void Window::setRefreshCallback(RefreshCallback cb) {
    m_refreshCb = std::move(cb);
}

void Window::handleResize(GLFWwindow* win) {
    int newW = 0, newH = 0;
    int newFbW = 0, newFbH = 0;
    glfwGetWindowSize(win, &newW, &newH);
    glfwGetFramebufferSize(win, &newFbW, &newFbH);
    if (newW == m_width && newH == m_height &&
        newFbW == m_fbWidth && newFbH == m_fbHeight)
        return;
    m_width = newW;
    m_height = newH;
    m_fbWidth = newFbW;
    m_fbHeight = newFbH;
    m_resized = true;
    if (m_resizeCb)
        m_resizeCb(m_fbWidth, m_fbHeight, m_width, m_height);
}

void Window::onFramebufferResize(GLFWwindow* win, int, int) {
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(win));
    if (!self) return;
    self->handleResize(win);
}

void Window::onWindowResize(GLFWwindow* win, int, int) {
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(win));
    if (!self) return;
    self->handleResize(win);
}

void Window::onMouseButton(GLFWwindow* win, int button, int action, int mods) {
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(win));
    if (!self || !self->m_mouseButtonCb) return;
    double x = 0.0;
    double y = 0.0;
    glfwGetCursorPos(win, &x, &y);
    self->m_mouseButtonCb(button, action, mods, x, y);
}

void Window::onCursorPosition(GLFWwindow* win, double x, double y) {
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(win));
    if (self && self->m_cursorPositionCb) self->m_cursorPositionCb(x, y);
}

void Window::onCursorEnter(GLFWwindow* win, int entered) {
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(win));
    if (self && self->m_cursorEnterCb) self->m_cursorEnterCb(entered == GLFW_TRUE);
}

void Window::onChar(GLFWwindow* win, unsigned int codepoint) {
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(win));
    if (!self || !self->m_charCb) return;
    self->m_charCb(codepoint);
}

void Window::onKey(GLFWwindow* win, int key, int scancode,
                   int action, int mods) {
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(win));
    if (!self || !self->m_keyCb) return;
    self->m_keyCb(key, scancode, action, mods);
}

void Window::onRefresh(GLFWwindow* win) {
    Window* self = static_cast<Window*>(glfwGetWindowUserPointer(win));
    if (self && self->m_refreshCb) self->m_refreshCb();
}
