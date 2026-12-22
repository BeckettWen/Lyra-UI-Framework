#include "lyra/core/View.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <type_traits>

static_assert(!std::is_copy_constructible_v<View>);
static_assert(!std::is_copy_assignable_v<View>);

namespace {
bool near(float a, float b) {
    return std::fabs(a - b) < 0.001f;
}
}

int main() {
    ViewSpace space;
    auto horizontalResult = space.createHorizontalView(10.0f, 20.0f, 120.0f, 60.0f);
    assert(horizontalResult);
    View* horizontal = *horizontalResult;

    auto overlap = space.createVerticalView(100.0f, 30.0f, 50.0f, 50.0f);
    assert(!overlap && overlap.error() == ViewError::Overlap);
    auto touching = space.createVerticalView(130.0f, 20.0f, 50.0f, 50.0f);
    assert(touching);

    Rectangle first(0.0f, 0.0f, 30.0f, 20.0f, {1, 0, 0, 1});
    Rectangle second(0.0f, 0.0f, 40.0f, 25.0f, {0, 1, 0, 1});
    TextLabel label{"label"};
    assert(horizontal->add(first));
    assert(horizontal->add(second));
    assert(horizontal->add(label, 40.0f, 20.0f));
    assert(near(first.x, 10.0f) && near(first.y, 20.0f));
    assert(near(second.x, 40.0f) && near(second.y, 20.0f));
    assert(near(label.x, 80.0f) && near(label.baselineY, 40.0f));

    auto duplicate = horizontal->add(first);
    assert(!duplicate && duplicate.error() == ViewError::ComponentAlreadyAdded);
    Rectangle tooLargeRectangle(0.0f, 0.0f, 20.0f, 20.0f, {1, 1, 1, 1});
    auto tooLarge = horizontal->add(tooLargeRectangle);
    assert(!tooLarge && tooLarge.error() == ViewError::ComponentDoesNotFit);

    assert(horizontal->remove(second));
    assert(near(label.x, 40.0f));
    assert(space.removeView(*touching));
    auto reused = space.createVerticalView(130.0f, 20.0f, 50.0f, 50.0f);
    assert(reused);

    // Cross-view component uniqueness within the same ViewSpace.
    auto crossDuplicateRect = (*reused)->add(first);
    assert(!crossDuplicateRect &&
           crossDuplicateRect.error() == ViewError::ComponentAlreadyAdded);
    auto crossDuplicateLabel = (*reused)->add(label, 40.0f, 20.0f);
    assert(!crossDuplicateLabel &&
           crossDuplicateLabel.error() == ViewError::ComponentAlreadyAdded);
    assert(horizontal->remove(first));
    assert(horizontal->remove(label));
    assert((*reused)->add(first));
    assert((*reused)->add(label, 40.0f, 20.0f));

    // Floating-point accumulation drift: 3 equal items of 500/3 must fit in 500.
    auto evenViewResult = space.createHorizontalView(0.0f, 200.0f, 500.0f, 40.0f);
    assert(evenViewResult);
    View* evenView = *evenViewResult;
    const float thirdWidth = 500.0f / 3.0f;
    Rectangle thirdA(0.0f, 0.0f, thirdWidth, 20.0f, {1, 0, 0, 1});
    Rectangle thirdB(0.0f, 0.0f, thirdWidth, 20.0f, {0, 1, 0, 1});
    Rectangle thirdC(0.0f, 0.0f, thirdWidth, 20.0f, {0, 0, 1, 1});
    Rectangle fourth(0.0f, 0.0f, 1.0f, 20.0f, {1, 1, 0, 1});
    assert(evenView->add(thirdA));
    assert(evenView->add(thirdB));
    assert(evenView->add(thirdC));
    assert(near(thirdA.x, 0.0f));
    assert(near(thirdB.x, thirdWidth));
    assert(near(thirdC.x, thirdWidth * 2.0f));
    auto overflow = evenView->add(fourth);
    assert(!overflow && overflow.error() == ViewError::ComponentDoesNotFit);

    std::cout << "View collision handling and layout passed\n";
    return 0;
}
