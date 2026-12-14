#include "gate_wifi.h"
#include "gate_config.h"
#include "gate_display.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
namespace {
const IPAddress CONFIG_AP_IP(192,168,4,1), CONFIG_AP_SUBNET(255,255,255,0);
String wifiSsid;
String wifiPassword;
String serverHost;
bool forceConfigPortal = false;

DNSServer configDnsServer;
WebServer configWebServer(80);
bool configSavePending = false;
unsigned long configSavedAt = 0;
unsigned long configButtonPressedAt = 0;
bool configButtonHoldAccepted = false;
String configApSsid;

bool configDraftAvailable = false;
String configDraftSsid;
String configDraftPassword;
String configDraftServer;
bool configDraftOpenNetwork = false;

}
String escapeHtml(String value);
void loadRuntimeConfig();
bool saveRuntimeConfig(const String &newSsid,
                       const String &newPassword,
                       const String &newServerHost);
bool markConfigPortalForNextBoot();
bool configButtonAtStartup();
void sendConfigPortalPage(const String &message = "", int statusCode = 200);
void handleConfigDraft();
void configPortalWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info);
void handleConfigSave();
void redirectToConfigPortal();
void showConfigPortalForApple();
void startConfigPortal();
bool connectConfiguredWifi();
void handleConfigButton();
void configButtonTask(void *pvParameters);
String escapeHtml(String value) {
  value.replace("&", "&amp;");
  value.replace("<", "&lt;");
  value.replace(">", "&gt;");
  value.replace("\"", "&quot;");
  value.replace("'", "&#39;");
  return value;
}

void loadRuntimeConfig() {
  wifiSsid = DEFAULT_WIFI_SSID;
  wifiPassword = DEFAULT_WIFI_PASSWORD;
  serverHost = DEFAULT_SERVER_HOST;
  forceConfigPortal = false;

  Preferences prefs;
  if (!prefs.begin("parking", false)) {
    Serial.println("[CONFIG] Khong mo duoc NVS, dung cau hinh mac dinh.");
    return;
  }

  wifiSsid = prefs.getString("ssid", DEFAULT_WIFI_SSID);
  wifiPassword = prefs.getString("pass", DEFAULT_WIFI_PASSWORD);
  serverHost = prefs.getString("server", DEFAULT_SERVER_HOST);
  forceConfigPortal = prefs.getBool("portal", false);
  if (forceConfigPortal) prefs.putBool("portal", false);
  prefs.end();
}

bool saveRuntimeConfig(const String &newSsid,
                       const String &newPassword,
                       const String &newServerHost) {
  Preferences prefs;
  if (!prefs.begin("parking", false)) return false;
  bool ok = prefs.putString("ssid", newSsid) > 0;
  // putString("") tra 0 ca khi thanh cong; doc lai de kiem tra mang mo.
  prefs.putString("pass", newPassword);
  ok = prefs.isKey("pass") && prefs.getString("pass") == newPassword && ok;
  ok = prefs.putString("server", newServerHost) > 0 && ok;
  ok = prefs.putBool("portal", false) > 0 && ok;
  prefs.end();
  return ok;
}

bool markConfigPortalForNextBoot() {
  Preferences prefs;
  if (prefs.begin("parking", false)) {
    bool ok = prefs.putBool("portal", true) > 0;
    prefs.end();
    return ok;
  }
  return false;
}

bool configButtonAtStartup() {
  // Lay mau sau khi ROM da chay firmware; khong the ghi de boot strap GPIO0.
  Serial.println("[CONFIG] Trong 4 giay dau sau RESET, giu BOOT de mo Wi-Fi.");
  uint32_t startedAt = millis();
  uint32_t heldSince = millis();
  while (millis() - startedAt < CONFIG_BOOT_WINDOW_MS) {
    if (digitalRead(CONFIG_BUTTON_PIN) == HIGH) {
      heldSince = millis();
    } else if (millis() - heldSince >= CONFIG_BOOT_DEBOUNCE_MS) {
      Serial.println("[CONFIG] Da nhan BOOT sau RESET. Mo portal.");
      return true;
    }
    delay(10);
  }
  return false;
}

void sendConfigPortalPage(const String &message, int statusCode) {
  const String shownSsid = configDraftAvailable ? configDraftSsid : wifiSsid;
  const String shownPassword = configDraftAvailable ? configDraftPassword : "";
  const String shownServer = configDraftAvailable ? configDraftServer : serverHost;
  String page;
  page.reserve(7500);
  page += F("<!doctype html><html lang=\"vi\"><head><meta charset=\"utf-8\">");
  page += F("<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
  page += F("<title>Smart Parking Setup</title><style>");
  page += F("body{font-family:Arial,sans-serif;background:#eef2f7;margin:0;padding:20px;color:#18212f}");
  page += F("main{max-width:480px;margin:auto;background:white;padding:24px;border-radius:16px;box-shadow:0 8px 30px #0002}");
  page += F("h1{font-size:24px;margin-top:0}label{display:block;font-weight:700;margin-top:18px}");
  page += F("input,select,button{box-sizing:border-box;width:100%;padding:12px;margin-top:7px;border:1px solid #b7c0cc;border-radius:9px;font-size:16px}");
  page += F("button{background:#1267e5;color:white;border:0;font-weight:700;margin-top:24px}");
  page += F("input[type=checkbox]{width:auto;margin-right:8px}small{display:block;color:#5d6877;margin-top:5px;line-height:1.4}.msg{background:#fff4d6;padding:10px;border-radius:8px}");
  page += F("</style></head><body><main><h1>Cau hinh cong Smart Parking</h1>");
  if (message.length() > 0) {
    page += "<p class=\"msg\">" + escapeHtml(message) + "</p>";
  }
  page += F("<form method=\"post\" action=\"/save\">");
  page += F("<label>Ten Wi-Fi (SSID)</label>");
  page += "<input id=\"ssid\" name=\"ssid\" maxlength=\"32\" required value=\"";
  page += escapeHtml(shownSsid) + "\" autocapitalize=\"none\" autocorrect=\"off\" spellcheck=\"false\">";
  page += F("<small>Nhap ten Wi-Fi 2.4 GHz muon ESP32 ket noi.</small>");
  page += F("<label>Mat khau Wi-Fi</label><input id=\"password\" name=\"password\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\" value=\"");
  page += escapeHtml(shownPassword) + "\">";
  page += F("<small>De trong de giu mat khau cu khi SSID khong doi. Mang mo co the de trong.</small>");
  page += F("<label><input type=\"checkbox\" name=\"open\" value=\"1\"");
  if (configDraftOpenNetwork) page += F(" checked");
  page += F(">Wi-Fi moi khong co mat khau</label>");
  page += F("<label>IP laptop chay AI va backend</label>");
  page += "<input id=\"server\" name=\"server\" inputmode=\"decimal\" required value=\"";
  page += escapeHtml(shownServer) + "\" placeholder=\"192.168.1.100\">";
  page += F("<small>AI dung port 8000, backend dung port 4000.</small>");
  page += F("<button type=\"submit\">Luu va khoi dong lai</button></form>");
  page += "<p><small>Wi-Fi cau hinh: " + escapeHtml(configApSsid);
  page += F(" | Khong can mat khau | <a href=\"http://192.168.4.1/\">192.168.4.1</a></small></p>");
  page += F("<small>Tren iPhone: neu trang khong tu mo, mo Safari va nhap http://192.168.4.1. Mang cau hinh khong co Internet.</small>");
  // Heartbeat giu lien lac voi portal; khong dam bao iOS giu cua so CNA.
  // Moi thay doi cung duoc luu tam vao RAM ESP32; mo lai trang khong mat du lieu.
  page += F("<script>const f=document.querySelector('form');let draftTimer;"
            "function draft(){const b=new URLSearchParams(new FormData(f));"
            "fetch('/draft',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b,cache:'no-store'}).catch(()=>{});}"
            "f.addEventListener('input',()=>{clearTimeout(draftTimer);draftTimer=setTimeout(draft,250);});"
            "setInterval(()=>fetch('/keepalive?t='+Date.now(),{cache:'no-store'}).catch(()=>{}),1500);"
            "window.addEventListener('pagehide',()=>{try{navigator.sendBeacon('/draft',new URLSearchParams(new FormData(f)));}catch(e){}});"
            "</script></main></body></html>");

  configWebServer.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
  configWebServer.sendHeader("Pragma", "no-cache");
  configWebServer.sendHeader("Expires", "-1");
  configWebServer.send(statusCode, "text/html; charset=utf-8", page);
}

void handleConfigDraft() {
  if (configSavePending) {
    configWebServer.send(409, "text/plain", "Restart pending");
    return;
  }
  configDraftSsid = configWebServer.arg("ssid");
  configDraftPassword = configWebServer.arg("password");
  configDraftServer = configWebServer.arg("server");
  configDraftOpenNetwork = configWebServer.arg("open") == "1";
  if (configDraftSsid.length() > 32) configDraftSsid.remove(32);
  if (configDraftPassword.length() > 64) configDraftPassword.remove(64);
  if (configDraftServer.length() > 15) configDraftServer.remove(15);
  configDraftAvailable = true;
  configWebServer.sendHeader("Cache-Control", "no-store");
  configWebServer.send(200, "text/plain", "OK");
}

void configPortalWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  if (event == ARDUINO_EVENT_WIFI_AP_STACONNECTED) {
    Serial.println("[CONFIG WIFI] Dien thoai da ket noi vao portal.");
  } else if (event == ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED) {
    Serial.printf("[CONFIG WIFI] Da cap IP: %s\n",
                  IPAddress(info.wifi_ap_staipassigned.ip.addr).toString().c_str());
  } else if (event == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED) {
    Serial.printf("[CONFIG WIFI] Dien thoai mat ket noi, reason=%u\n",
                  info.wifi_ap_stadisconnected.reason);
  }
}

void handleConfigSave() {
  if (configSavePending) {
    configWebServer.send(409, "text/plain", "Da luu, dang khoi dong lai.");
    return;
  }
  String newSsid = configWebServer.arg("ssid");
  String newPassword = configWebServer.arg("password");
  String newServerHost = configWebServer.arg("server");
  newSsid.trim();
  newServerHost.trim();
  // Giu lai noi dung khi validation that bai, ke ca khi JS bi iOS chan.
  configDraftSsid = newSsid;
  configDraftPassword = newPassword;
  configDraftServer = newServerHost;
  configDraftOpenNetwork = configWebServer.arg("open") == "1";
  configDraftAvailable = true;

  if (newSsid.length() == 0 || newSsid.length() > 32) {
    sendConfigPortalPage("SSID khong hop le.", 400);
    return;
  }

  if (configDraftOpenNetwork) {
    newPassword = "";
  } else if (newPassword.length() == 0 && newSsid == wifiSsid) {
    newPassword = wifiPassword;
  }
  bool isHexPsk = newPassword.length() == 64;
  for (size_t i = 0; isHexPsk && i < newPassword.length(); i++) {
    char ch = newPassword[i];
    isHexPsk = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
               (ch >= 'A' && ch <= 'F');
  }
  if (newPassword.length() > 0 &&
      (newPassword.length() < 8 || (newPassword.length() > 63 && !isHexPsk))) {
    sendConfigPortalPage("Mat khau phai co 8-63 ky tu hoac dung 64 ky tu hex.", 400);
    return;
  }

  IPAddress parsedServerIp;
  if (!parsedServerIp.fromString(newServerHost)) {
    sendConfigPortalPage("IP laptop khong hop le. Vi du: 192.168.1.100", 400);
    return;
  }

  if (!saveRuntimeConfig(newSsid, newPassword, newServerHost)) {
    sendConfigPortalPage("Khong luu duoc cau hinh vao NVS.", 500);
    return;
  }

  wifiSsid = newSsid;
  wifiPassword = newPassword;
  serverHost = newServerHost;
  configWebServer.send(200, "text/html; charset=utf-8",
    "<!doctype html><meta charset='utf-8'><meta name='viewport' content='width=device-width'>"
    "<h2>Da luu cau hinh</h2><p>ESP32 se khoi dong lai va ket noi Wi-Fi moi.</p>");
  configSavePending = true;
  configSavedAt = millis();
}

void redirectToConfigPortal() {
  Serial.printf("[CONFIG HTTP] Redirect uri=%s, client=%s\n",
                configWebServer.uri().c_str(),
                configWebServer.client().remoteIP().toString().c_str());
  configWebServer.sendHeader("Location", "http://192.168.4.1/", true);
  configWebServer.send(302, "text/plain", "");
}

void showConfigPortalForApple() {
  Serial.printf("[CONFIG HTTP] Apple portal uri=%s, client=%s\n",
                configWebServer.uri().c_str(),
                configWebServer.client().remoteIP().toString().c_str());
  sendConfigPortalPage();
}

void startConfigPortal() {
  Serial.println();
  Serial.println("[CONFIG] Dang mo captive portal...");
  lcdShow("CHE DO CAU HINH", "WiFi Config");

  configSavePending = false;
  WiFi.persistent(false);
  // Dung hoan toan STA truoc khi phat AP: khong reconnect/doi kenh ngam.
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
  delay(200);
  WiFi.onEvent(configPortalWiFiEvent);
  bool apReady = WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  String macSuffix = WiFi.softAPmacAddress();
  macSuffix.replace(":", "");
  configApSsid = String(CONFIG_AP_SSID) + "_" + macSuffix.substring(6);
  // DHCP cap IP, gateway va DNS ve ESP32. AP mo tren kenh 1 (2.4 GHz).
  apReady = apReady && WiFi.softAPConfig(CONFIG_AP_IP, CONFIG_AP_IP,
                                        CONFIG_AP_SUBNET, IPAddress(192, 168, 4, 2),
                                        CONFIG_AP_IP);
  apReady = apReady && WiFi.softAP(configApSsid.c_str(), nullptr, 1, 0, 4);
  delay(100);
  IPAddress actualIp = WiFi.softAPIP();

  if (!apReady || actualIp != CONFIG_AP_IP) {
    Serial.println("[CONFIG] Khong tao duoc SoftAP.");
    markConfigPortalForNextBoot();
    Serial.println("[CONFIG] Se khoi dong lai va thu lai portal.");
    delay(2000);
    ESP.restart();
  }

  Serial.printf("[CONFIG] SoftAP SSID=%s IP=%s OPEN, channel=1.\n",
                configApSsid.c_str(), actualIp.toString().c_str());
  Serial.println("[CONFIG] Wi-Fi cau hinh khong can mat khau.");
  lcdShow("WiFi: ..." + macSuffix.substring(6), actualIp.toString());
  Serial.println("[CONFIG] Mo trinh duyet: http://192.168.4.1");
  Serial.println("[CONFIG] Wi-Fi nay se duoc giu cho den khi ban luu cau hinh.");

  configDnsServer.setErrorReplyCode(DNSReplyCode::NoError);
  bool dnsStarted = configDnsServer.start(53, "*", actualIp);
  Serial.printf("[CONFIG] DNS wildcard port 53: %s\n",
                dnsStarted ? "OK" : "FAILED");
  configWebServer.on("/", HTTP_GET, []() {
    Serial.printf("[CONFIG HTTP] Mo trang portal, client=%s\n",
                  configWebServer.client().remoteIP().toString().c_str());
    sendConfigPortalPage();
  });
  configWebServer.on("/save", HTTP_POST, handleConfigSave);
  configWebServer.on("/draft", HTTP_POST, handleConfigDraft);
  configWebServer.on("/keepalive", HTTP_GET, []() {
    configWebServer.sendHeader("Cache-Control", "no-store");
    configWebServer.send(200, "text/plain", "portal-alive");
  });

  // URL probe captive portal cua Android, Apple, Windows va Firefox.
  configWebServer.on("/generate_204", HTTP_GET, redirectToConfigPortal);
  configWebServer.on("/gen_204", HTTP_GET, redirectToConfigPortal);
  // iPhone/iPad can trang HTML 200 khac chuoi "Success" de bat CNA popup.
  configWebServer.on("/hotspot-detect.html", HTTP_GET, showConfigPortalForApple);
  configWebServer.on("/library/test/success.html", HTTP_GET, showConfigPortalForApple);
  configWebServer.on("/success.html", HTTP_GET, showConfigPortalForApple);
  configWebServer.on("/ncsi.txt", HTTP_GET, redirectToConfigPortal);
  configWebServer.on("/connecttest.txt", HTTP_GET, redirectToConfigPortal);
  configWebServer.on("/redirect", HTTP_GET, redirectToConfigPortal);
  configWebServer.on("/canonical.html", HTTP_GET, redirectToConfigPortal);
  configWebServer.on("/success.txt", HTTP_GET, redirectToConfigPortal);
  configWebServer.on("/fwlink", HTTP_GET, redirectToConfigPortal);
  // Voi iPhone, mot so phien ban iOS dung URL probe moi. Bat ky HTTP GET nao
  // chua biet cung tra trang cau hinh, tranh vong lap redirect.
  configWebServer.onNotFound(showConfigPortalForApple);
  configWebServer.begin();

  unsigned long lastPortalStatusAt = 0;
  for (;;) {
    configDnsServer.processNextRequest();
    configWebServer.handleClient();
    if (configSavePending && millis() - configSavedAt >= 1500) {
      Serial.println("[CONFIG] Da luu. Dang khoi dong lai...");
      delay(100);
      ESP.restart();
    }
    if (millis() - lastPortalStatusAt >= 5000) {
      lastPortalStatusAt = millis();
      IPAddress currentApIp = WiFi.softAPIP();
      Serial.printf("[CONFIG] AP status: mode=%d, IP=%s, clients=%u, uptime=%lus\n",
                    (int)WiFi.getMode(), currentApIp.toString().c_str(),
                    WiFi.softAPgetStationNum(), millis() / 1000UL);
    }
    delay(2);
  }
}

bool connectConfiguredWifi() {
  if (wifiSsid.length() == 0) return false;

  lcdShow("DANG KET NOI", wifiSsid);

  WiFi.persistent(false);
  WiFi.setHostname("smart-parking-gate");
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());

  Serial.print("Dang ket noi WiFi '" + wifiSsid + "'");
  unsigned long startedAt = millis();
  while (WiFi.status() != WL_CONNECTED &&
         millis() - startedAt < WIFI_CONNECT_TIMEOUT_MS) {
    handleConfigButton();
    delay(20);
  }

  if (WiFi.status() != WL_CONNECTED) {
    Serial.printf("\n[WIFI] Ket noi that bai, status=%d.\n", (int)WiFi.status());
    return false;
  }

  Serial.println("\nWiFi da ket noi! IP: " + WiFi.localIP().toString());
  Serial.println("[CONFIG] Laptop server: " + serverHost);
  lcdShow("WIFI DA KET NOI", WiFi.localIP().toString());
  return true;
}

void handleConfigButton() {
  if (digitalRead(CONFIG_BUTTON_PIN) == LOW) {
    if (configButtonPressedAt == 0) configButtonPressedAt = millis();
    if (!configButtonHoldAccepted &&
        millis() - configButtonPressedAt >= CONFIG_BUTTON_HOLD_MS) {
      // Luu ngay, de yeu cau van con neu nhan RESET truoc khi tha BOOT.
      configButtonHoldAccepted = markConfigPortalForNextBoot();
      if (configButtonHoldAccepted) {
        Serial.println("[CONFIG] Da luu yeu cau cau hinh. Tha BOOT de phat Wi-Fi.");
      } else {
        Serial.println("[CONFIG] Loi luu yeu cau vao NVS. Hay thu lai.");
        configButtonPressedAt = millis();
      }
    }
  } else {
    if (configButtonHoldAccepted) {
      Serial.println("[CONFIG] Da tha BOOT. Khoi dong sach vao che do cau hinh...");
      delay(300);
      ESP.restart();
    }
    configButtonPressedAt = 0;
    configButtonHoldAccepted = false;
  }
}

void configButtonTask(void *pvParameters) {
  // Theo doi rieng de van nhan BOOT khi camera/HTTP dang cho server.
  for (;;) {
    handleConfigButton();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
const String &gateServerHost() { return serverHost; }
void setupGateWifi(bool bootRequested) {
  loadRuntimeConfig();
  if (forceConfigPortal || bootRequested) startConfigPortal();
  if (!connectConfiguredWifi()) startConfigPortal();
  if (xTaskCreate(configButtonTask,"gateBoot",4096,nullptr,1,nullptr)!=pdPASS) {
    Serial.println("[CONFIG] Loi task BOOT; mo portal de khoi phuc.");
    startConfigPortal();
  }
}
