#include "gate_diagnostics.h"
#include "gate_config.h"
#include "gate_wifi.h"
#include "gate_display.h"
#include "gate_barrier.h"
bool ultrasonicDebug=false;
bool serialDetailDebug=false;
namespace { String serialConfigCommand; }
void handleSerialConfigCommand() {
  while (Serial.available() > 0) {
    char ch = (char)Serial.read();
    if (ch == '\r') continue;
    if (ch != '\n') {
      if (serialConfigCommand.length() < 32) serialConfigCommand += ch;
      continue;
    }

    serialConfigCommand.trim();
    if (serialConfigCommand.equalsIgnoreCase("CONFIG")) {
      Serial.println("[CONFIG] Da nhan lenh CONFIG tu Serial Monitor.");
      if (markConfigPortalForNextBoot()) {
        delay(300);
        ESP.restart();
      } else {
        Serial.println("[CONFIG] Khong luu duoc yeu cau vao NVS.");
      }
    } else if (serialConfigCommand.equalsIgnoreCase("SERVO_OPEN")) {
      Serial.println("[SERVO TEST] Lenh mo barrier.");
      setBarrierAngle(SERVO_OPEN_DEG);
    } else if (serialConfigCommand.equalsIgnoreCase("SERVO_CLOSE")) {
      Serial.println("[SERVO TEST] Lenh dong barrier.");
      setBarrierAngle(SERVO_CLOSED_DEG);
    } else if (serialConfigCommand.equalsIgnoreCase("SERVO_TEST")) {
      Serial.println("[SERVO TEST] Mo 5 giay roi tu dong dong.");
      openBarrierBlocking();
    } else if (serialConfigCommand.equalsIgnoreCase("LCD_RETRY")) {
      retryLcd();
      printLcdStatus();
    } else if (serialConfigCommand.equalsIgnoreCase("LCD_STATUS")) {
      printLcdStatus();
    } else if (serialConfigCommand.equalsIgnoreCase("HC_DEBUG_ON")) {
      ultrasonicDebug = true;
      Serial.println("[HC-SR04] Bat log khoang cach moi giay.");
    } else if (serialConfigCommand.equalsIgnoreCase("HC_DEBUG_OFF")) {
      ultrasonicDebug = false;
      Serial.println("[HC-SR04] Tat log khoang cach; chi in su kien trigger.");
    } else if (serialConfigCommand.equalsIgnoreCase("LOG_DETAIL_ON")) {
      serialDetailDebug = true;
      Serial.println("[LOG] Bat chi tiet HTTP/phase.");
    } else if (serialConfigCommand.equalsIgnoreCase("LOG_DETAIL_OFF")) {
      serialDetailDebug = false;
      Serial.println("[LOG] Chi in su kien chinh.");
    } else if (serialConfigCommand.length() > 0) {
      Serial.println("[SERIAL] CONFIG | SERVO_OPEN | SERVO_CLOSE | SERVO_TEST | LCD_RETRY | LCD_STATUS | HC_DEBUG_ON/OFF | LOG_DETAIL_ON/OFF");
    }
    serialConfigCommand = "";
  }
}
