#include "gate_display.h"
#include "gate_config.h"
#include "gate_diagnostics.h"
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
namespace {
SemaphoreHandle_t lcdMutex=nullptr;
LiquidCrystal_I2C *lcd = nullptr;
bool lcdReady = false;
uint8_t lcdAddress = 0;
uint32_t lastLcdInitAttempt = 0;
bool lcdInitErrorReported = false;
uint32_t lcdSceneStartedAt = 0;
String lcdPaintedLine1;
String lcdPaintedLine2;

String lcdRequestedLine1, lcdRequestedLine2;
}
String lcdFitLine(String value) {
  value.replace("\r", " ");
  value.replace("\n", " ");
  if (value.length() > LCD_COLUMNS) value.remove(LCD_COLUMNS);
  while (value.length() < LCD_COLUMNS) value += ' ';
  return value;
}

uint8_t detectLcdAddress() {
  const uint8_t commonAddresses[] = {0x27, 0x3F};
  for (uint8_t address : commonAddresses) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) return address;
  }

  // PCF8574/PCF8574A backpacks: scan their address ranges only. A full
  // 126-address scan can block the sensor/exit loop for seconds on a bad bus.
  for (uint8_t address = 0x20; address <= 0x3F; address++) {
    if (address > 0x27 && address < 0x38) continue;
    if (address == 0x27 || address == 0x3F) continue;
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) return address;
  }
  return 0;
}

void initLcd() {
  if (lcdReady) return;
  lastLcdInitAttempt = millis();
  if (lcdMutex == nullptr) lcdMutex = xSemaphoreCreateMutex();
  if (lcdMutex == NULL) {
    Serial.println("[LCD] Khong tao duoc lcdMutex.");
    return;
  }

  Wire.end();
  // LiquidCrystal_I2C::init() calls Wire.begin() without pins. Keep the
  // configured pins explicit so the library uses GPIO47/48, not defaults.
  if (!Wire.setPins(LCD_SDA_PIN, LCD_SCL_PIN) ||
      !Wire.begin(LCD_SDA_PIN, LCD_SCL_PIN, 50000)) {
    Serial.println("[LCD] Khong khoi tao duoc bus I2C; se thu lai sau 5s.");
    return;
  }
  Wire.setTimeOut(20);
  delay(150);
  lcdAddress = detectLcdAddress();
  if (lcdAddress == 0) {
    if (!lcdInitErrorReported) {
      Serial.printf("[LCD] Khong co ACK I2C tren SDA=%d, SCL=%d. Kiem tra day/nguon; tu thu lai, gui LCD_STATUS de chan doan.\n",
                    LCD_SDA_PIN, LCD_SCL_PIN);
      lcdInitErrorReported = true;
    }
    return;
  }

  delete lcd;
  lcd = new LiquidCrystal_I2C(lcdAddress, LCD_COLUMNS, LCD_ROWS);
  if (lcd == nullptr) {
    Serial.println("[LCD] Khong cap phat duoc doi tuong LCD.");
    return;
  }
  lcd->init();
  lcd->backlight();
  lcdReady = true;
  lcdInitErrorReported = false;
  lcdPaintedLine1 = "";
  lcdPaintedLine2 = "";
  Serial.printf("[LCD] Khoi tao thanh cong: address=0x%02X SDA=%d SCL=%d.\n",
                lcdAddress, LCD_SDA_PIN, LCD_SCL_PIN);
  if (lcdRequestedLine1.length() == 0) lcdShow("SMART PARKING", "Dang khoi dong");
  else serviceLcd();
}

void lcdShow(const String &line1, const String &line2) {
  if (lcdMutex == NULL) {
    Serial.println("[LCD] Chua co mutex.");
    return;
  }
  if (xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(250)) != pdTRUE) {
    Serial.println("[LCD] Bo qua cap nhat vi bus dang ban.");
    return;
  }
  bool changed = lcdRequestedLine1 != line1 || lcdRequestedLine2 != line2;
  if (lcdRequestedLine1 != line1 || lcdRequestedLine2 != line2) {
    lcdRequestedLine1 = line1;
    lcdRequestedLine2 = line2;
    lcdSceneStartedAt = millis();
    lcdPaintedLine1 = "";
    lcdPaintedLine2 = "";
  }
  xSemaphoreGive(lcdMutex);
  if (changed) {
    if (serialDetailDebug) Serial.printf("[LCD] %s | %s\n", line1.c_str(), line2.c_str());
    serviceLcd(); // Show the new scene before any camera/HTTP/servo wait.
  }
}

void printLcdStatus() {
  Serial.printf("[LCD STATUS] ready=%d, SDA=GPIO%d, SCL=GPIO%d, address=0x%02X, display=loop\n",
                lcdReady ? 1 : 0, LCD_SDA_PIN, LCD_SCL_PIN, lcdAddress);
  if (lcdMutex == nullptr || xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(500)) != pdTRUE) {
    Serial.println("[LCD STATUS] Khong lay duoc mutex LCD.");
    return;
  }
  Serial.printf("[LCD STATUS] Bus idle: SDA=%d SCL=%d (binh thuong ca hai = 1).\n",
                digitalRead(LCD_SDA_PIN), digitalRead(LCD_SCL_PIN));
  uint8_t address = detectLcdAddress();
  xSemaphoreGive(lcdMutex);
  if (address == 0) {
    Serial.println("[LCD STATUS] Khong co ACK PCF8574/PCF8574A; kiem tra SDA/SCL, GND chung va nguon LCD.");
  } else {
    Serial.printf("[LCD STATUS] Co ACK tai 0x%02X. Neu den nen sang nhung khong co chu, chinh bien tro contrast.\n", address);
  }
}

String lcdScrolledLine(const String &text, uint32_t elapsed) {
  if (text.length() <= LCD_COLUMNS) return lcdFitLine(text);
  uint32_t steps = text.length() - LCD_COLUMNS;
  uint32_t scrollDuration = steps * LCD_SCROLL_STEP_MS;
  uint32_t position = elapsed % (2 * LCD_SCROLL_PAUSE_MS + scrollDuration);
  uint32_t offset = position <= LCD_SCROLL_PAUSE_MS ? 0 :
    min(steps, (position - LCD_SCROLL_PAUSE_MS) / LCD_SCROLL_STEP_MS);
  return lcdFitLine(text.substring(offset, offset + LCD_COLUMNS));
}

void serviceLcd() {
  if (!lcdReady || lcd == nullptr || lcdMutex == nullptr ||
      xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(50)) != pdTRUE) return;
  uint32_t elapsed = millis() - lcdSceneStartedAt;
  String line1 = lcdScrolledLine(lcdRequestedLine1, elapsed);
  String line2 = lcdScrolledLine(lcdRequestedLine2, elapsed);
  if (line1 != lcdPaintedLine1 || line2 != lcdPaintedLine2) {
    Wire.beginTransmission(lcdAddress);
    if (Wire.endTransmission() != 0) {
      lcdReady = false;
      lcdPaintedLine1 = "";
      lcdPaintedLine2 = "";
      Serial.printf("[LCD] Mat ACK I2C tai 0x%02X; se khoi tao lai.\n", lcdAddress);
    } else {
      lcd->setCursor(0, 0);
      lcd->print(line1);
      lcd->setCursor(0, 1);
      lcd->print(line2);
      lcdPaintedLine1 = line1;
      lcdPaintedLine2 = line2;
    }
  }
  xSemaphoreGive(lcdMutex);
}

void showVehicleIdentity(const String &type, const String &plate) {
  String line = "Bien: " + plate;
  lcdShow(type, line);
  uint32_t displayMs = IDENTITY_DISPLAY_MIN_MS;
  if (line.length() > LCD_COLUMNS) {
    displayMs += (line.length() - LCD_COLUMNS) * LCD_SCROLL_STEP_MS;
  }
  uint32_t shownAt = millis();
  while (uint32_t(millis() - shownAt) < displayMs) {
    serviceLcd();
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}
void maintainLcd() {
  serviceLcd();
  if (!lcdReady && uint32_t(millis()-lastLcdInitAttempt)>=5000) initLcd();
}
void retryLcd() { lcdReady=false; lcdInitErrorReported=false; initLcd(); }
bool isLcdReady() { return lcdReady; }
