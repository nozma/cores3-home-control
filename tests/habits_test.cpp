#include "habits.h"
#include <cassert>
#include <iostream>
#include <string>
using namespace habits;

static std::string replace(std::string s, const char* from, const char* to) {
    return s.replace(s.find(from), strlen(from), to);
}
int main() {
    // Fictional day, noon JST.
    const time_t now = 1893456000 + 3*3600;
    const int day = today(now);
    std::string good = R"({"date":"2030-01-01","updated_at":"2030-01-01T10:00:00+09:00",
      "habits":[{"key":"exercise","state":"rest"},{"key":"duolingo","state":"done","detail":"8分"},
      {"key":"cleaning","state":"pending","detail":"玄関"}],"next":{"time":"15:30","label":"掃除"}})";
    Day data;
    auto read = [&](const std::string& s) {return parse(s.c_str(),s.size(),now,data);};
    assert(read(good) && data.date==day && data.updated==36000 && data.next==930);
    assert(data.states[0]==Status::Pending && data.states[1]==Status::Rest && data.states[2]==Status::Done);
    assert(!strcmp(data.details[2],"8分") && !strcmp(data.reminder,"掃除"));
    assert(!parse(good.c_str(),good.size(),0,data));
    assert(!parse(good.c_str(),good.size(),now+86400,data));
    assert(!read(replace(good,"exercise","cleaning")));
    assert(!read(replace(good,"pending","other")));
    assert(!read(replace(good,"15:30","24:00")));
    assert(!read(replace(good,"10:00:00","18:00:00")));
    assert(!read(replace(good,"玄関","\\u0000")));
    assert(!read(std::string(limit+1,' ')));
    assert(!read("{"));
    Cache c;
    c.receive(data, day);
    assert(!c.failed && c.value.updated==36000);
    assert(read(replace(good,"2030-01-01T10:00:00+09:00","2029-12-31T16:00:00Z")));
    assert(data.updated == 3600);
    c.receive(data, day);
    assert(c.failed && c.value.updated==36000);
    c.receive({}, day);
    assert(c.failed && c.value.states[1]==Status::Rest);
    assert(read(replace(good,"rest","skipped")));
    c.receive(data, day);
    assert(!c.failed && c.value.states[1]==Status::Skipped);
    c.expire(day+1);
    assert(!c.value.date && c.value.states[0]==Status::Unknown);
    c.receive(data,day+1);
    assert(c.failed && !c.value.date);
    const time_t midnight = now-12*3600;
    assert(today(midnight-1)==day-1 && today(midnight)==day);
    assert(!dim(0,390,false) && !dim(midnight,390,true));
    assert(dim(midnight+389*60,390,false) && !dim(midnight+390*60,390,false));
    assert(!dim(midnight-3601,390,false) && dim(midnight-3600,390,false));
    std::cout<<"habits tests passed\n";
}
