"""Exercise the real LCD scene/render functions with a fake 16x2 backpack."""
from pathlib import Path
import re
import sys

source = (Path(__file__).resolve().parents[1] / 'gate_display.cpp').read_text(encoding='utf-8')

def extract(name):
    found = re.search(r'^(?:void|String) ' + name + r'\([^)]*\)\s*\{', source, re.M)
    if not found:
        raise ValueError(f'Missing firmware function: {name}')
    depth, at = 1, found.end()
    while depth:
        char = source[at]
        depth += (char == '{') - (char == '}')
        at += 1
    return source[found.start():at]

prelude = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string>
#include <algorithm>
template<class T> T min(T a, T b) { return a < b ? a : b; }
class String : public std::string {
public:
  using std::string::string;
  using std::string::operator=;
  String() = default;
  String(const std::string &s) : std::string(s) {}
  void remove(size_t pos) { resize(pos); }
  void replace(const char *from, const char *to) {
    size_t at = 0;
    while ((at = find(from, at)) != npos) {
      std::string::replace(at, std::string(from).size(), to);
      at += std::string(to).size();
    }
  }
  String substring(size_t a, size_t b) const { return String(substr(a, b-a)); }
};
struct { template<class... A> void printf(const char*, A...) {} template<class T> void println(const T&) {} } Serial;
uint32_t nowMs=1000;
uint32_t millis() { return nowMs; }
#define pdMS_TO_TICKS(x) (x)
constexpr int pdTRUE=1;
using SemaphoreHandle_t=void*;
SemaphoreHandle_t lcdMutex=(void*)1;
int xSemaphoreTake(SemaphoreHandle_t, int) { return pdTRUE; }
void xSemaphoreGive(SemaphoreHandle_t) {}
constexpr size_t LCD_COLUMNS=16;
constexpr uint32_t LCD_SCROLL_STEP_MS=350, LCD_SCROLL_PAUSE_MS=1000;
String lcdRequestedLine1, lcdRequestedLine2, lcdPaintedLine1, lcdPaintedLine2;
uint32_t lcdSceneStartedAt=0;
bool lcdReady=true;
bool serialDetailDebug=false;
uint8_t lcdAddress=0x27;
struct WireFake {
  bool ack=true;
  void beginTransmission(uint8_t) {}
  int endTransmission() { return ack ? 0 : 2; }
} Wire;
struct LcdFake {
  int row=0, writes=0;
  String line1, line2;
  void setCursor(int, int target) { row=target; }
  void print(const String &s) { (row==0 ? line1 : line2)=s; ++writes; }
} screen, *lcd=&screen;
void serviceLcd();
'''

checks = r'''
int main() {
  lcdShow("DANG KET NOI", "PH-403");
  assert(screen.line1=="DANG KET NOI    " && screen.line2=="PH-403          ");
  lcdShow("Bai xe con", "12 o do");
  assert(screen.line1=="Bai xe con      " && screen.line2=="12 o do         ");
  int writes=screen.writes;
  lcdShow("Bai xe con", "12 o do");
  assert(screen.writes==writes); // repeated slot polls cannot spam LCD/Serial
  lcdShow("Khong doc duoc", "Bien so xe");
  assert(screen.line1=="Khong doc duoc  " && screen.line2=="Bien so xe      ");
  lcdShow("Khach dat app", "Bien: 92A123456789");
  assert(screen.line2=="Bien: 92A1234567");
  nowMs+=1500;
  serviceLcd();
  assert(screen.line2!="Bien: 92A1234567"); // long plate advances without an LCD task
  Wire.ack=false;
  lcdShow("Mo cong", "Moi xe di qua");
  assert(!lcdReady);
  Wire.ack=true;
  lcdReady=true; // simulated successful five-second I2C reinitialization
  serviceLcd();
  assert(screen.line1=="Mo cong         " && screen.line2=="Moi xe di qua   ");
  puts("Actual LCD functions passed: Wi-Fi scene replaced immediately, idle/error/open scenes rendered, repeats quiet, scroll and lost-ACK replay work.");
}
'''

output = prelude + '\n\n'.join(extract(name) for name in ('lcdFitLine', 'lcdScrolledLine', 'serviceLcd', 'lcdShow')) + checks
Path(sys.argv[1]).write_text(output, encoding='utf-8')
