#include "gateway.h"
#include "gate_config.h"
#include "gate_flow.h"
#include "gate_wifi.h"
#include "gate_display.h"
#include "gate_barrier.h"
#include "gate_sensor.h"
#include "gate_camera.h"
#include "gate_backend.h"
#include "gate_rfid.h"
#include "gate_diagnostics.h"
#include <Preferences.h>
#include <esp_system.h>

namespace {
GatePhase currentState=GATE_IDLE;
String pendingGuestPlate,pendingGuestImageUrl;
uint32_t guestWindowStartedAt=0,vehicleCycle=0;
int availableSlotCount=-1;
bool slotRefreshNeeded=true;
VehicleReleaseTracker vehicleReleaseTracker;
EntranceTriggerTracker entranceTrigger;
StableVehiclePresence exitPresence;
String pendingExitCommand,lastCompletedExitCommand;
bool exitCompletionSaved=false,exitPollStarted=false;
uint32_t lastExitPollAt=0,lastSensorLogAt=0;
uint32_t exitPendingStartedAt=0;
bool exitIsGuest=false, exitIsEntry=false;
double exitTotalFee=-1;
uint32_t exitIdentityStartedAt=0;
}
void publishRfidPolicy(GatePhase phase) { updateRfidPolicy(phase,vehicleCycle,guestWindowStartedAt); }
void refreshParkingAvailability();
void pollExitCommand();
void acknowledgeExitCommand();
void setGatePhase(GatePhase phase) {
  if (serialDetailDebug && currentState != phase) {
    Serial.printf("[FLOW] phase=%d -> %d, cycle=%lu\n", (int)currentState,
                  (int)phase, (unsigned long)vehicleCycle);
  }
  currentState = phase;
  publishRfidPolicy(phase);
  setBackendPollingEnabled(phase==GATE_IDLE || phase==GATE_WAIT_LEAVE || phase==GATE_EXIT_PENDING);
}

void showParkingAvailability() {
  if (availableSlotCount >= 0) {
    lcdShow("Bai xe con", String(availableSlotCount) + " o do");
  } else {
    lcdShow("Bai xe con", "Chua ro so o do");
  }
}

void clearPendingVehicleState() {
  pendingGuestPlate = "";
  pendingGuestImageUrl = "";
  guestWindowStartedAt = 0;
}

void beginGuestWindow(const String &plate, const String &imageUrl) {
  pendingGuestPlate = plate;
  pendingGuestImageUrl = imageUrl;
  clearRfidScans();
  guestWindowStartedAt = millis();
  setGatePhase(GATE_WAIT_RFID);
  lcdShow("Khach vang lai", "Bien: " + pendingGuestPlate);
  Serial.printf("[GUEST] Bien=%s; cho RFID 15 giay.\n", pendingGuestPlate.c_str());
}

void completeVehicleEntry(const String &type, const String &plate) {
  // Recognition reserves the workflow only. The gate stays closed until the
  // lift reports that this slot's pallet is at 0.0 and the shuttle is retracted.
  clearPendingVehicleState();
  clearRfidScans();
  exitPollStarted=false;
  exitPendingStartedAt=millis();
  setGatePhase(GATE_EXIT_PENDING);
  requestBackendRefresh();
  lcdShow("Dang chuan bi pallet", "Cho thang xuong");
  Serial.printf("[ENTRY] %s %s: cho pallet cua dung o, chua mo cong.\n", type.c_str(), plate.c_str());
}

void finishGuestWindow() {
  setGatePhase(GATE_WAIT_LEAVE);
  vehicleReleaseTracker.reset();
  clearPendingVehicleState();
  lcdShow("Het 15 giay", "Chua check-in");
  Serial.println("[GUEST] Het han RFID. Khong mo cong, xoa bien so cho xe nay.");
  vTaskDelay(pdMS_TO_TICKS(1500));
  showParkingAvailability();
}

void processGuestRfid(const RfidScanMessage &scan) {
  RfidPolicy policy = {currentState, vehicleCycle, guestWindowStartedAt};
  if (!acceptsGuestScan(policy, scan)) return;
  setGatePhase(GATE_SUBMITTING_RFID);
  lcdShow("Dang gan the", "Voi bien so xe");
  String action;
  String event;
  String message;
  bool ok = postRfidScan(String(scan.uid), pendingGuestPlate, pendingGuestImageUrl,
                         action, event, message, true);
  if (ok && action == "wait_lift" && event == "checkin") {
    completeVehicleEntry("Khach vang lai", pendingGuestPlate);
    return;
  }
  Serial.println("[GUEST] Chua check-in: " + message);
  if (ok && action == "reject") {
    lcdShow("The bi tu choi", "Quet the khac");
  } else {
    lcdShow("Loi backend", "Quet the thu lai");
  }
  vTaskDelay(pdMS_TO_TICKS(1000));
  if (guestWindowExpired(millis(), guestWindowStartedAt)) {
    finishGuestWindow();
  } else {
    // Retry phai la lan quet moi, khong tu dong gui lai UID cu.
    clearRfidScans();
    setGatePhase(GATE_WAIT_RFID);
  }
}

void processIdleRfid(const RfidScanMessage &scan) {
  if ((scan.phase != GATE_IDLE && scan.phase != GATE_WAIT_LEAVE) ||
      scan.cycle != vehicleCycle) return;
  // Giu checkout RFID cu; the moi quet khi chua co xe khong duoc luu de check-in.
  setGatePhase(GATE_SUBMITTING_RFID);
  String action;
  String event;
  String message;
  bool ok = postRfidScan(String(scan.uid), "", "", action, event, message);
  if (ok && action == "wait_lift" && event == "checkout") {
    // Checkout queues a durable exit command. The common poll path opens and
    // holds the servo; no five-second timer is used for exiting cars.
    Serial.println("[EXIT] RFID da checkout; nhan lenh mo tu backend.");
    exitPollStarted = false;
    exitPendingStartedAt = millis();
    setGatePhase(GATE_EXIT_PENDING);
    requestBackendRefresh();
    lcdShow("Dang lay xe", "Cho lenh mo cong");
    return;
  }
  setGatePhase(GATE_IDLE);
  showParkingAvailability();
}

bool vehicleHasLeft(float distance) {
  return vehicleReleaseTracker.update(distance, millis());
}

void beginVehicleExit(const String &commandId, const String &type, const String &plate, double totalFee, bool entry = false) {
  if (!moveExitBarrier(SERVO_OPEN_DEG)) {
    Serial.println("[EXIT] Khong mo duoc servo; giu lenh backend de thu lai.");
    return;
  }
  pendingExitCommand = commandId;
  exitIsEntry = entry;
  exitIsGuest = !entry && type == "RFID";
  requestBackendOpened(commandId);
  exitTotalFee = totalFee;
  exitIdentityStartedAt = millis();
  exitCompletionSaved = false;
  clearPendingVehicleState();
  ++vehicleCycle;
  clearRfidScans();
  exitPresence.reset();
  vehicleReleaseTracker.reset();
  setGatePhase(GATE_EXIT_WAIT_TRIGGER);
  lcdShow(entry ? "Pallet da san sang" : (type == "RFID" ? "Khach vang lai ra" : "Khach app lay xe"), "Bien: " + plate);
  Serial.printf("[EXIT] Lenh=%s, bien=%s. Giu cong MO cho den khi xe qua HC-SR04.\n",
                commandId.c_str(), plate.c_str());
}

// Khong delay: van do HC-SR04/giu cong mo trong khi cho hien bien so 2 giay.
void showExitFee() {
  if (!exitIsGuest || uint32_t(millis()-exitIdentityStartedAt)<2000) return;
  if (exitTotalFee<0) {
    lcdShow("Tien gui xe", "Chua co du lieu");
    return;
  }
  char amount[32];
  snprintf(amount,sizeof(amount),"%.0f VND",exitTotalFee);
  lcdShow("Tien gui xe",String(amount));
}

bool saveCompletedExitCommand() {
  Preferences prefs;
  if (!prefs.begin("gate-exit", false)) return false;
  prefs.putString("completed", pendingExitCommand);
  bool ok = prefs.getString("completed", "") == pendingExitCommand;
  prefs.end();
  if (ok) lastCompletedExitCommand = pendingExitCommand;
  return ok;
}

void finishVehicleExit() {
  if (!moveExitBarrier(SERVO_CLOSED_DEG)) return;
  setGatePhase(GATE_EXIT_ACK);
  exitCompletionSaved = saveCompletedExitCommand();
  exitPollStarted = false;
  lcdShow("Da dong cong", "Xe da di qua");
  Serial.printf("[EXIT] Xe da qua; dong cong, xac nhan lenh %s.\n", pendingExitCommand.c_str());
}

bool exitRequestDue() {
  if (exitPollStarted && uint32_t(millis() - lastExitPollAt) < 2000) return false;
  exitPollStarted = true;
  lastExitPollAt = millis();
  return true;
}
void refreshParkingAvailability() {
  if (slotRefreshNeeded) { requestBackendRefresh(); slotRefreshNeeded=false; }
  int count=cachedAvailableSlots();
  if (count != availableSlotCount) {
    if (count >= 0) Serial.printf("[CHO XE] Bai xe con %d o.\n", count);
    else Serial.println("[CHO XE] Chua cap nhat duoc so o do.");
    availableSlotCount=count;
  }
  showParkingAvailability();
}
void pollExitCommand() {
  ExitCommand command;
  if (!readCachedExit(command) || !exitRequestDue()) return;
  String id=command.id;
  if (id==lastCompletedExitCommand) {
    pendingExitCommand=id; exitCompletionSaved=true;
    setGatePhase(GATE_EXIT_ACK); exitPollStarted=false;
    return;
  }
  beginVehicleExit(id,command.type,command.plate,command.totalFee,command.entry);
}
void acknowledgeExitCommand() {
  if (!exitRequestDue()) return;
  if (!exitCompletionSaved) exitCompletionSaved=saveCompletedExitCommand();
  if (!exitCompletionSaved) { lcdShow("Loi luu NVS","Cong da dong"); return; }
  if (!completeBackendExit(pendingExitCommand)) return;
  pendingExitCommand=""; ++vehicleCycle; clearRfidScans();
  entranceTrigger.rearmAfterClear(); setGatePhase(GATE_IDLE);
  slotRefreshNeeded=true; showParkingAvailability();
}
void showCaptureFailure() {
  switch (lastCaptureStatus()) {
    case CaptureStatus::NoPlate: lcdShow("Chua thay bien so","Chinh lai camera"); break;
    case CaptureStatus::OcrUnreadable: lcdShow("Da thay bien so","Khong doc ro chu"); break;
    case CaptureStatus::CameraError: lcdShow("Loi camera","Khong chup duoc"); break;
    case CaptureStatus::WifiError: lcdShow("Mat WiFi","Kiem tra ket noi"); break;
    case CaptureStatus::InvalidResponse: lcdShow("Loi du lieu AI","Kiem tra server"); break;
    default: lcdShow("Loi ket noi AI","Kiem tra server"); break;
  }
}
void setupGateway() {
  Serial.begin(115200);
  pinMode(CONFIG_BUTTON_PIN,INPUT_PULLUP);
  bool portal=configButtonAtStartup();
  Serial.printf("\n[GATEWAY %s] Khoi dong, reset=%d.\n",GATEWAY_VERSION,(int)esp_reset_reason());
  initLcd();
  initGateSensor();
  setupGateWifi(portal);
  bool cameraOk=initGateCamera();
  if (cameraOk) cameraOk=testGateCamera("Truoc servo/RFID");
  bool servoOk=initBarrier();
  publishRfidPolicy(GATE_IDLE);
  bool rfidOk=initGateRfid();
  if (cameraOk) cameraOk=testGateCamera("Sau servo/RFID");
  Preferences prefs;
  if (prefs.begin("gate-exit",true)) {
    lastCompletedExitCommand=prefs.getString("completed",""); prefs.end();
  }
  entranceTrigger.reset();
  bool backendOk=startBackendPolling();
  Serial.printf("[KHOI TAO] Camera=%s RFID=%s Servo=%s LCD=%s Poll=%s.\n",
    cameraOk?"OK":"LOI",rfidOk?"OK":"LOI",servoOk?"OK":"LOI",
    isLcdReady()?"OK":"LOI",backendOk?"OK":"LOI");
  Serial.println("[HC-SR04] Cho vung trong sau reset; chi chup khi xe den on dinh.");
  refreshParkingAvailability();
}
bool openPortalForServerFailure(bool vehicleReleased) {
  // Never reboot with an open barrier, an RFID window, or an unacknowledged exit.
  if ((currentState!=GATE_IDLE && currentState!=GATE_WAIT_LEAVE) ||
      !vehicleReleased || pendingExitCommand.length()>0) return false;
  int servers=serverConfigPortalNeeded();
  if (!servers) return false;
  static bool attempted=false;
  static uint32_t attemptedAt=0;
  if (attempted && uint32_t(millis()-attemptedAt)<5000) return false;
  attempted=true; attemptedAt=millis();
  if (!markConfigPortalForNextBoot()) {
    Serial.println("[CONFIG] Khong luu duoc yeu cau portal; thu lai sau 5 giay.");
    return false;
  }
  Serial.printf("[CONFIG] %s%s khong phan hoi tai %s hon 60 giay. Mo Wi-Fi de doi IP.\n",
                servers&1 ? "BE " : "", servers&2 ? "AI" : "",gateServerHost().c_str());
  setBackendPollingEnabled(false);
  lcdShow("Loi ket noi server","Mo WiFi cai dat");
  delay(300);
  ESP.restart(); // Boot into the existing AP-only portal before hardware tasks start.
  return true;
}
void runGateway() {
  handleSerialConfigCommand();
  maintainLcd();
  // Exit commands and RFID checkout have priority over entrance detection,
  // including after a failed camera capture. Do not poll while a car passes.
  if (currentState == GATE_IDLE || currentState == GATE_WAIT_LEAVE) {
    RfidScanMessage scan;
    if (readRfidScan(scan)) processIdleRfid(scan);
    pollExitCommand();
  }
  if (currentState == GATE_EXIT_PENDING) pollExitCommand();
  if (currentState == GATE_EXIT_WAIT_TRIGGER || currentState == GATE_EXIT_WAIT_CLEAR) {
    showExitFee();
  }
  float distance = getDistanceCM();
  bool hasLeft = vehicleHasLeft(distance);
  if (openPortalForServerFailure(hasLeft)) return;
  if (ultrasonicDebug && uint32_t(millis() - lastSensorLogAt) >= 1000) {
    lastSensorLogAt = millis();
    Serial.printf("[HC-SR04] distance=%.1fcm, entry_armed=%d, phase=%d\n",
                  distance, entranceTrigger.armed ? 1 : 0, (int)currentState);
  }
  switch (currentState) {
    case GATE_IDLE:
      if (entranceTrigger.update(distance, millis())) {
          ++vehicleCycle;
          vehicleReleaseTracker.reset();
          setGatePhase(GATE_CHECKING_PLATE);
          clearRfidScans();
          clearPendingVehicleState();
          lcdShow("Phat hien xe", "Dang kiem tra bien so");
          Serial.printf("[XE VAO] Phat hien xe %.1fcm; dang doc bien so.\n", distance);
          String imageUrl;
          PlateBackendResult aiDecision = PLATE_BACKEND_ERROR;
          bool decisionProvided = false;
          String plate = captureAndDetectPlate(&imageUrl, &aiDecision, &decisionProvided);
          if (plate.length() > 0) {
            // Tuong thich AI cu; AI moi da goi BE thi tuyet doi khong POST lai.
            PlateBackendResult result = decisionProvided ? aiDecision :
              checkPlateWithBackend(plate, imageUrl);
            if (result == PLATE_BACKEND_WAIT_LIFT) {
              completeVehicleEntry("Khach dat app", plate);
            } else if (result == PLATE_BACKEND_UNMATCHED) {
              beginGuestWindow(plate, imageUrl);
            } else {
              setGatePhase(GATE_WAIT_LEAVE);
              lcdShow("Loi backend", "Chua mo cong");
            }
          } else {
            setGatePhase(GATE_WAIT_LEAVE);
            showCaptureFailure();
          }
      } else {
        if (currentState == GATE_IDLE) refreshParkingAvailability();
      }
      break;

    case GATE_WAIT_RFID: {
      RfidScanMessage scan;
      // Nhan the theo thoi diem doc, ke ca loop xu ly cham hon deadline.
      while (currentState == GATE_WAIT_RFID &&
             readRfidScan(scan)) {
        processGuestRfid(scan);
      }
      if (currentState != GATE_WAIT_RFID) break;
      if (gatePhaseAfterTick(currentState, millis(), guestWindowStartedAt, hasLeft) == GATE_WAIT_LEAVE) {
        finishGuestWindow();
      } else {
        uint32_t elapsed = millis() - guestWindowStartedAt;
        uint32_t remaining = (GUEST_RFID_WAIT_MS - elapsed + 999) / 1000;
        // Luon cho thay bien so da nhan dien, luan phien voi huong dan/timeout.
        if (elapsed % 6000 < 3000) {
          lcdShow("Khach vang lai", "Bien: " + pendingGuestPlate);
        } else {
          lcdShow("Vui long quet the", "Con " + String(remaining) + " giay");
        }
      }
      break;
    }

    case GATE_WAIT_LEAVE:
      // Khong chup lai/gan the lai cho cung xe neu xe van dung che cam bien.
      if (gatePhaseAfterTick(currentState, millis(), guestWindowStartedAt, hasLeft) == GATE_IDLE) {
        ++vehicleCycle;
        clearPendingVehicleState();
        clearRfidScans();
        setGatePhase(GATE_IDLE);
        entranceTrigger.rearmAfterClear();
        slotRefreshNeeded = true;
        showParkingAvailability();
      }
      break;

    case GATE_EXIT_WAIT_TRIGGER:
      // No camera/AI and no time-based closing while the exit gate is open.
      if (exitPresence.update(distance, millis())) {
        setGatePhase(GATE_EXIT_WAIT_CLEAR);
        vehicleReleaseTracker.reset();
        if (!exitIsGuest) lcdShow("Xe dang qua cong", "Cho xe di het");
        Serial.println("[EXIT] HC-SR04 da kich hoat; cho xe roi cam bien roi dong.");
      }
      break;

    case GATE_EXIT_PENDING:
      // RFID checkout has committed. Do not mistake this departing car for
      // a new arrival while the background worker waits for its durable command.
      if (uint32_t(millis()-exitPendingStartedAt) >= 600000) {
        setGatePhase(GATE_WAIT_LEAVE);
        vehicleReleaseTracker.reset();
        lcdShow("Thang chua san sang", "Kiem tra loi thang");
      }
      break;

    case GATE_EXIT_WAIT_CLEAR:
      if (hasLeft) finishVehicleExit();
      break;

    case GATE_EXIT_ACK:
      acknowledgeExitCommand();
      break;

    case GATE_CHECKING_PLATE:
    case GATE_SUBMITTING_RFID:
      break;
  }
  delay(60); // HC-SR04: space pings to avoid echoes from the previous pulse.
}
