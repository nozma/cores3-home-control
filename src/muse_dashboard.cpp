#include "habits.h"
#include "ui_render.h"
#include "muse_dashboard.h"
#include "ui_masks.h"

extern "C" {
extern const uint8_t muse_avatar_start[];
extern const uint8_t muse_avatar_end[];
}

namespace muse_dashboard {
namespace {
constexpr uint32_t bg = 0x111e1c, text = 0xe9f0e9, muted = 0xafc2b9;
constexpr uint32_t green = 0xb9e699, amber = 0xf3cd91, panel = 0x253832;
using habits::Status;
struct Demo {
    Status states[3];
    const char* details[3];
    const char* time;
    const char* reminder;
    const char* footer;
};
constexpr Demo demos[] = {
    {{Status::Pending, Status::Pending, Status::Done},
     {"玄関と廊下", "ストレッチ", "12分"}, "15:00", "掃除の声かけ", "デモ　今日の習慣　1 / 3 済"},
    {{Status::Done, Status::Rest, Status::Pending},
     {"玄関と廊下", "休養日", "今日のレッスン"}, "19:30", "語学の声かけ", "デモ　今日の習慣　1 / 2 済"},
    {{Status::Done, Status::Done, Status::Done},
     {"玄関と廊下", "ストレッチ", "18分"}, "", "次の予定はありません", "デモ　今日の習慣　3 / 3 済"},
    {{Status::Done, Status::Skipped, Status::Done},
     {"玄関と廊下", "今日は見送り", "18分"}, "", "次の予定はありません", "デモ　今日の習慣　2 / 3 済"}
};
unsigned current = 0;

void drawStatus(lgfx::LGFXBase& d, Status s, int y) {
    const char* label = "まだ";
    uint32_t color = text;
    switch (s) {
        case Status::Unknown:
            color = muted;
            label = "不明";
            break;
        case Status::Pending:
            d.fillSmoothCircle(264, y, 6, text);
            d.fillSmoothCircle(264, y, 5, bg);
            break;
        case Status::Done:
            label = "済";
            color = green;
            d.drawWideLine(274, y, 278, y+4, 2, green);
            d.drawWideLine(278, y+4, 286, y-5, 2, green);
            break;
        case Status::Rest:
            label = "休み";
            color = muted;
            for (int x : {260, 266}) d.fillRect(x, y-5, 2, 11, muted);
            break;
        case Status::Skipped:
            label = "スキップ";
            color = muted;
            ui::mask(d, 238, y-8, ui::masks::skip, 16, muted);
            break;
    }
    d.setFont(s == Status::Skipped ? ui::small() : ui::large());
    d.setTextDatum(middle_right);
    d.setTextColor(color, bg);
    d.drawString(label, 305, y);
}
}  // namespace

void onTabPress() {
    if (!demoMode()) {
        refresh();
        return;
    }
    current = (current + 1) % (sizeof(demos) / sizeof(demos[0]));
}

// Reserve the status column and truncate only at UTF-8 character boundaries.
static String fit(lgfx::LGFXBase& d, const char* value, int width) {
    String s(value);
    if (d.textWidth(s) <= width) return s;
    const int maxWidth = width - d.textWidth("…");
    while (s.length() && d.textWidth(s)>maxWidth) {
        unsigned n = s.length()-1;
        while (n && (uint8_t(s[n]) & 0xc0) == 0x80) --n;
        s.remove(n);
    }
    return s + "…";
}

String draw(lgfx::LGFXBase& d) {
    Demo demo = demos[current];
    String footer = demo.footer;
    char clock[6]{};
    if (!demoMode()) {
        const auto& day = snapshot();
        const time_t now = time(nullptr);
        const bool valid = day.date && day.date == habits::today(now);
        int done = 0, total = 0;
        for (int i=0; i<3; ++i) {
            demo.states[i] = valid ? day.states[i] : Status::Unknown;
            demo.details[i] = valid ? day.details[i] : "";
            done += demo.states[i] == Status::Done;
            total += demo.states[i] != Status::Rest;
        }
        demo.time = clock;
        demo.reminder = "今日のデータを待っています";
        if (valid) {
            if (day.next >= habits::minute(now)) {
                snprintf(clock, sizeof(clock), "%02d:%02d", day.next/60, day.next%60);
                demo.reminder = day.reminder;
            } else {
                demo.reminder = day.next < 0 ? "次の予定はありません" : "次の予定を確認中";
            }
        }
        footer = notice();
        if (!footer.length() && valid) {
            footer = total ? String("今日の習慣　") + done + " / " + total + " 済" : String("今日は休み");
        }
    }
    constexpr const uint8_t* icons[] = {ui::masks::broom, ui::masks::dumbbell, ui::masks::book_open_variant};
    const char* names[] = {"掃除", "運動", "Duolingo"};
    if (const auto* pixels = avatar()) d.pushImage(0, 49, 120, 120, pixels);
    else d.drawPng(muse_avatar_start, muse_avatar_end - muse_avatar_start, 0, 49);
    for (int row = 0; row < 3; ++row) {
        int y = 64 + row*45;
        if (row) d.drawFastHLine(118, y-22, 192, uint32_t{0x2a3c36});
        ui::mask(d, 118, y-11, icons[row], 22, text);
        d.setTextDatum(middle_left);
        d.setFont(ui::large());
        d.setTextColor(text, bg);
        d.drawString(names[row], 146, y-8);
        d.setFont(ui::small());
        d.setTextColor(muted, bg);
        d.drawString(fit(d, demo.details[row], demo.states[row]==Status::Skipped ? 88 : 108), 146, y+9);
        drawStatus(d, demo.states[row], y);
    }
    d.fillSmoothRoundRect(10, 182, 300, 32, 6, panel);
    ui::mask(d, 19, 190, ui::masks::bell, 16, amber);
    d.setTextDatum(middle_left);
    d.setFont(ui::large());
    d.setTextColor(amber, panel);
    d.drawString(demo.time, 44, 198);
    d.setFont(ui::small());
    d.setTextColor(text, panel);
    d.drawString(fit(d, demo.reminder, demo.time[0] ? 206 : 256), demo.time[0] ? 94 : 44, 198);
    return footer;
}
}  // namespace muse_dashboard
