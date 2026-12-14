#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <Update.h>

// ============================================================================
// Nap firmware qua web (OTA) trong setting mode: mo http://192.168.4.1/update,
// chon file firmware.bin (.pio\build\esp32dev\firmware.bin) roi bam Nap.
// Nap xong board tu khoi dong lai vao firmware moi (che do chay thuong).
// Can bang phan vung co ota_0/ota_1 (partitions.csv da co).
// ============================================================================

static const char OTA_PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="vi"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Nạp firmware</title>
<style>body{font-family:sans-serif;max-width:520px;margin:20px auto;padding:0 12px}
button{padding:10px 18px;font-size:16px}progress{width:100%;height:22px}#m{margin-top:10px;font-weight:bold}</style></head>
<body><h2>Nạp firmware qua Wi-Fi (OTA)</h2>
<p>Chọn file <code>firmware.bin</code> trong <code>main_controller\.pio\build\esp32dev\</code> (build bằng <code>pio run</code>).</p>
<p>Không tắt nguồn trong lúc nạp. Nạp xong board tự khởi động lại.</p>
<input type="file" id="f" accept=".bin"><br><br><button id="b">Nạp</button>
<p><progress id="p" max="100" value="0"></progress></p><div id="m"></div>
<p><a href="/">← Về trang chỉnh ô</a></p>
<script>
const $=id=>document.getElementById(id);
$('b').onclick=()=>{
  const file=$('f').files[0]; if(!file){$('m').textContent='Chưa chọn file';return;}
  if(!confirm('Nạp '+file.name+' ('+Math.round(file.size/1024)+' KB)?'))return;
  const fd=new FormData(); fd.append('firmware',file,file.name);
  const x=new XMLHttpRequest(); x.open('POST','/update');
  x.upload.onprogress=e=>{if(e.lengthComputable){const v=Math.round(e.loaded*100/e.total);$('p').value=v;$('m').textContent='Đang gửi '+v+'%';}};
  x.onload=()=>{$('m').textContent=x.status==200?'✅ '+x.responseText+' – chờ ~10 giây rồi kết nối lại':'❌ '+x.responseText;};
  x.onerror=()=>{$('m').textContent='Mất kết nối (nếu đã 100% thì board có thể đang khởi động lại)';};
  $('b').disabled=true; x.send(fd);
};
</script></body></html>)HTML";

inline bool &otaFailed() { static bool v = false; return v; }

// busy(): tra ve true neu dang chay co cau -> tu choi nap.
inline void otaRegister(WebServer *server, bool (*busy)()) {
    server->on("/update", HTTP_GET, [server]() {
        server->send_P(200, "text/html; charset=utf-8", OTA_PAGE);
    });
    server->on("/update", HTTP_POST,
        [server]() {   // xong upload
            bool ok = !otaFailed() && !Update.hasError();
            server->sendHeader("Connection", "close");
            server->send(ok ? 200 : 500, "text/plain; charset=utf-8",
                         ok ? "Nạp xong, đang khởi động lại" : "Nạp thất bại - xem Serial");
            if (ok) {
                Serial.println("[ota] Xong - khoi dong lai");
                delay(800);
                ESP.restart();
            }
        },
        [server, busy]() {   // tung khuc du lieu
            HTTPUpload &up = server->upload();
            if (up.status == UPLOAD_FILE_START) {
                otaFailed() = false;
                if (busy && busy()) {
                    Serial.println("[ota] Tu choi: co cau dang chay");
                    otaFailed() = true;
                    return;
                }
                Serial.printf("[ota] Bat dau nap %s\n", up.filename.c_str());
                if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
                    Update.printError(Serial);
                    otaFailed() = true;
                }
            } else if (up.status == UPLOAD_FILE_WRITE) {
                if (otaFailed()) return;
                if (Update.write(up.buf, up.currentSize) != up.currentSize) {
                    Update.printError(Serial);
                    otaFailed() = true;
                }
            } else if (up.status == UPLOAD_FILE_END) {
                if (otaFailed()) { Update.abort(); return; }
                if (Update.end(true)) Serial.printf("[ota] Da nhan %u byte\n", (unsigned)up.totalSize);
                else { Update.printError(Serial); otaFailed() = true; }
            } else if (up.status == UPLOAD_FILE_ABORTED) {
                Update.abort();
                otaFailed() = true;
                Serial.println("[ota] Huy giua chung");
            }
        });
}
