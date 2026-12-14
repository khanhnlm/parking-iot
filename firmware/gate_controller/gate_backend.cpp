#include "gate_backend.h"
#include "gate_config.h"
#include "gate_wifi.h"
#include "gate_diagnostics.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "gate_polling.h"
static void configureBackendHttp(HTTPClient &http) {
  http.setReuse(false); http.useHTTP10(true);
  http.setConnectTimeout(2500); http.setTimeout(5000);
}

namespace {
portMUX_TYPE cacheMux = portMUX_INITIALIZER_UNLOCKED;
bool pollingEnabled = true, refreshRequested = true;
uint32_t generation = 0, slotsAt = 0, exitAt = 0;
int cachedSlots = -1;
ExitCommand cachedCommand;
char openedCommandId[20] = {};
ServerReachability backendReachability, aiReachability;

struct PollHealth {
  uint8_t failures = 0;
  bool reported = false;
  uint32_t loggedAt = 0;
  void update(const char *name, bool ok, int code) {
    if (ok) {
      if (reported) Serial.printf("[%s] Da ket noi lai.\n", name);
      failures = 0; reported = false;
    } else {
      if (failures < 255) ++failures;
      if (failures >= 3 && (!reported || uint32_t(millis()-loggedAt) >= 60000)) {
        Serial.printf("[%s] Khong lien lac duoc backend (HTTP=%d); tu thu lai.\n", name, code);
        reported = true; loggedAt = millis();
      }
    }
  }
};
}

void setBackendPollingEnabled(bool enabled) {
  portENTER_CRITICAL(&cacheMux);
  if (pollingEnabled != enabled) {
    pollingEnabled = enabled;
    ++generation;
    cachedCommand = ExitCommand{};
    backendReachability.reset();
    aiReachability.reset();
    if (enabled) refreshRequested = true;
  }
  portEXIT_CRITICAL(&cacheMux);
}
void requestBackendRefresh() {
  portENTER_CRITICAL(&cacheMux);
  refreshRequested = true;
  portEXIT_CRITICAL(&cacheMux);
}
int serverConfigPortalNeeded() {
  portENTER_CRITICAL(&cacheMux);
  uint32_t now=millis();
  int mask=pollingEnabled ?
    (backendReachability.needsConfiguration(now) ? 1 : 0) |
    (aiReachability.needsConfiguration(now) ? 2 : 0) : 0;
  portEXIT_CRITICAL(&cacheMux);
  return mask;
}
int cachedAvailableSlots() {
  portENTER_CRITICAL(&cacheMux);
  int count = cachedSlots;
  uint32_t at = slotsAt;
  portEXIT_CRITICAL(&cacheMux);
  return uint32_t(millis()-at) < 30000 ? count : -1;
}
bool readCachedExit(ExitCommand &command) {
  portENTER_CRITICAL(&cacheMux);
  command = cachedCommand;
  bool valid = pollingEnabled && command.id[0] && uint32_t(millis()-exitAt) < 10000;
  portEXIT_CRITICAL(&cacheMux);
  return valid;
}
String backendBaseUrl() {
  return "http://" + gateServerHost() + ":" + String(BACKEND_SERVER_PORT);
}

String backendPlateUrl() { return backendBaseUrl() + "/api/gate/plate-detected"; }

String backendRfidUrl()  { return backendBaseUrl() + "/api/gate/rfid-scan"; }

PlateBackendResult checkPlateWithBackend(const String &plate,
                                         const String &imageUrl) {
  if (plate.length() == 0) return PLATE_BACKEND_ERROR;
  if (WiFi.status() != WL_CONNECTED) {

    return PLATE_BACKEND_ERROR;
  }

  PlateBackendResult result = PLATE_BACKEND_ERROR;
  HTTPClient http;
  http.begin(backendPlateUrl());
  configureBackendHttp(http);
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(15000);

  DynamicJsonDocument payloadDoc(512);
  payloadDoc["plate_number"] = plate;
  payloadDoc["device_code"] = DEVICE_CODE;
  if (imageUrl.length() > 0) payloadDoc["image_url"] = imageUrl;
  String payload;
  serializeJson(payloadDoc, payload);
  int code = http.POST(payload);

  if (code >= 200 && code < 300) {
    String response = http.getString();
    if (serialDetailDebug) Serial.printf("✅ Backend plate-detected [%d]: %s\n", code, response.c_str());

    DynamicJsonDocument doc(1024);
    if (!deserializeJson(doc, response) && doc["matched"].is<bool>()) {
      bool matched = doc["matched"] | false;
      String action = doc["action"] | "";
      if (matched && action == "wait_lift") {
        result = PLATE_BACKEND_WAIT_LIFT;
      } else if (!matched) {
        result = PLATE_BACKEND_UNMATCHED;
        Serial.println("ℹ️ Biển số không khớp đặt chỗ nào — cần nhân viên xử lý (cấp thẻ RFID).");
      }
    }
  } else {
    Serial.printf("❌ Gọi backend plate-detected thất bại: %s\n", http.errorToString(code).c_str());

  }
  http.end();

  return result;
}

bool postRfidScan(const String &uid,
                  const String &plate,
                  const String &imageUrl,
                  String &action,
                  String &event,
                  String &message,
                  bool checkinOnly) {
  action = "";
  event = "";
  message = "";

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("❌ Mất WiFi, không gửi được UID.");
    return false;
  }

  HTTPClient http;
  http.begin(backendRfidUrl());
  configureBackendHttp(http);
  http.addHeader("Content-Type", "application/json");
  http.setConnectTimeout(10000);
  http.setTimeout(30000);

  DynamicJsonDocument payloadDoc(512);
  payloadDoc["rfid_uid"] = uid;
  if (checkinOnly) payloadDoc["intent"] = "checkin";
  payloadDoc["device_code"] = DEVICE_CODE;
  if (plate.length() > 0) payloadDoc["plate_number"] = plate;
  if (imageUrl.length() > 0) payloadDoc["image_url"] = imageUrl;
  String payload;
  serializeJson(payloadDoc, payload);

  if (serialDetailDebug) {
    Serial.printf("[RFID HTTP] UID=%s, bien=%s, intent=%s\n",
                  uid.c_str(), plate.c_str(), checkinOnly ? "checkin" : "checkout/legacy");
  }

  int code = http.POST(payload);
  bool gotResponse = code >= 200 && code < 300;
  if (code > 0) {
    String response = http.getString();
    if (serialDetailDebug) Serial.printf("[RFID HTTP] HTTP=%d, JSON=%s\n", code, response.c_str());

    DynamicJsonDocument doc(1536);
    DeserializationError jsonError = deserializeJson(doc, response);
    if (!jsonError) {
      action = doc["action"] | "";
      event = doc["event"] | "";
      message = doc["error"] | "";
      if (message.length() == 0) message = doc["message"] | "";
      Serial.printf("[RFID] HTTP=%d, action=%s%s%s.\n", code, action.c_str(),
                    plate.length() > 0 ? ", bien=" : "",
                    plate.length() > 0 ? plate.c_str() : "");
      // 4xx reject duoc hien thi nhu tu choi, 5xx khong duoc coi la thanh cong.
      gotResponse = gotResponse || (code >= 400 && code < 500 && action == "reject");
    } else {
      Serial.printf("[RFID] Loi parse JSON backend: %s\n", jsonError.c_str());
      gotResponse = false;
    }
  } else {
    Serial.printf("❌ Gọi backend rfid-scan thất bại: %s\n",
                  http.errorToString(code).c_str());
  }

  http.end();

  return gotResponse;
}


// Only this task polls. It never reads HC-SR04 or touches LCD/servo/state-machine.
// Each request owns its HTTPClient/socket; no shared HTTP mutex blocks the loop.
static int getBackendJson(const String &path, JsonDocument &doc) {
  if (WiFi.status()!=WL_CONNECTED) return -1;
  HTTPClient http;
  configureBackendHttp(http);
  if (!http.begin(backendBaseUrl()+path)) return -1;
  int code=http.GET();
  if (code==200) {
    if (http.getSize()>4096) code=-100;
    else if (deserializeJson(doc,http.getStream())) code=-100;
  }
  http.end();
  return code;
}

// Read-only health probes. No OCR, image upload or parking mutation is triggered.
static bool probeGateServer(uint16_t port, const char *service) {
  if (WiFi.status()!=WL_CONNECTED) return false;
  HTTPClient http;
  configureBackendHttp(http);
  http.setConnectTimeout(1000); http.setTimeout(2000);
  if (!http.begin("http://"+gateServerHost()+":"+String(port)+"/")) return false;
  int code=http.GET();
  JsonDocument doc;
  bool ok=code==200 && http.getSize()<=2048 &&
          !deserializeJson(doc,http.getStream()) &&
          String(doc["status"] | "")=="online" &&
          String(doc["service"] | "")==service;
  http.end();
  return ok;
}

void requestBackendOpened(const String &id) {
  portENTER_CRITICAL(&cacheMux);
  id.toCharArray(openedCommandId, sizeof(openedCommandId));
  portEXIT_CRITICAL(&cacheMux);
}
static bool postBackendOpened(const char *id) {
  if (WiFi.status()!=WL_CONNECTED) return false;
  HTTPClient http;
  configureBackendHttp(http);
  if (!http.begin(backendBaseUrl()+"/api/gate/exit-command/"+id+"/opened")) return false;
  http.addHeader("Content-Type","application/json");
  int code=http.POST("{\"device_code\":\""+String(DEVICE_CODE)+"\"}");
  JsonDocument doc;
  bool ok=code==200 && !deserializeJson(doc,http.getStream()) &&
          doc["ok"].is<bool>() && doc["ok"].as<bool>() && String(doc["command_id"] | "")==id;
  http.end();
  return ok;
}

static void backendPollingTask(void *) {
  PollSchedule exits, slots, opened;
  PollSchedule serverChecks;
  PollHealth exitHealth, slotHealth;
  for (;;) {
    char openedId[20];
    portENTER_CRITICAL(&cacheMux);
    strlcpy(openedId, openedCommandId, sizeof(openedId));
    portEXIT_CRITICAL(&cacheMux);
    if (openedId[0] && opened.due(millis())) {
      bool ok=postBackendOpened(openedId);
      opened.completed(millis(),ok,1000);
      if (ok) {
        portENTER_CRITICAL(&cacheMux);
        if (strcmp(openedId,openedCommandId)==0) openedCommandId[0]=0;
        portEXIT_CRITICAL(&cacheMux);
      }
    }
    portENTER_CRITICAL(&cacheMux);
    bool enabled=pollingEnabled;
    bool refresh=refreshRequested;
    uint32_t requestGeneration=generation;
    if (enabled) refreshRequested=false;
    portEXIT_CRITICAL(&cacheMux);
    if (!enabled) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
    if (refresh) {
      // Foreground requests do not bypass failure backoff.
      if (!exits.failures) exits.started=false;
      if (!slots.failures) slots.started=false;
    }
    if (exits.due(millis())) {
      JsonDocument doc;
      int code=getBackendJson("/api/gate/exit-command?workflow_version=2&device_code="+String(DEVICE_CODE),doc);
      ExitCommand command;
      String action=doc["action"] | "";
      bool ok=code==200 && (action=="none" || action=="open_barrier");
      if (ok && action=="open_barrier") {
        String id=doc["command_id"] | "";
        String type=doc["customer_type"] | "";
        String plate=doc["plate_number"] | "";
        ok=id.length()>0 && id.length()<sizeof(command.id) &&
           (type=="APP" || type=="RFID") && plate.length()>0 && plate.length()<sizeof(command.plate);
        for (size_t i=0;i<id.length();++i) if (id[i]<'0' || id[i]>'9') ok=false;
        if (ok) {
          command.entry = String(doc["event_type"] | "") == "ENTRY";
          id.toCharArray(command.id,sizeof(command.id));
          type.toCharArray(command.type,sizeof(command.type));
          plate.toCharArray(command.plate,sizeof(command.plate));
          if (doc["total_fee"].is<double>()) {
            double fee=doc["total_fee"].as<double>();
            if (fee>=0 && fee<1e12) command.totalFee=fee;
          }
        }
      }
      if (!ok) command=ExitCommand{};
      portENTER_CRITICAL(&cacheMux);
      // Discard a response that began before a foreground transition/ack.
      if (generation==requestGeneration && pollingEnabled) {
        cachedCommand=command; exitAt=millis();
      }
      portEXIT_CRITICAL(&cacheMux);
      exits.completed(millis(),ok,2000);
      exitHealth.update("EXIT",ok,code==200 && !ok ? -100 : code);
    }
    portENTER_CRITICAL(&cacheMux);
    bool stillEnabled=pollingEnabled && generation==requestGeneration;
    portEXIT_CRITICAL(&cacheMux);
    if (stillEnabled && slots.due(millis())) {
      JsonDocument doc;
      int code=getBackendJson("/api/gate/status",doc);
      bool ok=code==200 && doc["available_slots"].is<int>() && doc["available_slots"].as<int>()>=0;
      int count=ok ? doc["available_slots"].as<int>() : -1;
      portENTER_CRITICAL(&cacheMux);
      if (generation==requestGeneration) { cachedSlots=count; slotsAt=millis(); }
      portEXIT_CRITICAL(&cacheMux);
      slots.completed(millis(),ok,10000);
      slotHealth.update("SLOTS",ok,code==200 && !ok ? -100 : code);
    }
    portENTER_CRITICAL(&cacheMux);
    stillEnabled=pollingEnabled && generation==requestGeneration;
    portEXIT_CRITICAL(&cacheMux);
    if (stillEnabled && serverChecks.due(millis())) {
      bool backendOk=probeGateServer(BACKEND_SERVER_PORT,"Smart Parking API");
      bool aiOk=probeGateServer(AI_SERVER_PORT,"Smart Parking AI Trigger Server");
      portENTER_CRITICAL(&cacheMux);
      // Never publish failures from a request spanning a vehicle transition.
      if (generation==requestGeneration && pollingEnabled) {
        backendReachability.completed(millis(),backendOk);
        aiReachability.completed(millis(),aiOk);
      }
      portEXIT_CRITICAL(&cacheMux);
      serverChecks.completed(millis(),true,10000);
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// Legacy API retained as a no-op: never fetch an unassigned pallet on sensor trigger.
void requestParkPrefetch() {}
bool startBackendPolling() {
  return xTaskCreatePinnedToCore(backendPollingTask,"gateBackend",8192,nullptr,1,nullptr,0)==pdPASS;
}

bool completeBackendExit(const String &id) {
  if (WiFi.status()!=WL_CONNECTED) return false;
  HTTPClient http;
  configureBackendHttp(http);
  if (!http.begin(backendBaseUrl()+"/api/gate/exit-command/"+id+"/complete")) return false;
  http.addHeader("Content-Type","application/json");
  int code=http.POST("{\"device_code\":\""+String(DEVICE_CODE)+"\"}");
  JsonDocument doc;
  bool ok=code==200 && !deserializeJson(doc,http.getStream()) &&
          doc["ok"].is<bool>() && doc["ok"].as<bool>() &&
          String(doc["command_id"] | "")==id;
  http.end();
  static PollHealth health;
  health.update("EXIT ACK",ok,code==200 && !ok ? -100 : code);
  if (!ok) return false;
  portENTER_CRITICAL(&cacheMux);
  ++generation; cachedCommand=ExitCommand{}; refreshRequested=true;
  portEXIT_CRITICAL(&cacheMux);
  return true;
}
