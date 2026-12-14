"""Exercise actual initialization/frame ownership/recovery without a board."""
from pathlib import Path
import re
import sys

source = (Path(__file__).resolve().parents[1] / "gate_camera.cpp").read_text(encoding="utf-8")


def extract(name):
    match = re.search(r"^(?:static )?(?:bool|camera_fb_t \*)\s*" + name + r"\([^)]*\)\s*\{", source, re.M)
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
#include <deque>
#include <vector>
struct { template<class... T> void printf(const char*,T...) {} template<class T> void println(const T&) {} } Serial;
using esp_err_t=int;
constexpr int ESP_OK=0, LEDC_CHANNEL_0=0, LEDC_TIMER_0=0;
constexpr int FRAMESIZE_VGA=1, PIXFORMAT_JPEG=2, CAMERA_GRAB_WHEN_EMPTY=0;
constexpr int CAMERA_FB_IN_PSRAM=1, CAMERA_FB_IN_DRAM=0, OV2640_PID=0x26;
constexpr int CAM_PIN_D0=11,CAM_PIN_D1=9,CAM_PIN_D2=8,CAM_PIN_D3=10;
constexpr int CAM_PIN_D4=12,CAM_PIN_D5=18,CAM_PIN_D6=17,CAM_PIN_D7=16;
constexpr int CAM_PIN_XCLK=15,CAM_PIN_PCLK=13,CAM_PIN_VSYNC=6,CAM_PIN_HREF=7;
constexpr int CAM_PIN_SIOD=4,CAM_PIN_SIOC=5,CAM_PIN_PWDN=-1,CAM_PIN_RESET=-1;
struct camera_config_t {
  int ledc_channel,ledc_timer,pin_d0,pin_d1,pin_d2,pin_d3,pin_d4,pin_d5,pin_d6,pin_d7;
  int pin_xclk,pin_pclk,pin_vsync,pin_href,pin_sccb_sda,pin_sccb_scl,pin_pwdn,pin_reset;
  int xclk_freq_hz,frame_size,pixel_format,grab_mode,fb_location,jpeg_quality,fb_count;
};
camera_config_t lastConfig={};
struct camera_fb_t {
  uint8_t *buf; size_t len; int format;
  struct { int64_t tv_sec,tv_usec; } timestamp;
  size_t width=640,height=480;
};
struct sensor_t {
  struct { int PID=OV2640_PID; } id;
  void set_brightness(sensor_t*,int) {}
  void set_saturation(sensor_t*,int) {}
} sensor;
uint64_t clockUs=1000000;
uint32_t millis() { return uint32_t(clockUs/1000); }
int64_t esp_timer_get_time() { return int64_t(clockUs); }
void delay(uint32_t ms) { clockUs+=uint64_t(ms)*1000; }
bool cameraReady=false,cameraDriverInitialized=false,initWorks=true,deinitWorks=true,hasPsram=true;
int inits=0,deinits=0,gets=0;
uint32_t cameraXclkHz=20000000;
int signalReports=0;
void printCameraSignals() { ++signalReports; }
camera_fb_t *owned=nullptr;
std::deque<camera_fb_t*> frames;
std::vector<camera_fb_t*> returned;
bool psramFound() { return hasPsram; }
esp_err_t esp_camera_init(const camera_config_t *config) {
  assert(!owned); ++inits; lastConfig=*config; return initWorks ? ESP_OK : -1;
}
esp_err_t esp_camera_deinit() { assert(!owned); ++deinits; return deinitWorks ? ESP_OK : -1; }
sensor_t *esp_camera_sensor_get() { return &sensor; }
camera_fb_t *esp_camera_fb_get() {
  assert(!owned); ++gets;
  assert(!frames.empty() && "unexpected extra camera read");
  auto frame=frames.front(); frames.pop_front();
  if (!frame) delay(8000); // reproduce observed driver timeout on ESP32-S3
  else if (frame->timestamp.tv_sec==-1) {
    delay(40); frame->timestamp={int64_t(clockUs/1000000),int64_t(clockUs%1000000)};
  }
  owned=frame; return frame;
}
void esp_camera_fb_return(camera_fb_t *frame) {
  assert(frame && frame==owned); returned.push_back(frame); owned=nullptr;
}
uint8_t jpeg[]={0xFF,0xD8,0x12,0x34,0xFF,0xD9};
uint8_t corrupt[]={0xFF,0xD8,0x12,0x34,0,0};
camera_fb_t fresh={jpeg,sizeof(jpeg),PIXFORMAT_JPEG,{-1,0}};
camera_fb_t old={jpeg,sizeof(jpeg),PIXFORMAT_JPEG,{0,0}};
camera_fb_t bad={corrupt,sizeof(corrupt),PIXFORMAT_JPEG,{-1,0}};
void reset() {
  assert(!owned); frames.clear(); returned.clear(); clockUs=1000000; signalReports=0;
  inits=deinits=gets=0; initWorks=deinitWorks=hasPsram=true; cameraXclkHz=20000000;
  cameraReady=cameraDriverInitialized=true;
  fresh.timestamp={-1,0}; bad.timestamp={-1,0};
}
'''
checks = r'''
int main() {
  reset(); cameraReady=cameraDriverInitialized=false;
  assert(initGateCamera());
  assert(lastConfig.fb_count==1 && lastConfig.grab_mode==CAMERA_GRAB_WHEN_EMPTY);
  assert(lastConfig.frame_size==FRAMESIZE_VGA && lastConfig.fb_location==CAMERA_FB_IN_PSRAM);
  assert(lastConfig.xclk_freq_hz==20000000);
  assert(initGateCamera() && inits==1); // no duplicate driver initialization

  reset(); frames={&fresh}; auto fb=captureFrameWithRecovery();
  assert(fb==&fresh && gets==1 && deinits==0); esp_camera_fb_return(fb);

  reset(); frames={&old,&fresh}; fb=captureFrameWithRecovery();
  assert(fb==&fresh && gets==2 && returned.size()==1 && returned[0]==&old);
  esp_camera_fb_return(fb); // reject stale image without discarding two fresh ones

  reset(); frames={nullptr,&fresh}; fb=captureFrameWithRecovery();
  assert(fb==&fresh && gets==2 && deinits==1 && inits==1);
  assert(lastConfig.xclk_freq_hz==10000000);
  assert(millis()<10000); esp_camera_fb_return(fb);

  reset(); frames={nullptr,nullptr};
  assert(!captureFrameWithRecovery() && gets==2 && deinits==1 && inits==1);
  assert(!cameraReady && millis()<18000); // never repeat four driver timeouts
  frames={&fresh}; fb=captureFrameWithRecovery();
  assert(fb==&fresh && cameraReady && deinits==2); esp_camera_fb_return(fb);

  reset(); frames={&bad,&fresh}; fb=captureFrameWithRecovery();
  assert(fb==&fresh && returned.size()==1 && returned[0]==&bad && deinits==1);
  esp_camera_fb_return(fb); // no corrupt JPEG upload or use-after-free

  reset(); initWorks=false; frames={nullptr};
  assert(!captureFrameWithRecovery() && gets==1 && inits==1 && !cameraReady);
  reset(); deinitWorks=false; frames={nullptr};
  assert(!captureFrameWithRecovery() && gets==1 && inits==0 && cameraDriverInitialized);

  reset(); cameraReady=false; frames={nullptr};
  assert(!captureFrameWithRecovery() && gets==1 && inits==1); // at most one restart per request
  reset(); frames={&fresh}; assert(testGateCamera("boot") && !owned && signalReports==0);
  reset(); frames={nullptr,nullptr}; assert(!testGateCamera("boot") && !owned && signalReports==1);
  puts("Actual camera: one buffer, fresh timestamps, NULL short-circuit, JPEG validation, bounded recovery and frame ownership passed.");
}
'''
names = ("initGateCamera", "restartGateCamera", "takeFreshCameraFrame", "captureFrameWithRecovery", "testGateCamera")
Path(sys.argv[1]).write_text(prelude + "\n\n".join(extract(name) for name in names) + checks, encoding="utf-8")
