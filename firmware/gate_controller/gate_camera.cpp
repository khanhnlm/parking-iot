#include "gate_camera.h"
#include "gate_config.h"
#include "gate_wifi.h"
#include "gate_diagnostics.h"
#include "esp_camera.h"
#include "esp_timer.h"
#include <WiFi.h>
#include <WiFiClient.h>
#include <ArduinoJson.h>
namespace {
bool cameraReady=false;
bool cameraDriverInitialized=false;
uint32_t cameraXclkHz=20000000;
CaptureStatus captureStatus=CaptureStatus::CameraError;
}
CaptureStatus lastCaptureStatus() { return captureStatus; }
bool initGateCamera() {
  if (cameraReady) return true;
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0 = CAM_PIN_D0;
  config.pin_d1 = CAM_PIN_D1;
  config.pin_d2 = CAM_PIN_D2;
  config.pin_d3 = CAM_PIN_D3;
  config.pin_d4 = CAM_PIN_D4;
  config.pin_d5 = CAM_PIN_D5;
  config.pin_d6 = CAM_PIN_D6;
  config.pin_d7 = CAM_PIN_D7;
  config.pin_xclk = CAM_PIN_XCLK;
  config.pin_pclk = CAM_PIN_PCLK;
  config.pin_vsync = CAM_PIN_VSYNC;
  config.pin_href = CAM_PIN_HREF;
  config.pin_sccb_sda = CAM_PIN_SIOD;
  config.pin_sccb_scl = CAM_PIN_SIOC;
  config.pin_pwdn = CAM_PIN_PWDN;
  config.pin_reset = CAM_PIN_RESET;
  config.xclk_freq_hz = cameraXclkHz;
  config.frame_size = FRAMESIZE_VGA;
  config.pixel_format = PIXFORMAT_JPEG;
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.jpeg_quality = 12;
  config.fb_count = 1;

  // One buffer: capture pauses while HTTP owns the JPEG, rather than running
  // continuous double-buffer DMA alongside Wi-Fi. Keep VGA for plate detail.
  if (!psramFound()) {
    config.fb_location = CAMERA_FB_IN_DRAM;
    Serial.println("⚠️ Không thấy PSRAM! Kiểm tra lại Tools > PSRAM = OPI PSRAM trong Arduino IDE.");
  }

  esp_err_t err = esp_camera_init(&config);
  cameraReady = err == ESP_OK;
  cameraDriverInitialized = cameraReady;
  if (err != ESP_OK) {
    Serial.printf("❌ Camera init failed: 0x%x\n", err);
  } else {
    sensor_t *s = esp_camera_sensor_get();
    if (s && s->id.PID == OV2640_PID) {
      s->set_brightness(s, 1);
      s->set_saturation(s, -2);
    }
    delay(200); // Allow auto exposure to settle after initialization/reset.
    Serial.printf("[CAMERA] Da nhan sensor; VGA 640x480, XCLK=%luMHz; chua xac nhan frame.\n",
                  (unsigned long)(cameraXclkHz/1000000));
  }

  return cameraReady;
}

// Only the foreground camera owner calls these functions. Every frame is
// returned before deinit; camera recovery never restarts the board or servo.
static bool restartGateCamera() {
  cameraReady=false;
  if (cameraDriverInitialized) {
    esp_err_t err=esp_camera_deinit();
    if (err!=ESP_OK) {
      Serial.printf("[CAMERA] Khong dung duoc driver: 0x%x.\n",err);
      return false;
    }
    cameraDriverInitialized=false;
  }
  delay(100);
  return initGateCamera();
}

static camera_fb_t *takeFreshCameraFrame() {
  const int64_t requestedAt=esp_timer_get_time();
  // A single-buffer camera may hold one old frame. Discard it only when its
  // timestamp predates this request. A NULL is already a driver timeout: STOP.
  for (int read=0;read<2;++read) {
    camera_fb_t *fb=esp_camera_fb_get();
    if (!fb) return nullptr;
    const int64_t capturedAt=int64_t(fb->timestamp.tv_sec)*1000000LL+fb->timestamp.tv_usec;
    if (capturedAt<requestedAt) {
      esp_camera_fb_return(fb);
      continue;
    }
    if (fb->format!=PIXFORMAT_JPEG || !fb->buf || fb->len<4 ||
        fb->buf[0]!=0xFF || fb->buf[1]!=0xD8 ||
        fb->buf[fb->len-2]!=0xFF || fb->buf[fb->len-1]!=0xD9) {
      esp_camera_fb_return(fb);
      Serial.println("[CAMERA] Frame JPEG hong; khong gui AI.");
      return nullptr;
    }
    return fb;
  }
  return nullptr;
}

static camera_fb_t *captureFrameWithRecovery() {
  bool recovered=false;
  if (!cameraReady) {
    cameraXclkHz=10000000;
    if (!restartGateCamera()) return nullptr;
    recovered=true;
  }
  camera_fb_t *fb=takeFreshCameraFrame();
  if (fb) return fb;
  cameraReady=false;
  if (!recovered) {
    cameraXclkHz=10000000;
    Serial.println("[CAMERA] Mat frame; thu khoi tao lai voi XCLK 10MHz.");
    if (restartGateCamera()) {
      fb=takeFreshCameraFrame();
      if (fb) {
        Serial.println("[CAMERA] Da phuc hoi, chup anh thanh cong.");
        return fb;
      }
    }
  }
  cameraReady=false;
  Serial.println("[CAMERA] Van khong co anh sau phuc hoi; kiem tra nguon/day camera.");
  return nullptr;
}

void printCameraSignals() {
  // Read only: never change pin modes or install interrupts on driver pins.
  // Edge counts are samples, NOT a frequency measurement (PCLK/XCLK are fast).
  const int pins[]={CAM_PIN_XCLK,CAM_PIN_PCLK,CAM_PIN_VSYNC,CAM_PIN_HREF};
  int previous[4],last[4];
  uint32_t edges[4]={};
  for (int i=0;i<4;++i) previous[i]=last[i]=digitalRead(pins[i]);
  uint32_t started=millis();
  while (uint32_t(millis()-started)<250) {
    for (int i=0;i<4;++i) {
      last[i]=digitalRead(pins[i]);
      if (last[i]!=previous[i]) ++edges[i];
      previous[i]=last[i];
    }
    delayMicroseconds(5);
  }
  Serial.printf("[CAMERA SIGNAL] Mau 250ms: XCLK15=%lu PCLK13=%lu VSYNC6=%lu HREF7=%lu; muc=%d%d%d%d.\n",
                (unsigned long)edges[0],(unsigned long)edges[1],
                (unsigned long)edges[2],(unsigned long)edges[3],
                last[0],last[1],last[2],last[3]);
  Serial.println("[CAMERA SIGNAL] So lan thay doi muc lay mau, khong phai tan so; 0 chua du ket luan dut day.");
}

bool testGateCamera(const char *stage) {
  uint32_t started=millis();
  camera_fb_t *fb=captureFrameWithRecovery();
  if (!fb) {
    Serial.printf("[CAMERA TEST] %s: KHONG CO FRAME, %lums.\n",stage,(unsigned long)(millis()-started));
    printCameraSignals();
    return false;
  }
  Serial.printf("[CAMERA TEST] %s: OK %ux%u, %u bytes, %lums.\n",stage,
                (unsigned)fb->width,(unsigned)fb->height,(unsigned)fb->len,
                (unsigned long)(millis()-started));
  esp_camera_fb_return(fb);
  return true;
}
// Bound both line length and total receive time. A partial response is never
// interpreted as a booking decision, and mutations are never retried here.
static bool readAiLine(WiFiClient &client, String &line, size_t limit, uint32_t started) {
  line = "";
  while (uint32_t(millis()-started) < 60000) {
    if (client.available()) {
      int ch=client.read();
      if (ch < 0) continue;
      if (ch == '\n') return true;
      if (line.length() >= limit) return false;
      line += char(ch);
    } else {
      if (!client.connected()) return false;
      vTaskDelay(pdMS_TO_TICKS(1));
    }
  }
  return false;
}

int postJpegToAi(const uint8_t *data, size_t length, String &responseBody) {
  WiFiClient client;
  client.setTimeout(60000);
  client.setNoDelay(true);

  if (!client.connect(gateServerHost().c_str(), AI_SERVER_PORT, 10000)) {
    Serial.printf("[AI HTTP] Khong ket noi duoc %s:%u.\n",
                  gateServerHost().c_str(), AI_SERVER_PORT);
    return -1;
  }

  client.printf("POST %s?device_code=%s&check_booking=1 HTTP/1.0\r\n",
                AI_DETECT_PATH, DEVICE_CODE);
  client.printf("Host: %s:%u\r\n", gateServerHost().c_str(), AI_SERVER_PORT);
  client.print("Content-Type: image/jpeg\r\n");
  client.printf("Content-Length: %u\r\n", (unsigned int)length);
  client.print("Connection: close\r\n\r\n");

  const size_t chunkSize = 1024;
  size_t sent = 0;
  unsigned long lastProgress = millis();

  while (sent < length && client.connected()) {
    size_t remaining = length - sent;
    size_t toWrite = remaining < chunkSize ? remaining : chunkSize;
    size_t written = client.write(data + sent, toWrite);

    if (written > 0) {
      sent += written;
      lastProgress = millis();
      vTaskDelay(pdMS_TO_TICKS(1));
    } else {
      if (millis() - lastProgress > 10000) break;
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }

  if (sent != length) {
    Serial.printf("[AI HTTP] Gui anh thieu: %u/%u bytes.\n",
                  (unsigned int)sent, (unsigned int)length);
    client.stop();
    return -2;
  }
  if (serialDetailDebug) Serial.printf("[AI HTTP] Da gui %u bytes.\n", (unsigned int)sent);

  unsigned long responseStart = millis();
  while (!client.available() && client.connected()) {
    if (millis() - responseStart > 60000) {
      Serial.println("[AI HTTP] Timeout cho phan hoi AI.");
      client.stop();
      return -3;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }

  if (!client.available()) {
    Serial.println("[AI HTTP] AI dong ket noi ma khong tra response.");
    client.stop();
    return -4;
  }

  String statusLine;
  if (!readAiLine(client,statusLine,128,responseStart)) { client.stop(); return -5; }
  statusLine.trim();
  int firstSpace = statusLine.indexOf(' ');
  int secondSpace = statusLine.indexOf(' ', firstSpace + 1);
  int statusCode = firstSpace >= 0 && secondSpace > firstSpace
    ? statusLine.substring(firstSpace + 1, secondSpace).toInt()
    : 0;

  int contentLength = -1;
  bool chunked=false;
  bool headersComplete=false;
  size_t headerBytes=0;
  while (client.connected() || client.available()) {
    String headerLine;
    if (!readAiLine(client,headerLine,1024,responseStart)) { client.stop(); return -5; }
    if (headerLine == "\r" || headerLine.length() == 0) { headersComplete=true; break; }
    headerBytes += headerLine.length();
    if (headerBytes>8192 || headerLine.length()>1024) { client.stop(); return -5; }
    String lowerHeader = headerLine;
    lowerHeader.toLowerCase();
    if (lowerHeader.startsWith("transfer-encoding:") && lowerHeader.indexOf("chunked")>=0) chunked=true;
    if (lowerHeader.startsWith("content-length:")) {
      contentLength = headerLine.substring(headerLine.indexOf(':') + 1).toInt();
    }
  }

  if (!headersComplete || chunked || contentLength>16384 || statusCode<100) { client.stop(); return -5; }
  responseBody = "";
  if (contentLength > 0) responseBody.reserve(contentLength);
  bool timedOut=false;
  while (client.connected() || client.available()) {
    while (client.available()) {
      if (responseBody.length()>=16384) { client.stop(); return -5; }
      responseBody += (char)client.read();
    }
    if (contentLength >= 0 && responseBody.length() >= (size_t)contentLength) break;
    if (uint32_t(millis()-responseStart) >= 60000) { timedOut=true; break; }
    vTaskDelay(pdMS_TO_TICKS(1));
  }

  client.stop();
  if (timedOut) return -3;
  if (contentLength>=0 && responseBody.length()!=(size_t)contentLength) return -6;
  return statusCode;
}
String captureAndDetectPlate(String *capturedImageUrl,
                             PlateBackendResult *bookingResult,
                             bool *bookingDecisionProvided) {
  if (bookingResult != nullptr) *bookingResult = PLATE_BACKEND_ERROR;
  if (bookingDecisionProvided != nullptr) *bookingDecisionProvided = false;
  if (capturedImageUrl != nullptr) capturedImageUrl->remove(0);

  captureStatus=CaptureStatus::CameraError;
  if (WiFi.status()!=WL_CONNECTED) {
    captureStatus=CaptureStatus::WifiError;
    Serial.println("[CAMERA] Mat WiFi; chua chup/gui anh.");
    return "";
  }
  const uint32_t captureStarted=millis();
  camera_fb_t *fb=captureFrameWithRecovery();
  if (!fb) {
    Serial.printf("[CAMERA] Huy luot chup sau %lums; cong giu dong.\n",
                  (unsigned long)(millis()-captureStarted));
    return "";
  }

  if (serialDetailDebug) Serial.printf("[CAMERA] Anh %u bytes.\n", fb->len);


  String plate = "";
  if (WiFi.status() == WL_CONNECTED) {
    captureStatus=CaptureStatus::NetworkError;
    String response;
    int code = postJpegToAi(fb->buf, fb->len, response);
    if (code >= 200 && code < 300) {
      if (serialDetailDebug) Serial.printf("[AI HTTP] HTTP=%d, JSON=%s\n", code, response.c_str());

      DynamicJsonDocument doc(4096);
      DeserializationError err = deserializeJson(doc, response);
      captureStatus=CaptureStatus::InvalidResponse;
      if (!err && doc["status"].as<String>() == "success" && doc["plates"].is<JsonArray>()) {
        JsonArray plates = doc["plates"].as<JsonArray>();
        if (plates.size() > 0) {
          if (plates[0]["plate"].is<const char *>()) plate = plates[0]["plate"].as<String>();
          if (plate.length()==0 || plate.length()>31) {
            Serial.println("[AI] Du lieu bien so khong hop le.");
            esp_camera_fb_return(fb);
            return "";
          }
        }
        if (doc["gate_decision"].is<JsonObject>()) {
          if (bookingDecisionProvided != nullptr) *bookingDecisionProvided = true;
          JsonObject decision = doc["gate_decision"].as<JsonObject>();
          if (bookingResult != nullptr && decision["ok"].as<bool>() &&
              decision["matched"].is<bool>()) {
            bool matched = decision["matched"].as<bool>();
            if (matched && decision["action"].as<String>() == "wait_lift") {
              *bookingResult = PLATE_BACKEND_WAIT_LIFT;
            } else if (!matched) {
              *bookingResult = PLATE_BACKEND_UNMATCHED;
            }
          }
        }
        if (capturedImageUrl != nullptr) {
          String resultImage = doc["result_image"] | "";
          if (resultImage.length() > 0) {
            *capturedImageUrl = "trigger_results/" + resultImage;
          }
        }
        captureStatus=plate.length() ? CaptureStatus::Ok : CaptureStatus::NoPlate;
        if (plate.length() == 0) {
          bool hasBox=String(doc["reason"] | "")=="ocr_unreadable";
          if (hasBox) captureStatus=CaptureStatus::OcrUnreadable;
          Serial.printf("[AI] %s; anh=%s.\n",
                        hasBox ? "Thay bien so nhung khong doc ro chu" : "Khong thay bien so trong anh",
                        doc["result_image"] | "khong co");
        } else {
          Serial.printf("[AI] Bien=%s, dat_app=%s.\n", plate.c_str(),
                        bookingResult != nullptr && *bookingResult == PLATE_BACKEND_MATCHED ? "co" : (bookingResult != nullptr && *bookingResult == PLATE_BACKEND_UNMATCHED ? "khong" : "chua xac nhan"));
        }
      } else {
        Serial.printf("[AI] Du lieu khong hop le: %s\n", err ? err.c_str() : "thieu status/plates");
      }
    } else if (code > 0) {
      Serial.printf("[AI] Server tra loi HTTP=%d.\n", code);
      if (serialDetailDebug) Serial.println(response);

    } else {
      Serial.printf("❌ Gửi ảnh AI server thất bại, mã nội bộ: %d\n", code);

    }

  } else {
    captureStatus=CaptureStatus::WifiError;
    Serial.println("❌ Mất WiFi, không gửi được ảnh.");

  }

  esp_camera_fb_return(fb);

  return plate;
}
