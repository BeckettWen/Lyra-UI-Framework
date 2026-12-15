#pragma once

#include "lyra/components/Rectangle.hpp"
#include "lyra/components/Text.hpp"
#include "lyra/core/RendererSignal.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The inherited rectangle is the clickable area. The underline rectangle is a
// decorative indicator (also used on the side of vertical tabs), and is
// disabled for hit testing; labels use the normal text batch.
class Tab : public Rectangle {
public:
    Tab(float x, float y, float width, float height, const std::string& text);
    TextLabel label;
    Rectangle underline;
};

enum class TabOrientation { Horizontal, Vertical };
enum class TabIndicatorSide { Left, Right };

// Owns tabs, but not their panel components or renderer. The renderer and panel
// components must outlive the layout, or detach before destroying the renderer.
// Panel components must not be registered separately while attached.
class TabLayout {
public:
    TabLayout(float x, float y, float tabWidth, float tabHeight,
              TabOrientation orientation = TabOrientation::Horizontal,
              TabIndicatorSide side = TabIndicatorSide::Left);
    ~TabLayout();
    TabLayout(const TabLayout&) = delete;
    TabLayout& operator=(const TabLayout&) = delete;
    TabLayout(TabLayout&&) = delete;
    TabLayout& operator=(TabLayout&&) = delete;

    std::size_t addTab(const std::string& text);
    bool select(std::size_t index);
    bool setTabEnabled(std::size_t index, bool enabled);
    bool addContent(std::size_t index, Rectangle& rectangle);
    bool addContent(std::size_t index, TextLabel& label);
    std::optional<std::size_t> selectedIndex() const { return m_selected; }
    std::size_t tabCount() const { return m_tabs.size(); }
    const Tab* tab(std::size_t index) const;

    // Thickness is a fraction of height for horizontal tabs, or width for
    // vertical tabs; inset is a fraction of the indicator's length per end.
    // Thickness is clamped to [0, 1], inset to [0, 0.5].
    void setUnderlineFractions(float thickness, float inset);
    // Selects the indicator side for vertical layouts; horizontal layouts
    // always use the bottom edge.
    void setIndicatorSide(TabIndicatorSide side);
    void setOnSelectionChanged(std::function<void(std::size_t)> callback);

    // Use the same API for Metal and Vulkan. Register a layout only once;
    // subsequent additions are registered automatically.
    template<typename RendererType>
    bool attach(RendererType& renderer) {
        if (m_attached) return false;
        m_addRectangle = [&renderer](Rectangle* r) { renderer.addRectangle(r); };
        m_removeRectangle = [&renderer](Rectangle* r) { renderer.removeRectangle(r); };
        m_addText = [&renderer](TextLabel* t) { renderer.addText(t); };
        m_removeText = [&renderer](TextLabel* t) { renderer.removeText(t); };
        m_signal = [&renderer] { renderer.signal(RendererSignal::ContentChanged); };
        m_attached = true;
        refresh();
        for (const auto& entry : m_tabs) {
            for (const auto& content : entry->rectangles) m_addRectangle(content.object);
            for (const auto& content : entry->labels) m_addText(content.object);
        }
        for (const auto& entry : m_tabs) registerTab(*entry);
        return true;
    }
    void detach();

private:
    struct RectangleContent { Rectangle* object; bool visible; bool enabled; };
    struct TextContent { TextLabel* object; bool visible; };
    struct Entry {
        std::unique_ptr<Tab> tab;
        std::vector<RectangleContent> rectangles;
        std::vector<TextContent> labels;
    };
    void registerTab(Entry& entry);
    void refresh();
    void notify();
    bool contains(const Rectangle* rectangle) const;
    bool contains(const TextLabel* label) const;

    float m_x, m_y, m_tabWidth, m_tabHeight;
    TabOrientation m_orientation;
    TabIndicatorSide m_indicatorSide;
    float m_underlineThickness = 0.05f, m_underlineInset = 0.05f;
    std::vector<std::unique_ptr<Entry>> m_tabs;
    std::optional<std::size_t> m_selected;
    std::function<void(std::size_t)> m_onSelectionChanged;
    bool m_attached = false;
    bool m_controlsContent = false;
    std::function<void(Rectangle*)> m_addRectangle, m_removeRectangle;
    std::function<void(TextLabel*)> m_addText, m_removeText;
    std::function<void()> m_signal;
};
