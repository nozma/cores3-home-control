#include "device_storage.h"
#include <LittleFS.h>
#include <esp_partition.h>
#include <memory>

namespace {
bool erasedPartition() {
    const auto* p=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_SPIFFS,"spiffs");
    if(!p)return false;
    std::unique_ptr<uint8_t[]> bytes(new(std::nothrow) uint8_t[4096]);
    if(!bytes)return false;
    for(size_t offset=0;offset<p->size;offset+=4096) {
        size_t n=std::min(size_t(4096),p->size-offset);
        if(esp_partition_read(p,offset,bytes.get(),n)!=ESP_OK)return false;
        for(size_t i=0;i<n;++i)if(bytes[i]!=0xff)return false;
    }
    return true;
}
}

bool beginDeviceStorage() {
    static const bool ready = [] {
        // Never format existing or unrecognised data.
        if (LittleFS.begin(false, "/env-history", 4, "spiffs")) return true;
        return erasedPartition() && LittleFS.format() &&
               LittleFS.begin(false, "/env-history", 4, "spiffs");
    }();
    return ready;
}
