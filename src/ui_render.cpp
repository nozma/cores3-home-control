#include "ui_render.h"
#include "ui_masks.h"

extern "C" {
extern const uint8_t ui12_start[], ui12_end[], ui16_start[], ui16_end[];
}

namespace ui {
namespace {
// The VLW index lives for the lifetime of the display. Keep the data wrapper
// alive until after the font's destructor and avoid reloading on each label.
struct Font : lgfx::VLWfont {
    const lgfx::IFont* fallback;

    bool updateFontMetric(lgfx::FontMetrics* metrics, uint16_t c) const override {
        return VLWfont::updateFontMetric(metrics, c) || fallback->updateFontMetric(metrics, c);
    }

    size_t drawChar(lgfx::LGFXBase* gfx, int32_t x, int32_t y, uint16_t c,
                    const lgfx::TextStyle* style, lgfx::FontMetrics* metrics,
                    int32_t& filled) const override {
        uint16_t index;
        if (getUnicodeIndex(c, &index))
            return VLWfont::drawChar(gfx, x, y, c, style, metrics, filled);
        lgfx::FontMetrics m{};
        fallback->getDefaultMetric(&m);
        fallback->updateFontMetric(&m, c);
        return fallback->drawChar(gfx, x, y + metrics->baseline,
                                  c, style, &m, filled);
    }
};

struct Face {
    lgfx::PointerWrapper data;
    Font font;
    const lgfx::IFont* selected;

    Face(const uint8_t* start, const uint8_t* end, const lgfx::IFont* fallback)
        : data(start, end - start), selected(fallback) {
        font.fallback = fallback;
        if (font.loadFont(&data)) selected = &font;
        else font.unloadFont();
    }
};
}

const lgfx::IFont* small() {
    static Face face(ui12_start, ui12_end, &fonts::efontJA_12);
    return face.selected;
}

const lgfx::IFont* large() {
    static Face face(ui16_start, ui16_end, &fonts::efontJA_16);
    return face.selected;
}

void mask(lgfx::LGFXBase& d, int x, int y, const uint8_t* alpha, int size, uint32_t color) {
    d.startWrite();
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            const uint8_t a = *alpha++;
            if (a == 255) d.drawPixel(x+i, y+j, color);
            else if (a) d.fillRectAlpha(x+i, y+j, 1, 1, a, color);
        }
    }
    d.endWrite();
}

void wifi(lgfx::LGFXBase& d, bool connected) {
    const uint32_t color = connected ? 0xb9d58d : 0x819087;
    mask(d, 286, 9, masks::wifi, 24, color);
    if (!connected) {
        d.drawWideLine(288, 13, 307, 30, 2.2f, uint32_t{0x111e1c});
        d.drawWideLine(288, 13, 307, 30, 1.0f, color);
    }
}
}
