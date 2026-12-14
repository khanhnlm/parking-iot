#pragma once
#include <Arduino.h>
#include "pinmap.h"
#include "queues.h"
#include "stepper_drv8825.h"
#include "config_store.h"
#include "actuator.h"
#include "estop.h"

inline park_config_t &parkConfig() {
    static park_config_t cfg;
    return cfg;
}

inline stepper_drv8825_t &liftStepper() {
    static stepper_drv8825_t s;
    return s;
}

inline stepper_drv8825_t &rotateStepper() {
    static stepper_drv8825_t s;
    return s;
}

inline park_slot_t &parkSlot(int floor, int angle) {
    return parkConfig().slots[parkSlotIndex(floor, angle)];
}

inline const char *motorCalText(uint8_t cal, uint8_t bit) { return (cal & bit) ? "" : "?"; }

inline void motorTaskPrintStatus() {
    const park_config_t &cfg = parkConfig();
    Serial.printf("[motor] Hien tai: lift=%ld buoc, rotate=%ld buoc, pallet %s%s\n",
                  (long)cfg.lift_current_steps, (long)cfg.rotate_current_steps,
                  cfg.pallet_extended ? "DANG DAY RA" : "da thu vao", "");
    Serial.printf("  goc di chuyen: %ld buoc | toa do co dinh (park_coordinates.h), 400 xung/mm\n",
                  (long)cfg.travel_angle_steps);
    Serial.println("  o   | thap      | cao       | goc       | ra ms | vao ms");
    for (int f = 0; f < PARK_FLOOR_COUNT; f++) {
        for (int a = 0; a < PARK_ANGLE_COUNT; a++) {
            const park_slot_t &s = cfg.slots[parkSlotIndex(f, a)];
            Serial.printf("  %d.%d | %8ld%s | %8ld%s | %8ld%s | %5u | %5u\n", f, a,
                          (long)s.low_steps, motorCalText(s.calibrated, PARK_SLOT_CAL_LOW),
                          (long)s.high_steps, motorCalText(s.calibrated, PARK_SLOT_CAL_HIGH),
                          (long)s.angle_steps, motorCalText(s.calibrated, PARK_SLOT_CAL_ANGLE),
                          s.extend_ms, s.retract_ms);
        }
    }
}

// Khoi tao 2 driver va nap vi tri tu flash (lan dau: tang tret, goc 0).
inline void motorInit() {
    // M2 = HIGH (3.3V), M0/M1 de trong (pull-down noi) -> che do 1/16 buoc.
    const float degPerStep = 360.0f / PARK_STEPS_PER_REV;
    stepperInit(&liftStepper(), LIFT_STEP_PIN, LIFT_DIR_PIN, LIFT_ENABLE_PIN, degPerStep);
    liftStepper().dir_invert = true;  // dao chieu DIR: buoc duong = di LEN
    // Lift chay cham hon de du luc nang (200us bi mat buoc khi nang tai):
    // 500us -> 1000 buoc/s = 2,5 mm/s, khoang 32 giay moi tang (80 mm).
    // Tang toc tu tu qua 1600 buoc (4 mm) o moi dau hanh trinh.
    liftStepper().step_pulse_us = LIFT_STEP_PULSE_US;
    liftStepper().ramp_steps = LIFT_RAMP_STEPS;
    stepperInit(&rotateStepper(), ROTATE_STEP_PIN, ROTATE_DIR_PIN, ROTATE_ENABLE_PIN, degPerStep);

    if (parkConfigLoad(&parkConfig())) {
        Serial.println("[motor] Da doc cau hinh tu flash");
    } else {
        parkConfigSetDefaults(&parkConfig(), MAIN_DEVICE_ID);
        parkConfigSave(&parkConfig());
        Serial.println("[motor] Chua co du lieu - coi cho dang dung la goc: o 0.0 THAP, huong 0");
    }
    actuatorInit(parkConfig().pallet_extended); // xuat muc GPIO18 theo trang thai da luu
    motorTaskPrintStatus();
}

enum motor_axis_t { AXIS_LIFT, AXIS_ROTATE };

inline int32_t motorCurrentSteps(motor_axis_t axis) {
    return axis == AXIS_LIFT ? parkConfig().lift_current_steps : parkConfig().rotate_current_steps;
}

// Di chuyen tho (khong kiem tra quy tac): bat driver -> quay toi vi tri tuyet
// doi -> giu dong 1s cho on dinh -> tat de motor khong nong; luu vi tri THAT
// da di duoc. Tra ve false neu bi DUNG KHAN CAP giua chung.
inline bool motorMoveTo(motor_axis_t axis, int32_t target) {
    park_config_t &cfg = parkConfig();
    stepper_drv8825_t &s = axis == AXIS_LIFT ? liftStepper() : rotateStepper();
    int32_t current = motorCurrentSteps(axis);
    bool completed = true;
    if (target != current) {
        stepperEnable(&s, true);
        int32_t done = stepperMoveSteps(&s, target - current);
        completed = (done == target - current);
        if (completed) vTaskDelay(pdMS_TO_TICKS(1000));
        stepperEnable(&s, false);
        if (axis == AXIS_LIFT) cfg.lift_current_steps = current + done;
        else                   cfg.rotate_current_steps = current + done;
    }
    if (!parkConfigSave(&cfg)) Serial.println("[motor] CANH BAO: khong luu duoc vi tri vao flash - chay tiep");
    if (!completed) Serial.println("[motor] DUNG KHAN CAP - da dung giua chung");
    return completed;
}

// ---- Quy tac chong ket -----------------------------------------------------
// - XOAY: chi khi pallet da thu vao.
// - LEN/XUONG: chi khi pallet da thu vao VA ban xoay o goc di chuyen.
//   Ngoai le: nang/ha trong khoang THAP..CAO cua o dang dung (ban xoay dang o
//   dung goc cua o) thi duoc ca khi pallet dang day ra (buoc nhac/dat pallet).
inline bool motorPalletRetracted() { return !parkConfig().pallet_extended; }
inline bool motorAtTravelAngle() {
    return parkConfig().travel_calibrated && parkConfig().rotate_current_steps == parkConfig().travel_angle_steps;
}

inline bool motorWithinSlot(const park_slot_t &s, int32_t liftSteps) {
    if ((s.calibrated & PARK_SLOT_CAL_ALL) != PARK_SLOT_CAL_ALL) return false;
    if (parkConfig().rotate_current_steps != s.angle_steps) return false;
    int32_t lo = min(s.low_steps, s.high_steps), hi = max(s.low_steps, s.high_steps);
    return liftSteps >= lo && liftSteps <= hi;
}

// 'within' (co the null): o dang thao tac (vd ban nhap tren web), xet them ngoai le cho o nay.
inline bool motorCanLiftTo(int32_t target, const park_slot_t *within = nullptr) {
    int32_t cur = parkConfig().lift_current_steps;
    if (within && motorWithinSlot(*within, cur) && motorWithinSlot(*within, target)) return true;
    for (int i = 0; i < PARK_SLOT_COUNT; i++) {
        const park_slot_t &s = parkConfig().slots[i];
        if (motorWithinSlot(s, cur) && motorWithinSlot(s, target)) return true;
    }
    return motorPalletRetracted() && motorAtTravelAngle();
}

inline bool motorCanRotate() { return motorPalletRetracted(); }

inline bool motorLiftTo(int32_t target, const park_slot_t *within = nullptr) {
    if (target == parkConfig().lift_current_steps) return true;
    if (!motorCanLiftTo(target, within))
        Serial.println("[motor] CANH BAO: len/xuong khi pallet chua thu / chua o goc di chuyen - KHONG CHAN, chay tiep");
    return motorMoveTo(AXIS_LIFT, target);
}

inline bool motorRotateTo(int32_t target) {
    if (target == parkConfig().rotate_current_steps) return true;
    if (!motorCanRotate())
        Serial.println("[motor] CANH BAO: xoay khi pallet chua thu - KHONG CHAN, chay tiep");
    if (!parkRotateInRange(target))
        Serial.println("[motor] CANH BAO: goc xoay ngoai khoang -90..180 do - KHONG CHAN, chay tiep");
    return motorMoveTo(AXIS_ROTATE, target);
}

// Di toi o 's' (do cao THAP hoac CAO). Neu khong phai nang/ha trong o thi:
// xoay ve goc di chuyen -> len/xuong -> xoay toi goc cua o.
inline bool motorGoToSlot(const park_slot_t &s, bool high) {
    park_config_t &cfg = parkConfig();
    if (!parkOriginsReady(&cfg))
        Serial.println("[motor] CANH BAO: chua can du 2 moc - KHONG CHAN, chay tiep");
    int32_t tF = high ? s.high_steps : s.low_steps;
    if (tF != cfg.lift_current_steps) {
        bool inSlot = motorWithinSlot(s, cfg.lift_current_steps) && motorWithinSlot(s, tF);
        if (!inSlot) {
            if (!cfg.travel_calibrated)
                Serial.println("[motor] CANH BAO: chua luu goc di chuyen - van xoay ve goc 0");
            motorRotateTo(cfg.travel_angle_steps);
        }
        motorLiftTo(tF, &s);
    }
    return motorRotateTo(s.angle_steps);
}

inline bool motorGoTo(int floor, int angle, bool high = false) {
    return motorGoToSlot(parkSlot(floor, angle), high);
}

// ---- Pallet = xi lanh dien 5V (GPIO, khong ESP-NOW) -------------------------
inline const char *&motorFailureReason();

inline bool motorPalletExtend(uint16_t ms) {
    parkConfig().pallet_extended = 1;
    parkConfigSave(&parkConfig());
    Serial.printf("[motor] Xi lanh DAY ra, giu %u ms\n", ms);
    actuatorSet(true);
    actuatorWait(ms);
    return true;
}

inline bool motorPalletRetract(uint16_t ms) {
    Serial.printf("[motor] Xi lanh THU vao, cho %u ms\n", ms);
    actuatorSet(false);
    actuatorWait(ms);
    parkConfig().pallet_extended = 0;
    parkConfigSave(&parkConfig());
    return true;
}

// NHAT pallet o 's': toi THAP -> day ra -> nang len CAO -> thu vao.
inline bool motorPickSlot(const park_slot_t &s) {
    return motorGoToSlot(s, false) && motorPalletExtend(s.extend_ms) &&
           motorGoToSlot(s, true) && motorPalletRetract(s.retract_ms);
}

// THA pallet o 's': toi CAO -> day ra -> ha xuong THAP -> thu vao.
inline bool motorDropSlot(const park_slot_t &s) {
    return motorGoToSlot(s, true) && motorPalletExtend(s.extend_ms) &&
           motorGoToSlot(s, false) && motorPalletRetract(s.retract_ms);
}

inline bool motorPick(int floor, int angle) {
    Serial.printf("[motor] NHAT pallet o o %d.%d\n", floor, angle);
    return motorPickSlot(parkSlot(floor, angle));
}

inline bool motorDrop(int floor, int angle) {
    Serial.printf("[motor] THA pallet o o %d.%d\n", floor, angle);
    return motorDropSlot(parkSlot(floor, angle));
}

// Every slot owns its pallet. Both commands start AND end at that slot;
// the only difference is whether the pallet travels down empty or with a car.
#define PARK_VEHICLE_WAIT_MS 10000
#define PARK_EXCHANGE_TIMEOUT_MS 180000
#define PARK_ENTRANCE_FLOOR 0
#define PARK_ENTRANCE_ANGLE 0

inline const char *&motorFailureReason() {
    static const char *reason = "MOTION_OR_PALLET_FAILED";
    return reason;
}
inline bool motorCommandCalibrated(const ParkMoveCmd &cmd) {
    return cmd.workflowVersion == 2 &&
        (cmd.commandType == PARK_CMD_STORE || cmd.commandType == PARK_CMD_RETRIEVE) &&
        cmd.targetFloor > 0 && cmd.targetFloor < PARK_FLOOR_COUNT &&
        cmd.targetDirection < PARK_ANGLE_COUNT; // khong chan vi moc/can chinh
}

inline bool motorWaitForVehicle(const ParkMoveCmd &cmd) {
    VehicleExchangeStatus gate{};
    while (xQueueReceive(netToMotorExchangeQueue(), &gate, 0) == pdTRUE) {}
    MotorStatusMsg message{};
    strlcpy(message.commandId, cmd.commandId, sizeof(message.commandId));
    message.kind = 1;
    if (xQueueSend(motorToNetQueue(), &message, pdMS_TO_TICKS(1000)) != pdTRUE) {
        Serial.println("[motor] CANH BAO: khong bao duoc server de cho xe - cho 10 giay roi chay tiep");
        vTaskDelay(pdMS_TO_TICKS(PARK_VEHICLE_WAIT_MS));
        return true;
    }
    Serial.printf("[motor] %s: pallet da o 0.0, da thu co cau. Cho cong mo va xe di qua.\n", cmd.commandId);
    uint32_t started = millis(), openedAt = 0;
    bool opened = false, cleared = false;
    while (uint32_t(millis() - started) < PARK_EXCHANGE_TIMEOUT_MS) {
        if (parkStopFlag()) { motorFailureReason() = "EMERGENCY_STOP"; return false; }
        if (xQueueReceive(netToMotorExchangeQueue(), &gate, pdMS_TO_TICKS(100)) == pdTRUE) {
            if (gate.rejected) {
                Serial.println("[motor] CANH BAO: server tu choi doi xe - KHONG CHAN, chay tiep");
                return true;
            }
            if (gate.opened && !opened) {
                opened = true; openedAt = millis();
                Serial.printf("[motor] Cong da mo: cho toi thieu %u giay de xe %s pallet.\n",
                    PARK_VEHICLE_WAIT_MS / 1000, cmd.commandType == PARK_CMD_STORE ? "vao" : "roi");
            }
            cleared = gate.cleared;
        }
        if (opened && cleared && uint32_t(millis() - openedAt) >= PARK_VEHICLE_WAIT_MS) return true;
    }
    Serial.println("[motor] CANH BAO: het thoi gian cho xe/cong - KHONG CHAN, chay tiep");
    return true;
}

inline bool motorRunCommand(const ParkMoveCmd &cmd) {
    if (cmd.workflowVersion != 2 ||
        (cmd.commandType != PARK_CMD_STORE && cmd.commandType != PARK_CMD_RETRIEVE) ||
        cmd.targetFloor == 0 || cmd.targetFloor >= PARK_FLOOR_COUNT || cmd.targetDirection >= PARK_ANGLE_COUNT) {
        motorFailureReason() = "INVALID_WORKFLOW";
        return false;
    }
    const int f = cmd.targetFloor, a = cmd.targetDirection;
    Serial.printf("[motor] %s %s: 1/4 NHAT o %d.%d -> THA o 0.0\n", cmd.commandId,
        cmd.commandType == PARK_CMD_STORE ? "CHECKIN" : "CHECKOUT", f, a);
    // KHONG CHAN: buoc nao loi chi in canh bao, van chay het 4 buoc.
    motorPick(f, a); motorDrop(0, 0);
    if (parkStopFlag()) { motorFailureReason() = "EMERGENCY_STOP"; return false; }
    Serial.println("[motor] 2/4 Cho xe/cong, toi thieu 10 giay.");
    if (!motorWaitForVehicle(cmd)) return false; // chi con DUNG KHAN CAP moi dung
    Serial.printf("[motor] 3/4 NHAT o 0.0 -> THA tra dung o %d.%d\n", f, a);
    motorPick(0, 0); motorDrop(f, a);
    if (parkStopFlag()) { motorFailureReason() = "EMERGENCY_STOP"; return false; }
    Serial.printf("[motor] 4/4 Hoan tat, da thu co cau. Dung yen o %d.%d THAP.\n", f, a);
    return true;
}

// Mode thuong: chi di chuyen theo lenh tu netToMotorQueue.
inline void motorTaskFn(void *pvParameters) {
    (void)pvParameters;
    motorInit();

    for (;;) {
        ParkMoveCmd cmd;
        if (xQueueReceive(netToMotorQueue(), &cmd, portMAX_DELAY) != pdTRUE) continue;

        park_config_t &cfg = parkConfig();
        MotorStatusMsg status{};
        memcpy(status.commandId, cmd.commandId, sizeof(status.commandId));
        status.targetFloor = cmd.targetFloor;
        status.ok = false;

        motorFailureReason() = "MOTION_FAILED";
        // Da bo khoa loi: lenh moi luon duoc chay. Coi nhu pallet da thu vao va xoa
        // co loi cu (neu pallet con tho ra that thi phai tu thu tay truoc khi bam lenh).
        if (cfg.fault || cfg.pallet_extended) {
            Serial.printf("[motor] Bo qua trang thai cu (%s%s) - chay lenh moi\n",
                cfg.fault ? "loi lenh truoc " : "", cfg.pallet_extended ? "co pallet dang ra" : "");
            cfg.fault = 0;
            cfg.pallet_extended = 0;
            parkConfigSave(&cfg);
        }
        if (!motorCommandCalibrated(cmd)) {
            motorFailureReason() = "INVALID_COMMAND_OR_ORIGIN";
            Serial.println("[motor] LOI: chua can du 2 moc hoac o trong lenh khong hop le");
        } else {
            // Da bo khoa loi: khong ghi co loi, lenh sau van chay binh thuong.
            status.ok = motorRunCommand(cmd);
            Serial.printf("[motor] Lenh %s: %s (%s)\n", cmd.commandId,
                status.ok ? "HOAN TAT" : "DUNG LOI", status.ok ? "OK" : motorFailureReason());
            motorTaskPrintStatus();
        }
        if (!status.ok) strlcpy(status.errorCode, motorFailureReason(), sizeof(status.errorCode));
        xQueueSend(motorToNetQueue(), &status, portMAX_DELAY);
    }
}
