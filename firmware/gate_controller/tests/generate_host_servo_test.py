"""Replay the LEDC readback timing that disabled the user's servo in 2.0.0."""
from pathlib import Path
import re
import sys

source = (Path(__file__).resolve().parents[1] / "gate_barrier.cpp").read_text(encoding="utf-8")
match = re.search(r"bool initBarrier\(\)\s*\{", source)
at, depth = match.end(), 1
while depth:
    depth += (source[at] == "{") - (source[at] == "}")
    at += 1
function = source[match.start():at]
prelude = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
struct { template<class... T> void printf(const char*,T...) {} } Serial;
constexpr int SERVO_PIN=21, SERVO_PWM_FREQ_HZ=50, SERVO_PWM_RESOLUTION=14;
constexpr int SERVO_PWM_CHANNEL=7, SERVO_CLOSED_DEG=135, SERVO_OPEN_DEG=45;
bool barrierPwmReady=false, attachOk=true, writeOk=true, stuck=false;
void *servoMutex=nullptr;
void *xSemaphoreCreateMutex() { return (void*)1; }
uint32_t now=0,writtenAt=0;
uint32_t millis() { return now; }
void delay(uint32_t n) { now+=n; }
bool ledcAttachChannel(int,int,int,int) { return attachOk; }
bool setBarrierAngle(int angle) { assert(angle==135); writtenAt=now; return writeOk; }
uint32_t ledcRead(int) { return !stuck && uint32_t(now-writtenAt)>=20 ? 1576 : 0; }
uint32_t ledcReadFreq(int pin) { return ledcRead(pin) ? 50 : 0; }
'''
checks = r'''
int main() {
  assert(initBarrier());
  assert(now>=20 && now<=120 && barrierPwmReady);
  now=UINT32_MAX-10; assert(initBarrier()); // wait also works across millis wrap
  stuck=true; now=0; assert(!initBarrier() && now==120 && !barrierPwmReady);
  stuck=false; writeOk=false; now=0; assert(!initBarrier() && now==0);
  writeOk=true; attachOk=false; assert(!initBarrier());
  puts("Actual servo init: next-cycle PWM readback, bounded failure and millis wrap passed.");
}
'''
Path(sys.argv[1]).write_text(prelude + function + checks, encoding="utf-8")
