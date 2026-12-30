#include "habits.h"
#include "ui_render.h"
#include "muse_api.h"
#include "lighting.h"
#include "tab_navigation.h"
#include "muse_dashboard.h"
#include "auto_control.h"
#include "error_log.h"
#include "light_storage.h"
#include "light_model.h"
#include "environment_model.h"
#include "environment_control.h"
#include "remo_ca.h"
#if __has_include("environment_secrets.h")
#include "environment_secrets.h"
#else
#include "environment_secrets.example.h"
#endif
#if __has_include("remo_local.h")
#include "remo_local.h"
#else
#include "remo_local.example.h"
#endif
#if __has_include("living_secrets.h")
#include "living_secrets.h"
#else
#include "living_secrets.example.h"
#endif
#if __has_include("remo_secrets.h")
#include "remo_secrets.h"
#else
#include "remo_secrets.example.h"
#endif

#include <M5Unified.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <atomic>
#include <ctime>

namespace {
using namespace light;
struct Job : Plan { Id id = Id::Kitchen; bool automatic = false; bool fromMuse = false; };
enum class ResultKind { Completion, RetryPending, RetryLog };
struct Result {
    Job job;
    int completed;
    int code;
    LightingError error;
    ResultKind kind;
    bool retriedAny;
};
QueueHandle_t requests = nullptr;
QueueHandle_t results = nullptr;
QueueHandle_t environmentResults = nullptr;
EnvironmentSample environment;
int environmentCode = 0;
bool environmentBrightness = false;
uint32_t environmentFetchedAt = 0;
bool environmentAttempted = false;
constexpr uint32_t kEnvironmentInterval = 60000;

State states[2];
bool busy[2]{};
bool normal[2]{};
std::atomic<int> progress[2]{};
int total[2]{};
String notices[2] = {"点灯中にキャリブレーションを押す", "照明を選んで操作してください"};
using navigation::Page;
constexpr int tabWidth = 68;
Page page = Page::Muse;
bool editingAutomationTimes = false;
bool automationIssues[2]{};
uint32_t lastTouchAt = 0;
constexpr uint32_t kReturnToMuseMs = 3 * 60 * 1000;
// Remember the selected room independently of the top-level page.
int selected = 0;
M5Canvas canvas(&M5.Display);
bool canvasReady = false;

lgfx::LGFXBase& drawingSurface() {
    if (canvasReady) return canvas;
    return M5.Display;
}

int index(Id id) { return static_cast<int>(id); }
Id selectedId() { return static_cast<Id>(selected); }
uint32_t sentAt[30]{};
unsigned sentCount = 0;
uint32_t lastSent = 0;
bool hasSent = false;
uint32_t rateLimitedAt = 0;
bool rateLimited = false;
uint32_t localUntil = 0;
bool localPending = false;

const char* localPayload(Signal signal) {
    return signal == Signal::Up ? REMO_LOCAL_UP : signal == Signal::Down ? REMO_LOCAL_DOWN :
           signal == Signal::Warm ? REMO_LOCAL_WARM : REMO_LOCAL_COOL;
}
unsigned localDuration(Signal signal) {
    return signal == Signal::Up ? REMO_LOCAL_UP_MS : signal == Signal::Down ? REMO_LOCAL_DOWN_MS :
           signal == Signal::Warm ? REMO_LOCAL_WARM_MS : REMO_LOCAL_COOL_MS;
}

class TimedWiFiClient : public WiFiClient {
public:
#ifdef REMO_WRITE_COMPARISON
    bool combined = false;
#endif
    LocalTiming timing;
    uint32_t started = millis(), firstByteMs = 0;

    LocalTiming finish(int code) const {
        auto result = timing;
        if (!result.received && code == HTTPC_ERROR_READ_TIMEOUT && result.sentBytes)
            result.responseWaitMs = millis() - lastWriteAt;
        return result;
    }
    int connect(const char* host, uint16_t port, int32_t timeout) override {
        const uint32_t at = millis();
        int result = WiFiClient::connect(host, port, timeout);
        timing.connectMs = millis() - at;
        return result;
    }
    size_t write(const uint8_t* data, size_t size) override {
#ifdef REMO_WRITE_COMPARISON
        if (combinedFailed) return 0;
        if (combined && size >= 5 && memcmp(data, "POST ", 5) == 0) {
            if (!request || size > kRequestCapacity) return 0;
            memcpy(request.get(), data, size);
            headerSize = size;
            return size;
        }
        if (headerSize) {
            if (size > kRequestCapacity - headerSize) return 0;
            memcpy(request.get() + headerSize, data, size);
            const size_t header = headerSize;
            headerSize = 0;
            const size_t sent = writeMeasured(request.get(), header + size);
            // Do not allow HTTPClient to resend a partial combined request.
            combinedFailed = sent != header + size;
            return combinedFailed ? 0 : size;
        }
#endif
        return writeMeasured(data, size);
    }
    size_t writeMeasured(const uint8_t* data, size_t size) {
        const size_t sent = WiFiClient::write(data, size);
        if (sent) {
            timing.sentBytes += sent;
            lastWriteAt = millis();
        }
        return sent;
    }
    int available() override {
        int n = WiFiClient::available();
        if (n > 0 && !timing.received) {
            const uint32_t now = millis();
            firstByteMs = now - started;
            timing.received = true;
            if (timing.sentBytes) timing.responseWaitMs = now - lastWriteAt;
        }
        return n;
    }
private:
#ifdef REMO_WRITE_COMPARISON
    static constexpr size_t kRequestCapacity = 2560;
    std::unique_ptr<uint8_t[]> request{new (std::nothrow) uint8_t[kRequestCapacity]};
    size_t headerSize = 0;
    bool combinedFailed = false;
#endif
    uint32_t lastWriteAt = 0;
};

int sendLocal(Signal signal, LocalTiming& timing) {
    if (WiFi.status() != WL_CONNECTED) return -100;
    TimedWiFiClient client;
#ifdef REMO_WRITE_COMPARISON
    static unsigned attempts[10]{};
    const unsigned iteration = attempts[static_cast<unsigned>(signal)]++ % 4;
    client.combined = iteration == 1 || iteration == 2;
#endif
    HTTPClient http;
    http.setConnectTimeout(800);
    // Remo may respond only after emitting the burst; allow for LAN latency too.
    http.setTimeout(localDuration(signal) + 5000);
    http.setReuse(false);
    if (!http.begin(client, String("http://") + REMO_LOCAL_HOST + "/messages")) return -102;
    http.addHeader("X-Requested-With", "XMLHttpRequest");
    http.addHeader("Content-Type", "application/json");
    const uint32_t started = millis();
    int code = http.POST(String(localPayload(signal)));
    timing = client.finish(code);
#ifdef REMO_WRITE_COMPARISON
    Serial.printf("WRITE_AB: mode=%s signal=%d code=%d elapsed_ms=%lu wait_ms=%ld bytes=%lu\n",
        client.combined ? "combined" : "split", int(signal), code,
        static_cast<unsigned long>(millis() - started), static_cast<long>(timing.responseWaitMs),
        static_cast<unsigned long>(timing.sentBytes));
#endif
#ifdef MORNING_DIAGNOSTICS
    Serial.printf("LOCAL_DIAG: signal=%d connect_ms=%lu sent_bytes=%lu received=%d first_byte_ms=%lu heap=%lu\n",
        int(signal), static_cast<unsigned long>(timing.connectMs), static_cast<unsigned long>(timing.sentBytes),
        timing.received, static_cast<unsigned long>(client.firstByteMs), static_cast<unsigned long>(ESP.getFreeHeap()));
#endif
    Serial.printf("REMO_LOCAL_RESULT: signal=%d elapsed_ms=%lu code=%d\n",
                  static_cast<int>(signal), static_cast<unsigned long>(millis() - started), code);
    http.end();
    // Even an uncertain HTTP result may have started IR transmission.
    localUntil = millis() + localDuration(signal) + 80;
    localPending = true;
    return code;
}

bool validUrl(const char* value) {
    String url(value);
    return url.startsWith("https://api.nature.global/1/signals/") && url.endsWith("/send");
}
bool configured(Id id) {
    if (id == Id::Living) return REMO_ACCESS_TOKEN[0] && REMO_LIVING_ID[0] &&
        validUrl(REMO_LIVING_FULL) && validUrl(REMO_LIVING_NORMAL);
    return REMO_ACCESS_TOKEN[0] && validUrl(REMO_LIGHT_SWITCH) &&
           validUrl(REMO_LIGHT_UP) && validUrl(REMO_LIGHT_DOWN);
}

int sendSignal(Id id, Signal signal) {
    if (WiFi.status() != WL_CONNECTED) return -100;
    if (time(nullptr) < 1704067200) return -101;
    const uint32_t now = millis();
    if (rateLimited && now - rateLimitedAt < 300000) return 429;
    if (sentCount >= 30 && now - sentAt[sentCount % 30] < 300000) return 429;

    WiFiClientSecure client;
    client.setCACert(kRemoRootCa);
    client.setHandshakeTimeout(8);
    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(8000);
    String url;
    String payload;
    if (id == Id::Kitchen) {
        url = signal == Signal::Cycle ? REMO_LIGHT_SWITCH :
              signal == Signal::Up ? REMO_LIGHT_UP : REMO_LIGHT_DOWN;
    } else if (signal == Signal::Full || signal == Signal::Normal || signal == Signal::On) {
        url = signal == Signal::Full ? REMO_LIVING_FULL : REMO_LIVING_NORMAL;
    } else {
        url = String("https://api.nature.global/1/appliances/") + REMO_LIVING_ID + "/light";
        const char* button = signal == Signal::On ? "on" : signal == Signal::Off ? "off" :
            signal == Signal::Night ? "night" : signal == Signal::Up ? "bright-up" :
            signal == Signal::Down ? "bright-down" : signal == Signal::Warm ? "colortemp-down" : "colortemp-up";
        payload = String("button=") + button;
    }
    if (!http.begin(client, url)) return -102;
    http.addHeader("Authorization", String("Bearer ") + REMO_ACCESS_TOKEN);
    http.addHeader("accept", "application/json");
    sentAt[sentCount % 30] = millis();
    ++sentCount;
    if (payload.length()) http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    const uint32_t started = millis();
    const int code = http.POST(payload);
    Serial.printf("REMO_CLOUD_RESULT: device=%d signal=%d elapsed_ms=%lu code=%d\n",
                  index(id), static_cast<int>(signal), static_cast<unsigned long>(millis() - started), code);
    http.end();
    lastSent = millis();
    hasSent = true;
    if (code == 429) {
        rateLimited = true;
        rateLimitedAt = millis();
    }
    return code;
}

// Runs only on the common worker; the API budget is shared with lighting.
void fetchEnvironment() {
    EnvironmentSample sample;
    const uint32_t now = millis();
    if ((rateLimited && now - rateLimitedAt < 300000) ||
        (sentCount >= 30 && now - sentAt[sentCount % 30] < 300000)) {
        sample.code = 429;
    } else {
        WiFiClientSecure client;
        client.setCACert(kRemoRootCa);
        client.setHandshakeTimeout(8);
        HTTPClient http;
        http.setConnectTimeout(8000);
        http.setTimeout(8000);
        if (!http.begin(client, "https://api.nature.global/1/devices")) sample.code = -102;
        else {
            http.addHeader("Authorization", String("Bearer ") + REMO_ACCESS_TOKEN);
            http.addHeader("accept", "application/json");
            sentAt[sentCount % 30] = millis();
            ++sentCount;
            sample.code = http.GET();
            if (sample.code == 200) {
                // Filter out identifiers and unrelated device metadata.
                StaticJsonDocument<256> filter;
                filter[0]["name"] = true;
                filter[0]["newest_events"] = true;
                DynamicJsonDocument doc(8192);
                if (deserializeJson(doc, http.getString(), DeserializationOption::Filter(filter)) ||
                    !doc.is<JsonArray>()) sample.code = -103;
                else {
                    sample = parseEnvironment(doc.as<JsonArray>(), REMO_ENVIRONMENT_NAME);
                }
            }
            http.end();
            lastSent = millis();
            hasSent = true;
            if (sample.code == 429) {
                rateLimited = true;
                rateLimitedAt = millis();
            }
        }
    }
    xQueueOverwrite(environmentResults, &sample);
}

void senderTask(void*) {
    Job job;
    uint32_t previousEnd = 0;
    bool attempted = false;
    int8_t previousLocal = -1;
    while (true) {
        if (xQueueReceive(requests, &job, pdMS_TO_TICKS(100)) != pdTRUE) {
            serviceEnvironmentStorage();
            if (environmentResults &&
                WiFi.status() == WL_CONNECTED && time(nullptr) >= 1704067200 &&
                (!environmentAttempted || millis() - environmentFetchedAt >= kEnvironmentInterval)) {
                environmentAttempted = true;
                fetchEnvironment();
                environmentFetchedAt = millis();
            }
            continue;
        }
        Result result{job, 0, 200, {}, ResultKind::Completion, false};
        for (int i = 0; i < job.count; ++i) {
            // All send paths share this worker so emitted IR never overlaps.
            while (localPending && static_cast<int32_t>(localUntil - millis()) > 0)
                vTaskDelay(pdMS_TO_TICKS(10));
            localPending = false;
            const bool local = job.id == Id::Living && isAdjustment(job.signals[i]);
            if (!local)
                while (hasSent && millis() - lastSent < 1000) vTaskDelay(pdMS_TO_TICKS(20));
            const uint32_t started = millis();
            const time_t now = time(nullptr);
            result.error = {};
            result.error.unixTime = now >= 1704067200 ? now : 0;
            result.error.uptimeMs = started;
            result.error.gapMs = attempted ? static_cast<int32_t>(started - previousEnd) : -1;
            result.error.rssi = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
            result.error.device = index(job.id);
            result.error.signal = static_cast<uint8_t>(job.signals[i]);
            result.error.local = local;
            result.error.completed = i;
            result.error.total = job.count;
            result.error.previousLocal = previousLocal;
            result.error.automatic = job.automatic;
            result.error.timing = {};
            if (local) {
                result.code = sendLocal(job.signals[i], result.error.timing);
                constexpr int kMaxRetries = 5;
                constexpr uint32_t kRetryIntervalMs = 60000;
                for (int retry = 0; retry < kMaxRetries &&
                     (result.code == 400 || result.code == HTTPC_ERROR_READ_TIMEOUT); ++retry) {
                    auto& error = result.error;
                    if (!error.retried) {
                        error.code = result.code;
                        error.elapsedMs = millis() - started;
                        error.retried = true;
                    }
                    if (job.automatic && !result.retriedAny) {
                        result.kind = ResultKind::RetryPending;
                        xQueueSend(results, &result, portMAX_DELAY);
                    }
                    result.retriedAny = true;
                    const uint32_t retryAfter = millis() + kRetryIntervalMs;
                    while (static_cast<int32_t>(millis() - retryAfter) < 0)
                        vTaskDelay(pdMS_TO_TICKS(100));
                    const uint32_t retryStarted = millis();
                    error.retryTiming = {};
                    result.code = sendLocal(job.signals[i], error.retryTiming);
                    error.retryCode = result.code;
                    error.retryElapsedMs = millis() - retryStarted;
                    // Save each retry with its original failure, even on recovery.
                    result.kind = ResultKind::RetryLog;
                    xQueueSend(results, &result, portMAX_DELAY);
                    result.kind = ResultKind::Completion;
                }
            } else {
                result.code = sendSignal(job.id, job.signals[i]);
            }
            previousEnd = millis();
            previousLocal = local;
            attempted = true;
            if (!result.error.retried) {
                result.error.elapsedMs = previousEnd - started;
                result.error.code = result.code;
            }
            if (result.code < 200 || result.code >= 300) break;
            ++result.completed;
            progress[index(job.id)].store(result.completed);
        }
        xQueueSend(results, &result, portMAX_DELAY);
    }
}

void button(int x, int y, int width, const char* label, uint32_t color = TFT_DARKGREY) {
    auto& d = drawingSurface();
    uint32_t background = busy[selected] ? TFT_DARKGREY : color;
    d.fillSmoothRoundRect(x, y, width, 31, 4, background);
    d.setTextColor(TFT_WHITE, background);
    d.drawString(label, x + width / 2, y + 15);
}

bool enqueue(const Job& job) {
    int n = index(job.id);
    auto& notice = notices[n];
    if (busy[n]) { notice = "送信中：完了後に再操作してください"; return false; }
    if (!requests || !results) { notice = "送信機能を開始できません"; return false; }
    bool needsCloud = false;
    for (int i = 0; i < job.count; ++i) {
        bool local = job.id == Id::Living && isAdjustment(job.signals[i]);
        if (local && (!REMO_LOCAL_HOST[0] || !localPayload(job.signals[i])[0])) {
            notice = "ローカルIR設定を確認してください"; return false;
        }
        if (!local) needsCloud = true;
    }
    if (needsCloud && !configured(job.id)) { notice = "Remoの設定を確認してください"; return false; }
    if (WiFi.status() != WL_CONNECTED) { notice = "Wi-Fi未接続です"; return false; }
    if (needsCloud && time(nullptr) < 1704067200) { notice = "時刻同期待ち：しばらくして再操作"; return false; }
    if (!prepareLightState(job.id, states[n], normal[n], job)) {
        notice = "状態保存失敗：送信を中止しました"; return false;
    }
    if (xQueueSend(requests, &job, 0) != pdTRUE) {
        saveLightState(job.id, states[n], normal[n]);
        notice = "送信待ちです"; return false;
    }
    busy[n] = true;
    total[n] = job.count;
    progress[n].store(0);
    notice = "送信中";
    return true;
}

void start(Signal signal, int count = 1, int syncLevel = -1) {
    Job job;
    job.id = selectedId();
    automationManual(job.id);
    job.count = count;
    job.syncLevel = syncLevel;
    for (int i = 0; i < count; ++i) job.signals[i] = signal;
    enqueue(job);
}

void handleButton(int column, int row) {
    auto& estimated = states[selected];
    auto& notice = notices[selected];
    if (row == 0) requestLighting(column == 0 ? Power::On : column == 1 ? Power::Night : Power::Off,
                                  -1, selectedId());
    else if (selected == 0) {
        if (row == 1 && column == 2) start(Signal::Cycle);
        else if (row == 2) {
            start(Signal::Up, kSyncPresses, kMaxStep);
            if (busy[0]) { estimated.power = Power::On; estimated.brightness = -1; }
        } else if (row == 1) {
            if (estimated.power != Power::On) notice = "点灯状態に合わせてから調光してください";
            else start(column == 0 ? Signal::Down : Signal::Up);
        }
    }
}


}  // namespace

namespace {
String footerClock() {
    time_t now=time(nullptr);
    if (now < 1704067200) return "--:--";
    now += 9 * 3600;
    struct tm local;
    gmtime_r(&now,&local);
    char text[6]; strftime(text,sizeof(text),"%H:%M",&local);
    return text;
}
void drawFooter(String message) {
    auto& d=drawingSurface();
    constexpr uint32_t bg=0x111e1c, accent=0xc8dda7, muted=0x95aba0;
    d.setFont(ui::small());
    d.setTextSize(1);
    String clock=footerClock();
    // Give long messages the entire footer instead of abbreviating them.
    int messageWidth=d.textWidth(message);
    d.setFont(ui::large());
    int clockWidth=d.textWidth(clock);
    d.setFont(ui::small());
    bool showClock=messageWidth+clockWidth+8<=300;
    d.drawFastHLine(10,219,300,uint32_t{0x25302c});
    d.setTextDatum(middle_left); d.setTextColor(accent,bg);
    d.drawString(message,10,230);
    if (showClock) {
        d.setFont(ui::large());
        d.setTextDatum(middle_right); d.setTextColor(muted,bg);
        d.drawString(clock,310,230);
    }
    d.setFont(ui::small());
    d.setTextDatum(middle_center);
}
}

void redrawLighting() {
    auto& d = drawingSurface();
    constexpr uint32_t bg = 0x111e1c, surface = 0x233630, accent = 0xc8dda7;
    constexpr uint32_t text = 0xe9f0e9, muted = 0x95aba0, selectedBg = 0x30434c;
    d.fillScreen(bg);
    d.setTextSize(1);
    d.setFont(ui::small());
    d.setTextDatum(middle_center);
    auto label = [&](const String& value, int x, int y, uint32_t color = 0xe9f0e9,
                     uint32_t background = 0x111e1c) {
        d.setTextColor(color, background);
        d.drawString(value, x, y);
    };
    struct ControlPalette { uint32_t panel, button, active, text, ink, caption; };
    constexpr ControlPalette powerColors{0x1c3028, 0x29443a, 0xb9d7bc, 0xdeebe0, 0x14271b, 0xa7baac};
    constexpr ControlPalette brightnessColors{0x2e291e, 0x493c2a, 0xead09c, 0xeadfc9, 0x2c2619, 0xb9ad96};
    constexpr ControlPalette utilityColors{0x1e292f, 0x29383e, 0x8fa9b6, 0xc0d0d7, 0x142127, 0xa0b0b8};
    auto control = [&](int x, int y, int w, int h, const String& value,
                       bool active = false, bool secondary = false, const String& hint = "",
                       const ControlPalette* palette = nullptr) {
        uint32_t fill = palette ? (active ? palette->active : palette->button) :
                        secondary ? 0x1b2b26 : active ? accent : surface;
        d.fillSmoothRoundRect(x, y, w, h, 5, fill);
        const bool sending = page == Page::Remote && busy[selected];
        d.setTextColor(active ? (palette ? palette->ink : bg) : sending ? muted :
                       palette ? palette->text : secondary ? 0xa7baac : text, fill);
        d.setFont(ui::large());
        d.drawString(value, x + w / 2, y + h / 2 - (hint.length() ? 7 : 0));
        d.setFont(ui::small());
        if (hint.length()) {
            d.setTextColor(palette ? palette->caption : muted);
            d.drawString(hint, x + w / 2, y + h / 2 + 9);
        }
    };
    const char* tabs[] = {"Muse", "環境", "自動制御", "リモコン"};
    for (int n = 0; n < 4; ++n) {
        const bool active = static_cast<int>(page) == n;
        d.fillSmoothRoundRect(8 + n * tabWidth, 8, tabWidth - 4, 26, 6, active ? selectedBg : bg);
        d.setTextColor(active ? text : muted, active ? selectedBg : bg);
        d.drawString(tabs[n], 40 + n * tabWidth, 21);
    }
    bool connected = WiFi.status() == WL_CONNECTED;
    ui::wifi(d, connected);
    if (page == Page::Muse) {
        drawFooter(muse_dashboard::draw(d));
        if (canvasReady) canvas.pushSprite(0, 0);
        return;
    }
    if (page == Page::Environment) {
        drawFooter(drawEnvironmentGraph(d, environment, environmentCode, connected, environmentBrightness));
        if (canvasReady) canvas.pushSprite(0, 0);
        return;
    }
    if (page == Page::Automation) {
        const auto& cfg = automationSettings();
        const int values[] = {cfg.wake, cfg.work, cfg.bed};
        const char* names[] = {"起床", "終業", "就寝"};
        if (editingAutomationTimes) {
            control(8, 43, 80, 29, "戻る");
            d.setFont(ui::large());
            label("時刻設定", 160, 57, text, bg);
            for (int i=0; i<3; ++i) {
                const int y=82+i*44;
                constexpr uint32_t rowBg = 0x1d2b2a;
                d.fillSmoothRoundRect(8, y-4, 304, 40, 6, rowBg);
                d.setFont(ui::large());
                label(names[i], 33, y+16, text, rowBg);
                d.setFont(ui::small());
                control(80,y,48,32,"−");
                char value[8]; snprintf(value,sizeof(value),"%02d:%02d",values[i]/60,values[i]%60);
                d.setFont(ui::large());
                label(value,192,y+16,text,rowBg);
                d.setFont(ui::small());
                control(264,y,48,32,"＋");
            }
        } else {
            control(8, 43, 304, 29, cfg.enabled ? "自動制御：有効" : "自動制御：無効", cfg.enabled);
            d.setFont(ui::large());
            for (int i=0; i<3; ++i) {
                char summary[24];
                snprintf(summary, sizeof(summary), "%s %02d:%02d", names[i], values[i]/60, values[i]%60);
                label(summary, 58+i*102, 92, text, bg);
            }
            d.setFont(ui::small());
            control(8, 111, 304, 35, "時刻設定");
            control(8, 154, 304, 42, "現在の時刻に合わせる");
            label(automationNext(), 160, 210, muted, bg);
        }
        drawFooter(automationStatus());
        if (canvasReady) canvas.pushSprite(0,0);
        return;
    }
    // Room navigation stays enabled while either light is sending.
    d.fillSmoothRoundRect(8, 42, 304, 28, 6, uint32_t{0x1b2b26});
    for (int n = 0; n < 2; ++n) {
        const uint32_t fill = selected == n ? selectedBg : uint32_t{0x1b2b26};
        d.fillSmoothRoundRect(10 + n * 154, 44, 146, 24, 5, fill);
        d.setTextColor(selected == n ? text : muted, fill);
        d.drawString(n == 0 ? "キッチン" : "リビング", 83 + n * 154, 56);
    }
    const auto& state = states[selected];
    d.fillSmoothRoundRect(8, 76, 304, 34, 7, powerColors.panel);
    for (int i = 0; i < 3; ++i) {
        Power power = i == 0 ? Power::On : i == 1 ? Power::Night : Power::Off;
        control(12 + i * 100, 80, 96, 26,
                i == 0 ? "点灯" : i == 1 ? "常夜灯" : "消灯", state.power == power, false, "", &powerColors);
    }
    if (selected == 0) {
        d.fillSmoothRoundRect(8, 116, 304, 44, 7, brightnessColors.panel);
        for (int i = 0; i < 5; ++i) {
            control(12 + i * 60, 120, 56, 36, String((i + 1) * 20) + "%", state.brightness == i,
                    false, "", &brightnessColors);
        }
        d.fillSmoothRoundRect(8, 174, 304, 42, 7, utilityColors.panel);
        control(12, 178, 184, 34, "キャリブレーション", false, true, "点灯中に押す", &utilityColors);
        control(200, 178, 108, 34, "電源ボタン", false, true, "", &utilityColors);
    } else {
        constexpr uint32_t colors[] = {0xffbd6b, 0xffd08c, 0xffdfb0, 0xffeacb, 0xfff2e3, 0xf4f8ff};
        d.fillSmoothRoundRect(8, 116, 304, 32, 7, brightnessColors.panel);
        d.fillSmoothRoundRect(8, 154, 304, 32, 7, uint32_t{0x242b32});
        for (int i = 0; i < 6; ++i) {
            int x = 12 + i * 50;
            control(x, 120, 46, 24, String(i * 20) + "%", state.brightness == i, false, "", &brightnessColors);
            if (state.color == i) {
                d.fillSmoothRoundRect(x, 158, 46, 24, 4, accent);
                d.fillSmoothRoundRect(x + 1, 159, 44, 22, 3, bg);
                d.fillSmoothRoundRect(x + 2, 160, 42, 20, 2, colors[i]);
                d.drawSmoothLine(x + 15, 169, x + 19, 173, bg);
                d.drawSmoothLine(x + 19, 173, x + 26, 165, bg);
            } else {
                d.fillSmoothRoundRect(x, 158, 46, 24, 4, colors[i]);
            }
        }
        d.fillSmoothRoundRect(8, 192, 304, 26, 7, utilityColors.panel);
        control(12, 194, 144, 22, "全灯", false, false, "", &utilityColors);
        control(164, 194, 144, 22, "普段", false, false, "", &utilityColors);
    }
    String notice = busy[selected] ? String("送信中 ") + progress[selected].load() + " / " + total[selected] : notices[selected];
    drawFooter(notice);
    if (canvasReady) canvas.pushSprite(0, 0);
}

void beginLighting() {
    beginLightStorage();
    if (REMO_ACCESS_TOKEN[0] && REMO_ENVIRONMENT_NAME[0]) {
        beginEnvironmentHistory();
        environmentResults = xQueueCreate(1, sizeof(EnvironmentSample));
        if (!environmentResults) environmentCode = -105;
    } else {
        environmentCode = kEnvironmentUnconfigured;
    }
    for (int n = 0; n < 2; ++n) {
        const bool restored = loadLightState(static_cast<Id>(n), states[n], normal[n]);
        if (restored)
            notices[n] = "保存した推定状態を復元しました";
        Serial.printf("LIGHT_STATE_RESTORE: device=%d restored=%d power=%d brightness=%d color=%d normal=%d\n",
                      n, restored, static_cast<int>(states[n].power), states[n].brightness,
                      states[n].color, normal[n]);
    }
    canvas.setColorDepth(16);
    canvasReady = canvas.createSprite(M5.Display.width(), M5.Display.height()) != nullptr;
    requests = xQueueCreate(2, sizeof(Job));
    results = xQueueCreate(2, sizeof(Result));
    if (!requests || !results ||
        xTaskCreate(senderTask, "remo", 12288, nullptr, 1, nullptr) != pdPASS) {
        requests = nullptr;
        environmentCode = -105;
        notices[0] = notices[1] = "送信機能を開始できません";
    }
    muse_dashboard::begin();
    redrawLighting();
    Serial.printf("LIGHTING_READY: kitchen=%d living=%d\n", configured(Id::Kitchen), configured(Id::Living));
    Serial.printf("LOCAL_IR_READY: %d\n", REMO_LOCAL_HOST[0] && REMO_LOCAL_UP[0] && REMO_LOCAL_DOWN[0] && REMO_LOCAL_WARM[0] && REMO_LOCAL_COOL[0]);
}

void showAutomationOutcome(light::Id id, bool issue, bool recovered) {
    automationIssues[index(id)] = issue;
    if (issue) {
        page = Page::Automation;
        editingAutomationTimes = false;
    } else if (recovered && !automationIssues[0] && !automationIssues[1]) {
        page = Page::Muse;
        editingAutomationTimes = false;
    }
}

void updateLighting() {
    EnvironmentSample sample;
    if (environmentResults && xQueueReceive(environmentResults, &sample, 0) == pdTRUE) {
        environmentCode = sample.code;
        if (sample.code == 200) {
            environment = sample;
            acceptEnvironmentSample(sample, time(nullptr));
        }
        if (page == Page::Environment) redrawLighting();
    }
    if (environmentResults && updateEnvironmentHistory(time(nullptr)) && page == Page::Environment) redrawLighting();
    const bool museChanged = muse_dashboard::update(!busy[0] && !busy[1]);
    static String lastClock;
    String clock=footerClock();
    if (clock!=lastClock || (museChanged && page==Page::Muse)) { lastClock=clock; redrawLighting(); }
    Result result;
    if (results && xQueueReceive(results, &result, 0) == pdTRUE) {
        if (result.kind == ResultKind::RetryLog) {
            saveLightingError(result.error);
            return;
        }
        if (result.kind == ResultKind::RetryPending) {
            automationRetrying(result.job.id);
            redrawLighting();
            return;
        }
        int n = index(result.job.id);
        auto& estimated = states[n];
        for (int i = 0; i < result.completed; ++i) {
            if (n == 0) apply(estimated, result.job.signals[i]);
            else light::applyLiving(estimated, result.job.signals[i]);
        }
        if (result.completed == result.job.count) {
            if (result.job.syncLevel >= 0) estimated.brightness = result.job.syncLevel;
            if (result.job.syncColor >= 0) estimated.color = result.job.syncColor;
            if (n == 1 && result.completed > 0) normal[1] = (!result.job.fromMuse || result.completed == 1) &&
                (result.job.signals[0] == Signal::On || result.job.signals[0] == Signal::Normal);
            notices[n] = "送信完了";
        } else {
            if (!result.error.retried) saveLightingError(result.error);
            Signal failed = result.job.signals[result.completed];
            if (n == 0) uncertain(estimated, failed);
            else {
                uncertainLiving(estimated, failed);
                normal[1] = false;
            }
            notices[n] = result.code == HTTPC_ERROR_READ_TIMEOUT ? "応答時間切れ：実際の照明を確認" :
                result.code == 429 ? "送信制限：5分待ってから再操作" :
                "送信失敗 " + String(result.code) + "：実際の照明を確認";
        }
        const bool saved = saveLightState(result.job.id, estimated, normal[n]);
        if (!saved)
            notices[n] = "状態保存失敗：再起動後は一部未確認";
        Serial.printf("LIGHT_STATE_SAVE: device=%d saved=%d power=%d brightness=%d color=%d normal=%d\n",
                      n, saved, static_cast<int>(estimated.power), estimated.brightness,
                      estimated.color, normal[n]);
        Serial.printf("REMO_RESULT: device=%d completed=%d/%d code=%d\n", n, result.completed, result.job.count, result.code);
        if (result.job.automatic) automationResult(result.job.id, result.completed == result.job.count && saved, result.retriedAny);
        busy[n] = false;
        finishMuse(result.job.id, result.completed == result.job.count, saved);
        redrawLighting();
    }
    static int lastProgress[2] = {-1, -1};
    if (page == Page::Remote && busy[selected] && progress[selected].load() != lastProgress[selected]) {
        lastProgress[selected] = progress[selected].load();
        redrawLighting();
    }
    const auto touch = M5.Touch.getDetail();
    const uint32_t now = millis();
    static bool touched = false, dimmed = false;
    if (touch.isPressed() || touch.wasPressed()) {
        touched = true;
        lastTouchAt = now;
    }
    if (now-lastTouchAt >= kReturnToMuseMs) touched = false;
    const bool dim = habits::dim(time(nullptr), automationSettings().wake, touched);
    if (dim != dimmed) {
        dimmed = dim;
        M5.Display.setBrightness(dim ? 24 : 128);
    }
    if (page != Page::Muse && !automationIssues[0] && !automationIssues[1] &&
        now - lastTouchAt >= kReturnToMuseMs) {
        page = Page::Muse;
        editingAutomationTimes = false;
        redrawLighting();
    }
    if (!touch.wasPressed()) return;
    // CoreS3 SE's touch panel extends 40 pixels below the visible LCD.
    if (touch.y >= 240 && touch.y < 280 && touch.x >= 0 && touch.x < 320) {
        page = navigation::stripTarget(page, touch.x);
        editingAutomationTimes = false;
        redrawLighting();
        return;
    }
    if (touch.y >= 8 && touch.y < 34 && touch.x >= 8 && touch.x < 280) {
        const Page target = static_cast<Page>((touch.x - 8) / tabWidth);
        if (page == Page::Muse && target == Page::Muse) muse_dashboard::onTabPress();
        page = target;
        editingAutomationTimes = false;
        redrawLighting();
        return;
    }
    if (page == Page::Muse) return;
    if (page == Page::Automation) {
        if (touch.x < 8 || touch.x >= 312) return;
        if (editingAutomationTimes) {
            if (touch.x < 88 && touch.y >= 43 && touch.y < 72) editingAutomationTimes = false;
            for (int i=0; i<3; ++i) {
                if (touch.y < 82+i*44 || touch.y >= 114+i*44) continue;
                if (touch.x >= 80 && touch.x < 128) changeAutomation(i+1,-1);
                if (touch.x >= 264) changeAutomation(i+1,1);
            }
        } else if (touch.y >= 43 && touch.y < 72) {
            changeAutomation(0,0);
        } else if (touch.y >= 111 && touch.y < 146) {
            editingAutomationTimes = true;
        } else if (touch.y >= 154 && touch.y < 196) {
            applyCurrentAutomation();
        }
        redrawLighting();
        return;
    }
    if (page == Page::Environment) {
        if (touch.y >= 42 && touch.y < 108 && touch.x >= 8 && touch.x < 312) {
            environmentBrightness = touch.x >= 163;
            redrawLighting();
        }
        return;
    }
    if (touch.y >= 42 && touch.y < 70 && touch.x >= 8 && touch.x < 312) {
        selected = touch.x < 160 ? 0 : 1;
        redrawLighting();
        return;
    }
    if (busy[selected]) return;
    auto inside = [&](int x, int y, int w, int h) {
        return touch.x >= x && touch.x < x + w && touch.y >= y && touch.y < y + h;
    };
    for (int i = 0; i < 3; ++i) {
        if (inside(12 + i * 100, 76, 96, 34)) {
            requestLighting(i == 0 ? Power::On : i == 1 ? Power::Night : Power::Off, -1, selectedId());
        }
    }
    if (selected == 1) {
        for (int i = 0; i < 6; ++i) {
            if (inside(12 + i * 50, 116, 46, 32)) requestLivingPercent(Axis::Brightness, i);
            if (inside(12 + i * 50, 154, 46, 32)) requestLivingPercent(Axis::Color, i);
        }
        if (inside(12, 192, 144, 26)) start(Signal::Full);
        if (inside(164, 192, 144, 26)) start(Signal::Normal);
    } else {
        for (int i = 0; i < 5; ++i) {
            if (!inside(12 + i * 60, 116, 56, 44)) continue;
            if (states[0].power != Power::On) notices[0] = "点灯状態に合わせてから調光してください";
            else requestLighting(Power::On, i, Id::Kitchen);
        }
        if (inside(12, 174, 184, 42)) handleButton(0, 2);
        if (inside(200, 174, 108, 42)) handleButton(2, 1);
    }
    redrawLighting();
}

bool requestLivingPercent(Axis axis, int step) {
    automationManual(Id::Living);
    Plan plan = planLivingAxis(states[1], axis, step);
    bool accepted = false;
    if (busy[1]) notices[1] = "送信中：完了後に再操作してください";
    else if (!plan.valid) notices[1] = "指定は0〜100%の20%刻みです";
    else if (plan.count == 0) { notices[1] = "推定では既にその値です"; accepted = true; }
    else {
        Job job;
        static_cast<Plan&>(job) = plan;
        job.id = Id::Living;
        accepted = enqueue(job);
    }
    redrawLighting();
    return accepted;
}

light::State getLightingState(Id id) { return states[index(id)]; }
bool isLightingBusy(Id id) { return busy[index(id)]; }

bool requestLighting(Power power, int brightness, Id id) {
    automationManual(id);
    int n = index(id);
    Plan plan = n == 0 ? light::planTarget(states[n], power, brightness) :
                        light::planLiving(states[n], power, brightness);
    bool accepted = false;
    if (busy[n]) notices[n] = "送信中：完了後に再操作してください";
    else if (!plan.valid) notices[n] = n == 0 ? "点灯中にキャリブレーションを押す" : "明るさの段階数を設定してください";
    else if (plan.count == 0) { notices[n] = "推定では既にその状態です"; accepted = true; }
    else {
        Job job;
        static_cast<Plan&>(job) = plan;
        job.id = id;
        accepted = enqueue(job);
    }
    redrawLighting();
    return accepted;
}

// Build one atomic job so another producer cannot interleave a preset and its adjustments.
bool requestAutomaticLighting(Id id, Power power, int brightness, int color,
                              bool full, bool restore, int savedBrightness, int savedColor) {
    int n=index(id);
    if (busy[n]) return false;
    Job job; job.id=id; job.automatic=true;
    static_cast<Plan&>(job)=automation::plan(id,states[n],power,brightness,color,
                                           full,restore,savedBrightness,savedColor);
    if (!job.valid) { notices[n]="自動制御：点灯中にキャリブレーション"; redrawLighting(); return false; }
    if (!job.count) return true;
    bool accepted=enqueue(job);
    redrawLighting();
    return accepted;
}



#ifdef REMO_PROBE_TEST
bool requestBoundaryProbe(light::Signal signal) {
    const auto state = getLightingState(light::Id::Living);
    if (state.power != light::Power::On || isLightingBusy(light::Id::Kitchen) ||
        (signal == light::Signal::Down && state.brightness < 0)) return false;
    Job job;
    job.id = light::Id::Living;
    job.signals[job.count++] = signal;
    return enqueue(job);
}
#endif

bool submitMusePlan(Id id, const Plan& plan) {
    Job job;
    static_cast<Plan&>(job) = plan;
    job.id = id;
    job.fromMuse = true;
    if (plan.count && !enqueue(job)) return false;
    automationManual(id);
    if (id == Id::Kitchen && plan.syncLevel >= 0) {
        states[0].power = Power::On;
        states[0].brightness = -1;
    }
    redrawLighting();
    return true;
}

bool correctLighting(Id id, const State& state) {
    int n = index(id);
    if (busy[n] || !saveLightState(id, state, false)) return false;
    automationManual(id);
    states[n] = state;
    normal[n] = false;
    notices[n] = "推定状態を補正しました";
    redrawLighting();
    return true;
}
