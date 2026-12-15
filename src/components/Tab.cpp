#include "lyra/components/Tab.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

Tab::Tab(float x, float y, float width, float height, const std::string& text)
    : Rectangle(x, y, width, height, {0.08f, 0.18f, 0.28f, 1.0f}),
      label{text, x + 10.0f, y + height * 0.67f, 0.32f,
            {0.94f, 0.97f, 1.0f, 1.0f}},
      underline(x, y, width, 0.0f, {0.48f, 0.74f, 0.94f, 1.0f}) {
    underline.enabled = false;
}

TabLayout::TabLayout(float x, float y, float tabWidth, float tabHeight,
                     TabOrientation orientation, TabIndicatorSide side)
    : m_x(x), m_y(y), m_tabWidth(tabWidth), m_tabHeight(tabHeight),
      m_orientation(orientation), m_indicatorSide(side) {}

TabLayout::~TabLayout() {
    detach();
}

std::size_t TabLayout::addTab(const std::string& text) {
    const auto index = m_tabs.size();
    auto entry = std::make_unique<Entry>();
    entry->tab = std::make_unique<Tab>(
        m_x + (m_orientation == TabOrientation::Horizontal
                   ? static_cast<float>(index) * m_tabWidth : 0.0f),
        m_y + (m_orientation == TabOrientation::Vertical
                   ? static_cast<float>(index) * m_tabHeight : 0.0f),
        m_tabWidth, m_tabHeight, text);
    entry->tab->onClick = [this, index] { select(index); };
    m_tabs.push_back(std::move(entry));
    if (!m_selected) m_selected = index;
    refresh();
    if (m_attached) registerTab(*m_tabs.back());
    notify();
    return index;
}

bool TabLayout::select(std::size_t index) {
    if (index >= m_tabs.size() || !m_tabs[index]->tab->enabled) return false;
    if (m_selected == index) return true;
    m_selected = index;
    refresh();
    notify();
    // Copy before calling: user callbacks may change the layout or callback.
    auto callback = m_onSelectionChanged;
    if (callback) callback(index);
    return true;
}

bool TabLayout::setTabEnabled(std::size_t index, bool enabled) {
    if (index >= m_tabs.size()) return false;
    m_tabs[index]->tab->enabled = enabled;
    if (!enabled && m_selected == index) {
        m_selected.reset();
        for (std::size_t i = 0; i < m_tabs.size(); ++i) {
            if (m_tabs[i]->tab->enabled) {
                m_selected = i;
                break;
            }
        }
        refresh();
        notify();
        auto callback = m_onSelectionChanged;
        if (callback && m_selected) callback(*m_selected);
        return true;
    }
    if (enabled && !m_selected) {
        m_selected = index;
        refresh();
        notify();
        auto callback = m_onSelectionChanged;
        if (callback) callback(index);
        return true;
    }
    refresh();
    notify();
    return true;
}

bool TabLayout::contains(const Rectangle* rectangle) const {
    for (const auto& entry : m_tabs)
        for (const auto& item : entry->rectangles)
            if (item.object == rectangle) return true;
    return false;
}

bool TabLayout::contains(const TextLabel* label) const {
    for (const auto& entry : m_tabs)
        for (const auto& item : entry->labels)
            if (item.object == label) return true;
    return false;
}

bool TabLayout::addContent(std::size_t index, Rectangle& rectangle) {
    if (index >= m_tabs.size() || contains(&rectangle)) return false;
    m_tabs[index]->rectangles.push_back({&rectangle, rectangle.visible, rectangle.enabled});
    refresh();
    if (m_attached) m_addRectangle(&rectangle);
    notify();
    return true;
}

bool TabLayout::addContent(std::size_t index, TextLabel& label) {
    if (index >= m_tabs.size() || contains(&label)) return false;
    m_tabs[index]->labels.push_back({&label, label.visible});
    refresh();
    if (m_attached) m_addText(&label);
    notify();
    return true;
}

const Tab* TabLayout::tab(std::size_t index) const {
    return index < m_tabs.size() ? m_tabs[index]->tab.get() : nullptr;
}

void TabLayout::setUnderlineFractions(float thickness, float inset) {
    m_underlineThickness = std::isfinite(thickness)
        ? std::clamp(thickness, 0.0f, 1.0f) : 0.05f;
    m_underlineInset = std::isfinite(inset)
        ? std::clamp(inset, 0.0f, 0.5f) : 0.05f;
    refresh();
    notify();
}

void TabLayout::setIndicatorSide(TabIndicatorSide side) {
    m_indicatorSide = side;
    refresh();
    notify();
}

void TabLayout::setOnSelectionChanged(std::function<void(std::size_t)> callback) {
    m_onSelectionChanged = std::move(callback);
}

void TabLayout::registerTab(Entry& entry) {
    m_addRectangle(entry.tab.get());
    m_addRectangle(&entry.tab->underline);
    m_addText(&entry.tab->label);
}

void TabLayout::refresh() {
    m_controlsContent = true;
    for (std::size_t i = 0; i < m_tabs.size(); ++i) {
        Entry& entry = *m_tabs[i];
        Tab& tab = *entry.tab;
        const bool active = m_selected == i;
        const bool vertical = m_orientation == TabOrientation::Vertical;
        const float length = std::max(0.0f, vertical ? tab.height : tab.width);
        const float depth = std::max(0.0f, vertical ? tab.width : tab.height);
        const float inset = length * m_underlineInset;
        const float thickness = depth * m_underlineThickness;
        if (vertical) {
            tab.underline.x = m_indicatorSide == TabIndicatorSide::Left
                ? tab.x : tab.x + tab.width - thickness;
            tab.underline.y = tab.y + inset;
            tab.underline.width = thickness;
            tab.underline.height = std::max(0.0f, length - 2.0f * inset);
            tab.label.x = tab.x + (m_indicatorSide == TabIndicatorSide::Left
                ? std::max(10.0f, thickness + 5.0f) : 10.0f);
        } else {
            tab.underline.x = tab.x + inset;
            tab.underline.y = tab.y + tab.height - thickness;
            tab.underline.width = std::max(0.0f, length - 2.0f * inset);
            tab.underline.height = thickness;
        }
        tab.underline.visible = tab.visible && active && thickness > 0.0f;
        tab.label.visible = tab.visible;
        tab.label.color = !tab.enabled
            ? std::array<float, 4>{0.48f, 0.56f, 0.64f, 1.0f}
            : active ? std::array<float, 4>{0.94f, 0.97f, 1.0f, 1.0f}
                     : std::array<float, 4>{0.65f, 0.72f, 0.78f, 1.0f};
        for (const auto& item : entry.rectangles) {
            item.object->visible = active && item.visible;
            item.object->enabled = active && item.enabled;
        }
        for (const auto& item : entry.labels)
            item.object->visible = active && item.visible;
    }
}

void TabLayout::notify() {
    if (m_signal) m_signal();
}

void TabLayout::detach() {
    if (!m_attached && !m_controlsContent) return;
    for (const auto& entry : m_tabs) {
        if (m_attached) {
            m_removeRectangle(entry->tab.get());
            m_removeRectangle(&entry->tab->underline);
            m_removeText(&entry->tab->label);
        }
        for (const auto& item : entry->rectangles) {
            if (m_attached) m_removeRectangle(item.object);
            item.object->visible = item.visible;
            item.object->enabled = item.enabled;
        }
        for (const auto& item : entry->labels) {
            if (m_attached) m_removeText(item.object);
            item.object->visible = item.visible;
        }
    }
    m_attached = false;
    m_controlsContent = false;
    m_addRectangle = {};
    m_removeRectangle = {};
    m_addText = {};
    m_removeText = {};
    m_signal = {};
}
