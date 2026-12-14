#pragma once

// ============================================================================
// SO DO CHAN - main_controller (ESP32 WROOM, ESP-NOW sender)
// ----------------------------------------------------------------------------
// Dieu khien truc tiep 2 dong co NEMA17 qua 2 DRV8825 rieng biet:
//   - LIFT_*   : co cau nang thang may len/xuong
//   - ROTATE_* : co cau xoay huong cua ban nang
// TODO: doi chieu lai voi so do mach that truoc khi lap rap.
// ============================================================================
#define LIFT_STEP_PIN   26
#define LIFT_DIR_PIN    27
#define LIFT_ENABLE_PIN 25 // DRV8825 EN la active-LOW

#define ROTATE_STEP_PIN   14
#define ROTATE_DIR_PIN    33 // khong dung GPIO12 (chan strapping, tren mach nay bi dinh HIGH)
#define ROTATE_ENABLE_PIN 13 // DRV8825 EN la active-LOW

// Xi lanh dien 5V (thay pallet C3): S+ -> GPIO18, S- -> GND ESP32 (dieu khien theo muc)
#define ACTUATOR_PIN          18
#define ACTUATOR_EXTEND_LEVEL LOW  // GPIO18=0 DAY RA, GPIO18=1 THU VAO

// Dinh danh thiet bi - khop voi devices.device_code o backend (main_be/schema.sql).
// TODO: thay bang ID thuc te khi dang ky thiet bi.
#define MAIN_DEVICE_ID 1001
