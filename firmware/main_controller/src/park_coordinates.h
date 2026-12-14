#pragma once
#include <stdint.h>

// ============================================================================
// TOA DO CO DINH cua 12 o - tinh tu thong so co khi, KHONG luu/chinh theo tung o.
// Sua so o day (roi nap lai firmware) neu do thuc te lech.
//
//   Dong co 200 buoc/vong, DRV8825 1/16 -> 3200 xung/vong.
//   Vit me 8 mm/vong -> 400 xung/mm.
//   Tang 0 / 1 / 2: THAP o 0 / 80 / 160 mm (moi tang cach 8 cm). CAO = THAP + 15 mm.
//   Huong 0 / 1 / 2 / 3 = 0 / +90 / +180 / -90 do = 0 / 800 / 1600 / -800 xung.
//   Pallet: xi lanh GPIO18, day ra / thu vao giu 5 s.
//
// Goc toa do (0, 0) = o 0.0 o vi tri THAP, huong 0. Dat goc trong setting mode.
// ============================================================================
#define PARK_STEPS_PER_REV 3200
#define PARK_LEAD_MM       8
#define PARK_STEPS_PER_MM  (PARK_STEPS_PER_REV / PARK_LEAD_MM) // 400

#define PARK_FLOOR_MM_0    0
#define PARK_FLOOR_MM_1    80
#define PARK_FLOOR_MM_2    160
#define PARK_HIGH_MM       15

static const int32_t PARK_LOW_STEPS[3] = {
    PARK_FLOOR_MM_0 * PARK_STEPS_PER_MM, // 0
    PARK_FLOOR_MM_1 * PARK_STEPS_PER_MM, // 32000
    PARK_FLOOR_MM_2 * PARK_STEPS_PER_MM, // 64000
};
#define PARK_HIGH_OFFSET_STEPS (PARK_HIGH_MM * PARK_STEPS_PER_MM) // 6000

static const int32_t PARK_ANGLE_STEPS[4] = {0, 800, 1600, -800};

// Gioi han ban xoay -90..+180 do: tu huong 2 sang huong 3 quay nguoc -270 do
// (qua huong 1, 0), khong quay tiep qua +270 do. Jog co '!' (bo qua chong ket)
// moi duoc ra ngoai khoang nay.
#define PARK_ROTATE_MIN_STEPS (-800)
#define PARK_ROTATE_MAX_STEPS 1600

// Goc di chuyen (chi len/xuong giua cac tang khi o goc nay) = huong 0.
#define PARK_TRAVEL_ANGLE_STEPS 0

// Toc do lift: nua chu ky xung STEP (us) va so buoc tang/giam toc. Tang
// LIFT_STEP_PULSE_US neu con mat buoc khi nang; giam neu muon nhanh hon.
#define LIFT_STEP_PULSE_US 500
#define LIFT_RAMP_STEPS    1600

// Thoi gian day ra / thu vao (giay). Web setting va menu Serial tu lay so nay.
#define PARK_EXTEND_S   5
#define PARK_RETRACT_S  5
#define PARK_EXTEND_MS  (PARK_EXTEND_S * 1000)
#define PARK_RETRACT_MS (PARK_RETRACT_S * 1000)
#define PARK_STR_(x) #x
#define PARK_STR(x)  PARK_STR_(x)
