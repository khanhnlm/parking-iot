#pragma once

// ============================================================================
// Co DUNG KHAN CAP dung chung: nut dung tren web / lenh "stop" dat co nay;
// vong phat xung stepper va vong cho pallet ESP-NOW kiem tra va thoat ngay.
// Moi lenh chuyen dong moi (trong setting mode) xoa co truoc khi chay.
// ============================================================================
inline volatile bool &parkStopFlag() {
    static volatile bool flag = false;
    return flag;
}
