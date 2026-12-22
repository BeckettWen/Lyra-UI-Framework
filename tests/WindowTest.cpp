#include "lyra/core/Window.hpp"

#include <cassert>
#include <iostream>

int main() {
    {
        Window uncreated;
        assert(uncreated.handle() == nullptr);
        assert(uncreated.shouldClose());
        assert(uncreated.width() == 0);
        assert(uncreated.height() == 0);
        assert(uncreated.fbWidth() == 0);
        assert(uncreated.fbHeight() == 0);
        assert(!uncreated.framebufferResized());

        double cx = 42.0;
        double cy = 99.0;
        uncreated.cursorPos(cx, cy);
        assert(cx == 0.0 && cy == 0.0);

        uncreated.destroy();
        assert(uncreated.shouldClose());
    }

    if (!glfwInit()) {
        std::cout << "Window test: GLFW init unavailable, skipped live window checks\n";
        return 0;
    }

    {
        Window window;
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        assert(window.create(320, 240, nullptr));
        assert(window.handle() != nullptr);
        assert(!window.shouldClose());
        assert(window.width() > 0 && window.height() > 0);
        assert(window.fbWidth() > 0 && window.fbHeight() > 0);
        assert(!window.framebufferResized());

        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        assert(window.create(400, 300, "second"));
        assert(window.handle() != nullptr);
        assert(!window.shouldClose());
        assert(window.width() > 0 && window.height() > 0);
        assert(window.fbWidth() > 0 && window.fbHeight() > 0);
        assert(!window.framebufferResized());

        window.destroy();
        assert(window.handle() == nullptr);
        assert(window.shouldClose());
        assert(window.width() == 0 && window.height() == 0);
        assert(window.fbWidth() == 0 && window.fbHeight() == 0);
        assert(!window.framebufferResized());
    }

    glfwTerminate();
    std::cout << "Window lifecycle and resize handling passed\n";
    return 0;
}
