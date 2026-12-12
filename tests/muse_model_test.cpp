#include "muse_model.h"
#include <cassert>
using namespace muse;

bool readCommand(const char* json, Command& c, Id id = Id::Living, bool sync = false) {
    StaticJsonDocument<512> doc;
    assert(!deserializeJson(doc, json));
    c = Command{};
    return parse(doc.as<JsonObjectConst>(), id, sync, c);
}

int main() {
    Command c;
    assert(!readCommand(R"({"color":40})", c, Id::Kitchen));
    assert(!readCommand(R"({"brightness":101})", c));
    assert(!readCommand(R"({"power":"off","brightness":0})", c));
    assert(!readCommand(R"({"preset":"usual"})", c, Id::Living, true));
    assert(readCommand(R"({"brightness":0})", c, Id::Kitchen));
    assert(!operation(Id::Kitchen, {}, c).valid);
    auto p = operation(Id::Kitchen, {Power::Off, 3}, c);
    assert(p.count == 4 && p.signals[0] == Signal::Cycle && p.signals[3] == Signal::Down);
    assert(readCommand(R"({"preset":"full","brightness":61,"color":0})", c));
    p = operation(Id::Living, {}, c);
    assert(p.count == 8 && p.signals[0] == Signal::Full && p.signals[1] == Signal::Down);
    assert(p.syncLevel == 3 && p.syncColor == 0 && p.signals[7] == Signal::Warm);
    assert(readCommand(R"({"color":40})", c, Id::Living, true));
    auto s = corrected({Power::On, 0, -1}, c);
    assert(s.power == Power::On && s.brightness == 0 && s.color == 2);
    assert(operation(Id::Living, s, c).count == 0);
    StaticJsonDocument<512> doc;
    describe(doc.to<JsonObject>(), Id::Living, s, false);
    assert(doc["confirmed"] == true && doc["brightness"] == 0 && doc["color"] == 40);
    describe(doc.to<JsonObject>(), Id::Kitchen, {Power::Night, 1}, true);
    assert(doc["confirmed"] == false && doc["brightness"] == 40 && !doc.containsKey("color"));
    describe(doc.to<JsonObject>(), Id::Living, corrected({}, c), false);
    assert(doc["brightness"].isNull() && doc["confirmed"] == false);
    assert(calibration(Id::Kitchen).count == 4 && calibration(Id::Living).signals[0] == Signal::Full);
}
