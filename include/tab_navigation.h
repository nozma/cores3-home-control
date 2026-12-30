#pragma once

namespace navigation {
enum class Page { Muse, Environment, Automation, Remote };

// The strip below the LCD has three equal touch zones.
inline Page stripTarget(Page current, int x) {
    constexpr int count = static_cast<int>(Page::Remote) + 1;
    const int zone = x * 3 / 320;
    if (zone == 1) return Page::Muse;
    const int step = zone == 0 ? -1 : 1;
    return static_cast<Page>((static_cast<int>(current) + count + step) % count);
}
}
