#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

struct StartupQueueReset {
    bool ready = false;
    char bootId[33] = {};

    // Generate only once, after WiFi has enabled the ESP32 random source.
    // Retries and WiFi reconnects within this boot retain the same token.
    void begin(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        if (bootId[0]) return;
        std::snprintf(bootId, sizeof(bootId), "%08lx%08lx%08lx%08lx",
            (unsigned long)a, (unsigned long)b, (unsigned long)c, (unsigned long)d);
    }
    bool acknowledge(const char *id) {
        if (!bootId[0] || !id || std::strcmp(bootId, id) != 0) return false;
        ready = true;
        return true;
    }
};
