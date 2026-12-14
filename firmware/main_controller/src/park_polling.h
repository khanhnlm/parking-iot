#pragma once
#include <stdint.h>

// Lich poll co backoff khi loi - giong main_gate/gate_controller/gate_polling.h:
// thanh cong -> normalInterval, loi lien tiep -> 3s, 6s, 12s (toi da).
struct PollSchedule {
    bool started = false;
    uint32_t lastAttempt = 0;
    uint32_t interval = 0;
    uint8_t failures = 0;
    bool due(uint32_t now) const {
        return !started || uint32_t(now - lastAttempt) >= interval;
    }
    void completed(uint32_t now, bool ok, uint32_t normalInterval) {
        started = true;
        lastAttempt = now;
        if (ok) failures = 0;
        else if (failures < 5) ++failures;
        interval = ok ? normalInterval : uint32_t(3000) << (failures > 3 ? 2 : failures - 1);
    }
};
