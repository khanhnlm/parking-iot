#pragma once
#include <Arduino.h>
// Hardware and deployment defaults. Saved NVS settings take precedence.
constexpr const char *DEFAULT_WIFI_SSID = "PH-403";
constexpr const char *DEFAULT_WIFI_PASSWORD = "10022024";
constexpr const char *DEFAULT_SERVER_HOST = "192.168.102.35";
constexpr const char *CONFIG_AP_SSID = "SmartParking_Setup";
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 20000;
constexpr uint32_t CONFIG_BUTTON_HOLD_MS = 3000;
constexpr uint32_t CONFIG_BOOT_WINDOW_MS = 4000;
constexpr uint32_t CONFIG_BOOT_DEBOUNCE_MS = 300;
constexpr uint16_t AI_SERVER_PORT = 8000;
constexpr uint16_t BACKEND_SERVER_PORT = 4000;
constexpr const char *AI_DETECT_PATH = "/api/detect";
constexpr const char *DEVICE_CODE = "GATE-ENTRY-1";
// ---- Camera OV2640 ----
#define CAM_PIN_PWDN    -1   // Nối thẳng PWDN xuống GND ở phần cứng, không cần GPIO
#define CAM_PIN_RESET   -1   // Để trống (module tự có pull-up reset khi cấp nguồn)
#define CAM_PIN_XCLK    15
#define CAM_PIN_SIOD    4    // SDA (SCCB)
#define CAM_PIN_SIOC    5    // SCL (SCCB)
#define CAM_PIN_D7      16
#define CAM_PIN_D6      17
#define CAM_PIN_D5      18
#define CAM_PIN_D4      12
#define CAM_PIN_D3      10
#define CAM_PIN_D2      8
#define CAM_PIN_D1      9
#define CAM_PIN_D0      11
#define CAM_PIN_VSYNC   6
#define CAM_PIN_HREF    7
#define CAM_PIN_PCLK    13

// ---- RC522 (SPI) ----
#define RFID_SCK_PIN    39
#define RFID_MISO_PIN   40
#define RFID_MOSI_PIN   41
#define RFID_SS_PIN     42
#define RFID_RST_PIN    2

// ---- Servo (barrier) ----
#define SERVO_PIN       21
// Servo thuc te quay theo chieu kim dong ho khi GIAM goc: 135 -> 45.
// Thao tay don, chay SERVO_CLOSE, roi lap lai tay don o vi tri cong dong.
// Khong giu goc dong 45: mo theo chieu nay 90 do se thanh -45 (ngoai 0..180).
#define SERVO_CLOSED_DEG 135
#define SERVO_OPEN_DEG   45
#define SERVO_PWM_CHANNEL 7
#define SERVO_PWM_FREQ_HZ 50
#define SERVO_PWM_RESOLUTION 14  // ESP32-S3 LEDC ho tro toi da 14 bit
#define SERVO_MIN_PULSE_US 500
#define SERVO_MAX_PULSE_US 2400
#define BARRIER_OPEN_MS  5000UL   // thời gian mở barrier trước khi tự đóng lại

// ---- HC-SR04 ----
#define TRIG_PIN        1
#define ECHO_PIN        38   // BẮT BUỘC qua cầu phân áp 5V->3.3V trước khi vào chân này!

// ---- LCD 16x2 I2C ----
// LCD backpack thuong co dia chi 0x27 hoac 0x3F; firmware se tu dong do.
#define LCD_SDA_PIN     47
#define LCD_SCL_PIN     48
#define LCD_COLUMNS     16
#define LCD_ROWS        2

// ---- Nút cấu hình ----
// Giu BOOT 3 giay khi dang chay, sau do tha de vao portal.
// Sau RESET: tha RESET truoc, roi giu BOOT trong 4 giay dau.
// GPIO0 LOW luc tha RESET se vao ROM download; firmware khong chay duoc.
#define CONFIG_BUTTON_PIN 0


constexpr uint32_t IDENTITY_DISPLAY_MIN_MS=2000;
constexpr uint32_t LCD_SCROLL_STEP_MS=350;
constexpr uint32_t LCD_SCROLL_PAUSE_MS=1000;
constexpr const char *GATEWAY_VERSION="2.0.3";
