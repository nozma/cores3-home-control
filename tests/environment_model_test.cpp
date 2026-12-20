#include "environment_model.h"
#include <cassert>
#include <iostream>

EnvironmentSample parse(const char* json, const char* targetName) {
    DynamicJsonDocument doc(4096);
    assert(!deserializeJson(doc, json));
    return parseEnvironment(doc.as<JsonArray>(), targetName);
}

int main() {
    // Synthetic devices, readings and UTC timestamps for the parser only.
    const char* devices = R"([
        {"name":"fixture-A","newest_events":{"te":{"val":-3}}},
        {"name":"模擬センサーB","newest_events":{
            "te":{"val":12.5,"created_at":"2099-01-01T00:00:00Z"},
            "hu":{"val":67},"il":{"val":0},
            "mo":{"val":1,"created_at":"2099-01-01T00:05:00Z"}
        }}
    ])";
    auto sample = parse(devices, "模擬センサーB");
    assert(sample.code == 200);
    assert(sample.available[0] && sample.values[0] == 12.5f);
    assert(sample.available[1] && sample.values[1] == 67);
    assert(sample.available[2] && sample.values[2] == 0);
    assert(sample.available[3] && sample.values[3] == 1);
    assert(std::strcmp(sample.timestamps[0], "2099-01-01T00:00:00Z") == 0);
    assert(std::strcmp(sample.timestamps[3], "2099-01-01T00:05:00Z") == 0);
    assert(sample.timestamps[1][0] == '\0');

    sample = parse(devices, "fixture-A");
    assert(sample.code == 200 && sample.values[0] == -3);
    assert(!sample.available[3]);
    sample = parse(R"([{"name":"fixture-A","newest_events":{
        "te":{"val":null},"hu":{"val":"67"},"il":{"val":false}}}])", "fixture-A");
    assert(sample.code == 200);
    for (bool available : sample.available) assert(!available);

    assert(parse(devices, nullptr).code == kEnvironmentUnconfigured);
    assert(parse(R"([{"name":""}])", "").code == kEnvironmentUnconfigured);
    assert(parse(devices, "Fixture-A").code == kEnvironmentNameMismatch);
    assert(parse(R"([{}])", "fixture-A").code == kEnvironmentNameMismatch);
    assert(parse(R"([{"name":"fixture-B"}])", "fixture-A").code == kEnvironmentNameMismatch);
    sample = parse(R"([{"name":"fixture-A","newest_events":{"te":{"val":1}}},
                       {"name":"fixture-A"}])", "fixture-A");
    assert(sample.code == kEnvironmentNameMismatch);
    for (bool available : sample.available) assert(!available);
    std::cout << "environment_model_test passed\n";
}
