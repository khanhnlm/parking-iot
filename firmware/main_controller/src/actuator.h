#pragma once
#include <Arduino.h>
#include "pinmap.h"
#include "estop.h"

// ============================================================================
// Xi lanh dien 5V (thay khoi pallet C3 + ESP-NOW).
// Chan: + -> 5V nguon, - -> GND nguon, S+ -> ACTUATOR_PIN, S- -> GND ESP32.
// Mach xi lanh chi nhan HUONG: S+=1 day ra, S+=0 thu ve; tu dung o cong tac
// hanh trinh. Main chi dat muc chan roi cho het thoi gian hanh trinh.
// ============================================================================

// Goi SAU khi doc flash: xuat lai dung muc da luu de bat dien khong lam xi lanh tu chay.
inline void actuatorInit(bool extended) {
    digitalWrite(ACTUATOR_PIN, extended ? ACTUATOR_EXTEND_LEVEL : !ACTUATOR_EXTEND_LEVEL);
    pinMode(ACTUATOR_PIN, OUTPUT);
    digitalWrite(ACTUATOR_PIN, extended ? ACTUATOR_EXTEND_LEVEL : !ACTUATOR_EXTEND_LEVEL);
    Serial.printf("[act] Xi lanh GPIO%d = %d, theo flash: %s\n", ACTUATOR_PIN,
                  digitalRead(ACTUATOR_PIN), extended ? "DANG O NGOAI" : "DA THU");
}

inline void actuatorSet(bool extend) {
    digitalWrite(ACTUATOR_PIN, extend ? ACTUATOR_EXTEND_LEVEL : !ACTUATOR_EXTEND_LEVEL);
    Serial.printf("[act] GPIO%d = %d -> %s\n", ACTUATOR_PIN, digitalRead(ACTUATOR_PIN), extend ? "DAY RA" : "THU VE");
}

// Cho het hanh trinh; thoat som neu dung khan cap (xi lanh van tu chay toi cong tac).
inline void actuatorWait(uint32_t ms) {
    uint32_t t0 = millis();
    while (millis() - t0 < ms) {
        if (parkStopFlag()) { Serial.println("[act] Dung khan cap - thoi cho"); return; }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
