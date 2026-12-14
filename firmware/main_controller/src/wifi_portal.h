#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ArduinoJson.h>
#include "net_config.h"

// ============================================================================
// WiFi portal cho setting mode: ESP phat AP "PARK-SETUP-xxxx". Trang WiFi/server
// o http://192.168.4.1/wifi (co nut Scan do ten WiFi); trang "/" (chinh o) do
// config_mode.h dang ky sau portalStart().
// Luu vao NVS qua netConfigSave(); ap dung sau khi bam RESET.
// ============================================================================
#define PORTAL_AP_PASS "parking123" // toi thieu 8 ky tu (WPA2)

static const char PORTAL_PAGE[] PROGMEM = R"rawliteral(<!doctype html>
<html lang="vi"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cau hinh bai xe</title>
<style>
body{font-family:sans-serif;max-width:420px;margin:16px auto;padding:0 16px;color:#222}
h2{font-size:20px}label{display:block;margin-top:12px;font-size:14px}
input{width:100%;padding:10px;font-size:16px;box-sizing:border-box;margin-top:4px}
button{padding:10px 14px;font-size:16px;margin-top:14px;cursor:pointer}
#nets div{padding:8px;border-bottom:1px solid #ddd;cursor:pointer}#nets div:hover{background:#eef}
small{color:#666}#msg{margin-top:12px;font-weight:bold}
</style></head><body>
<p><a href="/">&larr; Chỉnh ô</a></p>
<h2>Cấu hình mạng main_controller</h2>
<button type="button" id="scan">Scan WiFi</button> <small id="scanst"></small>
<div id="nets"></div>
<form id="f">
<label>Tên WiFi (SSID)<input name="ssid" id="ssid" required maxlength="32"></label>
<label>Mật khẩu WiFi<input name="pass" type="password" maxlength="64" placeholder="Để trống = giữ mật khẩu cũ"></label>
<label>Địa chỉ server (IP)<input name="host" id="host" required maxlength="63"></label>
<label>Port<input name="port" id="port" type="number" min="1" max="65535" required></label>
<label>Device code<input name="dev" id="dev" required maxlength="50"></label>
<button type="submit">Lưu</button>
</form>
<div id="msg"></div>
<script>
const $=id=>document.getElementById(id);
fetch('/config').then(r=>r.json()).then(c=>{$('ssid').value=c.ssid;$('host').value=c.host;$('port').value=c.port;$('dev').value=c.dev;});
$('scan').onclick=()=>{
  $('scanst').textContent='Đang dò...';$('nets').textContent='';
  fetch('/scan').then(r=>r.json()).then(list=>{
    $('scanst').textContent=list.length+' mạng';
    list.forEach(n=>{const d=document.createElement('div');
      d.textContent=n.ssid+'  ('+n.rssi+' dBm'+(n.secure?', có mật khẩu':', mở')+')';
      d.onclick=()=>{$('ssid').value=n.ssid;};$('nets').appendChild(d);});
  }).catch(()=>{$('scanst').textContent='Lỗi khi dò';});
};
$('f').onsubmit=e=>{e.preventDefault();
  fetch('/save',{method:'POST',body:new URLSearchParams(new FormData($('f')))})
  .then(r=>r.text()).then(t=>{$('msg').textContent=t;}).catch(()=>{$('msg').textContent='Lỗi khi lưu';});
};
</script></body></html>)rawliteral";

inline WebServer *&portalServer() {
    static WebServer *server = nullptr;
    return server;
}

// Captive portal: DNS tra moi ten mien ve IP cua AP, de dien thoai/laptop tu
// bat trang cau hinh ngay khi vua ket noi WiFi.
inline DNSServer &portalDns() {
    static DNSServer dns;
    return dns;
}

// Moi URL la (vd /generate_204 cua Android, /hotspot-detect.html cua iOS,
// /connecttest.txt cua Windows) deu chuyen huong ve trang cau hinh.
inline void portalRedirect() {
    WebServer &s = *portalServer();
    s.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
    s.send(302, "text/plain", "");
}

inline void portalHandleConfig() {
    const NetConfig &c = netConfig();
    JsonDocument doc;
    doc["ssid"] = c.ssid;
    doc["host"] = c.host;
    doc["port"] = c.port;
    doc["dev"] = c.deviceCode;
    String out;
    serializeJson(doc, out);
    portalServer()->send(200, "application/json", out);
}

inline void portalHandleScan() {
    int n = WiFi.scanNetworks();
    JsonDocument doc;
    JsonArray list = doc.to<JsonArray>();
    // Moi SSID chi giu 1 dong (manh nhat); scanNetworks da sap xep theo RSSI giam dan.
    for (int i = 0; i < n; i++) {
        String ssid = WiFi.SSID(i);
        if (ssid.length() == 0) continue;
        bool seen = false;
        for (JsonObject o : list) {
            if (ssid == o["ssid"].as<const char *>()) { seen = true; break; }
        }
        if (seen) continue;
        JsonObject o = list.add<JsonObject>();
        o["ssid"] = ssid;
        o["rssi"] = WiFi.RSSI(i);
        o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    }
    WiFi.scanDelete();
    String out;
    serializeJson(doc, out);
    portalServer()->send(200, "application/json", out);
}

inline void portalHandleSave() {
    WebServer &s = *portalServer();
    String ssid = s.arg("ssid"), pass = s.arg("pass"), host = s.arg("host"), dev = s.arg("dev");
    long port = s.arg("port").toInt();
    ssid.trim(); host.trim(); dev.trim();
    if (ssid.length() == 0 || ssid.length() > 32 || host.length() == 0 || dev.length() == 0 ||
        port <= 0 || port > 65535) {
        s.send(400, "text/plain; charset=utf-8", "Dữ liệu không hợp lệ");
        return;
    }
    NetConfig &c = netConfig();
    c.ssid = ssid;
    if (pass.length()) c.pass = pass;
    c.host = host;
    c.port = (uint16_t)port;
    c.deviceCode = dev;
    netConfigSave();
    netConfigPrint();
    Serial.println("[portal] Da luu cau hinh tu web - bam RESET de ap dung");
    s.send(200, "text/plain; charset=utf-8", "Đã lưu. Bấm nút RESET trên ESP32 để áp dụng.");
}

inline void portalStart() {
    if (portalServer()) {
        Serial.println("[portal] Portal dang chay");
        return;
    }
    uint8_t mac[6];
    WiFi.macAddress(mac);
    char apName[24];
    snprintf(apName, sizeof(apName), "PARK-SETUP-%02X%02X", mac[4], mac[5]);

    WiFi.mode(WIFI_AP_STA); // AP de nguoi dung ket noi, STA de scan
    WiFi.softAP(apName, PORTAL_AP_PASS);

    WebServer *server = new WebServer(80);
    server->on("/wifi", HTTP_GET, [server]() { server->send_P(200, "text/html; charset=utf-8", PORTAL_PAGE); });
    server->on("/config", HTTP_GET, portalHandleConfig);
    server->on("/scan", HTTP_GET, portalHandleScan);
    server->on("/save", HTTP_POST, portalHandleSave);
    server->onNotFound(portalRedirect);
    server->begin();
    portalServer() = server;
    portalDns().setErrorReplyCode(DNSReplyCode::NoError);
    portalDns().start(53, "*", WiFi.softAPIP());

    Serial.printf("[portal] Da bat WiFi '%s', mat khau '%s'\n", apName, PORTAL_AP_PASS);
    Serial.printf("[portal] Ket noi roi mo http://%s\n", WiFi.softAPIP().toString().c_str());
}

inline void portalLoop() {
    if (!portalServer()) return;
    portalDns().processNextRequest();
    portalServer()->handleClient();
}
