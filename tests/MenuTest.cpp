#include "lyra/components/Menu.hpp"

#include <cassert>
#include <iostream>

int main() {
    Menu menu(20.0f, 30.0f, 180.0f, 44.0f);
    int clicks = 0;

    assert(menu.itemCount() == 0);
    assert(menu.addItem("New") == 0);
    assert(menu.addItem("Open", [&clicks]() { ++clicks; }) == 1);
    assert(menu.itemCount() == 2);

    assert(menu.items()[0].text == "New");
    assert(menu.items()[0].label.text == "New");
    assert(menu.items()[1].background.contains(30.0, 75.0));
    menu.items()[1].background.onClick();
    assert(clicks == 1);

    assert(menu.setItemText(0, "Create"));
    assert(menu.items()[0].label.text == "Create");
    assert(menu.removeItem(0));
    assert(menu.itemCount() == 1);
    assert(menu.items()[0].background.y == 30.0f);
    assert(menu.setItemEnabled(0, false));
    assert(!menu.items()[0].background.enabled);
    assert(menu.setItemVisible(0, false));
    assert(!menu.items()[0].background.visible);
    menu.setLineSpacing(12.0f);
    assert(menu.getLineSpacing() == 12.0f);
    assert(menu.items()[0].spacingBelow.height == 12.0f);
    assert(menu.items()[0].spacingBelow.y == 74.0f);

    menu.clear();
    assert(menu.itemCount() == 0);

    menu.addItem("Animated");
    const auto* animatedItem = &menu.items()[0];
    const auto animationRevision = menu.revision();
    assert(menu.animateTo(100.0f, 150.0f, 1.0f));
    assert(menu.animationActive());
    assert(menu.advanceAnimation(0.25f));
    assert(&menu.items()[0] == animatedItem);
    assert(menu.revision() == animationRevision);
    assert(menu.items()[0].background.x > 20.0f);
    assert(menu.items()[0].label.x > 20.0f);
    assert(menu.advanceAnimation(1.0f));
    assert(!menu.animationActive());
    assert(menu.x == 100.0f);
    assert(menu.y == 150.0f);
    assert(menu.items()[0].background.x == 100.0f);
    assert(menu.items()[0].label.x == 110.0f);

    Menu navigation(0.0f, 0.0f, 160.0f, 40.0f);
    navigation.backgroundColor = {0.1f, 0.2f, 0.3f, 0.8f};
    navigation.addItem("Disabled");
    navigation.setItemEnabled(0, false);
    navigation.addItem("More");
    navigation.addItem("Action", [&clicks]() { ++clicks; });
    Menu* submenu = navigation.createSubmenu(1);
    assert(submenu);
    submenu->addItem("Child", [&clicks]() { clicks += 10; });
    assert(!submenu->items()[0].background.visible);

    assert(navigation.handlePointerMove(20.0, 60.0));
    const auto hoverColor = navigation.items()[1].background.color;
    assert(hoverColor[0] > navigation.backgroundColor[0]);
    assert(hoverColor[3] == navigation.backgroundColor[3]);
    assert(submenu->items()[0].background.visible);
    assert(navigation.handlePointerMove(180.0, 100.0));
    assert(submenu->items()[0].background.visible);
    navigation.clearHover();
    assert(!submenu->items()[0].background.visible);
    assert(navigation.items()[1].background.color == navigation.backgroundColor);

    const MenuColorPalette palette{
        .background = {0.10f, 0.20f, 0.30f, 0.90f},
        .hover = {0.30f, 0.30f, 0.40f, 0.90f},
        .selected = {0.40f, 0.40f, 0.50f, 0.95f},
        .disabled = {0.05f, 0.06f, 0.07f, 0.80f},
        .separator = {0.01f, 0.02f, 0.03f, 1.0f},
        .text = {0.90f, 0.95f, 1.0f, 1.0f},
        .disabledText = {0.35f, 0.40f, 0.45f, 1.0f},
    };
    navigation.setColorPalette(palette);
    assert(navigation.items()[0].background.color == palette.disabled);
    assert(navigation.items()[0].label.color == palette.disabledText);
    assert(navigation.items()[1].background.color == palette.background);
    assert(submenu->colorPalette().background == palette.background);
    navigation.handlePointerMove(20.0, 60.0);
    assert(navigation.items()[1].background.color == palette.hover);
    navigation.clearHover();

    navigation.setFocused(true);
    assert(navigation.handleKey(Menu::Key::Down));
    assert(navigation.handleKey(Menu::Key::Right));
    assert(submenu->items()[0].background.visible);
    assert(navigation.handleKey(Menu::Key::Activate));
    assert(clicks == 11);
    assert(navigation.handleKey(Menu::Key::Left));
    assert(!submenu->items()[0].background.visible);

    navigation.handlePointerMove(20.0, 60.0);
    assert(navigation.handlePointerPress(155.0, 60.0));
    assert(submenu->items()[0].background.visible);
    assert(navigation.handleKey(Menu::Key::Left));
    navigation.handlePointerMove(20.0, 60.0);
    assert(!submenu->items()[0].background.visible);
    navigation.handlePointerMove(20.0, 100.0);
    navigation.handlePointerMove(20.0, 60.0);
    assert(submenu->items()[0].background.visible);
    assert(navigation.handlePointerPress(155.0, 60.0));
    navigation.clearHover();
    assert(submenu->items()[0].background.visible);
    assert(navigation.handlePointerPress(170.0, 50.0));
    assert(!submenu->items()[0].background.visible);

    navigation.handlePointerMove(20.0, 60.0);
    assert(navigation.handlePointerPress(180.0, 100.0));
    assert(clicks == 21);
    navigation.clearHover();
    assert(submenu->items()[0].background.visible);
    assert(navigation.removeSubmenu(1));
    assert(!navigation.items()[1].submenu);

    Menu nested(0.0f, 0.0f, 100.0f, 30.0f);
    nested.addItem("First");
    Menu* child = nested.createSubmenu(0);
    child->addItem("Second");
    Menu* grandchild = child->createSubmenu(0);
    grandchild->addItem("Third");
    nested.setFocused(true);
    assert(nested.handleKey(Menu::Key::Down));
    assert(nested.handleKey(Menu::Key::Right));
    assert(nested.handleKey(Menu::Key::Right));
    assert(grandchild->items()[0].background.visible);
    assert(nested.handleKey(Menu::Key::Left));
    assert(!grandchild->items()[0].background.visible);
    assert(child->items()[0].background.visible);
    assert(nested.handleKey(Menu::Key::Left));
    assert(!child->items()[0].background.visible);

    std::cout << "Menu item layout and callbacks passed\n";
    return 0;
}
