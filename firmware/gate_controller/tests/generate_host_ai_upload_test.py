"""Exercise the real JPEG HTTP transport against deterministic socket responses."""
from pathlib import Path
import re
import sys

source = (Path(__file__).resolve().parents[1] / "gate_camera.cpp").read_text(encoding="utf-8")


def extract(name):
    match = re.search(r"^(?:static )?(?:bool|int) " + name + r"\([^)]*\)\s*\{", source, re.M)
    if not match:
        raise ValueError(name)
    at, depth = match.end(), 1
    while depth:
        depth += (source[at] == "{") - (source[at] == "}")
        at += 1
    return source[match.start():at]


prelude = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string>
#include <algorithm>
#include <cctype>
class String : public std::string {
public:
  using std::string::string;
  using std::string::operator=;
  String()=default;
  String(const std::string &v):std::string(v) {}
  void trim() {
    size_t a=find_first_not_of(" \r\n\t"), b=find_last_not_of(" \r\n\t");
    *this = a==npos ? "" : substr(a,b-a+1);
  }
  int indexOf(char ch,int start=0) const { auto p=find(ch,start); return p==npos ? -1 : int(p); }
  int indexOf(const char *s) const { auto p=find(s); return p==npos ? -1 : int(p); }
  String substring(int a,int b) const { return substr(a,b-a); }
  String substring(int a) const { return substr(a); }
  void toLowerCase() { for (char &ch:*this) ch=char(std::tolower((unsigned char)ch)); }
  bool startsWith(const char *s) const { return rfind(s,0)==0; }
  int toInt() const { try { return std::stoi(*this); } catch (...) { return 0; } }
};
struct { template<class... A> void printf(const char*,A...) {} template<class T> void println(const T&) {} } Serial;
uint32_t now=0;
uint32_t millis() { return now; }
#define pdMS_TO_TICKS(x) (x)
void vTaskDelay(uint32_t n) { now+=n; }
bool serialDetailDebug=false;
const char *AI_DETECT_PATH="/api/detect", *DEVICE_CODE="GATE-ENTRY-1";
const unsigned AI_SERVER_PORT=8000;
String host="127.0.0.1";
const String &gateServerHost() { return host; }
struct SocketScenario {
  String response;
  size_t at=0,sent=0,maxWrite=1024;
  bool connectOk=true,holdOpen=false,stopped=false;
} scenario;
class WiFiClient {
public:
  void setTimeout(unsigned) {}
  void setNoDelay(bool) {}
  bool connect(const char*,unsigned,unsigned) { return scenario.connectOk; }
  template<class... A> void printf(const char*,A...) {}
  void print(const char*) {}
  bool connected() { return !scenario.stopped && (scenario.holdOpen || scenario.at<scenario.response.length()); }
  int available() { return scenario.stopped ? 0 : int(scenario.response.length()-scenario.at); }
  int read() { return available() ? (unsigned char)scenario.response[scenario.at++] : -1; }
  size_t write(const uint8_t*,size_t n) { n=std::min(n,scenario.maxWrite); scenario.sent+=n; return n; }
  void stop() { scenario.stopped=true; }
};
'''
checks = r'''
int request(const String &response, String &body, size_t maxWrite=1024, bool hold=false) {
  scenario=SocketScenario{}; scenario.response=response;
  scenario.maxWrite=maxWrite; scenario.holdOpen=hold; now=0;
  uint8_t jpeg[3000]={};
  return postJpegToAi(jpeg,sizeof(jpeg),body);
}
int main() {
  String body;
  assert(request("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}",body,73)==200);
  assert(body=="{}" && scenario.sent==3000); // handles partial socket writes
  assert(request("HTTP/1.0 200 OK\r\n\r\n{}",body)==200 && body=="{}");
  assert(request("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n{}",body)==-6);
  assert(request("HTTP/1.1 200 OK\r\nContent-Length: 90000\r\n\r\n",body)==-5);
  assert(request("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\n\r\n",body)==-5);
  assert(request("HTTP/1.1 200 OK\r\nX-Test: "+String(2000,'a')+"\r\n\r\n",body)==-5);
  assert(request("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n",body)==-5); // truncated headers
  assert(request("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{",body,1024,true)==-3);
  assert(request("",body,1024,true)==-3); // no response, bounded wait
  assert(request("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}",body,0)==-2);
  assert(request("HTTP/1.1 503 Unavailable\r\nContent-Length: 2\r\n\r\n{}",body)==503);
  puts("Actual AI upload: partial writes, complete/truncated responses, size limits, chunk rejection and timeouts passed.");
}
'''
Path(sys.argv[1]).write_text(prelude + extract("readAiLine") + "\n" + extract("postJpegToAi") + checks, encoding="utf-8")
