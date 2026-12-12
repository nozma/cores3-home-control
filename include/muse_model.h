#pragma once
#include <ArduinoJson.h>
#include <cstring>
#include "light_model.h"

namespace muse {
using namespace light;
enum class Preset { None, Full, Usual, Night };
struct Command : State { Preset preset = Preset::None; };

inline bool parse(JsonObjectConst body, Id id, bool sync, Command& cmd) {
    if (!body.size()) return false;
    for (JsonPairConst pair : body) {
        auto key = pair.key();
        auto value = pair.value();
        if (key == "power") {
            if (value == "on") cmd.power = Power::On;
            else if (value == "off") cmd.power = Power::Off;
            else return false;
        } else if (key == "preset" && !sync) {
            if (value == "night") cmd.preset = Preset::Night;
            else if (value == "full") cmd.preset = Preset::Full;
            else if (id == Id::Living && value == "usual") cmd.preset = Preset::Usual;
            else return false;
        } else if (key == "brightness" || (id == Id::Living && key == "color")) {
            if (!value.is<int>() || value.as<int>() < 0 || value.as<int>() > 100) return false;
            int step = (value.as<int>() + 10) / 20;
            if (key == "color") cmd.color = step;
            else cmd.brightness = id == Id::Kitchen && step ? step - 1 : step;
        } else return false;
    }
    if (sync) return true;
    if (cmd.power == Power::Off)
        return cmd.preset == Preset::None && cmd.brightness < 0 && cmd.color < 0;
    if (cmd.preset == Preset::Night)
        return cmd.power == Power::Unknown && cmd.brightness < 0 && cmd.color < 0;
    return true;
}

inline State corrected(State state, const Command& cmd) {
    if (cmd.power != Power::Unknown) state.power = cmd.power;
    if (cmd.brightness >= 0) state.brightness = cmd.brightness;
    if (cmd.color >= 0) state.color = cmd.color;
    return state;
}

inline Plan calibration(Id id) {
    Plan p;
    if (id == Id::Living) p.signals[p.count++] = Signal::Full;
    else {
        while (p.count < kSyncPresses) p.signals[p.count++] = Signal::Up;
        p.syncLevel = kMaxStep;
    }
    return p;
}

inline Plan operation(Id id, State state, const Command& cmd) {
    Power power = cmd.preset == Preset::Night ? Power::Night :
                  cmd.power == Power::Off ? Power::Off : Power::On;
    if (id == Id::Kitchen)
        return planTarget(state, power, cmd.preset == Preset::Full && cmd.brightness < 0
                          ? kMaxStep : cmd.brightness);
    if (power != Power::On) return planLiving(state, power);
    Plan p;
    if (cmd.preset == Preset::Full || cmd.preset == Preset::Usual || state.power != Power::On) {
        Signal first = cmd.preset == Preset::Full ? Signal::Full : Signal::Normal;
        p.signals[p.count++] = first;
        applyLiving(state, first);
    }
    auto append = [&](Axis axis, int target) {
        if (target < 0) return;
        auto part = planLivingAxis(state, axis, target);
        for (int i = 0; i < part.count; ++i) p.signals[p.count++] = part.signals[i];
        if (axis == Axis::Brightness) p.syncLevel = target;
        else p.syncColor = target;
    };
    append(Axis::Brightness, cmd.brightness);
    append(Axis::Color, cmd.color);
    return p;
}

inline void describe(JsonObject out, Id id, State state, bool busy) {
    const char* names[] = {"unknown", "on", "night", "off"};
    out["power"] = names[static_cast<int>(state.power)];
    out["brightness"] = nullptr;
    if (state.brightness >= 0) out["brightness"] = (state.brightness + (id == Id::Kitchen)) * 20;
    if (id == Id::Living) {
        out["color"] = nullptr;
        if (state.color >= 0) out["color"] = state.color * 20;
    }
    out["confirmed"] = !busy && state.power != Power::Unknown && state.brightness >= 0 &&
                       (id == Id::Kitchen || state.color >= 0);
    out["busy"] = busy;
}
}
