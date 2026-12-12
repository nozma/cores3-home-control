#include <WebServer.h>
#include "muse_api.h"
#include "muse_model.h"
#include "lighting.h"
#include "auto_control.h"
#if __has_include("muse_secrets.h")
#include "muse_secrets.h"
#else
#include "muse_secrets.example.h"
#endif

namespace {
using light::Id;
// WebServer releases its client after dispatch. Keep a shared socket per queued light.
WiFiClient waiting[2];

void sendJson(WebServer& server, const JsonDocument& doc) {
    String body;
    serializeJson(doc, body);
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", body);
}

void error(WebServer& server, int status, const char* reason) {
    server.send(status, "application/json", String("{\"error\":\"") + reason + "\"}");
}

String clockText(int minute) {
    char buf[12];
    snprintf(buf, sizeof(buf), "%02d:%02d", minute / 60, minute % 60);
    return String(buf);
}

void describe(JsonObject out, Id id) {
    muse::describe(out, id, getLightingState(id), isLightingBusy(id));
}

void state(WebServer& server) {
    DynamicJsonDocument doc(1536);
    describe(doc.createNestedObject("kitchen"), Id::Kitchen);
    describe(doc.createNestedObject("living"), Id::Living);
    const auto& s = automationSettings();
    auto a = doc.createNestedObject("automation");
    a["enabled"] = s.enabled;
    a["wake"] = clockText(s.wake);
    a["work"] = clockText(s.work);
    a["bed"] = clockText(s.bed);
    a["next"] = nullptr;
    doc["nowJst"] = nullptr;
    const auto t = time(nullptr);
    if (t >= 1704067200) {
        const int64_t now = (int64_t(t) + 9 * 3600) / 60;
        doc["nowJst"] = clockText(now % 1440);
        const auto next = nextAutomationMinute(now);
        if (next >= 0) {
            const int m = next % 1440;
            auto event = a.createNestedObject("next");
            event["time"] = clockText(m);
            event["daysAhead"] = next / 1440 - now / 1440;
            const char* actions[] = {"off", "wake_ramp", "full", "evening", "dim", "night"};
            event["action"] = automation::kitchenBedtimeNight(s, m) ?
                "kitchen_night_living_min" : actions[static_cast<int>(automation::phase(s, m))];
        }
    }
    sendJson(server, doc);
}
}

void handleMuse(WebServer& server) {
    if (!MUSE_API_KEY[0] && !MUSE_ALLOW_UNAUTHENTICATED) return error(server, 403, "disabled");
    if (MUSE_API_KEY[0] && server.header("X-API-Key") != MUSE_API_KEY)
        return error(server, 401, "unauthorized");
    const String uri = server.uri();
    if (uri == "/muse/v1/state") {
        if (server.method() != HTTP_GET) return error(server, 405, "method");
        return state(server);
    }
    const String root = "/muse/v1/lights/";
    if (!uri.startsWith(root)) return error(server, 404, "path");
    const String path = uri.substring(root.length());
    const int slash = path.indexOf('/');
    const String room = slash < 0 ? path : path.substring(0, slash);
    const String suffix = slash < 0 ? String() : path.substring(slash);
    const bool sync = suffix == "/sync-state";
    const bool calibrate = suffix == "/calibrate";
    if ((room != "living" && room != "kitchen") || (suffix.length() && !sync && !calibrate))
        return error(server, 404, "path");
    if (server.method() != HTTP_POST) return error(server, 405, "method");
    const Id id = room == "living" ? Id::Living : Id::Kitchen;
    if (isLightingBusy(id)) return error(server, 409, "busy");
    muse::Command cmd;
    const String body = server.arg("plain");
    if (!calibrate || body.length()) {
        StaticJsonDocument<512> input;
        if (!server.header("Content-Type").startsWith("application/json") ||
            body.length() > 512 || deserializeJson(input, body) || !input.is<JsonObject>() ||
            (calibrate ? input.size() != 0 : !muse::parse(input.as<JsonObjectConst>(), id, sync, cmd)))
            return error(server, 400, "invalid_request");
    }
    const auto before = getLightingState(id);
    if (sync) {
        if (!correctLighting(id, muse::corrected(before, cmd))) return error(server, 500, "storage");
    } else {
        const auto plan = calibrate ? muse::calibration(id) : muse::operation(id, before, cmd);
        if (!plan.valid) return error(server, 409, "unconfirmed");
        if (!submitMusePlan(id, plan)) return error(server, 503, "unavailable");
        if (plan.count) {
            waiting[static_cast<int>(id)] = server.client();
            return;
        }
    }
    StaticJsonDocument<384> doc;
    describe(doc.createNestedObject("state"), id);
    doc["sent"] = false;
    sendJson(server, doc);
}

void finishMuse(light::Id id, bool success, bool saved) {
    auto& client = waiting[static_cast<int>(id)];
    if (client.connected()) {
        StaticJsonDocument<512> doc;
        describe(doc.createNestedObject("state"), id);
        doc["sent"] = success;
        doc["saved"] = saved;
        if (!success) doc["error"] = "transmission";
        else if (!saved) doc["error"] = "storage";
        const char* status = !success ? "502 Bad Gateway" :
                             !saved ? "500 Internal Server Error" : "200 OK";
        String body;
        serializeJson(doc, body);
        client.printf("HTTP/1.1 %s\r\nContent-Type: application/json\r\n"
                      "Connection: close\r\nContent-Length: %u\r\n\r\n%s",
                      status, unsigned(body.length()), body.c_str());
    }
    client.stop();
}
