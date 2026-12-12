#include <M5Unified.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include "lighting.h"
#include "auto_control.h"
#include "alexa_control.h"
#include "error_log.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

namespace {
constexpr uint32_t kConnectTimeoutMs = 15000;
constexpr uint32_t kRetryDelayMs = 5000;
enum class ConnectionState { Unconfigured, Connecting, Connected, Disconnected };
ConnectionState state = ConnectionState::Unconfigured;
uint32_t stateSince = 0;
bool mdnsActive = false;
uint32_t lastMdnsAttempt = 0;

void drawStatus() {
    redrawLighting();
}

void setState(ConnectionState next) {
    state = next;
    stateSince = millis();
    // Do not log SSIDs or passwords.
    Serial.printf("WIFI_STATE: %s\n",
                  next == ConnectionState::Connected ? "connected" :
                  next == ConnectionState::Connecting ? "connecting" :
                  next == ConnectionState::Disconnected ? "disconnected" : "unconfigured");
    drawStatus();
}

void startConnection() {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    setState(ConnectionState::Connecting);
}
}  // namespace

void setup() {
    auto config = M5.config();
    config.serial_baudrate = 115200;
    config.internal_mic = false;
    config.internal_spk = false;
    M5.begin(config);
    beginErrorLog();

    M5.Display.setRotation(1);
    M5.Display.setBrightness(128);
    beginLighting();
    beginAutomation();
    if (WIFI_SSID[0] == '\0') {
        setState(ConnectionState::Unconfigured);
        return;
    }
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    // Reconnect explicitly so failures also have a bounded retry interval.
    WiFi.setAutoReconnect(false);
    startConnection();
}

void loop() {
    M5.update();
    const uint32_t now = millis();
    if (state != ConnectionState::Unconfigured) {
        if (WiFi.status() == WL_CONNECTED) {
            if (state != ConnectionState::Connected) {
                setState(ConnectionState::Connected);
                lastMdnsAttempt = now - kRetryDelayMs;
            }
            if (!mdnsActive && now - lastMdnsAttempt >= kRetryDelayMs) {
                lastMdnsAttempt = now;
                mdnsActive = MDNS.begin("cores3-home");
                if (!mdnsActive) MDNS.end();
            }
        } else if (state == ConnectionState::Connected ||
                   (state == ConnectionState::Connecting && now - stateSince >= kConnectTimeoutMs)) {
            if (mdnsActive) {
                MDNS.end();
                mdnsActive = false;
            }
            WiFi.disconnect();
            setState(ConnectionState::Disconnected);
        } else if (state == ConnectionState::Disconnected && now - stateSince >= kRetryDelayMs) {
            startConnection();
        }
    }
    updateLighting();
    updateAlexa();
    updateAutomation();
    updateErrorLogConsole();
    delay(20);
}
