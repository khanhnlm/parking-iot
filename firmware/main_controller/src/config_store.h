#pragma once
#include <LittleFS.h>
#include <string.h>
#include "config_header.h"
#include "park_coordinates.h"

// ============================================================================
// Cau hinh bai xe luu trong LittleFS (partition "config"). Moi vi tri tinh bang
// so buoc tuyet doi (che do 1/16 buoc).
// 12 o = 3 tang (0 = tret/cua vao, 1, 2) x 4 goc (0..3). O "1.1" = tang 1 goc 1.
// Vi tri tung o (THAP, CAO, goc, ms day/thu) va GOC DI CHUYEN lay tu
// park_coordinates.h moi lan khoi dong - KHONG luu/chinh theo tung o nua.
// Flash chi giu trang thai: vi tri hien tai lift/ban xoay, pallet, loi.
// ============================================================================
#define PARK_FLOOR_COUNT 3
#define PARK_ANGLE_COUNT 4
#define PARK_SLOT_COUNT  (PARK_FLOOR_COUNT * PARK_ANGLE_COUNT)

#define PARK_SLOT_CAL_LOW   0x01
#define PARK_SLOT_CAL_HIGH  0x02
#define PARK_SLOT_CAL_ANGLE 0x04
#define PARK_SLOT_CAL_ALL   0x07

typedef struct __attribute__((packed)) {
    int32_t  low_steps;    // lift: do cao THAP cua o
    int32_t  high_steps;   // lift: do cao CAO cua o
    int32_t  angle_steps;  // ban xoay: huong cua o
    uint16_t extend_ms;    // thoi gian day pallet ra
    uint16_t retract_ms;   // thoi gian thu pallet vao
    uint8_t  calibrated;   // PARK_SLOT_CAL_*
    uint8_t  reserved[3];
} park_slot_t;
static_assert(sizeof(park_slot_t) == 20, "park_slot_t phai dung 20 byte");

typedef struct __attribute__((packed)) {
    config_header_t header;              // 20B
    park_slot_t slots[PARK_SLOT_COUNT];  // 240B - chi so = tang * 4 + goc
    int32_t  travel_angle_steps;         // 4B - goc di chuyen (len/xuong giua cac tang)
    int32_t  lift_current_steps;         // 4B - vi tri hien tai cua lift
    int32_t  rotate_current_steps;       // 4B - vi tri hien tai cua ban xoay
    uint8_t  travel_calibrated;          // 1B - 1 = da luu goc di chuyen
    uint8_t  pallet_extended;            // 1B - 1 = co cau pallet dang day ra
    uint8_t  fault;                      // 1B - 1 = lenh truoc loi giua chung, cho xu ly tay
    uint8_t  reserved[5];                // 5B
} park_config_t;
static_assert(sizeof(park_config_t) == 280, "park_config_t phai dung 280 byte");

inline int parkSlotIndex(int floor, int angle) { return floor * PARK_ANGLE_COUNT + angle; }
inline bool parkSlotValid(int floor, int angle) {
    return floor >= 0 && floor < PARK_FLOOR_COUNT && angle >= 0 && angle < PARK_ANGLE_COUNT;
}

#define PARK_CONFIG_PATH     "/config/park4.bin"
#define PARK_CONFIG_OLD_PATH "/config/park3.bin" // ban luu tung o cu - chi doc trang thai pallet

inline void parkConfigInitHeader(park_config_t *cfg, uint32_t device_id) {
    cfg->header.magic = CONFIG_MAGIC_BYTE;
    cfg->header.version = CONFIG_VERSION;
    memset(cfg->header.fw_version, 0, sizeof(cfg->header.fw_version));
    strncpy(cfg->header.fw_version, "0.4.0", sizeof(cfg->header.fw_version) - 1);
    cfg->header.device_id = device_id;
}

// Moc toa do (luu trong reserved[0]): da nhan huong 0 / da luu goc nang.
// Chua du 2 moc thi khong chay toi o nao (web, Serial, lenh tu server).
#define PARK_REF_LIFT   0x01
#define PARK_REF_ROTATE 0x02

// Ghi toa do co dinh vao 12 o + goc di chuyen (goi moi lan nap/tao cau hinh).
inline void parkApplyFixedGeometry(park_config_t *cfg) {
    for (int f = 0; f < PARK_FLOOR_COUNT; f++) {
        for (int a = 0; a < PARK_ANGLE_COUNT; a++) {
            park_slot_t &s = cfg->slots[parkSlotIndex(f, a)];
            memset(&s, 0, sizeof(s));
            s.low_steps = PARK_LOW_STEPS[f];
            s.high_steps = PARK_LOW_STEPS[f] + PARK_HIGH_OFFSET_STEPS;
            s.angle_steps = PARK_ANGLE_STEPS[a];
            s.extend_ms = PARK_EXTEND_MS;
            s.retract_ms = PARK_RETRACT_MS;
            s.calibrated = PARK_SLOT_CAL_ALL;
        }
    }
    cfg->travel_angle_steps = PARK_TRAVEL_ANGLE_STEPS;
    cfg->travel_calibrated = 1;
}

// Lan khoi dong dau tien: coi nhu dang o o 0.0 THAP, huong 0 (goc toa do).
inline void parkConfigSetDefaults(park_config_t *cfg, uint32_t device_id) {
    memset(cfg, 0, sizeof(*cfg));
    parkConfigInitHeader(cfg, device_id);
    parkApplyFixedGeometry(cfg);
    cfg->reserved[0] = PARK_REF_LIFT | PARK_REF_ROTATE;
}

inline bool parkLiftReferenced(const park_config_t *cfg)   { return cfg->reserved[0] & PARK_REF_LIFT; }
inline bool parkRotateReferenced(const park_config_t *cfg) { return cfg->reserved[0] & PARK_REF_ROTATE; }
inline bool parkOriginsReady(const park_config_t *cfg) {
    return parkLiftReferenced(cfg) && parkRotateReferenced(cfg);
}

inline bool parkSlotReady(const park_config_t *cfg, int floor, int angle) {
    return parkSlotValid(floor, angle) &&
           (cfg->slots[parkSlotIndex(floor, angle)].calibrated & PARK_SLOT_CAL_ALL) == PARK_SLOT_CAL_ALL;
}

template <typename T>
inline bool parkConfigReadFile(const char *path, T *out) {
    File f = LittleFS.open(path, "r");
    if (!f || f.size() != sizeof(T)) {
        if (f) f.close();
        return false;
    }
    f.read(reinterpret_cast<uint8_t *>(out), sizeof(T));
    f.close();
    if (out->header.magic != CONFIG_MAGIC_BYTE || out->header.version != CONFIG_VERSION) return false;
    uint16_t computed = crc16Ccitt(reinterpret_cast<uint8_t *>(out) + 4, sizeof(T) - 4);
    return computed == out->header.crc16;
}

inline bool parkConfigSave(const park_config_t *cfgIn);

inline bool parkRotateInRange(int32_t steps) {
    return steps >= PARK_ROTATE_MIN_STEPS && steps <= PARK_ROTATE_MAX_STEPS;
}

// Tra ve false neu chua co park4.bin (lan dau / vua nang cap) - khi do dung mac dinh.
// Nang cap tu ban luu tung o (park3.bin): vi tri cu tinh theo goc khac nen KHONG
// dung; bat LOI de bat buoc dat goc trong setting mode truoc khi chay lenh.
inline bool parkConfigLoad(park_config_t *out) {
    if (!LittleFS.begin(false, "/littlefs", 10, "config")) return false;
    if (parkConfigReadFile(PARK_CONFIG_PATH, out)) {
        parkApplyFixedGeometry(out);
        out->fault = 0; // da bo khoa loi
        if (!parkRotateInRange(out->rotate_current_steps)) {
            Serial.println("[config] Ban xoay ngoai -90..180 do - vao setting mode dat lai goc");
        }
        return true;
    }

    park_config_t old;
    if (!parkConfigReadFile(PARK_CONFIG_OLD_PATH, &old)) return false;
    parkConfigSetDefaults(out, old.header.device_id);
    out->pallet_extended = old.pallet_extended;
    out->fault = 0; // da bo khoa loi
    out->reserved[0] = 0; // bat buoc can lai ca 2 moc
    parkConfigSave(out);
    Serial.println("[config] Da chuyen sang toa do co dinh. Vao setting mode: dua thang ve o 0.0 THAP,");
    Serial.println("         huong 0, thu pallet, roi can 2 moc tren web (hoac lenh 'goc ok') truoc khi chay.");
    return true;
}

inline bool parkConfigSave(const park_config_t *cfgIn) {
    park_config_t cfg = *cfgIn;
    cfg.header.crc16 = crc16Ccitt(reinterpret_cast<uint8_t *>(&cfg) + 4, sizeof(cfg) - 4);
    static bool mounted = false; // tranh log "LittleFS Already Mounted!" moi lan luu
    if (!mounted && !LittleFS.begin(true, "/littlefs", 10, "config")) return false;
    mounted = true;
    LittleFS.mkdir("/config");
    File f = LittleFS.open(PARK_CONFIG_PATH, "w");
    if (!f) return false;
    size_t written = f.write(reinterpret_cast<const uint8_t *>(&cfg), sizeof(cfg));
    f.close();
    return written == sizeof(cfg);
}
