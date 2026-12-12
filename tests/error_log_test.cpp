#include <cassert>
#include "../src/error_log.cpp"

void command(const std::string& input) {
    Serial.output.clear(); Serial.input = input;
    while (Serial.available()) updateErrorLogConsole();
}
int main() {
    beginErrorLog();
    command("errorlog\r\n");
    assert(Serial.output.find("count=0") != std::string::npos);
    LightingError r;
    r.code = 200;
    saveLightingError(r);
    assert(newest == 0);
    r.code = 400;
    for (unsigned i = 1; i <= 25; ++i) { r.uptimeMs = i; saveLightingError(r); }
    command("errorlog\n");
    assert(Serial.output.find("count=20") != std::string::npos);
    assert(Serial.output.find("seq=5 ") == std::string::npos);
    assert(Serial.output.find("seq=6 ") != std::string::npos);
    assert(Serial.output.find("seq=25 ") != std::string::npos);
    // Simulate loss of all volatile log state at reboot, preserving NVS.
    newest = 0; count = 0; ready = false;
    beginErrorLog();
    assert(newest == 25 && count == 20);
    r.code = -11;
    r.timing = {19, 5564, 2060, false};
    r.automatic = true;
    r.previousLocal = 0;
    saveLightingError(r);
    assert(newest == 26);
    fakeWriteFailure = true;
    saveLightingError(r);
    assert(newest == 26);
    fakeWriteFailure = false;
    command(std::string(30, 'x') + "errorlog\n");
    assert(Serial.output.empty());
    command("errorlog\n");
    assert(Serial.output.find("seq=26 ") != std::string::npos);
    assert(Serial.output.find("code=-11") != std::string::npos);
    assert(Serial.output.find("automatic=1 previous_local=0 connect_ms=19 response_wait_ms=5564 received=0 sent_bytes=2060") != std::string::npos);
    LightingErrorV1 legacy;
    legacy.sequence = 25;
    legacy.code = 400;
    storage.putBytes("e04", &legacy, sizeof(legacy));
    LightingError loaded;
    assert(readSlot(4, loaded) && loaded.version == 1 && loaded.code == 400);
    assert(loaded.timing.connectMs == -1);
    // Truncated records do not get interpreted as valid errors on boot.
    fakeNvs["e00"] = "bad";
    newest = 0; count = 0; ready = false;
    beginErrorLog();
    assert(count == 19);
    assert(readSlot(5, loaded) && loaded.version == 3);
    assert(loaded.timing.responseWaitMs == 5564);
    LightingErrorV2 v2;
    v2.version = 2;
    v2.sequence = 28;
    v2.timing.connectMs = 42;
    storage.putBytes("e07", &v2, sizeof(v2));
    assert(readSlot(7, loaded) && loaded.version == 2 && loaded.timing.connectMs == 42);
    assert(!loaded.retried);
    r.code = 400;
    r.retried = true;
    r.retryCode = 200;
    r.retryElapsedMs = 450;
    r.retryTiming.responseWaitMs = 430;
    saveLightingError(r);
    command("errorlog\n");
    assert(Serial.output.find("retry_code=200 retry_elapsed_ms=450") != std::string::npos);
    puts("error_log tests passed");
}
