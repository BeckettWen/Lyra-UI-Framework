#pragma once

#include "lyra/components/Rectangle.hpp"
#include "lyra/components/Text.hpp"
#include "lyra/core/Animation.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// A vertical menu whose items are individually clickable text rows.
// Menu owns the visual Rectangle/TextLabel parts and layout; callers own the
// Menu and keep it alive while it is registered with a Renderer.
struct MenuColorPalette {
    std::array<float, 4> background = {0.18f, 0.22f, 0.28f, 1.0f};
    std::array<float, 4> hover = {0.24f, 0.27f, 0.32f, 1.0f};
    std::array<float, 4> selected = {0.28f, 0.32f, 0.39f, 1.0f};
    std::array<float, 4> disabled = {0.14f, 0.16f, 0.20f, 1.0f};
    std::array<float, 4> separator = {0.12f, 0.15f, 0.19f, 1.0f};
    std::array<float, 4> text = {1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 4> disabledText = {0.55f, 0.58f, 0.62f, 1.0f};
};

class Menu {
public:
    struct Item {
        std::string text;
        std::function<void()> onClick;
        bool enabled = true;
        bool visible = true;

        Rectangle background;
        Rectangle spacingBelow;
        TextLabel label;
        TextLabel submenuIndicator;
        std::unique_ptr<Menu> submenu;
    };

    Menu(float x, float y, float width, float rowHeight);

    float x = 0.0f;
    float y = 0.0f;
    float width = 200.0f;
    float rowHeight = 40.0f;
    float lineSpacing = 0.0f;
    float textScale = 0.32f;
    float textPadding = 10.0f;
    std::array<float, 4> backgroundColor = {0.18f, 0.22f, 0.28f, 1.0f};
    std::array<float, 4> textColor = {1.0f, 1.0f, 1.0f, 1.0f};
    float hoverGrayMix = 0.15f;
    bool enabled = true;
    bool visible = true;

    std::size_t addItem(const std::string& text,
                        std::function<void()> onClick = {});
    bool removeItem(std::size_t index);
    bool setItemText(std::size_t index, const std::string& text);
    bool setItemCallback(std::size_t index,
                         std::function<void()> onClick);
    bool setItemEnabled(std::size_t index, bool enabled);
    bool setItemVisible(std::size_t index, bool visible);
    void setColorPalette(const MenuColorPalette& palette, bool propagateToSubmenus = true);
    const MenuColorPalette& colorPalette() const { return m_palette; }
    Menu* createSubmenu(std::size_t index);
    bool removeSubmenu(std::size_t index);
    void setLineSpacing(float spacing);
    float getLineSpacing() const { return lineSpacing; }
    void clear();
    void refresh();
    std::uint64_t revision() const { return m_revision; }

    enum class Key { Up, Down, Left, Right, Activate };
    bool handleKey(Key key);
    bool handlePointerPress(double x, double y);
    bool handlePointerMove(double x, double y);
    void clearHover();
    void setFocused(bool focused);
    void collectVisuals(std::vector<Rectangle*>& rectangles,
                        std::vector<TextLabel*>& labels);

    // Animates the menu origin and every visual component owned by the menu.
    // The API and repeat semantics match Rectangle position animation.
    bool animateTo(float targetX, float targetY, float durationSeconds,
                   uint32_t repeatCount = 1);
    bool animateBezierTo(float targetX, float targetY,
                         float control1X, float control1Y,
                         float control2X, float control2Y,
                         float durationSeconds, uint32_t repeatCount = 1);
    void setAnimationRepeatCount(uint32_t repeatCount);
    void cancelAnimation();
    bool advanceAnimation(float deltaSeconds);
    bool animationActive() const;
    bool advance(float deltaSeconds) { return advanceAnimation(deltaSeconds); }
    bool active() const { return animationActive(); }

    std::size_t itemCount() const { return m_items.size(); }
    const std::deque<Item>& items() const { return m_items; }
    std::deque<Item>& items() { return m_items; }

private:
    void updateVisualGeometry();
    void markChanged();
    bool displayed() const;
    bool containsPoint(double px, double py) const;
    bool pointerMove(double px, double py);
    Menu* activeMenu();
    bool selectNext(int direction);
    void showSubmenu(std::size_t index, bool pinned);
    void hideSubmenu();

    std::deque<Item> m_items;
    std::uint64_t m_revision = 1;
    std::optional<Animation> m_positionAnimation;
    MenuColorPalette m_palette;
    Menu* m_parent = nullptr;
    std::optional<std::size_t> m_openSubmenu;
    std::optional<std::size_t> m_hovered;
    std::optional<std::size_t> m_hoverSuppressed;
    std::optional<std::size_t> m_selected;
    bool m_submenuPinned = false;
    bool m_focused = false;
    Rectangle m_backButton;
    TextLabel m_backLabel;
};
