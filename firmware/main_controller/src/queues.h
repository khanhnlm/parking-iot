#pragma once
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <stdint.h>
#include "config_store.h"

// command_id cua backend (BIGSERIAL) dang chuoi thap phan, toi da 19 chu so.
#define PARK_CMD_ID_LEN 24

// Lenh tu net_task (core 0) gui sang motor_task (core 1): di chuyen thang may
// toi 1 tang va xoay ve 1 goc, theo vi tri da luu trong park_config_t.
enum park_cmd_type_t : uint8_t {
    PARK_CMD_STORE    = 0, // mang pallet cua o dich xuong, cho xe vao, dua xe len
    PARK_CMD_RETRIEVE = 1, // mang xe xuong, cho xe ra, tra pallet ve dung o
    PARK_CMD_PREFETCH = 2, // legacy, rejected by workflow 2
    PARK_CMD_INVALID  = 255, // loai lenh khong biet -> bao loi, khong chay
};

struct ParkMoveCmd {
    uint8_t workflowVersion;
    char    commandId[PARK_CMD_ID_LEN];
    uint8_t commandType;      // park_cmd_type_t
    uint8_t targetFloor;      // o dich: chi so tang 0..PARK_FLOOR_COUNT-1
    uint8_t targetDirection;  // o dich: chi so goc 0..PARK_ANGLE_COUNT-1
};

// Ket qua thuc thi 1 lenh, gui tu motor_task (core 1) ve net_task (core 0)
// de bao cao ve backend (POST /api/park/command/:id/complete).
struct MotorStatusMsg {
    char    commandId[PARK_CMD_ID_LEN];
    uint8_t targetFloor;
    bool    ok;
    uint8_t kind; // 0 = final result, 1 = pallet down, waiting for vehicle
    char errorCode[64];
};
struct VehicleExchangeStatus {
    bool opened;
    bool cleared;
    bool rejected;
};
inline QueueHandle_t &netToMotorExchangeQueue() {
    static QueueHandle_t q = nullptr;
    return q;
}

// Dung ham tra ve tham chieu toi bien static thay vi bien global "inline"
// de tranh phu thuoc vao C++17 "inline variables" - van dam bao chi co 1
// instance duy nhat du header nay duoc include o nhieu noi trong cung 1
// file bien dich (main.cpp la file .cpp duy nhat cua project).
inline QueueHandle_t &netToMotorQueue() {
    static QueueHandle_t q = nullptr;
    return q;
}

inline QueueHandle_t &motorToNetQueue() {
    static QueueHandle_t q = nullptr;
    return q;
}
