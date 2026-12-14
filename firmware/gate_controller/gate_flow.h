#pragma once
#include <stdint.h>

// Shared by the firmware and host scenario tests. Unsigned elapsed time also
// works when millis() wraps; the RFID deadline is the time the card was read.
constexpr uint32_t GUEST_RFID_WAIT_MS = 15000;
constexpr float VEHICLE_TRIGGER_MIN_CM = 2.0f;
constexpr float VEHICLE_TRIGGER_MAX_CM = 17.0f;
enum GatePhase { GATE_IDLE, GATE_CHECKING_PLATE, GATE_WAIT_RFID,
                 GATE_SUBMITTING_RFID, GATE_WAIT_LEAVE,
                 GATE_EXIT_WAIT_TRIGGER, GATE_EXIT_WAIT_CLEAR, GATE_EXIT_ACK,
                 GATE_EXIT_PENDING };

struct RfidPolicy {
  GatePhase phase;
  uint32_t cycle;
  uint32_t windowStartedAt;
};

struct RfidScanMessage {
  char uid[21];  // RC522 UID: up to 10 bytes, encoded as hex.
  uint32_t scannedAt;
  uint32_t cycle;
  GatePhase phase;
};

inline bool guestWindowExpired(uint32_t now, uint32_t startedAt) {
  return uint32_t(now - startedAt) >= GUEST_RFID_WAIT_MS;
}

inline bool acceptsGuestScan(const RfidPolicy &policy,
                             const RfidScanMessage &scan) {
  return policy.phase == GATE_WAIT_RFID && scan.phase == GATE_WAIT_RFID &&
         scan.cycle == policy.cycle &&
         !guestWindowExpired(scan.scannedAt, policy.windowStartedAt);
}

// A recognized plate is latched for the full RFID window. Losing the ultrasonic
// echo while the driver moves to the card reader must not erase that plate.
inline GatePhase gatePhaseAfterTick(GatePhase phase, uint32_t now,
                                   uint32_t windowStartedAt, bool vehicleReleased) {
  if (phase == GATE_WAIT_RFID) {
    return guestWindowExpired(now, windowStartedAt) ? GATE_WAIT_LEAVE : GATE_WAIT_RFID;
  }
  if (phase == GATE_WAIT_LEAVE && vehicleReleased) return GATE_IDLE;
  return phase;
}

struct VehicleReleaseTracker {
  bool observingAbsence = false;
  bool sawMissingEcho = false;
  uint32_t absentSince = 0;

  void reset() { observingAbsence = false; sawMissingEcho = false; }

  bool update(float distanceCm, uint32_t now) {
    // Trigger is 2-17 cm; release uses hysteresis so 18 cm is still the same car.
    if (distanceCm > 0 && distanceCm <= 35) {
      reset();
      return false;
    }
    if (!observingAbsence) {
      observingAbsence = true;
      absentSince = now;
    }
    if (!(distanceCm > 0 && distanceCm < 999)) sawMissingEcho = true;
    const uint32_t releaseMs = sawMissingEcho ? 2000 : 1000;
    return uint32_t(now - absentSince) >= releaseMs;
  }
};

// Require several fresh, consecutive samples, not merely two readings separated
// by an HTTP request. Both entrance capture and exit passage use this filter.
struct StableVehiclePresence {
  bool observing = false;
  uint32_t since = 0, lastSampleAt = 0;
  uint8_t samples = 0;
  void reset() { observing = false; samples = 0; }
  bool update(float cm, uint32_t now) {
    if (!(cm >= VEHICLE_TRIGGER_MIN_CM && cm <= VEHICLE_TRIGGER_MAX_CM)) {
      reset();
      return false;
    }
    if (!observing || uint32_t(now - lastSampleAt) > 250) {
      observing = true; since = now; samples = 0;
    }
    lastSampleAt = now;
    if (samples < 255) ++samples;
    return samples >= 6 && uint32_t(now - since) >= 700;
  }
};

struct EntranceTriggerTracker {
  bool started = false, armed = false;
  uint32_t startedAt = 0;
  VehicleReleaseTracker clear;
  StableVehiclePresence presence;
  void reset() { started = false; armed = false; clear.reset(); presence.reset(); }
  void rearmAfterClear() { armed = true; presence.reset(); clear.reset(); }
  bool update(float cm, uint32_t now) {
    if (!started) { started = true; startedAt = now; }
    // First settle after reset, then establish an empty sensor area. A close
    // startup reading alone (even persistent) is never a vehicle arrival.
    if (uint32_t(now - startedAt) < 2500) { clear.reset(); return false; }
    if (!armed) {
      if (clear.update(cm, now)) rearmAfterClear();
      return false;
    }
    if (!presence.update(cm, now)) return false;
    armed = false; clear.reset(); presence.reset();
    return true;
  }
};
