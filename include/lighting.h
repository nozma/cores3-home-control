#pragma once
#include "light_model.h"

void beginLighting();
void updateLighting();
void redrawLighting();
void showAutomationOutcome(light::Id id, bool issue, bool recovered = false);
light::State getLightingState(light::Id id = light::Id::Kitchen);
bool requestLighting(light::Power power, int brightness = -1, light::Id id = light::Id::Kitchen);
bool isLightingBusy(light::Id id = light::Id::Kitchen);
bool requestLivingPercent(light::Axis axis, int step);

bool requestAutomaticLighting(light::Id id, light::Power power, int brightness, int color,
                              bool full, bool restore, int savedBrightness, int savedColor);



#ifdef REMO_PROBE_TEST
bool requestBoundaryProbe(light::Signal signal);
#endif

bool submitMusePlan(light::Id id, const light::Plan& plan);
bool correctLighting(light::Id id, const light::State& state);
