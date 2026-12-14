#pragma once
#include <stdint.h>
#include <stddef.h>

// ============================================================================
// Header dung chung (20 byte) cho struct config 32-byte cua ca 3 firmware
// (lift_controller / rotate_controller / pallet_controller). Moi project tu
// dinh nghia phan payload rieng trong config_store.h de tong cong du 32 byte.
// ============================================================================
#define CONFIG_MAGIC_BYTE 0xC0
#define CONFIG_VERSION    1

typedef struct __attribute__((packed)) {
    uint8_t  magic;         // 1B - CONFIG_MAGIC_BYTE, kiem tra hop le khi doc
    uint8_t  version;       // 1B - CONFIG_VERSION, du phong cho nang cap dinh dang sau nay
    uint16_t crc16;         // 2B - CRC16-CCITT tinh tren phan con lai cua struct
    uint32_t ota_id;        // 4B - du phong cho theo doi anh OTA (chua dung trong task nay)
    char     fw_version[8]; // 8B - vd "1.0.0", dem NUL, du phong kiem tra tuong thich OTA sau nay
    uint32_t device_id;     // 4B - khop voi devices.device_code o backend
} config_header_t;          // tong: 20 byte
static_assert(sizeof(config_header_t) == 20, "config_header_t phai dung 20 byte");

// CRC16-CCITT (poly 0x1021, seed 0xFFFF) - dung de kiem tra tinh toan ven
// cua config luu trong LittleFS.
static inline uint16_t crc16Ccitt(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}
