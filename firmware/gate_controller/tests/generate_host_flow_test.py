"""Compile the actual firmware flow functions with fake hardware/HTTP on Windows.

Usage: python tests/generate_host_flow_test.py <temporary-output.cpp>
No board, servo, camera, or user parking database is accessed.
"""
from pathlib import Path
import re
import sys

sketch = Path(__file__).resolve().parents[1] / "gateway.cpp"
source = sketch.read_text(encoding="utf-8")
names = ["publishRfidPolicy", "setGatePhase", "clearPendingVehicleState",
         "beginGuestWindow", "completeVehicleEntry", "finishGuestWindow",
         "processGuestRfid", "processIdleRfid", "vehicleHasLeft",
         "beginVehicleExit", "showExitFee", "finishVehicleExit", "exitRequestDue", "openPortalForServerFailure", "runGateway"]


def function_body(name):
    match = re.search(r"^(?:void|bool) " + name + r"\([^)]*\)\s*\{", source, re.M)
    if not match:
        raise ValueError(f"Firmware function not found: {name}")
    depth = 1
    cursor = match.end()
    # These flow functions contain no braces in string literals.
    while depth:
        char = source[cursor]
        depth += (char == "{") - (char == "}")
        cursor += 1
    return source[match.start():cursor]


prelude = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <deque>
#include <utility>
class String : public std::string {
public:
  using std::string::string;
  String() = default;
  String(const std::string &s) : std::string(s) {}
  String(uint32_t n) : std::string(std::to_string(n)) {}
};
struct SerialFake {
  template<typename... Args> void printf(const char *, Args...) {}
  template<typename T> void println(const T &) {}
} Serial;
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
#define pdMS_TO_TICKS(x) (x)
constexpr int pdTRUE = 1;
uint32_t nowMs = 1000;
uint32_t millis() { return nowMs; }
void delay(uint32_t n) { nowMs += n; }
void vTaskDelay(uint32_t n) { nowMs += n; }
enum PlateBackendResult { PLATE_BACKEND_ERROR, PLATE_BACKEND_UNMATCHED, PLATE_BACKEND_WAIT_LIFT };
GatePhase currentState = GATE_IDLE;
uint32_t vehicleCycle = 0, guestWindowStartedAt = 0;
String pendingGuestPlate, pendingGuestImageUrl;
VehicleReleaseTracker vehicleReleaseTracker;
EntranceTriggerTracker entranceTrigger;
StableVehiclePresence exitPresence;
String pendingExitCommand, lastCompletedExitCommand;
bool exitCompletionSaved = false, exitPollStarted = false;
uint32_t lastExitPollAt = 0, lastSensorLogAt = 0, exitPendingStartedAt=0;
bool exitIsGuest=false,exitIsEntry=false;
double exitTotalFee=-1;
uint32_t exitIdentityStartedAt=0;
bool ultrasonicDebug = false;
bool serialDetailDebug = false;
bool lcdReady = true;
uint32_t lastLcdInitAttempt = 0;
void initLcd() {}
void serviceLcd() {}
void maintainLcd() {}
void setBackendPollingEnabled(bool) {}
extern bool gateIsOpen;
int openedNotifications=0;
bool queuedEntry=false;
void requestBackendOpened(const String &) { assert(gateIsOpen); ++openedNotifications; }
void requestBackendRefresh() {}
int parkPrefetchRequests=0;
void requestParkPrefetch() { ++parkPrefetchRequests; }
int serverFaults=0, restartCount=0;
bool portalStorageOk=true;
int serverConfigPortalNeeded() { return serverFaults; }
bool markConfigPortalForNextBoot() { return portalStorageOk; }
String gateServerHost() { return "192.168.1.10"; }
struct EspFake { void restart() { ++restartCount; } } ESP;
constexpr int SERVO_CLOSED_DEG = 135, SERVO_OPEN_DEG = 45;
RfidPolicy rfidPolicy = {GATE_IDLE, 0, 0};
void updateRfidPolicy(GatePhase phase,uint32_t cycle,uint32_t start) { rfidPolicy={phase,cycle,start}; }
bool slotRefreshNeeded = true;
float measuredDistance = 999;
float getDistanceCM() { return measuredDistance; }
std::deque<RfidScanMessage> scans;
void *rfidScanQueue = nullptr;
void xQueueReset(void *) { scans.clear(); }
int xQueueReceive(void *, RfidScanMessage *scan, int) {
  if (scans.empty()) return 0;
  *scan = scans.front(); scans.pop_front(); return pdTRUE;
}
void clearRfidScans() { scans.clear(); }
bool readRfidScan(RfidScanMessage &scan) { return xQueueReceive(nullptr,&scan,0)==pdTRUE; }
std::vector<std::pair<String,String>> screens;
void lcdShow(const String &a, const String &b) { screens.emplace_back(a,b); }
void showParkingAvailability() { lcdShow("Bai xe con", "11 o do"); }
void refreshParkingAvailability() { showParkingAvailability(); }
void showVehicleIdentity(const String &type, const String &plate) {
  lcdShow(type, "Bien: " + plate);
}
int gateOpens = 0;
bool gateIsOpen = false, servoWorks = true;
bool moveExitBarrier(int angle) {
  if (!servoWorks) return false;
  gateIsOpen = angle == SERVO_OPEN_DEG;
  if (gateIsOpen) ++gateOpens;
  return true;
}
bool saveCompletedExitCommand() { lastCompletedExitCommand=pendingExitCommand; return true; }
void beginVehicleExit(const String &, const String &, const String &, double, bool);
String queuedExit, queuedType="APP";
double queuedFee=20000;
bool pollResponds=true;
void pollExitCommand() {
  if (pollResponds && !queuedExit.empty()) {
    beginVehicleExit(queuedExit, queuedType, "92A123456", queuedFee, queuedEntry);
    if (currentState == GATE_EXIT_WAIT_TRIGGER) queuedExit="";
  }
}
void acknowledgeExitCommand() { /* HTTP ack tested in backend suite */ }
bool openBarrierBlocking() { if (!servoWorks) return false; ++gateOpens; lcdShow("Mo cong", "Moi xe di qua"); return true; }
void showCaptureFailure() { lcdShow("Khong doc duoc", "Bien so xe"); }
void handleSerialConfigCommand() {}
PlateBackendResult aiResult = PLATE_BACKEND_UNMATCHED;
String recognizedPlate = "59V179379";
int captures=0;
String captureAndDetectPlate(String *image, PlateBackendResult *result, bool *provided) {
  ++captures; *image = "trigger_results/result_20261003_185420.jpg";
  *result = aiResult; *provided = true; return recognizedPlate;
}
PlateBackendResult checkPlateWithBackend(const String &, const String &) {
  assert(false && "AI already called BE: no second plate POST");
  return PLATE_BACKEND_ERROR;
}
struct RfidPost { String uid, plate; bool checkin; };
std::vector<RfidPost> requests;
bool postRfidScan(const String &uid, const String &plate, const String &image,
                  String &action, String &event, String &message, bool checkin = false) {
  requests.push_back({uid, plate, checkin});
  if (checkin && !plate.empty()) { action="wait_lift"; event="checkin"; }
  else if (String(uid) == "EXITCARD") { action="wait_lift"; event="checkout"; queuedExit="43"; queuedType="RFID"; }
  else { action="await_plate"; event="checkin_pending"; }
  return true;
}
'''

checks = r'''
bool displayed(const String &a, const String &b) {
  for (const auto &screen : screens) if (screen.first == a && screen.second == b) return true;
  return false;
}
void resetFlow() {
  currentState=GATE_IDLE; vehicleCycle=0; guestWindowStartedAt=0;
  pendingGuestPlate=""; pendingGuestImageUrl=""; nowMs=1000;
  vehicleReleaseTracker.reset(); measuredDistance=999; scans.clear(); screens.clear();
  entranceTrigger.reset(); exitPresence.reset(); captures=0;
  pendingExitCommand=""; lastCompletedExitCommand=""; queuedExit=""; queuedType="APP";
  exitCompletionSaved=false; exitPollStarted=false; lastExitPollAt=0; lastSensorLogAt=0;
  gateIsOpen=false; servoWorks=true; pollResponds=true;
  exitIsGuest=false; exitTotalFee=-1; exitIdentityStartedAt=0; queuedFee=20000;
  openedNotifications=0; queuedEntry=false;
  requests.clear(); gateOpens=0; aiResult=PLATE_BACKEND_UNMATCHED; recognizedPlate="59V179379";
  publishRfidPolicy(GATE_IDLE);
}
void runFor(uint32_t elapsed) {
  const uint32_t end=nowMs+elapsed;
  while (nowMs < end) loop();
}
void arrive() {
  measuredDistance=999; runFor(4800);
  assert(entranceTrigger.armed && captures==0);
  measuredDistance=10; runFor(780);
}
int main() {
  // User trace: reset with empty/noisy sensor must not take a photo.
  resetFlow(); measuredDistance=10; runFor(8000);
  assert(captures==0 && currentState==GATE_IDLE && !entranceTrigger.armed);
  measuredDistance=999; runFor(2400);
  assert(entranceTrigger.armed && captures==0);
  measuredDistance=10; runFor(180); measuredDistance=999; runFor(180);
  assert(captures==0 && parkPrefetchRequests==0); // a brief close echo is noise, not an arrival

  resetFlow(); arrive();
  assert(currentState == GATE_WAIT_RFID);
  assert(parkPrefetchRequests == 0); // xe toi -> bao thang lay pallet ngay luc phat hien
  assert(pendingGuestPlate == "59V179379");
  assert(displayed("Khach vang lai", "Bien: 59V179379"));
  assert(gateOpens == 0); // unmatched OCR alone must not open gate
  measuredDistance=999; runFor(2700);
  assert(currentState == GATE_WAIT_RFID); // even confirmed absence cannot cancel the 15s window
  assert(pendingGuestPlate == "59V179379");
  scans.push_back({"AABBCCDD", nowMs, vehicleCycle, GATE_WAIT_RFID});
  loop();
  assert(requests.size() == 1);
  assert(requests[0].uid == "AABBCCDD" && requests[0].plate == "59V179379" && requests[0].checkin);
  assert(gateOpens == 0 && currentState == GATE_EXIT_PENDING);
  assert(displayed("Dang chuan bi pallet", "Cho thang xuong"));
  assert(pendingGuestPlate.empty());

  resetFlow(); arrive(); measuredDistance=999;
  nowMs=guestWindowStartedAt + 15000; loop();
  assert(currentState == GATE_WAIT_LEAVE && pendingGuestPlate.empty());
  assert(requests.empty() && gateOpens == 0);
  assert(displayed("Het 15 giay", "Chua check-in"));

  resetFlow(); aiResult=PLATE_BACKEND_WAIT_LIFT; arrive();
  assert(currentState == GATE_EXIT_PENDING && gateOpens == 0);
  assert(requests.empty());
  assert(displayed("Dang chuan bi pallet", "Cho thang xuong"));

  resetFlow(); servoWorks=false; aiResult=PLATE_BACKEND_WAIT_LIFT; arrive();
  assert(gateOpens==0 && currentState==GATE_EXIT_PENDING);

  resetFlow(); aiResult=PLATE_BACKEND_WAIT_LIFT; arrive();
  runFor(120000);
  assert(gateOpens==0 && openedNotifications==0 && currentState==GATE_EXIT_PENDING && captures==1);
  queuedExit="50"; queuedType="RFID"; queuedEntry=true; loop();
  assert(gateIsOpen && exitIsEntry && !exitIsGuest && openedNotifications==1);
  assert(displayed("Pallet da san sang", "Bien: 92A123456"));
  measuredDistance=10; runFor(900); measuredDistance=999; runFor(2300);
  assert(!gateIsOpen && currentState==GATE_EXIT_ACK);

  resetFlow(); recognizedPlate=""; arrive();
  assert(currentState == GATE_WAIT_LEAVE && gateOpens == 0 && requests.empty());

  // App exit: hold open indefinitely with no trigger; never call camera/AI.
  resetFlow(); queuedExit="42"; loop();
  assert(currentState==GATE_EXIT_WAIT_TRIGGER && gateIsOpen && captures==0);
  runFor(20000);
  assert(currentState==GATE_EXIT_WAIT_TRIGGER && gateIsOpen && gateOpens==1 && captures==0);
  measuredDistance=10; runFor(180); measuredDistance=999; runFor(500);
  assert(currentState==GATE_EXIT_WAIT_TRIGGER && gateIsOpen); // reject short noise
  measuredDistance=10; runFor(780);
  assert(currentState==GATE_EXIT_WAIT_CLEAR && gateIsOpen);
  runFor(5000);
  assert(gateIsOpen && captures==0); // car still under barrier
  measuredDistance=999; runFor(2200);
  assert(currentState==GATE_EXIT_ACK && !gateIsOpen && lastCompletedExitCommand=="42");

  // RFID exits even when the sensor is close; it wins over entrance capture.
  resetFlow(); measuredDistance=10;
  scans.push_back({"EXITCARD", nowMs, vehicleCycle, GATE_IDLE}); loop();
  assert(currentState==GATE_EXIT_WAIT_TRIGGER && gateIsOpen && captures==0);
  assert(requests.size()==1 && !requests[0].checkin && requests[0].plate.empty());
  assert(displayed("Khach vang lai ra", "Bien: 92A123456"));
  assert(!displayed("Tien gui xe", "20000 VND"));
  runFor(1000); // Sensor can trigger while plate is still being shown.
  assert(currentState==GATE_EXIT_WAIT_CLEAR && gateIsOpen);
  assert(!displayed("Tien gui xe", "20000 VND"));
  runFor(1200);
  assert(displayed("Tien gui xe", "20000 VND") && gateIsOpen);
  measuredDistance=999; runFor(2200);
  assert(currentState==GATE_EXIT_ACK && !gateIsOpen && captures==0);

  resetFlow(); queuedExit="46"; queuedType="RFID"; queuedFee=0;
  loop(); runFor(2100);
  assert(displayed("Tien gui xe", "0 VND") && gateIsOpen);
  resetFlow(); queuedExit="47"; queuedType="RFID"; queuedFee=-1;
  loop(); runFor(2100);
  assert(displayed("Tien gui xe", "Chua co du lieu"));
  assert(!displayed("Tien gui xe", "0 VND"));

  // A slow command poll after successful RFID checkout must not trigger OCR.
  resetFlow(); measuredDistance=10; entranceTrigger.rearmAfterClear();
  scans.push_back({"EXITCARD",nowMs,vehicleCycle,GATE_IDLE}); pollResponds=false;
  loop(); runFor(8000);
  assert(currentState==GATE_EXIT_PENDING && captures==0 && !gateIsOpen);
  pollResponds=true; loop();
  assert(currentState==GATE_EXIT_WAIT_TRIGGER && gateIsOpen && captures==0);

  resetFlow(); currentState=GATE_WAIT_LEAVE; queuedExit="44"; loop();
  assert(currentState==GATE_EXIT_WAIT_TRIGGER && gateIsOpen); // failed entry OCR cannot block app exit
  resetFlow(); servoWorks=false; queuedExit="45"; loop();
  assert(currentState==GATE_IDLE && !gateIsOpen && queuedExit=="45");
  resetFlow(); serverFaults=3;
  assert(!openPortalForServerFailure(false)); // Car still present.
  for (GatePhase phase : {GATE_CHECKING_PLATE,GATE_WAIT_RFID,GATE_SUBMITTING_RFID,
       GATE_EXIT_WAIT_TRIGGER,GATE_EXIT_WAIT_CLEAR,GATE_EXIT_PENDING,GATE_EXIT_ACK}) {
    currentState=phase; assert(!openPortalForServerFailure(true));
  }
  currentState=GATE_IDLE; pendingExitCommand="88";
  assert(!openPortalForServerFailure(true));
  pendingExitCommand=""; portalStorageOk=false;
  assert(!openPortalForServerFailure(true) && restartCount==0);
  portalStorageOk=true; nowMs+=5000;
  assert(openPortalForServerFailure(true) && restartCount==1);
  serverFaults=0; nowMs+=5000;
  assert(!openPortalForServerFailure(true));
  puts("Actual firmware loop passed: boot/noise filter; entry RFID plate latch; app and RFID exits hold open until trigger + clearance; no exit photos; servo failures retain commands.");
}
'''

header = (sketch.parent / "gate_flow.h").as_posix()
output = f'#include "{header}"\n' + prelude
output += "\n\n".join(function_body(name) for name in names)
output += "\nvoid loop() { runGateway(); }\n"
output += checks
Path(sys.argv[1]).write_text(output, encoding="utf-8")
