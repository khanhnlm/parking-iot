#pragma once
#include <Arduino.h>
#include <Preferences.h>

// ============================================================================
// Cau hinh mang cua main_controller, luu trong NVS (Preferences). Gia tri mac
// dinh o day chi dung khi NVS chua co; doi qua config mode (lenh "set ...").
// ============================================================================
#define NET_DEFAULT_SSID        ""
#define NET_DEFAULT_PASS        ""
#define NET_DEFAULT_HOST        "192.168.1.100"
#define NET_DEFAULT_PORT        4000
#define NET_DEFAULT_DEVICE_CODE "PARK-MAIN-1" // phai khop PARK_DEVICE_CODE o main_be

#define NET_PREFS_NAMESPACE "net"

struct NetConfig {
    String   ssid;
    String   pass;
    String   host;
    uint16_t port;
    String   deviceCode;
};

inline NetConfig &netConfig() {
    static NetConfig cfg;
    return cfg;
}

inline void netConfigLoad() {
    Preferences p;
    p.begin(NET_PREFS_NAMESPACE, true);
    NetConfig &c = netConfig();
    c.ssid = p.getString("ssid", NET_DEFAULT_SSID);
    c.pass = p.getString("pass", NET_DEFAULT_PASS);
    c.host = p.getString("host", NET_DEFAULT_HOST);
    c.port = p.getUShort("port", NET_DEFAULT_PORT);
    c.deviceCode = p.getString("dev", NET_DEFAULT_DEVICE_CODE);
    p.end();
}

inline void netConfigSave() {
    Preferences p;
    p.begin(NET_PREFS_NAMESPACE, false);
    const NetConfig &c = netConfig();
    p.putString("ssid", c.ssid);
    p.putString("pass", c.pass);
    p.putString("host", c.host);
    p.putUShort("port", c.port);
    p.putString("dev", c.deviceCode);
    p.end();
}

inline void netConfigPrint() {
    const NetConfig &c = netConfig();
    Serial.printf("[net] ssid='%s' pass=%s server=%s:%u device=%s\n", c.ssid.c_str(),
                  c.pass.length() ? "(da dat)" : "(trong)", c.host.c_str(), c.port, c.deviceCode.c_str());
}
