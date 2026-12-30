#pragma once
#include <M5Unified.h>

namespace habits { struct Day; }
namespace muse_dashboard {
void begin();
bool update(bool idle);
bool demoMode();
void refresh();
const lgfx::bgr888_t* avatar();
const habits::Day& snapshot();
const char* notice();
void onTabPress();
String draw(lgfx::LGFXBase& display);
}
