#include <Arduino.h>
#include "queues.h"
#include "net_task.h"
#include "motor_task.h"
#include "config_mode.h"

// ============================================================================
// main_controller - ESP32 WROOM, ESP-NOW controller
// Dieu khien truc tiep 2 NEMA17 (lift len/xuong + xoay huong) qua 2 DRV8825,
// va ra lenh ESP-NOW cho pallet_controller.
//
// Core 0: net_task   - nhan lenh tu backend, gui vao netToMotorQueue
// Core 1: motor_task - dieu khien 2 stepper, phat lenh ESP-NOW cho pallet_controller,
//         bao ket qua qua motorToNetQueue
// ============================================================================

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("[main_controller] Khoi dong...");

    if (configModeRequested()) {
        configModeRun(); // khong bao gio tra ve - thoat bang RESET
    }

    netToMotorQueue() = xQueueCreate(4, sizeof(ParkMoveCmd));
    motorToNetQueue() = xQueueCreate(4, sizeof(MotorStatusMsg));
    netToMotorExchangeQueue() = xQueueCreate(1, sizeof(VehicleExchangeStatus));

    xTaskCreatePinnedToCore(netTaskFn, "net_task", 4096, nullptr, 1, nullptr, 0);   // Core 0
    xTaskCreatePinnedToCore(motorTaskFn, "motor_task", 8192, nullptr, 1, nullptr, 1); // Core 1
}

void loop() {
    // Toan bo cong viec nam trong 2 task rieng; loop() de trong.
    vTaskDelay(pdMS_TO_TICKS(1000));
}
