#include "gate_barrier.h"
#include "gate_config.h"
#include "gate_display.h"
#include "gate_diagnostics.h"
#include "esp32-hal-ledc.h"
namespace { bool barrierPwmReady=false; SemaphoreHandle_t servoMutex=nullptr; }
bool setBarrierAngle(int angle) {
  if (!barrierPwmReady) {
    Serial.println("[SERVO PWM] Chua khoi tao, khong the ghi goc.");
    return false;
  }
  angle = constrain(angle, 0, 180);
  const uint32_t pulseUs = map(angle, 0, 180,
                               SERVO_MIN_PULSE_US,
                               SERVO_MAX_PULSE_US);
  const uint32_t maxDuty = (1UL << SERVO_PWM_RESOLUTION) - 1UL;
  const uint32_t periodUs = 1000000UL / SERVO_PWM_FREQ_HZ;
  const uint32_t duty = (pulseUs * maxDuty) / periodUs;
  bool writeOk = ledcWrite(SERVO_PIN, duty);
  if (serialDetailDebug || !writeOk) {
    Serial.printf("[SERVO PWM] GPIO=%d angle=%d pulse=%luus duty=%lu/%lu freq=%luHz write=%s\n",
                  SERVO_PIN, angle, (unsigned long)pulseUs,
                  (unsigned long)duty, (unsigned long)maxDuty,
                  (unsigned long)ledcReadFreq(SERVO_PIN),
                  writeOk ? "OK" : "FAILED");
  }
  return writeOk;
}
bool moveExitBarrier(int angle) {
  if (!barrierPwmReady || servoMutex == nullptr ||
      xSemaphoreTake(servoMutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;
  bool ok = setBarrierAngle(angle);
  xSemaphoreGive(servoMutex);
  return ok;
}
bool initBarrier() {
  servoMutex=xSemaphoreCreateMutex();
  barrierPwmReady=servoMutex && ledcAttachChannel(SERVO_PIN,SERVO_PWM_FREQ_HZ,
                                               SERVO_PWM_RESOLUTION,SERVO_PWM_CHANNEL);
  // Duty readback changes on the NEXT PWM cycle (20 ms at 50 Hz), not when
  // ledcWrite returns. An immediate read incorrectly disabled a healthy servo.
  bool ok=barrierPwmReady && setBarrierAngle(SERVO_CLOSED_DEG);
  uint32_t frequency=0, duty=0;
  uint32_t started=millis();
  while (ok && uint32_t(millis()-started)<120) {
    frequency=ledcReadFreq(SERVO_PIN);
    duty=ledcRead(SERVO_PIN);
    if (frequency==SERVO_PWM_FREQ_HZ && duty>0) break;
    delay(5);
  }
  barrierPwmReady=ok && frequency==SERVO_PWM_FREQ_HZ && duty>0;
  Serial.printf("[SERVO] %s, PWM=%luHz, dong=%d, mo=%d.\n",
                barrierPwmReady ? "OK" : "LOI", (unsigned long)frequency,
                SERVO_CLOSED_DEG,SERVO_OPEN_DEG);
  return barrierPwmReady;
}
bool openBarrierBlocking() {
  if (!moveExitBarrier(SERVO_OPEN_DEG)) return false;
  Serial.println("[CONG] Mo cong vao.");
  lcdShow("Mo cong","Moi xe di qua");
  uint32_t started=millis();
  while (uint32_t(millis()-started)<BARRIER_OPEN_MS) {
    serviceLcd();
    delay(60);
  }
  if (!moveExitBarrier(SERVO_CLOSED_DEG)) return false;
  Serial.println("[CONG] Da dong.");
  return true;
}
