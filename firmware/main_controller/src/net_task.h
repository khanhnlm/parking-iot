#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_system.h>
#include "queues.h"
#include "net_config.h"
#include "park_polling.h"
#include "startup_queue_reset.h"

// ============================================================================
// net_task (core 0): poll GET /api/park/command, day lenh sang motor_task, roi
// POST /api/park/command/:id/complete khi co ket qua. Moi cuoc goi mang chi o
// task nay; motor_task (core 1) khong bao gio goi mang.
// ============================================================================
#define NET_POLL_INTERVAL_MS 1000
#define NET_HTTP_TIMEOUT_MS  3000
#define NET_WIFI_RETRY_MS    10000

inline StartupQueueReset &netStartupReset() {
    static StartupQueueReset reset;
    return reset;
}

// Ket qua cua lenh chay gan nhat. Luu NVS de: (1) POST loi/reset van khong mat
// ket qua, (2) server con tra lai lenh do thi chi bao lai, khong chay lai.
struct NetLastResult {
    char id[PARK_CMD_ID_LEN];
    bool ok;
    bool reported;
    char errorCode[64];
};

inline NetLastResult &netLastResult() {
    static NetLastResult r{};
    return r;
}

inline void netLastResultLoad() {
    Preferences p;
    p.begin("netres", true);
    NetLastResult &r = netLastResult();
    String id = p.getString("id", "");
    strlcpy(r.id, id.c_str(), sizeof(r.id));
    r.ok = p.getBool("ok", false);
    r.reported = p.getBool("rep", true);
    strlcpy(r.errorCode, p.getString("error", "").c_str(), sizeof(r.errorCode));
    p.end();
}

inline void netLastResultSave() {
    Preferences p;
    p.begin("netres", false);
    const NetLastResult &r = netLastResult();
    p.putString("id", r.id);
    p.putBool("ok", r.ok);
    p.putBool("rep", r.reported);
    p.putString("error", r.errorCode);
    p.end();
}

inline String netBaseUrl() {
    const NetConfig &c = netConfig();
    return String("http://") + c.host + ":" + c.port + "/api/park";
}

// Tra ve ma HTTP (<0 = loi ket noi), body dien vao *body neu khac null.
inline int netHttp(const String &url, const char *postBody, String *body) {
    WiFiClient client;
    HTTPClient http;
    http.setConnectTimeout(NET_HTTP_TIMEOUT_MS);
    http.setTimeout(NET_HTTP_TIMEOUT_MS);
    if (!http.begin(client, url)) return -1;
    int code;
    if (postBody) {
        http.addHeader("Content-Type", "application/json");
        code = http.POST(postBody);
    } else {
        code = http.GET();
    }
    if (body && code > 0) *body = http.getString();
    http.end();
    return code;
}

inline bool netResetStartupQueue() {
    StartupQueueReset &reset = netStartupReset();
    if (reset.ready) return true;
    if (!reset.bootId[0]) reset.begin(esp_random(), esp_random(), esp_random(), esp_random());
    JsonDocument request;
    request["device_code"] = netConfig().deviceCode;
    request["boot_id"] = reset.bootId;
    String payload;
    serializeJson(request, payload);
    String body;
    int code = netHttp(netBaseUrl() + "/startup/reset", payload.c_str(), &body);
    JsonDocument response;
    if (code != 200 || deserializeJson(response, body.c_str()) ||
        !response["ok"].is<bool>() || !response["ok"].as<bool>() ||
        !response["device_code"].is<const char *>() ||
        strcmp(response["device_code"].as<const char *>(), netConfig().deviceCode.c_str()) != 0 ||
        !response["deleted_count"].is<uint32_t>() ||
        !reset.acknowledge(response["boot_id"] | "")) {
        Serial.printf("[net] Chua xac nhan xoa lenh ton (HTTP %d). Dung yen, se thu lai.\n", code);
        return false;
    }
    Serial.printf("[net] Da xoa %lu lenh ton. Dung yen cho lenh moi; khong tu ve 0.0.\n",
        (unsigned long)response["deleted_count"].as<uint32_t>());
    return true;
}

inline void netWifiMaintain() {
    static uint32_t lastBegin = 0;
    static bool wasConnected = false;
    static bool warnedNoSsid = false;
    const NetConfig &c = netConfig();

    if (c.ssid.length() == 0) {
        if (!warnedNoSsid) {
            Serial.println("[net] Chua cau hinh WiFi - vao config mode, dung 'set ssid ...'");
            warnedNoSsid = true;
        }
        return;
    }
    bool connected = WiFi.status() == WL_CONNECTED;
    if (connected != wasConnected) {
        wasConnected = connected;
        if (connected) {
            Serial.printf("[net] Da ket noi WiFi, IP: %s, kenh %d\n",
                          WiFi.localIP().toString().c_str(), (int)WiFi.channel());
        }
        else           Serial.println("[net] Mat ket noi WiFi, dang ket noi lai...");
    }
    if (!connected && (lastBegin == 0 || millis() - lastBegin >= NET_WIFI_RETRY_MS)) {
        lastBegin = millis();
        WiFi.disconnect();
        WiFi.begin(c.ssid.c_str(), c.pass.c_str());
    }
}

// POST ket qua; 2xx hoac 404 (lenh khong con) deu coi la xong de khong thu lai mai.
inline bool netReportResult() {
    NetLastResult &r = netLastResult();
    JsonDocument payload;
    payload["device_code"] = netConfig().deviceCode;
    payload["ok"] = r.ok;
    if (!r.ok && r.errorCode[0]) payload["error_code"] = r.errorCode;
    String body; serializeJson(payload, body);
    int code = netHttp(netBaseUrl() + "/command/" + r.id + "/complete", body.c_str(), nullptr);
    if ((code >= 200 && code < 300) || code == 404) {
        Serial.printf("[net] Da bao ket qua lenh %s (%s), HTTP %d\n", r.id, r.ok ? "ok" : "loi", code);
        r.reported = true;
        netLastResultSave();
        return true;
    }
    Serial.printf("[net] Bao ket qua lenh %s that bai (HTTP %d), se thu lai\n", r.id, code);
    return false;
}

// Network task alone talks to the backend. The motor waits on a local queue.
inline bool netPollExchange(const char *id) {
    JsonDocument request;
    request["device_code"] = netConfig().deviceCode;
    String payload; serializeJson(request, payload);
    String body;
    int code = netHttp(netBaseUrl() + "/command/" + id + "/exchange", payload.c_str(), &body);
    VehicleExchangeStatus state{};
    if (code == 404 || code == 409) {
        state.rejected = true;
        xQueueOverwrite(netToMotorExchangeQueue(), &state);
        return true;
    }
    JsonDocument reply;
    if (code != 200 || deserializeJson(reply, body) ||
        !reply["ok"].is<bool>() || !reply["ok"].as<bool>() ||
        strcmp(reply["command_id"] | "", id) != 0 ||
        !reply["opened"].is<bool>() || !reply["cleared"].is<bool>()) return false;
    state.opened = reply["opened"].as<bool>();
    state.cleared = reply["cleared"].as<bool>();
    xQueueOverwrite(netToMotorExchangeQueue(), &state);
    return true;
}

// Tra ve true neu poll thanh cong (ke ca khi khong co lenh). *dispatched = true
// neu da day 1 lenh moi sang motor_task.
inline bool netPollCommand(bool *dispatched) {
    *dispatched = false;
    if (!netStartupReset().ready) return false;
    String body;
    static bool serverOk = false;
    int code = netHttp(netBaseUrl() + "/command?workflow_version=2&device_code=" + netConfig().deviceCode, nullptr, &body);
    if (code != 200) {
        if (serverOk) Serial.printf("[net] MAT ket noi server %s:%u\n", netConfig().host.c_str(), (unsigned)netConfig().port);
        serverOk = false;
        Serial.printf("[net] Poll lenh that bai (HTTP %d)\n", code);
        return false;
    }
    if (!serverOk) {
        serverOk = true;
        Serial.printf("[net] Da ket noi server %s:%u (device %s)\n", netConfig().host.c_str(),
                      (unsigned)netConfig().port, netConfig().deviceCode.c_str());
    }
    JsonDocument doc;
    if (deserializeJson(doc, body)) {
        Serial.println("[net] Phan hoi poll khong phai JSON hop le");
        return false;
    }
    if (doc["action"] == "none") return true;
    if (doc["action"] != "move") return false;
    if (!doc["workflow_version"].is<int>() || doc["workflow_version"].as<int>() != 2) {
        Serial.println("[net] Backend/lenh chua dung workflow 2. Khong chay.");
        return false;
    }

    const char *id = doc["command_id"] | "";
    int floor = doc["target_floor"] | -1;
    int angle = doc["target_angle"] | -1;
    if (strlen(id) == 0 || strlen(id) >= PARK_CMD_ID_LEN) {
        Serial.println("[net] command_id khong hop le");
        return false;
    }
    for (const char *p = id; *p; ++p) if (*p < '0' || *p > '9') return false;

    NetLastResult &last = netLastResult();
    if (strcmp(id, last.id) == 0 && !last.reported) {
        // Lenh nay da chay xong nhung server chua ghi nhan -> chi bao lai, khong chay lai.
        Serial.printf("[net] Lenh %s da chay xong nhung chua bao duoc - bao lai ket qua cu\n", id);
        return true;
    }
    if (strcmp(id, last.id) == 0) {
        // Da bao ket qua roi ma server van giao lai cung ma lenh: nguoi dung bam lai
        // (backend dung lai ma lenh cu) -> day la lan chay MOI, phai chay that.
        Serial.printf("[net] Lenh %s duoc giao lai sau khi da bao ket qua -> chay lai\n", id);
        last.id[0] = 0;
        netLastResultSave();
    }

    ParkMoveCmd cmd{};
    cmd.workflowVersion = 2;
    strlcpy(cmd.commandId, id, sizeof(cmd.commandId));
    // Loai lenh la khong duoc doan thanh STORE (se nhac pallet o cua vao).
    if (doc["command_type"] == "STORE")         cmd.commandType = PARK_CMD_STORE;
    else if (doc["command_type"] == "RETRIEVE") cmd.commandType = PARK_CMD_RETRIEVE;
    else if (doc["command_type"] == "PREFETCH") cmd.commandType = PARK_CMD_PREFETCH;
    else                                        cmd.commandType = PARK_CMD_INVALID;
    // Gia tri ngoai pham vi van gui sang motor_task de no tra ok=false ve server.
    cmd.targetFloor = (floor < 0 || floor > 255) ? 255 : (uint8_t)floor;
    cmd.targetDirection = (angle < 0 || angle > 255) ? 255 : (uint8_t)angle;
    if (xQueueSend(netToMotorQueue(), &cmd, 0) != pdTRUE) return false;
    Serial.printf("[net] Nhan lenh %s %s: tang %d, goc %d\n", id, (const char *)(doc["command_type"] | "?"), floor, angle);
    *dispatched = true;
    return true;
}

inline void netTaskFn(void *pvParameters) {
    (void)pvParameters;
    netConfigLoad();
    netConfigPrint();
    netLastResultLoad();
    Serial.println("[net] Khoi dong: cho backend xoa lenh ton truoc khi nhan lenh moi.");
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);

    PollSchedule pollSched;
    PollSchedule reportSched;
    PollSchedule startupSched;
    bool inFlight = false;
    char exchangeId[PARK_CMD_ID_LEN] = {};
    PollSchedule exchangeSched;

    for (;;) {
        netWifiMaintain();

        MotorStatusMsg status;
        if (xQueueReceive(motorToNetQueue(), &status, 0) == pdTRUE) {
            if (status.kind == 1) {
                strlcpy(exchangeId, status.commandId, sizeof(exchangeId));
                exchangeSched = PollSchedule();
            } else {
                exchangeId[0] = 0;
                NetLastResult &r = netLastResult();
                strlcpy(r.id, status.commandId, sizeof(r.id));
                strlcpy(r.errorCode, status.errorCode, sizeof(r.errorCode));
                r.ok = status.ok;
                r.reported = false;
                netLastResultSave();
                inFlight = false;
                reportSched = PollSchedule();
                Serial.printf("[net] Lenh %s xong: %s %s\n", r.id, r.ok ? "OK" : "LOI", r.errorCode);
            }
        }

        if (WiFi.status() == WL_CONNECTED) {
            uint32_t now = millis();
            if (!netStartupReset().ready) {
                if (startupSched.due(now)) startupSched.completed(now, netResetStartupQueue(), 0);
            } else if (!netLastResult().reported && netLastResult().id[0]) {
                if (reportSched.due(now)) reportSched.completed(now, netReportResult(), 0);
            } else if (exchangeId[0]) {
                if (exchangeSched.due(now)) exchangeSched.completed(now, netPollExchange(exchangeId), 1000);
            } else if (!inFlight && pollSched.due(now)) {
                bool dispatched = false;
                pollSched.completed(now, netPollCommand(&dispatched), NET_POLL_INTERVAL_MS);
                if (dispatched) inFlight = true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
