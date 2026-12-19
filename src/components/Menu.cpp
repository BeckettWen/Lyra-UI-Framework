#include "lyra/components/Menu.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
bool covers(const Rectangle& rectangle, double x, double y) {
    return rectangle.visible && x >= rectangle.x && x <= rectangle.x + rectangle.width &&
           y >= rectangle.y && y <= rectangle.y + rectangle.height;
}
}

Menu::Menu(float menuX, float menuY, float menuWidth, float menuRowHeight)
    : x(menuX), y(menuY), width(menuWidth), rowHeight(menuRowHeight) {
    refresh();
}

std::size_t Menu::addItem(const std::string& text,
                          std::function<void()> onClick) {
    Item item;
    item.text = text;
    item.onClick = std::move(onClick);
    m_items.push_back(std::move(item));
    refresh();
    return m_items.size() - 1;
}

bool Menu::removeItem(std::size_t index) {
    if (index >= m_items.size()) return false;
    hideSubmenu();
    m_hovered.reset();
    m_hoverSuppressed.reset();
    m_selected.reset();
    m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(index));
    refresh();
    return true;
}

bool Menu::setItemText(std::size_t index, const std::string& text) {
    if (index >= m_items.size()) return false;
    m_items[index].text = text;
    refresh();
    return true;
}

bool Menu::setItemCallback(std::size_t index,
                           std::function<void()> onClick) {
    if (index >= m_items.size()) return false;
    m_items[index].onClick = std::move(onClick);
    refresh();
    return true;
}

bool Menu::setItemEnabled(std::size_t index, bool enabled) {
    if (index >= m_items.size()) return false;
    m_items[index].enabled = enabled;
    if (!enabled) {
        if (m_openSubmenu == index) hideSubmenu();
        if (m_selected == index) m_selected.reset();
        if (m_hovered == index) m_hovered.reset();
    }
    refresh();
    return true;
}

bool Menu::setItemVisible(std::size_t index, bool visible) {
    if (index >= m_items.size()) return false;
    m_items[index].visible = visible;
    if (!visible) {
        if (m_openSubmenu == index) hideSubmenu();
        if (m_selected == index) m_selected.reset();
        if (m_hovered == index) m_hovered.reset();
    }
    refresh();
    return true;
}

Menu* Menu::createSubmenu(std::size_t index) {
    if (index >= m_items.size()) return nullptr;
    Item& item = m_items[index];
    if (!item.submenu) {
        item.submenu = std::make_unique<Menu>(x + width, y, width, rowHeight);
        item.submenu->m_parent = this;
        item.submenu->setColorPalette(m_palette);
        markChanged();
        updateVisualGeometry();
    }
    return item.submenu.get();
}

void Menu::setColorPalette(const MenuColorPalette& palette,
                           bool propagateToSubmenus) {
    m_palette = palette;
    backgroundColor = palette.background;
    textColor = palette.text;
    if (propagateToSubmenus) {
        for (Item& item : m_items)
            if (item.submenu)
                item.submenu->setColorPalette(palette, true);
    }
    updateVisualGeometry();
    markChanged();
}

bool Menu::removeSubmenu(std::size_t index) {
    if (index >= m_items.size() || !m_items[index].submenu) return false;
    if (m_openSubmenu == index) hideSubmenu();
    m_items[index].submenu.reset();
    markChanged();
    updateVisualGeometry();
    return true;
}

void Menu::setLineSpacing(float spacing) {
    lineSpacing = std::isfinite(spacing)
        ? std::max(0.0f, spacing)
        : 0.0f;
    refresh();
}

void Menu::clear() {
    hideSubmenu();
    m_hovered.reset();
    m_hoverSuppressed.reset();
    m_selected.reset();
    m_items.clear();
    refresh();
}

void Menu::refresh() {
    markChanged();
    for (std::size_t index = 0; index < m_items.size(); ++index) {
        Item& item = m_items[index];
        const float itemY =
            y + static_cast<float>(index + (m_parent ? 1 : 0)) *
                (rowHeight + lineSpacing);

        item.background = Rectangle(
            x, itemY, width, rowHeight, backgroundColor);
        item.background.enabled = enabled && item.enabled && item.visible;
        item.background.visible = visible && item.visible;
        item.background.textureLayer = -1;
        item.background.onClick = [this, index]() {
            if (index >= m_items.size()) return;
            Item& current = m_items[index];
            if (enabled && visible && current.enabled && current.visible &&
                current.onClick) {
                current.onClick();
            }
        };

        item.spacingBelow = Rectangle(
            x,
            itemY + rowHeight,
            width,
            lineSpacing,
            backgroundColor);
        item.spacingBelow.enabled = false;
        item.spacingBelow.visible =
            visible && item.visible && lineSpacing > 0.0f;
        item.spacingBelow.textureLayer = -1;

        item.label = TextLabel{
            item.text,
            x + textPadding,
            itemY + rowHeight * 0.67f,
            textScale,
            textColor,
            visible && item.visible
        };
        item.submenuIndicator = TextLabel{
            ">", x + width - textPadding - 12.0f,
            itemY + rowHeight * 0.67f, textScale, textColor, false
        };
    }
    updateVisualGeometry();
}

void Menu::updateVisualGeometry() {
    if (backgroundColor != m_palette.background) {
        m_palette.background = backgroundColor;
        const float mix = std::isfinite(hoverGrayMix)
            ? std::clamp(hoverGrayMix, 0.0f, 1.0f) : 0.0f;
        m_palette.hover = backgroundColor;
        for (std::size_t channel = 0; channel < 3; ++channel)
            m_palette.hover[channel] +=
                (0.5f - m_palette.hover[channel]) * mix;
        m_palette.selected = m_palette.hover;
    }
    if (textColor != m_palette.text)
        m_palette.text = textColor;

    const bool shown = displayed();
    if (m_parent) {
        m_backButton = Rectangle(x, y, width, rowHeight, m_palette.background);
        m_backButton.visible = shown;
        m_backButton.enabled = shown && enabled;
        m_backLabel = TextLabel{"< Back", x + textPadding,
            y + rowHeight * 0.67f, textScale, m_palette.text, shown};
    }
    for (std::size_t index = 0; index < m_items.size(); ++index) {
        Item& item = m_items[index];
        const float itemY =
            y + static_cast<float>(index + (m_parent ? 1 : 0)) *
                (rowHeight + lineSpacing);

        item.background.x = x;
        item.background.y = itemY;
        item.background.width = width;
        item.background.height = rowHeight;
        item.background.color = !item.enabled
            ? m_palette.disabled
            : (m_focused && m_selected == index ? m_palette.selected :
               m_hovered == index ? m_palette.hover : m_palette.background);
        item.background.enabled = enabled && item.enabled && item.visible;
        item.background.visible = shown && item.visible;
        item.background.textureLayer = -1;
        item.spacingBelow.x = x;
        item.spacingBelow.y = itemY + rowHeight;
        item.spacingBelow.width = width;
        item.spacingBelow.height = lineSpacing;
        item.spacingBelow.color = m_palette.separator;
        item.spacingBelow.enabled = false;
        item.spacingBelow.visible =
            shown && item.visible && lineSpacing > 0.0f;
        item.spacingBelow.textureLayer = -1;
        if (item.label.text != item.text)
            item.label.text = item.text;
        item.label.x = x + textPadding;
        item.label.baselineY = itemY + rowHeight * 0.67f;
        item.label.scale = textScale;
        item.label.color = item.enabled ? m_palette.text : m_palette.disabledText;
        item.label.visible = shown && item.visible;
        item.submenuIndicator.x = x + width - textPadding - 12.0f;
        item.submenuIndicator.baselineY = itemY + rowHeight * 0.67f;
        item.submenuIndicator.scale = textScale;
        item.submenuIndicator.color =
            item.enabled ? m_palette.text : m_palette.disabledText;
        item.submenuIndicator.visible = shown && item.visible && item.submenu != nullptr;
        if (item.submenu) {
            item.submenu->x = x + width;
            item.submenu->y = itemY;
            item.submenu->updateVisualGeometry();
        }
    }
}

void Menu::markChanged() {
    ++m_revision;
    if (m_parent) m_parent->markChanged();
}

bool Menu::displayed() const {
    if (!visible) return false;
    if (!m_parent) return true;
    return m_parent->displayed() && m_parent->m_openSubmenu &&
        *m_parent->m_openSubmenu < m_parent->m_items.size() &&
        m_parent->m_items[*m_parent->m_openSubmenu].submenu.get() == this;
}

void Menu::collectVisuals(std::vector<Rectangle*>& rectangles,
                          std::vector<TextLabel*>& labels) {
    if (m_parent) {
        rectangles.push_back(&m_backButton);
        labels.push_back(&m_backLabel);
    }
    for (Item& item : m_items) {
        rectangles.push_back(&item.background);
        if (lineSpacing > 0.0f) rectangles.push_back(&item.spacingBelow);
        labels.push_back(&item.label);
        if (item.submenu) labels.push_back(&item.submenuIndicator);
    }
    for (Item& item : m_items)
        if (item.submenu) item.submenu->collectVisuals(rectangles, labels);
}

bool Menu::containsPoint(double px, double py) const {
    if (!displayed() || !enabled) return false;
    if (m_parent && covers(m_backButton, px, py)) return true;
    for (const Item& item : m_items)
        if (covers(item.background, px, py)) return true;
    if (m_openSubmenu && *m_openSubmenu < m_items.size()) {
        const auto& child = m_items[*m_openSubmenu].submenu;
        if (child && child->containsPoint(px, py)) return true;
    }
    return false;
}

void Menu::showSubmenu(std::size_t index, bool pinned) {
    if (index >= m_items.size() || !m_items[index].submenu ||
        !m_items[index].enabled || !m_items[index].visible) return;
    if (m_openSubmenu != index) hideSubmenu();
    m_hoverSuppressed.reset();
    m_openSubmenu = index;
    m_submenuPinned = pinned;
    updateVisualGeometry();
}

void Menu::hideSubmenu() {
    if (m_openSubmenu && *m_openSubmenu < m_items.size()) {
        if (auto& child = m_items[*m_openSubmenu].submenu) {
            child->hideSubmenu();
            child->m_hovered.reset();
            child->m_selected.reset();
            child->m_focused = false;
        }
    }
    m_openSubmenu.reset();
    m_submenuPinned = false;
    updateVisualGeometry();
}

bool Menu::pointerMove(double px, double py) {
    if (!displayed() || !enabled) return false;
    if (m_openSubmenu && *m_openSubmenu < m_items.size()) {
        auto& child = m_items[*m_openSubmenu].submenu;
        if (child && child->containsPoint(px, py)) {
            child->pointerMove(px, py);
            return true;
        }
    }
    const auto previousHovered = m_hovered;
    const auto previousSuppressed = m_hoverSuppressed;
    const auto previousOpenSubmenu = m_openSubmenu;
    for (std::size_t index = 0; index < m_items.size(); ++index) {
        Item& item = m_items[index];
        if (!covers(item.background, px, py)) continue;
        if (m_hoverSuppressed && *m_hoverSuppressed != index)
            m_hoverSuppressed.reset();
        if (!item.background.enabled) {
            m_hovered.reset();
            if (!m_submenuPinned && m_openSubmenu) hideSubmenu();
            if (m_hovered != previousHovered ||
                m_hoverSuppressed != previousSuppressed ||
                m_openSubmenu != previousOpenSubmenu) {
                updateVisualGeometry();
            }
            return true;
        }
        m_hovered = index;
        if (item.submenu && m_hoverSuppressed != index &&
            (!m_submenuPinned || m_openSubmenu == index)) {
            if (m_openSubmenu != index) showSubmenu(index, false);
        } else if (!m_submenuPinned && m_openSubmenu) {
            hideSubmenu();
        }
        if (m_hovered != previousHovered ||
            m_hoverSuppressed != previousSuppressed ||
            m_openSubmenu != previousOpenSubmenu) {
            updateVisualGeometry();
        }
        return true;
    }
    m_hovered.reset();
    m_hoverSuppressed.reset();
    if (!m_submenuPinned && m_openSubmenu) hideSubmenu();
    if (m_hovered != previousHovered ||
        m_hoverSuppressed != previousSuppressed ||
        m_openSubmenu != previousOpenSubmenu) {
        updateVisualGeometry();
    }
    return m_parent && m_backButton.contains(px, py);
}

bool Menu::handlePointerMove(double px, double py) {
    return pointerMove(px, py);
}

void Menu::clearHover() {
    if (!m_hovered && !m_hoverSuppressed && !m_openSubmenu) return;
    m_hovered.reset();
    m_hoverSuppressed.reset();
    if (m_openSubmenu && *m_openSubmenu < m_items.size()) {
        if (auto& child = m_items[*m_openSubmenu].submenu) child->clearHover();
    }
    if (!m_submenuPinned && m_openSubmenu) hideSubmenu();
    updateVisualGeometry();
}

void Menu::setFocused(bool focused) {
    m_focused = focused;
    if (!focused) m_selected.reset();
    if (m_openSubmenu && *m_openSubmenu < m_items.size()) {
        if (auto& child = m_items[*m_openSubmenu].submenu)
            child->setFocused(focused && m_submenuPinned);
    }
    updateVisualGeometry();
}

Menu* Menu::activeMenu() {
    if (m_openSubmenu && m_submenuPinned && *m_openSubmenu < m_items.size()) {
        if (auto& child = m_items[*m_openSubmenu].submenu)
            return child->activeMenu();
    }
    return this;
}

bool Menu::selectNext(int direction) {
    if (m_items.empty()) return false;
    const std::size_t count = m_items.size();
    std::size_t index = m_selected.value_or(direction > 0 ? count - 1 : 0);
    for (std::size_t step = 0; step < count; ++step) {
        index = direction > 0 ? (index + 1) % count : (index + count - 1) % count;
        if (m_items[index].enabled && m_items[index].visible) {
            m_selected = index;
            updateVisualGeometry();
            return true;
        }
    }
    return false;
}

bool Menu::handleKey(Key key) {
    Menu* menu = activeMenu();
    if (!m_focused || !menu->displayed() || !menu->enabled) return false;
    switch (key) {
    case Key::Up: return menu->selectNext(-1);
    case Key::Down: return menu->selectNext(1);
    case Key::Left:
        if (!menu->m_parent) return false;
        menu->m_parent->m_hoverSuppressed = menu->m_parent->m_openSubmenu;
        menu->m_parent->hideSubmenu();
        return true;
    case Key::Right:
        if (!menu->m_selected || !menu->m_items[*menu->m_selected].submenu) return false;
        menu->showSubmenu(*menu->m_selected, true);
        menu->m_items[*menu->m_selected].submenu->m_focused = true;
        menu->m_items[*menu->m_selected].submenu->selectNext(1);
        return true;
    case Key::Activate:
        if (!menu->m_selected) return false;
        if (menu->m_items[*menu->m_selected].submenu)
            return handleKey(Key::Right);
        if (auto callback = menu->m_items[*menu->m_selected].onClick) callback();
        return true;
    }
    return false;
}

bool Menu::handlePointerPress(double px, double py) {
    if (!displayed() || !enabled) return false;
    if (m_openSubmenu && *m_openSubmenu < m_items.size()) {
        auto& child = m_items[*m_openSubmenu].submenu;
        if (child && child->containsPoint(px, py)) {
            m_submenuPinned = true;
            child->m_focused = true;
            return child->handlePointerPress(px, py);
        }
    }
    if (m_parent && m_backButton.contains(px, py)) {
        m_parent->hideSubmenu();
        return true;
    }
    for (std::size_t index = 0; index < m_items.size(); ++index) {
        Item& item = m_items[index];
        if (!item.background.contains(px, py)) continue;
        m_selected = index;
        m_focused = true;
        if (item.submenu && px >= x + width - std::max(rowHeight, 24.0f)) {
            showSubmenu(index, true);
            item.submenu->m_focused = true;
        } else {
            if (m_openSubmenu && *m_openSubmenu < m_items.size()) {
                if (auto& child = m_items[*m_openSubmenu].submenu)
                    child->setFocused(false);
                m_submenuPinned = false;
                if (m_openSubmenu != index) hideSubmenu();
            }
            updateVisualGeometry();
            if (auto callback = item.onClick) callback();
        }
        return true;
    }
    return false;
}

bool Menu::animateTo(float targetX, float targetY, float durationSeconds,
                     uint32_t repeatCount) {
    Animation animation = Animation::linear(
        {x, y}, {targetX, targetY}, durationSeconds, repeatCount);
    if (!animation.active()) return false;
    m_positionAnimation = std::move(animation);
    return true;
}

bool Menu::animateBezierTo(float targetX, float targetY,
                           float control1X, float control1Y,
                           float control2X, float control2Y,
                           float durationSeconds, uint32_t repeatCount) {
    Animation animation = Animation::bezier(
        {x, y}, {control1X, control1Y}, {control2X, control2Y},
        {targetX, targetY}, durationSeconds, repeatCount);
    if (!animation.active()) return false;
    m_positionAnimation = std::move(animation);
    return true;
}

void Menu::setAnimationRepeatCount(uint32_t repeatCount) {
    if (m_positionAnimation)
        m_positionAnimation->setRepeatCount(repeatCount);
}

void Menu::cancelAnimation() {
    m_positionAnimation.reset();
}

bool Menu::advanceAnimation(float deltaSeconds) {
    if (!m_positionAnimation) return false;

    const float oldX = x;
    const float oldY = y;
    AnimationPoint position{};
    const bool stillActive =
        m_positionAnimation->advance(deltaSeconds, position);
    x = position.x;
    y = position.y;
    updateVisualGeometry();

    if (!stillActive)
        m_positionAnimation.reset();
    return oldX != x || oldY != y;
}

bool Menu::animationActive() const {
    if (m_positionAnimation && m_positionAnimation->active()) return true;
    for (const Item& item : m_items)
        if (item.submenu && item.submenu->animationActive()) return true;
    return false;
}
