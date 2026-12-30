#include "tab_navigation.h"
#include <cassert>

int main() {
    using navigation::Page;
    constexpr Page order[] = {Page::Muse, Page::Environment, Page::Automation, Page::Remote};
    for (int i = 0; i < 4; ++i) {
        for (int x = 0; x < 320; ++x) {
            Page expected = x <= 106 ? order[(i+3)%4] :
                            x <= 213 ? Page::Muse : order[(i+1)%4];
            assert(navigation::stripTarget(order[i], x) == expected);
        }
    }
}
