#pragma once

#include <ArduinoJson.h>
#include <cmath>
#include <cstring>

constexpr int kEnvironmentNameMismatch = -104;
constexpr int kEnvironmentUnconfigured = -106;

struct EnvironmentSample {
    float values[4]{};
    char timestamps[4][25]{};
    bool available[4]{};
    int code = 0;
};

// Only a single exact match is safe, even when the account has just one device.
inline EnvironmentSample parseEnvironment(JsonArray devices, const char* targetName) {
    EnvironmentSample sample;
    if (!targetName || !targetName[0]) {
        sample.code = kEnvironmentUnconfigured;
        return sample;
    }
    sample.code = kEnvironmentNameMismatch;
    JsonObject target;
    unsigned matches = 0;
    for (JsonObject device : devices) {
        if (std::strcmp(device["name"] | "", targetName) == 0) {
            target = device;
            ++matches;
        }
    }
    if (matches != 1) return sample;
    sample.code = 200;
    const char* keys[] = {"te", "hu", "il", "mo"};
    for (int i = 0; i < 4; ++i) {
        JsonObject event = target["newest_events"][keys[i]];
        if (!event["val"].is<float>() && !event["val"].is<int>()) continue;
        float value = event["val"].as<float>();
        if (!std::isfinite(value)) continue;
        sample.available[i] = true;
        sample.values[i] = value;
        const char* stamp = event["created_at"] | "";
        std::strncpy(sample.timestamps[i], stamp, sizeof(sample.timestamps[i]) - 1);
    }
    return sample;
}
