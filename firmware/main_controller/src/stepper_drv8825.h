#pragma once
#include <Arduino.h>
#include <stdint.h>
#include <stdlib.h>
#include "estop.h"

// Tang/giam toc tuyen tinh: bat dau cham (STEPPER_START_PULSE_US) roi nhanh dan
// toi step_pulse_us, gan cuoi cham lai - tranh mat buoc khi tai co quan tinh.
#define STEPPER_START_PULSE_US 2000
#define STEPPER_RAMP_STEPS     400 // mac dinh; lift dat rieng dai hon (motor_task.h)

// Driver toi gian cho DRV8825 + NEMA17: sinh xung STEP/DIR bang phuong phap
// blocking (delayMicroseconds). Chap nhan duoc vi driver nay chay tren task
// FreeRTOS rieng (xem motor_task.h / main.cpp cua rotate_controller), khong
// chan cac task khac.
typedef struct {
    uint8_t  step_pin;
    uint8_t  dir_pin;
    uint8_t  enable_pin;
    bool     dir_invert;     // true = dao chieu DIR (khi chieu duong thuc te bi nguoc)
    float    deg_per_step;   // vd 1.8 cho NEMA17 full-step, dieu chinh theo jumper microstep
    uint16_t step_pulse_us;  // do rong nua chu ky xung STEP - quyet dinh toc do quay, khong phai
                             // gioi han toi thieu cua DRV8825 (~1.9us). NEMA17 dung khong tai
                             // (khong ramp) can toc do khoi dong thap, ~1000us (500 buoc/s) la
                             // muc an toan; giam dan de tang toc neu motor chay muot.
    uint16_t ramp_steps;     // so buoc tang toc (va giam toc) o moi dau hanh trinh
} stepper_drv8825_t;

inline void stepperInit(stepper_drv8825_t *s, uint8_t stepPin, uint8_t dirPin, uint8_t enablePin, float degPerStep) {
    s->step_pin = stepPin;
    s->dir_pin = dirPin;
    s->enable_pin = enablePin;
    s->dir_invert = false;
    s->deg_per_step = degPerStep;
    s->step_pulse_us = 1000; // ~500 buoc/s o 1/16 buoc; 300us lam ban xoay mat buoc khi chay lau
    s->ramp_steps = STEPPER_RAMP_STEPS;
    pinMode(s->step_pin, OUTPUT);
    pinMode(s->dir_pin, OUTPUT);
    pinMode(s->enable_pin, OUTPUT);
    digitalWrite(s->enable_pin, HIGH); // DRV8825 EN la active-LOW -> HIGH = disable luc khoi dong
}

// DRV8825 EN la active-LOW: enabled=true -> keo EN xuong LOW de giu dong,
// enabled=false -> keo EN len HIGH de tat dong giu (het nong/het re khi dung yen).
inline void stepperEnable(stepper_drv8825_t *s, bool enabled) {
    digitalWrite(s->enable_pin, enabled ? LOW : HIGH);
}

// Tang/giam toc tuyen tinh: bat dau cham (STEPPER_START_PULSE_US) roi nhanh dan
// toi step_pulse_us, gan cuoi cham lai - tranh mat buoc khi tai co quan tinh.

// Tra ve so buoc DA DI (co dau). Dung giua chung neu co DUNG KHAN CAP bat.
inline int32_t stepperMoveSteps(stepper_drv8825_t *s, int32_t steps) {
    digitalWrite(s->dir_pin, (steps >= 0) != s->dir_invert ? HIGH : LOW);
    uint32_t count = (uint32_t)abs(steps);
    uint32_t ramp = count / 2 < s->ramp_steps ? count / 2 : s->ramp_steps;
    uint32_t i = 0;
    for (; i < count; i++) {
        if (parkStopFlag()) break;
        uint32_t fromEdge = i < count - 1 - i ? i : count - 1 - i;
        uint32_t pulse = s->step_pulse_us;
        if (ramp > 0 && fromEdge < ramp) {
            pulse = STEPPER_START_PULSE_US - (STEPPER_START_PULSE_US - s->step_pulse_us) * fromEdge / ramp;
        }
        digitalWrite(s->step_pin, HIGH);
        delayMicroseconds(pulse);
        digitalWrite(s->step_pin, LOW);
        delayMicroseconds(pulse);
    }
    return steps >= 0 ? (int32_t)i : -(int32_t)i;
}

// Di chuyen tuong doi tu current_angle_deg den target_angle_deg dua tren
// deg_per_step da hieu chinh trong struct.
inline void stepperMoveToAngle(stepper_drv8825_t *s, float currentAngleDeg, float targetAngleDeg) {
    float delta = targetAngleDeg - currentAngleDeg;
    int32_t steps = (int32_t)(delta / s->deg_per_step);
    stepperMoveSteps(s, steps);
}
