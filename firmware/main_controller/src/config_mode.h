#pragma once
#include <Arduino.h>
#include <math.h>
#include <stdarg.h>
#include "motor_task.h"
#include "net_config.h"
#include "wifi_portal.h"
#include "actuator.h"
#include "estop.h"
#include "slot_page.h"
#include "ota_web.h"

// ============================================================================
// SETTING MODE: chi vao duoc luc khoi dong - bam RESET, nha, roi giu BOOT
// (GPIO0) trong 2 giay dau. Vao la tu phat WiFi PARK-SETUP-xxxx, thao tac tai
// http://192.168.4.1. Vi tri 12 o la TOA DO CO DINH (park_coordinates.h), khong
// chinh/luu theo o; chi DAT GOC (o 0.0 THAP, huong 0) khi can. "THOAT" khoi
// dong lai ve chay thuong.
//
// Luong: motor + xi lanh chay trong 1 task rieng (core 1) theo hang doi lenh; web +
// Serial chay task khac (core 0) nen nut DUNG KHAN CAP luon bam duoc.
// ============================================================================
#define CONFIG_MODE_BOOT_PIN    0
#define CONFIG_MODE_WINDOW_MS   2000
#define CONFIG_MODE_HOLD_MS     1000

inline bool configModeRequested() {
    pinMode(CONFIG_MODE_BOOT_PIN, INPUT_PULLUP);
    Serial.println("[config] Giu nut BOOT trong 2 giay de vao SETTING MODE...");

    uint32_t start = millis();
    uint32_t heldSince = 0;
    while (millis() - start < CONFIG_MODE_WINDOW_MS) {
        if (digitalRead(CONFIG_MODE_BOOT_PIN) == LOW) {
            if (heldSince == 0) heldSince = millis();
            if (millis() - heldSince >= CONFIG_MODE_HOLD_MS) return true;
        } else {
            heldSince = 0;
        }
        delay(10);
    }
    return false;
}

// ---- Hang doi lenh chuyen dong (worker task) -------------------------------
enum cfg_job_op_t : uint8_t { JOB_GOTO, JOB_JOG, JOB_PEXT, JOB_PRET, JOB_PICK, JOB_DROP };

struct CfgJob {
    uint8_t     op;
    park_slot_t slot;     // o dang chinh (ban nhap) - cho GOTO/PICK/DROP/PEXT/PRET va ngoai le jog
    bool        hasSlot;
    bool        high;     // GOTO: toi CAO thay vi THAP
    char        axis;     // JOG: 'l' = lift, 'r' = ban xoay
    float       deg;      // JOG: so do (+ = len / xoay phai)
    int32_t     steps;    // JOG lift theo so buoc (web v5); 0 = dung 'deg'
    bool        force;    // JOG: bo qua chong ket
    char        label[8]; // vd "1.1"
};

inline QueueHandle_t &cfgJobQueue() {
    static QueueHandle_t q = nullptr;
    return q;
}
inline volatile bool &cfgBusy() {
    static volatile bool b = false;
    return b;
}
// Khoa DUNG: sau DUNG KHAN CAP khong nhan lenh chuyen dong moi cho toi khi
// bam "Bo khoa dung" (web) / go 'resume' (Serial).
inline volatile bool &cfgStopped() {
    static volatile bool b = false;
    return b;
}
// Jog lift dang chay: bam them tren web duoc cong don vao day, worker chay tiep.
inline volatile bool &cfgJogging() {
    static volatile bool b = false;
    return b;
}
inline portMUX_TYPE &cfgJogMux() {
    static portMUX_TYPE m = portMUX_INITIALIZER_UNLOCKED;
    return m;
}
inline int32_t &cfgJogExtra() {
    static int32_t v = 0;
    return v;
}
inline int32_t cfgJogTakeExtra() {
    portENTER_CRITICAL(&cfgJogMux());
    int32_t v = cfgJogExtra();
    cfgJogExtra() = 0;
    portEXIT_CRITICAL(&cfgJogMux());
    return v;
}
inline char *cfgMsg() {
    static char msg[128] = "San sang";
    return msg;
}
inline void cfgSetMsg(const char *fmt, ...) {
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    strncpy(cfgMsg(), buf, 127);
    Serial.printf("[config] %s\n", buf);
}

inline bool cfgPost(const CfgJob &job) {
    if (cfgStopped()) {
        Serial.println("[config] Dang KHOA DUNG - bo khoa (web) hoac go 'resume' truoc");
        return false;
    }
    if (cfgBusy()) {
        Serial.println("[config] Dang chay lenh khac - cho xong hoac bam DUNG");
        return false;
    }
    cfgBusy() = true; // dat truoc de 2 lenh lien tiep khong cung lot vao hang doi
    if (xQueueSend(cfgJobQueue(), &job, 0) != pdTRUE) {
        cfgBusy() = false;
        return false;
    }
    return true;
}

inline bool cfgRunJog(const CfgJob &job) {
    bool isLift = job.axis == 'l';
    stepper_drv8825_t &s = isLift ? liftStepper() : rotateStepper();
    motor_axis_t axis = isLift ? AXIS_LIFT : AXIS_ROTATE;
    int32_t target = motorCurrentSteps(axis) +
                     (job.steps ? job.steps : (int32_t)lroundf(job.deg / s.deg_per_step));
    if (!job.force) {
        if (isLift && !motorCanLiftTo(target, job.hasSlot ? &job.slot : nullptr)) {
            cfgSetMsg("Chặn: chỉ lên/xuống khi pallet đã thu và ở góc di chuyển (trừ trong khoảng THẤP..CAO của ô). Gỡ kẹt: lệnh Serial có dấu '!'");
            return false;
        }
        if (!isLift && !motorCanRotate()) {
            cfgSetMsg("Chặn: chỉ được xoay khi pallet đã thu");
            return false;
        }
        if (!isLift && !parkRotateInRange(target)) {
            cfgSetMsg("Chặn: bàn xoay chỉ trong -90..180 độ. Gỡ kẹt: lệnh Serial có dấu '!'");
            return false;
        }
    }
    return motorMoveTo(axis, target);
}

inline void cfgWorkerFn(void *) {
    CfgJob job;
    for (;;) {
        if (xQueueReceive(cfgJobQueue(), &job, portMAX_DELAY) != pdTRUE) continue;
        cfgBusy() = true;
        parkStopFlag() = false;
        bool ok = false;
        switch (job.op) {
            case JOB_GOTO:
                cfgSetMsg("Đang tới ô %s (%s)...", job.label, job.high ? "CAO" : "THẤP");
                ok = motorGoToSlot(job.slot, job.high);
                break;
            case JOB_JOG:
                if (job.steps) {
                    cfgJogTakeExtra();
                    cfgJogging() = true;
                    CfgJob j = job;
                    for (;;) {
                        cfgSetMsg("Đang chỉnh lift %+.1f mm...", j.steps / (float)PARK_STEPS_PER_MM);
                        ok = cfgRunJog(j);
                        if (!ok || parkStopFlag()) break;
                        int32_t more = cfgJogTakeExtra();
                        if (more == 0) {
                            // Khoa lai truoc khi ket thuc de lan bam sau khong bi bo sot.
                            portENTER_CRITICAL(&cfgJogMux());
                            more = cfgJogExtra();
                            cfgJogExtra() = 0;
                            if (more == 0) cfgJogging() = false;
                            portEXIT_CRITICAL(&cfgJogMux());
                            if (more == 0) break;
                        }
                        j.steps = more;
                    }
                    cfgJogging() = false;
                    cfgJogTakeExtra();
                } else {
                    cfgSetMsg("Đang jog %s %.1f độ...", job.axis == 'l' ? "lift" : "bàn xoay", job.deg);
                    ok = cfgRunJog(job);
                }
                break;
            case JOB_PEXT:
                cfgSetMsg("Đang đẩy pallet ra %u giây...", (unsigned)(job.slot.extend_ms / 1000));
                ok = motorPalletExtend(job.slot.extend_ms);
                break;
            case JOB_PRET:
                cfgSetMsg("Đang thu pallet vào %u giây...", (unsigned)(job.slot.retract_ms / 1000));
                ok = motorPalletRetract(job.slot.retract_ms);
                break;
            case JOB_PICK:
                cfgSetMsg("Đang test NHẶT tại ô %s...", job.label);
                ok = motorPickSlot(job.slot);
                break;
            case JOB_DROP:
                cfgSetMsg("Đang test THẢ tại ô %s...", job.label);
                ok = motorDropSlot(job.slot);
                break;
        }
        if (parkStopFlag())  cfgSetMsg("🛑 ĐÃ DỪNG KHẨN CẤP - lift=%ld, xoay=%ld",
                                       (long)parkConfig().lift_current_steps, (long)parkConfig().rotate_current_steps);
        else if (ok)         cfgSetMsg("Xong - lift=%ld, xoay=%ld",
                                       (long)parkConfig().lift_current_steps, (long)parkConfig().rotate_current_steps);
        else if (job.op != JOB_JOG || !strstr(cfgMsg(), "Chặn")) cfgSetMsg("LỖI - xem log Serial (quy tắc chống kẹt / xi lanh)");
        cfgBusy() = false;
    }
}

// Dung khan cap: dung lift + ban xoay giua buoc va pallet, roi KHOA lenh moi.
inline void cfgEmergencyStop() {
    parkStopFlag() = true;
    cfgStopped() = true;
    // xi lanh khong dung giua chung duoc - tu dung o cong tac hanh trinh
    Serial.println("[config] 🛑 DUNG KHAN CAP");
}

// ---- Ban nhap o dang chinh qua Serial ---------------------------------------
struct CfgDraft {
    bool        selected = false;
    int         floor = 0, angle = 0;
    park_slot_t slot{};
};
inline CfgDraft &cfgDraft() {
    static CfgDraft d;
    return d;
}

inline void cfgPrintDraft() {
    const CfgDraft &d = cfgDraft();
    if (!d.selected) {
        Serial.println("[config] Chua chon o - go o <tang>.<goc> (vd: o 1.1)");
        return;
    }
    Serial.printf("[config] O %d.%d (co dinh): thap=%ld cao=%ld goc=%ld ra=%u s vao=%u s\n",
                  d.floor, d.angle, (long)d.slot.low_steps, (long)d.slot.high_steps, (long)d.slot.angle_steps,
                  (unsigned)(d.slot.extend_ms / 1000), (unsigned)(d.slot.retract_ms / 1000));
}

// Hen gio khoi dong lai ve chay thuong (nut/lenh THOAT).
inline volatile uint32_t &cfgRestartAt() {
    static volatile uint32_t t = 0;
    return t;
}

inline void cfgScheduleRestart() {
    Serial.println("[config] Thoat setting mode - khoi dong lai ve che do chay thuong");
    cfgRestartAt() = millis() + 1000;
}

// DAT GOC: coi cho thang dang dung la o 0.0 THAP, huong 0 (buoc 0 cho lift va
// ban xoay). Dua thang ve dung vi tri do (jog) va thu pallet truoc khi bam.
// Xoa LOI va danh dau pallet da thu (nhu XOA HET cu).
inline bool cfgSetOrigin() {
    if (cfgBusy()) return false;
    park_config_t &cfg = parkConfig();
    parkApplyFixedGeometry(&cfg);
    cfg.lift_current_steps = 0;
    cfg.rotate_current_steps = 0;
    cfg.reserved[0] = PARK_REF_LIFT | PARK_REF_ROTATE;
    cfg.pallet_extended = 0;
    cfg.fault = 0;
    cfgDraft().selected = false;
    if (!parkConfigSave(&cfg)) return false;
    cfgSetMsg("Đã ĐẶT GỐC - chỗ đang đứng là ô 0.0 THẤP, hướng 0");
    return true;
}

// Moc rieng tung truc (web v5): lift = do cao hien tai la THAP o 0.0; rotate =
// da can TAY ban xoay ve huong 0. Du 2 moc thi xoa LOI.
inline bool cfgSetAxisOrigin(bool lift, String &err) {
    park_config_t &cfg = parkConfig();
    if (cfgBusy() || cfgStopped()) { err = "Đang chạy hoặc đang khóa dừng"; return false; }
    if (cfg.pallet_extended) { err = "Pallet chưa thu - bấm Thu vào trước"; return false; }
    if (lift) { cfg.lift_current_steps = 0;   cfg.reserved[0] |= PARK_REF_LIFT; }
    else      { cfg.rotate_current_steps = 0; cfg.reserved[0] |= PARK_REF_ROTATE; }
    parkApplyFixedGeometry(&cfg);
    if (parkOriginsReady(&cfg)) cfg.fault = 0;
    if (!parkConfigSave(&cfg)) { err = "Lỗi ghi flash"; return false; }
    cfgSetMsg(lift ? "Đã lưu gốc nâng (ô 0.0 THẤP)%s" : "Đã nhận hướng 0%s",
              parkOriginsReady(&cfg) ? " - đủ 2 mốc, sẵn sàng" : " - còn thiếu 1 mốc");
    return true;
}

// ---- Web -------------------------------------------------------------------
inline bool cfgArgLong(const char *name, long &out) {
    WebServer &s = *portalServer();
    if (!s.hasArg(name)) return false;
    String v = s.arg(name);
    v.trim();
    if (v.length() == 0) return false;
    out = v.toInt();
    return true;
}

// Doc o tu request (f, a) - vi tri lay tu toa do co dinh.
inline bool cfgParseSlotArgs(int &floor, int &angle, park_slot_t &slot, String &err) {
    long f, a;
    if (!cfgArgLong("f", f) || !cfgArgLong("a", a) || !parkSlotValid(f, a)) { err = "Ô không hợp lệ"; return false; }
    floor = f;
    angle = a;
    slot = parkSlot(f, a);
    return true;
}

inline void cfgSend(int code, const String &text) {
    portalServer()->send(code, "text/plain; charset=utf-8", text);
}

// Trang thai cho web v5: 9 vi tri (o 0.0 + tang 1, 2).
inline void cfgHandleState() {
    const park_config_t &cfg = parkConfig();
    JsonDocument doc;
    doc["profile"] = 5;
    doc["busy"] = (bool)cfgBusy();
    doc["stopped"] = (bool)cfgStopped();
    doc["jogging"] = (bool)cfgJogging();
    bool idleFault = false; // da bo khoa loi
    doc["msg"] = idleFault ? String("ĐANG LỖI (lệnh trước dừng giữa chừng): kiểm tra, thu pallet rồi căn lại 2 mốc. ") + cfgMsg()
                           : String(cfgMsg());
    doc["lift"] = cfg.lift_current_steps;
    doc["rot"] = cfg.rotate_current_steps;
    doc["ext"] = cfg.pallet_extended;
    doc["fault"] = cfg.fault;
    doc["radio"] = true;
    doc["liftReady"] = parkLiftReferenced(&cfg);
    doc["rotateReady"] = parkRotateReferenced(&cfg);
    JsonArray slots = doc["slots"].to<JsonArray>();
    for (int f = 0; f < PARK_FLOOR_COUNT; f++) {
        for (int a = 0; a < PARK_ANGLE_COUNT; a++) {
            if (f == 0 && a != 0) continue; // tang 0 chi co cua vao 0.0
            const park_slot_t &sl = cfg.slots[parkSlotIndex(f, a)];
            JsonObject o = slots.add<JsonObject>();
            o["f"] = f;
            o["a"] = a;
            o["low"] = sl.low_steps;
            o["high"] = sl.high_steps;
            o["angle"] = sl.angle_steps;
        }
    }
    String out;
    serializeJson(doc, out);
    portalServer()->sendHeader("Cache-Control", "no-store");
    portalServer()->send(200, "application/json", out);
}

inline void cfgHandleJob() {
    WebServer &s = *portalServer();
    String op = s.arg("op");
    CfgJob job{};
    String err;
    int f = 0, a = 0;
    job.hasSlot = cfgParseSlotArgs(f, a, job.slot, err);
    snprintf(job.label, sizeof(job.label), "%d.%d", f, a);

    if (op == "jog" && s.hasArg("steps")) { // web v5: chi chinh lift theo so buoc
        long steps = s.arg("steps").toInt();
        if (steps == 0 || labs(steps) > 20 * PARK_STEPS_PER_MM) { cfgSend(400, "Khoảng chỉnh không hợp lệ"); return; }
        if (cfgStopped()) { cfgSend(409, "Đang khóa dừng - bấm Bỏ khóa dừng trước"); return; }
        bool added = false;
        portENTER_CRITICAL(&cfgJogMux());
        if (cfgBusy() && cfgJogging()) { cfgJogExtra() += (int32_t)steps; added = true; }
        portEXIT_CRITICAL(&cfgJogMux());
        if (added) { cfgSend(200, "Đã cộng thêm vào lần chỉnh đang chạy"); return; }
        job.op = JOB_JOG;
        job.axis = 'l';
        job.steps = steps;
    } else if (op == "pext" || op == "pret") { // web v5: khong can chon o
        job.op = op == "pext" ? JOB_PEXT : JOB_PRET;
        job.slot.extend_ms = PARK_EXTEND_MS;
        job.slot.retract_ms = PARK_RETRACT_MS;
    } else if (op == "jog") {
        float deg = s.arg("deg").toFloat();
        if (deg == 0 || fabsf(deg) > 1000) { cfgSend(400, "Số độ không hợp lệ"); return; }
        job.op = JOB_JOG;
        job.axis = s.arg("axis") == "l" ? 'l' : 'r';
        job.deg = deg;
        job.force = s.arg("force") == "1";
    } else {
        if (!job.hasSlot) { cfgSend(400, err); return; }
        if (op == "goto")      { job.op = JOB_GOTO; job.high = s.arg("tohigh") == "1"; } // "high" la gia tri CAO cua o
        else if (op == "pext") job.op = JOB_PEXT;
        else if (op == "pret") job.op = JOB_PRET;
        else if (op == "pick") job.op = JOB_PICK;
        else if (op == "drop") job.op = JOB_DROP;
        else { cfgSend(400, "Lệnh không hợp lệ"); return; }
    }
    if (cfgStopped()) { cfgSend(409, "Đang khóa dừng - bấm Bỏ khóa dừng trước"); return; }
    if (!cfgPost(job)) { cfgSend(409, "Đang chạy lệnh khác - chờ xong hoặc bấm DỪNG"); return; }
    cfgSend(200, "Đã nhận lệnh");
}

// Chi con THOAT (khoi dong lai ve chay thuong) - khong con luu tung o.
inline void cfgHandleSave() {
    if (cfgBusy()) { cfgSend(409, "Đang chạy - chờ xong rồi thoát"); return; }
    cfgScheduleRestart();
    cfgSend(200, "Đang khởi động lại về chế độ chạy thường...");
}

inline void cfgRegisterWeb() {
    WebServer *server = portalServer();
    if (!server) return;
    server->on("/", HTTP_GET, [server]() { server->send_P(200, "text/html; charset=utf-8", SLOT_PAGE); });
    otaRegister(server, []() -> bool { return cfgBusy(); }); // /update: nap firmware qua web
    server->on("/api/state", HTTP_GET, cfgHandleState);
    server->on("/api/job", HTTP_POST, cfgHandleJob);
    server->on("/api/stop", HTTP_POST, []() { cfgEmergencyStop(); cfgSend(200, "Đã dừng và khóa lệnh mới"); });
    server->on("/api/resume", HTTP_POST, []() {
        if (cfgBusy()) { cfgSend(409, "Cơ cấu chưa dừng hẳn - chờ rồi bỏ khóa"); return; }
        cfgStopped() = false;
        cfgSetMsg("Đã bỏ khóa dừng. Vị trí có thể đã lệch - kiểm tra trước khi chạy tiếp");
        cfgSend(200, cfgMsg());
    });
    server->on("/api/exit", HTTP_POST, cfgHandleSave);
    // Nut "Da thu pallet": dat GPIO18 ve muc THU.
    server->on("/api/pmark", HTTP_POST, []() {
        // Nut "Da thu pallet": dua vao hang doi nhu Thu vao (GPIO18 = THU, giu 5s, luu)
        // -> tra loi web ngay, khong chan web 5s (tranh loi "signal is aborted").
        CfgJob job{};
        job.op = JOB_PRET;
        job.slot.extend_ms = PARK_EXTEND_MS;
        job.slot.retract_ms = PARK_RETRACT_MS;
        if (cfgStopped()) { cfgSend(409, "Đang khóa dừng - bấm Bỏ khóa dừng trước"); return; }
        if (!cfgPost(job)) { cfgSend(409, "Đang chạy lệnh khác - chờ xong"); return; }
        cfgSend(200, "Đang thu pallet (GPIO18 = mức THU, 5 giây)...");
    });
    server->on("/api/origin", HTTP_POST, []() {
        WebServer &s = *portalServer();
        String axes = s.arg("axes");
        if (s.arg("confirm") != "1" || (axes != "lift" && axes != "rotate")) { cfgSend(400, "Yêu cầu không hợp lệ"); return; }
        long lift, rot;
        if (!cfgArgLong("lift", lift) || !cfgArgLong("rot", rot) ||
            lift != parkConfig().lift_current_steps || rot != parkConfig().rotate_current_steps) {
            cfgSend(409, "Vị trí đã đổi - hủy và chọn mốc lại");
            return;
        }
        String err;
        if (!cfgSetAxisOrigin(axes == "lift", err)) { cfgSend(409, err); return; }
        cfgSend(200, cfgMsg());
    });
    server->on("/api/save", HTTP_POST, cfgHandleSave);
    server->on("/api/reset", HTTP_POST, []() {
        if (!cfgSetOrigin()) { cfgSend(409, "Đang chạy hoặc lỗi ghi flash"); return; }
        cfgSend(200, "Đã đặt gốc");
    });
    server->on("/api/clr", HTTP_POST, []() {
        if (cfgBusy()) { cfgSend(409, "Đang chạy"); return; }
        parkConfig().fault = 0;
        parkConfigSave(&parkConfig());
        cfgSetMsg("Đã xóa trạng thái LỖI");
        cfgSend(200, "OK");
    });
    server->on("/api/pok", HTTP_POST, []() {
        CfgJob job{};
        job.op = JOB_PRET;
        job.slot.extend_ms = PARK_EXTEND_MS;
        job.slot.retract_ms = PARK_RETRACT_MS;
        if (!cfgPost(job)) { cfgSend(409, "Đang chạy hoặc đang khóa dừng"); return; }
        cfgSend(200, "OK");
    });
}

// ---- Serial ----------------------------------------------------------------
inline void configModePrintMenu() {
    Serial.println("=========== SETTING MODE (bam RESET de thoat) ===========");
    Serial.println("  WEB: ket noi WiFi PARK-SETUP-xxxx (mk parking123) -> http://192.168.4.1");
    Serial.println("  stop / resume   DUNG KHAN CAP (khoa lenh moi) / bo khoa dung");
    Serial.println("  o <tang>.<goc>  chon o va chay toi THAP + goc cua o (vd: o 1.1)");
    Serial.println("  oc              chay toi CAO cua o dang chon");
    Serial.println("  nhap            xem toa do co dinh cua o dang chon");
    Serial.println("  thoat           khoi dong lai ve chay thuong");
    Serial.println("  nhat / tha      test NHAT / THA tai o dang chon");
    Serial.printf("  pdr / pdv       test day ra %u giay / thu vao %u giay\n", PARK_EXTEND_MS / 1000, PARK_RETRACT_MS / 1000);
    Serial.println("  l<do> / x<do>   lift len / xuong            (vd: l50)");
    Serial.println("  t<do> / p<do>   ban xoay trai / phai       (vd: p90)");
    Serial.println("  !<lenh jog>     bo qua chong ket (vd: !x5) - CAN THAN");
    Serial.println("  Chong ket: len/xuong khi pallet da thu + o goc di chuyen (tru trong THAP..CAO cua o); xoay khi pallet da thu");
    Serial.println("  goc ok          DAT GOC: cho dang dung = o 0.0 THAP, huong 0 (buoc 0 lift + ban xoay)");
    Serial.println("  Toa do 12 o co dinh trong park_coordinates.h (400 xung/mm, tang 0/80/160 mm, CAO +15 mm)");
    Serial.println("  pok             thu pallet: GPIO18 = muc THU, giu 5s");
    Serial.println("  clr             xoa trang thai LOI");
    Serial.println("  set ssid <ten>  | set pass <mk> | set host <ip> | set port <n> | set dev <ma> | net");
    Serial.printf("  pe / pr         xi lanh GPIO%d day ra / thu vao, giu %us / %us\n", ACTUATOR_PIN, PARK_EXTEND_S, PARK_RETRACT_S);
    Serial.println("  s / bang        trang thai + bang 12 o     h   menu");
    Serial.println("=========================================================");
}

inline void configModePrintPalletInfo() {
    Serial.println("[config] Xi lanh GPIO" + String(ACTUATOR_PIN) + ": pe=day ra, pr=thu ve");
}

// pe/pr: xi lanh GPIO18 day ra / thu vao.
inline void configModeHandlePallet(const String &lower) {
    if (cfgBusy()) {
        Serial.println("[config] Dang chay lenh khac - cho xong hoac 'stop'");
        return;
    }
    char sub = lower[1];
    String num = lower.substring(2);
    num.trim();

    if (sub == 'e' || sub == 'r' || sub == 's') {
        if (num.length()) {
            Serial.println("[config] Dung pe / pr (khong kem so)");
            return;
        }
        if (sub == 's') {
            Serial.println("[config] Xi lanh tu dung o cong tac hanh trinh - khong co lenh dung");
            return;
        }
        if (sub == 'e') motorPalletExtend(PARK_EXTEND_MS);
        else            motorPalletRetract(PARK_RETRACT_MS);
        Serial.println("[config] Lenh xi lanh OK");
        return;
    }
    if (sub == 'i') {
        configModePrintPalletInfo();
        return;
    }

    Serial.println("[config] Lenh xi lanh: pe = day ra, pr = thu vao");
}

// "set <khoa> <gia tri>" giu nguyen hoa/thuong (SSID, mat khau). Tra ve true neu da xu ly.
inline bool configModeHandleNet(const String &line) {
    String lower = line;
    lower.toLowerCase();
    if (lower == "net") { netConfigPrint(); return true; }
    if (lower == "portal") { Serial.println("[config] Portal da tu bat trong setting mode"); return true; }
    // Lenh xi lanh pallet (GPIO18): pe/pr; ps/pi chi in huong dan.
    if (lower.length() >= 2 && lower[0] == 'p' && strchr("ersi", lower[1])) {
        configModeHandlePallet(lower);
        return true;
    }
    if (!lower.startsWith("set ")) return false;

    String rest = line.substring(4);
    rest.trim();
    int sp = rest.indexOf(' ');
    String key = sp < 0 ? rest : rest.substring(0, sp);
    String value = sp < 0 ? "" : rest.substring(sp + 1);
    key.toLowerCase();
    value.trim();

    NetConfig &c = netConfig();
    if (key == "ssid") c.ssid = value;
    else if (key == "pass") c.pass = value;
    else if (key == "host" && value.length()) c.host = value;
    else if (key == "port" && value.toInt() > 0 && value.toInt() <= 65535) c.port = (uint16_t)value.toInt();
    else if (key == "dev" && value.length()) c.deviceCode = value;
    else {
        Serial.println("[config] Cu phap: set ssid|pass|host|port|dev <gia tri>");
        return true;
    }
    netConfigSave();
    netConfigPrint();
    Serial.println("[config] Da luu - bam RESET de ap dung");
    return true;
}

inline CfgJob cfgDraftJob(uint8_t op) {
    CfgJob job{};
    const CfgDraft &d = cfgDraft();
    job.op = op;
    job.slot = d.slot;
    job.slot.calibrated = PARK_SLOT_CAL_ALL;
    job.hasSlot = d.selected;
    snprintf(job.label, sizeof(job.label), "%d.%d", d.floor, d.angle);
    return job;
}

inline bool cfgNeedSelected() {
    if (cfgDraft().selected) return true;
    Serial.println("[config] Chua chon o - go o <tang>.<goc> (vd: o 1.1)");
    return false;
}

inline void configModeHandleLine(String line) {
    line.trim();
    if (line.length() == 0) return;
    if (line.equalsIgnoreCase("stop")) { cfgEmergencyStop(); return; }
    if (line.equalsIgnoreCase("resume")) {
        if (cfgBusy()) { Serial.println("[config] Chua dung han - cho roi go lai"); return; }
        cfgStopped() = false;
        Serial.println("[config] Da bo khoa dung");
        return;
    }
    if (configModeHandleNet(line)) return;
    line.toLowerCase();

    park_config_t &cfg = parkConfig();
    CfgDraft &d = cfgDraft();
    char c = line[0];

    if (line == "s" || line == "bang") { motorTaskPrintStatus(); Serial.printf("[config] %s\n", cfgMsg()); return; }
    if (line == "h") { configModePrintMenu(); return; }
    if (line == "pok") {
        if (cfgBusy()) { Serial.println("[config] Dang chay"); return; }
        cfgBusy() = true;
        actuatorSet(false);
        actuatorWait(PARK_RETRACT_MS);
        cfg.pallet_extended = 0;
        cfgBusy() = false;
        parkConfigSave(&cfg);
        Serial.println("[config] Da thu pallet: GPIO18 = muc THU, giu 5s");
        return;
    }
    if (line == "goc ok" || line == "xoahet ok") {
        Serial.println(cfgSetOrigin() ? "[config] Da DAT GOC - cho dang dung = o 0.0 THAP, huong 0"
                                      : "[config] Khong dat duoc goc (dang chay?)");
        return;
    }
    if (line == "goc" || line == "xoahet") {
        Serial.println("[config] Dua thang ve o 0.0 THAP, huong 0, thu pallet roi go 'goc ok'");
        return;
    }
    if (line == "clr") {
        if (cfgBusy()) { Serial.println("[config] Dang chay"); return; }
        cfg.fault = 0;
        parkConfigSave(&cfg);
        Serial.println("[config] Da xoa trang thai LOI");
        return;
    }

    // o <tang>.<goc>
    if (line.startsWith("o ")) {
        String arg = line.substring(2);
        arg.trim();
        int dot = arg.indexOf('.');
        int f = dot < 0 ? -1 : arg.substring(0, dot).toInt();
        int a = dot < 0 ? -1 : arg.substring(dot + 1).toInt();
        if (dot <= 0 || !isDigit(arg[0]) || !isDigit(arg[dot + 1]) || !parkSlotValid(f, a)) {
            Serial.println("[config] Cu phap: o <tang>.<goc> (tang 0..2, goc 0..3), vd: o 1.1");
            return;
        }
        if (cfgBusy()) { Serial.println("[config] Dang chay lenh khac"); return; }
        d.selected = true;
        d.floor = f;
        d.angle = a;
        d.slot = parkSlot(f, a);
        cfgPrintDraft();
        cfgPost(cfgDraftJob(JOB_GOTO));
        return;
    }
    if (line == "oc") {
        if (!cfgNeedSelected()) return;
        CfgJob job = cfgDraftJob(JOB_GOTO);
        job.high = true;
        cfgPost(job);
        return;
    }
    if (line == "lt" || line == "lc" || line == "lg" || line == "lg0" || line == "luu" ||
        line.startsWith("gr") || line.startsWith("gv")) {
        Serial.println("[config] Toa do co dinh - khong con luu tung o. Sua park_coordinates.h neu can");
        return;
    }
    if (line == "nhap") { cfgPrintDraft(); return; }
    if (line == "thoat") {
        if (cfgBusy()) { Serial.println("[config] Dang chay - cho xong hoac 'stop'"); return; }
        cfgScheduleRestart();
        return;
    }
    if (line == "nhat" || line == "tha" || line == "pdr" || line == "pdv") {
        if (!cfgNeedSelected()) return;
        uint8_t op = line == "nhat" ? JOB_PICK : line == "tha" ? JOB_DROP : line == "pdr" ? JOB_PEXT : JOB_PRET;
        cfgPost(cfgDraftJob(op));
        return;
    }

    bool force = c == '!';
    if (force) {
        line = line.substring(1);
        line.trim();
        if (line.length() == 0) return;
        c = line[0];
    }
    if (c == 'l' || c == 'x' || c == 't' || c == 'p') {
        String num = line.substring(1);
        num.trim();
        float deg = num.toFloat();
        if (num.length() == 0 || deg <= 0) {
            Serial.println("[config] So do khong hop le");
            return;
        }
        CfgJob job = cfgDraftJob(JOB_JOG);
        job.axis = (c == 'l' || c == 'x') ? 'l' : 'r';
        job.deg = (c == 'l' || c == 'p') ? deg : -deg;
        job.force = force;
        cfgPost(job);
        return;
    }

    Serial.printf("[config] Lenh khong hop le: '%s' (go h de xem menu)\n", line.c_str());
}

// Web + Serial (core 0) - van chay khi motor dang quay de nhan lenh DUNG.
inline void cfgUiTaskFn(void *) {
    String buf;
    for (;;) {
        while (Serial.available()) {
            char ch = (char)Serial.read();
            if (ch == '\n' || ch == '\r') {
                configModeHandleLine(buf);
                buf = "";
            } else {
                buf += ch;
            }
        }
        portalLoop();
        uint32_t at = cfgRestartAt();
        if (at && (int32_t)(millis() - at) >= 0) {
            Serial.println("[config] Khoi dong lai...");
            delay(100);
            ESP.restart();
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// Chay vo han - thoat bang RESET hoac nut LUU TAT CA & THOAT.
inline void configModeRun() {
    motorInit();
    netConfigLoad();
    netConfigPrint();
    portalStart();
    cfgRegisterWeb();
    configModePrintMenu();

    cfgJobQueue() = xQueueCreate(1, sizeof(CfgJob));
    // Worker uu tien cao hon tren core 1 (phat xung stepper dung busy-wait);
    // web/Serial tren core 0 nen van nhan duoc nut DUNG trong luc motor quay.
    xTaskCreatePinnedToCore(cfgWorkerFn, "cfg_worker", 8192, nullptr, 2, nullptr, 1);
    xTaskCreatePinnedToCore(cfgUiTaskFn, "cfg_ui", 8192, nullptr, 1, nullptr, 0);
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}
