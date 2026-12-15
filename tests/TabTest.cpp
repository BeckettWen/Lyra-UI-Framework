#include "lyra/components/Tab.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <vector>

struct TestRenderer {
    std::vector<Rectangle*> rectangles;
    std::vector<TextLabel*> labels;
    int signals = 0;
    int addRectangle(Rectangle* r) { rectangles.push_back(r); return 0; }
    void removeRectangle(Rectangle* r) { std::erase(rectangles, r); }
    int addText(TextLabel* t) { labels.push_back(t); return 0; }
    void removeText(TextLabel* t) { std::erase(labels, t); }
    void signal(RendererSignal) { ++signals; }
    void click(double x, double y) {
        for (auto it = rectangles.rbegin(); it != rectangles.rend(); ++it) {
            Rectangle* r = *it;
            if (r->visible && r->enabled && r->contains(x, y)) {
                auto callback = r->onClick;
                if (callback) callback();
                return;
            }
        }
    }
};

int main() {
    TestRenderer renderer;
    Rectangle first(0, 60, 100, 20, {1, 1, 1, 1});
    Rectangle second(0, 60, 100, 20, {1, 1, 1, 1});
    TextLabel firstLabel{"First"};
    TextLabel hiddenLabel{"Hidden"};
    hiddenLabel.visible = false;
    TabLayout layout(0, 0, 100, 40);
    assert(layout.addTab("One") == 0);
    assert(layout.addTab("Two") == 1);
    assert(layout.addContent(0, first));
    assert(layout.addContent(1, second));
    assert(layout.addContent(0, firstLabel));
    assert(layout.addContent(1, hiddenLabel));
    assert(!layout.addContent(1, first));
    assert(first.visible && first.enabled && !second.visible && !second.enabled);
    assert(layout.tab(0)->underline.visible && !layout.tab(1)->underline.visible);
    assert(std::abs(layout.tab(0)->underline.height - 2.0f) < 0.001f);
    assert(std::abs(layout.tab(0)->underline.x - 5.0f) < 0.001f);
    assert(layout.attach(renderer));
    assert(!layout.attach(renderer));
    int changes = 0;
    layout.setOnSelectionChanged([&](std::size_t) { ++changes; });
    // The decorative underline must not intercept clicks.
    renderer.click(110, 39);
    assert(layout.selectedIndex() == 1);
    assert(!first.visible && !first.enabled && second.visible && second.enabled);
    assert(!firstLabel.visible && !hiddenLabel.visible);
    assert(changes == 1);
    renderer.click(110, 20);
    assert(changes == 1);
    assert(layout.setTabEnabled(1, false));
    assert(layout.selectedIndex() == 0);
    assert(!layout.select(1));
    assert(layout.setTabEnabled(0, false));
    assert(!layout.selectedIndex() && !first.visible && !second.visible);
    assert(layout.setTabEnabled(1, true));
    assert(layout.selectedIndex() == 1);
    layout.setUnderlineFractions(2.0f, 1.0f);
    assert(layout.tab(1)->underline.height == 40.0f);
    assert(layout.tab(1)->underline.width == 0.0f);
    assert(layout.addTab("Three") == 2);
    renderer.click(250, 20);
    assert(layout.selectedIndex() == 2);
    assert(renderer.signals > 0);
    layout.detach();
    assert(renderer.rectangles.empty() && renderer.labels.empty());
    assert(first.visible && first.enabled && second.visible && second.enabled);
    assert(firstLabel.visible && !hiddenLabel.visible);
    assert(layout.attach(renderer));
    assert(!first.visible && !second.visible);
    layout.detach();

    TextLabel verticalFirst{"First panel"};
    TextLabel verticalSecond{"Second panel"};
    TabLayout vertical(20, 100, 120, 40, TabOrientation::Vertical);
    vertical.addTab("First");
    vertical.addTab("Second");
    assert(vertical.addContent(0, verticalFirst));
    assert(vertical.addContent(1, verticalSecond));
    assert(vertical.tab(1)->x == 20 && vertical.tab(1)->y == 140);
    assert(vertical.tab(0)->underline.x == 20);
    assert(std::abs(vertical.tab(0)->underline.y - 102.0f) < 0.001f);
    assert(std::abs(vertical.tab(0)->underline.width - 6.0f) < 0.001f);
    assert(std::abs(vertical.tab(0)->underline.height - 36.0f) < 0.001f);
    assert(vertical.attach(renderer));
    renderer.click(21, 150);
    assert(vertical.selectedIndex() == 1);
    assert(!verticalFirst.visible && verticalSecond.visible);
    assert(!vertical.tab(0)->underline.visible && vertical.tab(1)->underline.visible);
    const int before = renderer.signals;
    vertical.setIndicatorSide(TabIndicatorSide::Right);
    assert(renderer.signals > before);
    assert(std::abs(vertical.tab(1)->underline.x - 134.0f) < 0.001f);
    renderer.click(139, 110);
    assert(vertical.selectedIndex() == 0);
    vertical.setUnderlineFractions(0.1f, 0.25f);
    assert(std::abs(vertical.tab(0)->underline.width - 12.0f) < 0.001f);
    assert(std::abs(vertical.tab(0)->underline.y - 110.0f) < 0.001f);
    assert(std::abs(vertical.tab(0)->underline.height - 20.0f) < 0.001f);
    vertical.setIndicatorSide(TabIndicatorSide::Left);
    assert(vertical.tab(0)->label.x >= vertical.tab(0)->underline.x +
                                         vertical.tab(0)->underline.width);
    vertical.detach();

    TabLayout right(0, 0, 80, 30, TabOrientation::Vertical,
                    TabIndicatorSide::Right);
    right.addTab("Right");
    assert(std::abs(right.tab(0)->underline.x - 76.0f) < 0.001f);
}
