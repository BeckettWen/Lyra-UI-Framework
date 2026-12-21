// Lyra demo: menus and tabs, with optional text entry and backdrop blur.

#include "lyra/core/Window.hpp"
#include "lyra/core/Version.hpp"
#include "lyra/core/Renderer.hpp"
#include "lyra/components/Rectangle.hpp"
#include "lyra/components/Text.hpp"
#include "lyra/components/TextBox.hpp"
#include "lyra/components/Menu.hpp"
#include "lyra/components/Tab.hpp"

#include <array>
#include <iostream>
#include <optional>

#ifndef SHADER_PATH
#define SHADER_PATH "Shaders"
#endif

int main(int argc, char** argv) {
    bool textboxDemo = false;
    bool blurDemo = false;
    bool staticMenu = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--textboxes" || argument == "--textbox-demo")
            textboxDemo = true;
        if (argument == "--blur-demo")
            blurDemo = true;
        if (argument == "--static-menu")
            staticMenu = true;
    }

    std::cout << lyra::version::projectName << " " << lyra::version::string
              << " (" << lyra::version::codename << ")\n";
    if (textboxDemo)
        std::cout << "Demo: click a text box, type text, or press Backspace.\n";
    if (blurDemo) {
#if defined(LYRA_ENABLE_BACKDROP_BLUR)
        std::cout << "Demo: the translucent panel blurs the stripes behind it.\n";
#else
        std::cerr << "Demo: backdrop blur was disabled at build time.\n";
#endif
    }
    if (!glfwInit()) {
        std::cerr << "Demo: failed to initialize GLFW\n";
        return 1;
    }

    const int winW = 800;
    const int winH = 600;

    Window window;
    const std::string windowTitle =
        std::string(lyra::version::projectName) + " " + lyra::version::string +
        " (" + lyra::version::codename + ") — Animation and Input";
    if (!window.create(winW, winH, windowTitle.c_str())) {
        std::cerr << "Demo: failed to create GLFW window\n";
        glfwTerminate();
        return 1;
    }

    Renderer renderer;
    if (!renderer.init(window.handle(),
                       window.fbWidth(), window.fbHeight(),
                       window.width(), window.height(),
                       SHADER_PATH)) {
        std::cerr << "Demo: failed to initialize the renderer\n";
        renderer.destroy();
        glfwTerminate();
        return 1;
    }

    window.setResizeCallback([&renderer](int fbw, int fbh, int ww, int wh) {
        renderer.framebufferResized(fbw, fbh, ww, wh);
    });
    window.setRefreshCallback([&renderer] {
        renderer.signal(RendererSignal::WindowExposed);
    });
    window.setMouseButtonCallback(
        [&renderer](int button, int action, int mods, double x, double y) {
            renderer.dispatchMouseButton(button, action, mods, x, y);
        });
    window.setCursorPositionCallback(
        [&renderer](double x, double y) {
            renderer.signal(RendererSignal::CursorMoved, x, y);
        });
    window.setCursorEnterCallback(
        [&renderer, &window](bool entered) {
            if (!entered) {
                renderer.signal(RendererSignal::CursorLeft);
            } else {
                double x, y;
                window.cursorPos(x, y);
                renderer.signal(RendererSignal::CursorEntered, x, y);
            }
        });
    window.setCharCallback(
        [&renderer](unsigned int codepoint) {
            renderer.dispatchChar(codepoint);
        });
    window.setKeyCallback(
        [&renderer](int key, int scancode, int action, int mods) {
            renderer.dispatchKey(key, scancode, action, mods);
        });

    std::optional<TextBox> demoTextBox;
    if (textboxDemo) {
        demoTextBox.emplace(25.0f, 45.0f, 280.0f, 44.0f);
        demoTextBox->setText("Edit me");
        renderer.addTextBox(&*demoTextBox);
    }

#if defined(LYRA_ENABLE_BACKDROP_BLUR)
    std::array<Rectangle, 10> blurStripes;
    Rectangle blurPanel(43.0f, 163.0f, 224.0f, 85.0f, {0.12f, 0.19f, 0.30f, 0.40f});
    TextLabel blurLabel{"Backdrop blur", 60.0f, 214.0f, 0.38f, {1, 1, 1, 1}};
    if (blurDemo) {
        constexpr std::array<float, 4> teal{0.12f, 0.70f, 0.66f, 1.0f};
        constexpr std::array<float, 4> purple{0.52f, 0.21f, 0.76f, 1.0f};
        for (std::size_t i = 0; i < blurStripes.size(); ++i) {
            Rectangle& stripe = blurStripes[i];
            stripe = Rectangle(25.0f + 26.0f * i, 140.0f, 26.0f, 130.0f,
                               i % 2 == 0 ? teal : purple);
            stripe.enabled = false;
            renderer.addRectangle(&stripe);
        }
        blurPanel.enabled = false;
        blurPanel.backdropBlurEnabled = true;
        blurPanel.backdropBlurRadius = 16.0f;
        renderer.addRectangle(&blurPanel);
        renderer.addText(&blurLabel);
    }
#endif

    Menu demoMenu(315.0f, 180.0f, 170.0f, 42.0f);
    demoMenu.setColorPalette({
        .background = {0.08f, 0.18f, 0.28f, 0.96f},
        .hover = {0.18f, 0.27f, 0.36f, 0.96f},
        .selected = {0.24f, 0.34f, 0.45f, 1.0f},
        .disabled = {0.07f, 0.12f, 0.18f, 0.90f},
        .separator = {0.04f, 0.09f, 0.14f, 1.0f},
        .text = {0.94f, 0.97f, 1.0f, 1.0f},
        .disabledText = {0.48f, 0.56f, 0.64f, 1.0f},
    });
    demoMenu.setLineSpacing(4.0f);
    demoMenu.addItem("New", []() {
        std::cout << "menu: New\n";
    });
    demoMenu.addItem("Open", []() {
        std::cout << "menu: Open\n";
    });
    demoMenu.addItem("Save", []() {
        std::cout << "menu: Save\n";
    });
    if (Menu* submenu = demoMenu.createSubmenu(1)) {
        submenu->addItem("Recent", []() { std::cout << "menu: Recent\n"; });
        submenu->addItem("Browse", []() { std::cout << "menu: Browse\n"; });
    }
    renderer.addMenu(&demoMenu);

    TextLabel overviewText{"Overview content", 35.0f, 500.0f, 0.32f,
                           {0.94f, 0.97f, 1.0f, 1.0f}};
    TextLabel activityText{"Activity content", 35.0f, 500.0f, 0.32f,
                           {0.94f, 0.97f, 1.0f, 1.0f}};
    TextLabel settingsText{"Settings content", 35.0f, 500.0f, 0.32f,
                           {0.94f, 0.97f, 1.0f, 1.0f}};
    TabLayout tabs(25.0f, 430.0f, 110.0f, 40.0f);
    const auto overview = tabs.addTab("Overview");
    const auto activity = tabs.addTab("Activity");
    const auto settings = tabs.addTab("Settings");
    tabs.addContent(overview, overviewText);
    tabs.addContent(activity, activityText);
    tabs.addContent(settings, settingsText);
    tabs.attach(renderer);

    if (!staticMenu && !demoMenu.animateBezierTo(
            315.0f, 330.0f,
            500.0f, 150.0f,
            500.0f, 360.0f,
            4.0f, 0)) {
        std::cerr << "Demo: failed to start menu animation\n";
    }

    if (!renderer.uploadTextures()) {
        std::cerr << "Demo: failed to initialize the renderer texture state\n";
        renderer.destroy();
        glfwTerminate();
        return 1;
    }

    while (!window.shouldClose()) {
        const bool animating = renderer.hasActiveAnimations();
        if ((renderer.needsRedraw() || animating) && !renderer.drawFrame())
            break;

        if (renderer.hasActiveAnimations())
            window.waitEventsTimeout(1.0 / 60.0);
        else
            window.waitEvents();
    }

    tabs.detach();
    renderer.destroy();
    glfwTerminate();
    return 0;
}
