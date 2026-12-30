#pragma once
#include <ArduinoJson.h>
#include <ctime>
#include <cstring>
#include <cstdint>

namespace habits {
constexpr size_t limit = 4096;
constexpr int jst = 9 * 3600;
enum class Status : uint8_t { Unknown, Pending, Done, Rest, Skipped };
struct Day {
    int date = 0; // Days since epoch in Japan. Zero means unavailable.
    int updated = -1; // Seconds since local midnight.
    Status states[3]{};
    char details[3][193]{};
    int next = -1;
    char reminder[193]{};
};

inline int today(time_t now) {
    return now < 1704067200 ? 0 : (int64_t(now) + jst) / 86400;
}
inline int minute(time_t now) {
    return (int64_t(now) + jst) / 60 % 1440;
}
inline bool dim(time_t now, int wake, bool active) {
    return today(now) && !active && (minute(now) >= 1380 || minute(now) < wake);
}
inline bool sameDate(const char* value, int day) {
    time_t t = int64_t(day) * 86400;
    tm date{};
    char buf[11];
    return gmtime_r(&t, &date) && strftime(buf, sizeof(buf), "%Y-%m-%d", &date)
           && !strncmp(value, buf, 10);
}
inline int pair(const char* s) {
    return s[0] >= '0' && s[0] <= '9' && s[1] >= '0' && s[1] <= '9'
        ? (s[0]-'0')*10 + s[1]-'0' : -1;
}
inline int hhmm(const char* s) {
    int h = pair(s), m = pair(s+3);
    return h >= 0 && h < 24 && s[2] == ':' && m >= 0 && m < 60 ? h*60+m : -1;
}
// Accept ISO timestamps with second precision and a numeric offset or Z.
inline int updatedAt(const char* s, int day) {
    const size_t len = strlen(s);
    if ((len != 20 && len != 25) || s[10]!='T' || s[16]!=':') return -1;
    int offset = 0;
    if (len == 20) {
        if (s[19]!='Z') return -1;
    } else {
        if (s[19]!='+' && s[19]!='-') return -1;
        offset = hhmm(s+20);
        if (offset < 0 || offset > 14*60) return -1;
        if (s[19]=='-') offset = -offset;
    }
    int m = hhmm(s+11), sec = pair(s+17);
    if (m < 0 || sec < 0 || sec >= 60) return -1;
    int local = (m-offset)*60 + sec + jst;
    int delta = local / 86400 - (local < 0 ? 1 : 0);
    return sameDate(s, day-delta) ? local - delta*86400 : -1;
}

inline bool copyText(JsonVariantConst v, char (&out)[193]) {
    if (!v.is<const char*>()) return false;
    JsonString str = v.as<JsonString>();
    if (str.size() >= sizeof(out) || strlen(str.c_str()) != str.size()) return false;
    for (size_t i=0; i<str.size(); ++i) {
        uint8_t c = str.c_str()[i];
        if (c < 32 || c == 127 || c >= 240) return false;
    }
    memcpy(out, str.c_str(), str.size()+1);
    return true;
}

inline bool parse(const char* body, size_t len, time_t now, Day& out) {
    if (!today(now) || !len || len > limit || memchr(body, 0, len)) return false;
    DynamicJsonDocument doc(8192);
    if (deserializeJson(doc, body, len, DeserializationOption::NestingLimit(4))) return false;
    Day result;
    result.date = today(now);
    const char* date = doc["date"] | "";
    if (strlen(date)!=10 || !sameDate(date, result.date)) return false;
    result.updated = updatedAt(doc["updated_at"] | "", result.date);
    if (result.updated < 0 || result.updated > (int64_t(now)+jst)%86400 + 60) return false;
    JsonArrayConst rows = doc["habits"].as<JsonArrayConst>();
    if (rows.size()!=3) return false;
    for (JsonObjectConst row : rows) {
        int i = row["key"]=="cleaning" ? 0 : row["key"]=="exercise" ? 1 :
                row["key"]=="duolingo" ? 2 : -1;
        if (i<0 || result.states[i]!=Status::Unknown) return false;
        if (row["state"]=="pending") result.states[i]=Status::Pending;
        else if (row["state"]=="done") result.states[i]=Status::Done;
        else if (row["state"]=="rest") result.states[i]=Status::Rest;
        else if (row["state"]=="skipped") result.states[i]=Status::Skipped;
        else return false;
        if (!row["detail"].isNull() && !copyText(row["detail"], result.details[i])) return false;
    }
    if (!doc.containsKey("next")) return false;
    if (!doc["next"].isNull()) {
        const char* t = doc["next"]["time"] | "";
        if (strlen(t)!=5 || (result.next=hhmm(t))<0 ||
            !copyText(doc["next"]["label"], result.reminder) || !result.reminder[0]) return false;
    }
    out = result;
    return true;
}

struct Cache {
    Day value;
    bool failed = false;
    void expire(int day) {
        if (value.date != day) value = Day{};
    }
    void receive(const Day& incoming, int day) {
        expire(day);
        failed = !day || incoming.date != day || incoming.updated < value.updated;
        if (!failed) value = incoming;
    }
};
}
