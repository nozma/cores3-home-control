#include "muse_dashboard.h"
#include "habits.h"
#include "device_storage.h"
#include <LittleFS.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <memory>
#include <atomic>
#include <mbedtls/sha256.h>
#if __has_include("habits_secrets.h")
#include "habits_secrets.h"
#else
#include "habits_secrets.example.h"
#endif

namespace muse_dashboard {
namespace {
QueueHandle_t results;
TaskHandle_t worker;
bool pending = false;
bool invalid = false;
bool connected = false;
bool attempted = false;
bool requested = false;
uint32_t lastRequest = 0;
int lastDay = 0;
habits::Cache cache;

// The UI owns the displayed frame. Only completed frames cross tasks.
std::atomic<uint8_t*> incoming{nullptr};
uint8_t* displayed = nullptr;

constexpr size_t avatarBytes = 120 * 120 * 3;
constexpr char avatarPath[] = "/muse-v1.rgb";
constexpr char stagingPath[] = "/muse-v1.tmp";
bool storageReady = false;
String avatarTag;

using Pixels = std::unique_ptr<uint8_t, decltype(&free)>;
Pixels allocatePixels() {
    return Pixels(static_cast<uint8_t*>(heap_caps_malloc(
        avatarBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)), free);
}

String imageTag(const uint8_t* pixels) {
    uint8_t digest[32];
    if (mbedtls_sha256_ret(pixels, avatarBytes, digest, 0)) return {};
    char tag[67] = {'"'};
    for (int i=0; i<32; ++i) snprintf(tag+1+2*i, 3, "%02x", digest[i]);
    tag[65] = '"';
    return String(tag);
}

// The fixed-size RGB frame is prefixed by its quoted SHA-256 ETag.
constexpr size_t tagBytes = 66;
bool readAvatar(const char* path, uint8_t* pixels, String& tag) {
    File file = LittleFS.open(path, "r");
    uint8_t header[tagBytes];
    if (!file || file.size() != tagBytes + avatarBytes ||
        file.read(header, tagBytes) != tagBytes ||
        file.read(pixels, avatarBytes) != avatarBytes) return false;
    String actual = imageTag(pixels);
    if (actual.length() != tagBytes || memcmp(header, actual.c_str(), tagBytes)) return false;
    tag = actual;
    return true;
}

void restoreAvatar() {
    storageReady = beginDeviceStorage();
    if (!storageReady || !LittleFS.exists(avatarPath)) return;
    auto pixels = allocatePixels();
    if (!pixels || !readAvatar(avatarPath, pixels.get(), avatarTag)) return;
    displayed = pixels.release();
    Serial.println("AVATAR_RESTORED");
}

bool saveAvatar(const uint8_t* pixels, const String& tag) {
    if (!storageReady) return false;
    // Keep the last good file until a complete replacement has been read back.
    File file = LittleFS.open(stagingPath, "w");
    if (!file) return false;
    bool written = file.write(reinterpret_cast<const uint8_t*>(tag.c_str()), tagBytes) == tagBytes &&
                   file.write(pixels, avatarBytes) == avatarBytes;
    file.close();
    auto check = allocatePixels();
    String saved;
    if (written && check && readAvatar(stagingPath, check.get(), saved) &&
        saved == tag && LittleFS.rename(stagingPath, avatarPath)) return true;
    LittleFS.remove(stagingPath);
    return false;
}

bool receive(WiFiClient& input, uint8_t* body, int size) {
    const uint32_t start = millis();
    int used = 0;
    while (used < size && millis()-start < 6000) {
        if (input.available()) {
            int n = input.read(body + used, size-used);
            if (n <= 0) break;
            used += n;
        } else if (!input.connected()) break;
        else delay(10);
    }
    return used == size;
}

void fetchAvatar() {
    String url(HABITS_URL);
    if (!url.endsWith("/today") || incoming.load()) return;
    url.remove(url.length()-5);
    url += "avatar";
    WiFiClientSecure client;
    client.setCACert(HABITS_CA_PEM);
    client.setHandshakeTimeout(6);
    HTTPClient http;
    http.setConnectTimeout(6000);
    http.setTimeout(6000);
    http.setReuse(false);
    if (!http.begin(client, url)) return;
    const char* headers[] = {"ETag", "Content-Type"};
    http.collectHeaders(headers, 2);
    http.addHeader("Authorization", String("Bearer ") + HABITS_TOKEN);
    if (avatarTag.length()) http.addHeader("If-None-Match", avatarTag);
    const int code = http.GET();
    if (code == 304 && avatarTag.length()) {
        Serial.println("AVATAR_UNCHANGED");
        return;
    }
    if (code != 200 || http.getSize() != int(avatarBytes) ||
        http.header("Content-Type") != "application/octet-stream") return;
    auto* stream = http.getStreamPtr();
    auto pixels = allocatePixels();
    if (!pixels || !stream || !receive(*stream, pixels.get(), avatarBytes)) return;
    String expected = imageTag(pixels.get());
    if (expected.length() != tagBytes || http.header("ETag") != expected || expected == avatarTag) return;
    http.end();
    // On storage failure display the new frame and retry persistence next sync.
    if (saveAvatar(pixels.get(), expected)) {
        avatarTag = expected;
        Serial.println("AVATAR_SAVED");
    } else {
        avatarTag.clear();
        Serial.println("AVATAR_SAVE_FAILED");
    }
    incoming.store(pixels.release());
}

void fetch(habits::Day& day) {
    WiFiClientSecure client;
    client.setCACert(HABITS_CA_PEM);
    client.setHandshakeTimeout(6);
    HTTPClient http;
    http.setConnectTimeout(6000);
    http.setTimeout(6000);
    http.setReuse(false);
    if (!http.begin(client, HABITS_URL)) return;
    http.addHeader("Authorization", String("Bearer ") + HABITS_TOKEN);
    http.addHeader("Accept", "application/json");
    int code = http.GET();
    int size = http.getSize();
    // The companion service always returns Content-Length. Never allocate
    // from an unbounded or chunked response, or follow a token redirect.
    if (code == 200 && size > 0 && size <= int(habits::limit)) {
        std::unique_ptr<char[]> body(new(std::nothrow) char[size]);
        auto* stream = http.getStreamPtr();
        if (body && stream) {
            if (receive(*stream, reinterpret_cast<uint8_t*>(body.get()), size))
                habits::parse(body.get(), size, time(nullptr), day);
        }
    }
    http.end();
}

void run(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        habits::Day day;
        fetch(day);
        xQueueOverwrite(results, &day);
        fetchAvatar();
    }
}
}

bool demoMode() {
    return !HABITS_URL[0] && !HABITS_TOKEN[0] && !HABITS_CA_PEM[0];
}

void begin() {
    if (demoMode()) return;
    invalid = strncmp(HABITS_URL, "https://", 8) || !HABITS_TOKEN[0] || !HABITS_CA_PEM[0];
    if (invalid) return;
    restoreAvatar();
    results = xQueueCreate(1, sizeof(habits::Day));
    if (results && xTaskCreate(run, "habits", 12288, nullptr, 1, &worker) != pdPASS) {
        vQueueDelete(results);
        results = nullptr;
        worker = nullptr;
    }
}

void refresh() {
    if (!pending) requested = true;
}

bool update(bool idle) {
    if (!worker) return false;
    const time_t now = time(nullptr);
    const int day = habits::today(now);
    const bool online = WiFi.status() == WL_CONNECTED;
    bool changed = online != connected || day != lastDay;
    if (auto* pixels = incoming.exchange(nullptr)) {
        free(displayed);
        displayed = pixels;
        Serial.println("AVATAR_SYNC_OK");
        changed = true;
    }
    if (online != connected || day != lastDay) {
        connected = online;
        lastDay = day;
        cache.expire(day);
        attempted = false;
        cache.failed = false;
    }
    habits::Day result;
    if (pending && xQueueReceive(results, &result, 0) == pdTRUE) {
        pending = false;
        cache.receive(result, day);
        // Report transport/validation health only, never habit data or credentials.
        Serial.println(cache.failed ? "HABITS_SYNC_FAILED" : "HABITS_SYNC_OK");
        changed = true;
    }
    const uint32_t elapsed = millis() - lastRequest;
    if (idle && online && day && !pending &&
        (!attempted || elapsed >= 120000 || (requested && elapsed >= 5000))) {
        attempted = true;
        requested = false;
        pending = true;
        lastRequest = millis();
        xTaskNotifyGive(worker);
        changed = true;
    }
    return changed;
}

const lgfx::bgr888_t* avatar() {
    // M5GFX bgr888_t stores R, G, B in ascending memory order.
    static_assert(sizeof(lgfx::bgr888_t) == 3);
    return reinterpret_cast<const lgfx::bgr888_t*>(displayed);
}

const habits::Day& snapshot() { return cache.value; }

const char* notice() {
    if (invalid) return "Museの設定を確認してください";
    if (!worker) return "Museを開始できません";
    if (!connected) return cache.value.date ? "Wi-Fi未接続：前回値を表示" : "Wi-Fi未接続";
    if (!lastDay) return "時刻同期待ち";
    if (pending) return "Museを更新中";
    if (cache.failed) return cache.value.date ? "取得失敗：前回値を表示" : "今日のデータを取得できません";
    return cache.value.date ? "" : "今日のデータを待っています";
}
}
