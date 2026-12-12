#pragma once
#include <cstdint>

struct LightingErrorV1 {
    uint32_t version = 1;
    uint32_t sequence = 0;
    int64_t unixTime = 0; // Zero until the clock is synchronized.
    uint32_t uptimeMs = 0;
    uint32_t elapsedMs = 0;
    int32_t gapMs = -1; // -1 if there was no previous attempt in this boot.
    int32_t code = 0;
    int32_t rssi = 0;
    uint8_t device = 0;
    uint8_t signal = 0;
    uint8_t local = 0;
    uint8_t completed = 0;
    uint8_t total = 0;
};
struct LocalTiming {
    int32_t connectMs = -1;
    int32_t responseWaitMs = -1;
    uint32_t sentBytes = 0;
    bool received = false;
};
struct LightingErrorV2 : LightingErrorV1 {
    LocalTiming timing;
    int8_t previousLocal = -1;
    bool automatic = false;
};
struct LightingError : LightingErrorV2 {
    bool retried = false;
    int32_t retryCode = 0;
    uint32_t retryElapsedMs = 0;
    LocalTiming retryTiming;
};
void beginErrorLog();
void saveLightingError(LightingError record);
void updateErrorLogConsole();
