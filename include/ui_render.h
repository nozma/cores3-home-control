#pragma once
#include <M5Unified.h>

namespace ui {
const lgfx::IFont* small();
const lgfx::IFont* large();

// Alpha masks are drawn over the current canvas, including selected buttons.
void mask(lgfx::LGFXBase& d, int x, int y, const uint8_t* alpha, int size, uint32_t color);
void wifi(lgfx::LGFXBase& d, bool connected);
}
