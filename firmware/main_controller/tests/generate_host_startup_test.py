"""Exercise the real startup HTTP handshake and command-dispatch functions."""
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[1]
source = (root / "src/net_task.h").read_text(encoding="utf-8")
queues = (root / "src/queues.h").read_text(encoding="utf-8")


def extract(name):
    match = re.search(r"^inline [^\n]*\b" + name + r"\([^)]*\)\s*\{", source, re.M)
    pos, depth = match.end(), 1
    while depth:
        depth += (source[pos] == "{") - (source[pos] == "}")
        pos += 1
    return source[match.start():pos]


prelude = r'''
#include <cassert>
#include <string>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <ArduinoJson.h>
using String = std::string;
struct FakeSerial {
    void println(const char *) {}
    template<class... T> void printf(const char *, T...) {}
} Serial;
struct Config { String deviceCode = "PARK-MAIN-1", host = "localhost"; uint16_t port = 4000; } cfg;
Config &netConfig() { return cfg; }
String netBaseUrl() { return "http://localhost:4000/api/park"; }
int httpCalls = 0, httpCode = 200, dispatches = 0;
String httpResponse, lastPayload, lastUrl;
int netHttp(const String &url, const char *payload, String *response) {
    ++httpCalls; lastUrl = url; lastPayload = payload ? payload : "";
    *response = httpResponse;
    return httpCode;
}
uint32_t esp_random() { static uint32_t n = 0x12345670; return ++n; }
struct NetLastResult { char id[24] = {}; bool reported = true; } last;
NetLastResult &netLastResult() { return last; }
void netLastResultSave() {}
size_t strlcpy(char *dst, const char *src, size_t cap) {
    std::snprintf(dst, cap, "%s", src); return std::strlen(src);
}
struct VehicleExchangeStatus { bool opened, cleared, rejected; } exchangeState{};
int exchangeWrites=0;
int netToMotorExchangeQueue(){ return 2; }
int xQueueOverwrite(int,const VehicleExchangeStatus *s){ exchangeState=*s; ++exchangeWrites; return 1; }
int netToMotorQueue() { return 1; }
constexpr int pdTRUE = 1;
int xQueueSend(int, const void *, int) { ++dispatches; return pdTRUE; }
'''

tests = r'''
String ack() {
    JsonDocument doc;
    doc["ok"] = true;
    doc["device_code"] = cfg.deviceCode;
    doc["boot_id"] = netStartupReset().bootId;
    doc["deleted_count"] = 3;
    String out; serializeJson(doc, out); return out;
}
int main() {
    bool dispatched = true;
    assert(!netPollCommand(&dispatched) && !dispatched && httpCalls == 0);
    httpCode = -1;
    assert(!netResetStartupQueue());
    String token = netStartupReset().bootId;
    assert(token.length() == 32 && lastUrl == netBaseUrl() + "/startup/reset");
    JsonDocument request;
    assert(!deserializeJson(request, lastPayload));
    assert(request["boot_id"] == token && request["device_code"] == cfg.deviceCode);
    // Network failure / old backend / malformed and mismatched acknowledgements
    // must never enable command polling. All retries retain this boot's token.
    for (int status : {404, 500}) {
        httpCode = status; httpResponse = ack();
        assert(!netResetStartupQueue() && !netStartupReset().ready);
    }
    httpCode = 200;
    for (const char *bad : {"not json", "{}", "{\"ok\":true}", "{\"action\":\"none\"}"}) {
        httpResponse = bad;
        assert(!netResetStartupQueue());
    }
    for (const char *field : {"ok", "device_code", "boot_id", "deleted_count"}) {
        JsonDocument doc; deserializeJson(doc, ack());
        doc[field] = "wrong";
        httpResponse.clear(); serializeJson(doc, httpResponse);
        assert(!netResetStartupQueue() && token == netStartupReset().bootId);
        int before = httpCalls;
        assert(!netPollCommand(&dispatched) && httpCalls == before && dispatches == 0);
    }
    httpResponse = ack();
    assert(netResetStartupQueue() && netStartupReset().ready && dispatches == 0);
    int afterReset = httpCalls;
    assert(netResetStartupQueue() && httpCalls == afterReset); // no reset on reconnect
    httpResponse = "{\"action\":\"none\"}";
    assert(netPollCommand(&dispatched) && !dispatched && dispatches == 0);
    httpResponse = R"({"action":"move","command_id":"36","command_type":"STORE","workflow_version":2,"target_floor":1,"target_angle":0})";
    assert(netPollCommand(&dispatched) && dispatched && dispatches == 1);
    // Reboot locks again and needs a NEW receipt; an old ack must not unlock it.
    String oldAck = ack();
    netStartupReset() = StartupQueueReset();
    int before = httpCalls;
    assert(!netPollCommand(&dispatched) && httpCalls == before);
    httpResponse = oldAck;
    assert(!netResetStartupQueue() && token != netStartupReset().bootId);
    httpResponse = ack();
    assert(netResetStartupQueue() && dispatches == 1);
    httpCode=200; httpResponse=R"({"ok":true,"command_id":"99","opened":true,"cleared":false})";
    assert(netPollExchange("99") && exchangeState.opened && !exchangeState.cleared);
    int writes=exchangeWrites;
    httpResponse=R"({"ok":true,"command_id":"98","opened":true,"cleared":true})";
    assert(!netPollExchange("99") && exchangeWrites==writes);
    httpResponse="not json";
    assert(!netPollExchange("99") && exchangeWrites==writes);
    httpCode=-1;
    assert(!netPollExchange("99") && exchangeWrites==writes);
    httpCode=200;httpResponse=R"({"ok":true,"command_id":"99","opened":true,"cleared":true})";
    assert(netPollExchange("99") && exchangeState.cleared);
    httpCode=409;
    assert(netPollExchange("99") && exchangeState.rejected);
    puts("Startup passed: reset before dispatch, retry token stable, invalid replies block, no automatic movement, new commands accepted, reboot requires new reset.");
}
'''

header = '#include "' + (root / "src/startup_queue_reset.h").as_posix() + '"\n'
types = queues[queues.index("#define PARK_CMD_ID_LEN"):queues.index("// Ket qua thuc thi")]
functions = "\n".join(extract(name) for name in (
    "netStartupReset", "netResetStartupQueue", "netPollExchange", "netPollCommand"))
Path(sys.argv[1]).write_text(prelude + header + types + functions + tests, encoding="utf-8")
