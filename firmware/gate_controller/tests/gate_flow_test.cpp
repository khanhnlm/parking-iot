#include "../gate_flow.h"
#include <assert.h>
#include <stdio.h>

int main() {
  RfidPolicy waiting = {GATE_WAIT_RFID, 7, 1000};
  RfidScanMessage card = {"AABBCCDD", 1000, 7, GATE_WAIT_RFID};
  assert(acceptsGuestScan(waiting, card));
  card.scannedAt = 15999;
  assert(acceptsGuestScan(waiting, card));  // last millisecond of 15s window
  card.scannedAt = 16000;
  assert(!acceptsGuestScan(waiting, card));
  assert(guestWindowExpired(16000, 1000));
  assert(!guestWindowExpired(15999, 1000));
  card.scannedAt = 999;
  assert(!acceptsGuestScan(waiting, card)); // scanned before unmatched result
  card.scannedAt = 2000;
  card.phase = GATE_IDLE;
  assert(!acceptsGuestScan(waiting, card)); // no pre-scanned guest card
  card.phase = GATE_CHECKING_PLATE;
  assert(!acceptsGuestScan(waiting, card)); // cannot interrupt app check
  card.phase = GATE_WAIT_RFID;
  card.cycle = 6;
  assert(!acceptsGuestScan(waiting, card)); // previous car's queue entry
  card.cycle = 7;
  waiting.phase = GATE_SUBMITTING_RFID;
  assert(!acceptsGuestScan(waiting, card)); // one in-flight check-in per car
  waiting.phase = GATE_WAIT_LEAVE;
  assert(!acceptsGuestScan(waiting, card)); // matched/opened/timed-out car
  waiting.phase = GATE_IDLE;
  assert(!acceptsGuestScan(waiting, card));

  // Same behavior across millis() overflow and with a window starting at zero.
  waiting = {GATE_WAIT_RFID, 8, UINT32_MAX - 1000};
  card = {"AABBCCDD", uint32_t(waiting.windowStartedAt + 14999), 8, GATE_WAIT_RFID};
  assert(acceptsGuestScan(waiting, card));
  card.scannedAt = uint32_t(waiting.windowStartedAt + 15000);
  assert(!acceptsGuestScan(waiting, card));
  waiting.windowStartedAt = 0;
  card.scannedAt = 0;
  assert(acceptsGuestScan(waiting, card));

  // Regression for the user's log: OCR -> unmatched -> echo loss -> RFID.
  // Previously echo loss at 300ms moved to IDLE and sent UID without a plate.
  waiting = {GATE_WAIT_RFID, 9, 1000};
  waiting.phase = gatePhaseAfterTick(waiting.phase, 1400, waiting.windowStartedAt, true);
  assert(waiting.phase == GATE_WAIT_RFID);
  waiting.phase = gatePhaseAfterTick(waiting.phase, 3732, waiting.windowStartedAt, true);
  card = {"AABBCCDD", 3732, 9, GATE_WAIT_RFID};
  assert(acceptsGuestScan(waiting, card));
  assert(gatePhaseAfterTick(GATE_WAIT_RFID, 15999, 1000, true) == GATE_WAIT_RFID);
  assert(gatePhaseAfterTick(GATE_WAIT_RFID, 16000, 1000, true) == GATE_WAIT_LEAVE);
  assert(gatePhaseAfterTick(GATE_SUBMITTING_RFID, 20000, 1000, true) == GATE_SUBMITTING_RFID);
  assert(gatePhaseAfterTick(GATE_WAIT_LEAVE, 20000, 0, false) == GATE_WAIT_LEAVE);
  assert(gatePhaseAfterTick(GATE_WAIT_LEAVE, 20000, 0, true) == GATE_IDLE);

  VehicleReleaseTracker sensor;
  assert(!sensor.update(10, 0));
  assert(!sensor.update(999, 100));
  assert(!sensor.update(999, 400));  // short echo loss must not rearm camera
  assert(!sensor.update(21, 500));   // moving just outside trigger is still same car
  assert(!sensor.update(999, 600));
  assert(!sensor.update(999, 2599));
  assert(sensor.update(999, 2600));
  sensor.reset();
  assert(!sensor.update(80, 100));
  assert(!sensor.update(80, 1099));
  assert(sensor.update(80, 1100));
  assert(!sensor.update(1, 1200));    // close to sensor still means present
  sensor.reset();
  assert(!sensor.update(999, UINT32_MAX - 1000));
  assert(sensor.update(999, 999));   // unsigned elapsed time across wrap

  EntranceTriggerTracker entrance;
  // Even continuous close echoes on boot cannot arm/capture without a clear area.
  for (uint32_t t=0; t<10000; t+=100) assert(!entrance.update(10,t));
  assert(!entrance.armed);
  for (uint32_t t=10000; t<=12000; t+=100) assert(!entrance.update(999,t));
  assert(entrance.armed);
  assert(!entrance.update(10,12100));
  assert(!entrance.update(10,12200));
  assert(!entrance.update(999,12300));
  for (uint32_t t=12400; t<13100; t+=100) assert(!entrance.update(10,t));
  assert(entrance.update(10,13100));
  assert(!entrance.armed);

  StableVehiclePresence presence;
  assert(!presence.update(10,0));
  assert(!presence.update(10,2000)); // blocking HTTP gap is not stable presence
  for (uint32_t t=2100; t<2700; t+=100) assert(!presence.update(10,t));
  assert(presence.update(10,2700));
  presence.reset();
  for (uint32_t offset=0; offset<700; offset+=100)
    assert(!presence.update(10,uint32_t(UINT32_MAX-400+offset)));
  assert(presence.update(10,uint32_t(UINT32_MAX-400+700)));
  assert(!presence.update(999,1000));

  // The new trigger window includes exactly 2 cm and 17 cm, but excludes
  // readings immediately outside it.
  StableVehiclePresence atMinimum, atMaximum, outside;
  for (uint32_t t=0; t<700; t+=100) {
    assert(!atMinimum.update(2.0f,t));
    assert(!atMaximum.update(17.0f,t));
  }
  assert(atMinimum.update(2.0f,700));
  assert(atMaximum.update(17.0f,700));
  for (uint32_t t=0; t<=800; t+=100) {
    assert(!outside.update(1.9f,t));
    assert(!outside.update(17.1f,t));
  }

  puts("RFID and sensor filters passed: full 15s plate latch, deadlines, boot clear-before-arm, consecutive samples, noise rejection and millis wrap.");
  return 0;
}
