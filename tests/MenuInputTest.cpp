#include "Lyra.hpp"
#include "lyra/components/Menu.hpp"
#include "lyra/components/Tab.hpp"
#include "lyra/components/TextBox.hpp"

#include <cassert>
#include <type_traits>

#if defined(LYRA_USE_VULKAN)
static_assert(std::is_same_v<Renderer, VulkanRenderer>);
#else
static_assert(std::is_same_v<Renderer, MetalRenderer>);
#endif

static_assert(!std::is_copy_constructible_v<Renderer>,
              "Renderer must not be copy-constructible");
static_assert(!std::is_copy_assignable_v<Renderer>,
              "Renderer must not be copy-assignable");

int main() {
    Renderer renderer;
    Menu menu(10.0f, 10.0f, 120.0f, 30.0f);
    int calls = 0;
    menu.addItem("Options");
    renderer.addMenu(&menu);

    Rectangle overlay(10.0f, 10.0f, 120.0f, 30.0f, {1, 1, 1, 1});
    renderer.addRectangle(&overlay);
    Menu* submenu = menu.createSubmenu(0);
    assert(submenu);
    submenu->addItem("Choose", [&calls] { ++calls; });
    renderer.dispatchMouseMove(20.0, 20.0);
    assert(!submenu->items()[0].background.visible);
    renderer.removeRectangle(&overlay);
    renderer.dispatchMouseMove(20.0, 20.0);
    assert(submenu->items()[0].background.visible);
    renderer.dispatchMouseMove(150.0, 50.0);
    renderer.dispatchMouseButton(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, 150.0, 50.0);
    assert(calls == 1);
    renderer.dispatchMouseLeave();
    assert(submenu->items()[0].background.visible);
    renderer.dispatchKey(GLFW_KEY_LEFT, 0, GLFW_PRESS, 0);
    assert(!submenu->items()[0].background.visible);

    renderer.dispatchMouseButton(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, 125.0, 20.0);
    renderer.dispatchKey(GLFW_KEY_DOWN, 0, GLFW_PRESS, 0);
    renderer.dispatchKey(GLFW_KEY_ENTER, 0, GLFW_PRESS, 0);
    assert(calls == 2);

    TextBox textBox(400.0f, 10.0f, 100.0f, 30.0f);
    renderer.addTextBox(&textBox);
    renderer.dispatchMouseButton(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, 405.0, 15.0);
    renderer.dispatchKey(GLFW_KEY_ENTER, 0, GLFW_PRESS, 0);
    assert(calls == 2);

    renderer.dispatchChar('A');
    assert(textBox.focused() && textBox.label.text == "A");
    textBox.visible = false;
    renderer.dispatchChar('B');
    renderer.dispatchKey(GLFW_KEY_BACKSPACE, 0, GLFW_PRESS, 0);
    assert(!textBox.focused() && textBox.label.text == "A");
    textBox.refresh();
    textBox.visible = true;
    textBox.refresh();
    assert(!textBox.focused());

    renderer.dispatchMouseButton(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, 405.0, 15.0);
    assert(textBox.focused());
    textBox.enabled = false;
    textBox.refresh();
    renderer.dispatchChar('B');
    renderer.dispatchKey(GLFW_KEY_BACKSPACE, 0, GLFW_PRESS, 0);
    assert(!textBox.focused() && textBox.label.text == "A");
    textBox.enabled = true;
    assert(!textBox.focused());

    renderer.framebufferResized(800, 600, 800, 600);
    menu.removeSubmenu(0);
    assert(!renderer.hasActiveAnimations());
    menu.addItem("Temporary");
    assert(menu.removeItem(1));
    assert(!renderer.hasActiveAnimations());
    menu.clear();
    assert(!renderer.hasActiveAnimations());
    renderer.dispatchMouseMove(20.0, 20.0);
    renderer.removeMenu(&menu);
    renderer.removeTextBox(&textBox);

    TextLabel panelA{"First"};
    TextLabel panelB{"Second"};
    TabLayout tabs(10.0f, 100.0f, 100.0f, 40.0f);
    tabs.addTab("First");
    tabs.addTab("Second");
    tabs.addContent(0, panelA);
    tabs.addContent(1, panelB);
    assert(tabs.attach(renderer));
    renderer.dispatchMouseButton(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, 120.0, 139.0);
    assert(tabs.selectedIndex() == 1);
    assert(!panelA.visible && panelB.visible);
    renderer.dispatchMouseButton(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, 20.0, 120.0);
    assert(tabs.selectedIndex() == 0);
    assert(panelA.visible && !panelB.visible);
    tabs.detach();

    TabLayout vertical(10.0f, 200.0f, 100.0f, 40.0f,
                       TabOrientation::Vertical, TabIndicatorSide::Right);
    vertical.addTab("First");
    vertical.addTab("Second");
    vertical.addContent(0, panelA);
    vertical.addContent(1, panelB);
    assert(vertical.attach(renderer));
    renderer.dispatchMouseButton(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, 109.0, 250.0);
    assert(vertical.selectedIndex() == 1);
    assert(!panelA.visible && panelB.visible);
    vertical.detach();
}
