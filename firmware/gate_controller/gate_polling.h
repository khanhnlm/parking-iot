#pragma once
#include <stdint.h>

// A single timeout must not force configuration. Only fresh, repeated failures
// over a full minute qualify; a successful probe or busy vehicle cycle resets it.
struct ServerReachability {
  uint8_t failures = 0;
  uint32_t failedSince = 0, checkedAt = 0;
  void reset() { failures = 0; }
  void completed(uint32_t now, bool ok) {
    checkedAt = now;
    if (ok) { reset(); return; }
    if (!failures) failedSince = now;
    if (failures < 255) ++failures;
  }
  bool needsConfiguration(uint32_t now) const {
    return failures >= 3 && uint32_t(now - failedSince) >= 60000 &&
           uint32_t(now - checkedAt) < 30000;
  }
};

// Pure scheduling policy, shared by the worker and host regression tests.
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
