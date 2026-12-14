# Lệnh Serial – main_controller

Trình tự tự động hiện tại: [pallet riêng từng ô — WORKFLOW_V2.md](WORKFLOW_V2.md).

Gõ lệnh rồi nhấn **Enter** trong Serial Monitor (115200 baud).

---

## 1. main_controller (ESP32 WROOM – thang máy)

### Vào setting mode
1. Bấm **RESET** rồi nhả.
2. Ngay sau đó **giữ BOOT ~1.5 giây** (trong 2 giây đầu).
3. Thấy `SETTING MODE` là đã vào. Board tự phát WiFi **PARK-SETUP-xxxx** (mật khẩu `parking123`).
4. Kết nối WiFi đó, mở **http://192.168.4.1** → trang **Chỉnh ô**. Cấu hình WiFi/server ở http://192.168.4.1/wifi.
5. Bấm **LƯU ô này** → ghi ô + góc di chuyển ngay, vẫn ở setting mode để chỉnh tiếp ô khác.
6. Xong hết bấm **LƯU TẤT CẢ & THOÁT** → lưu ô đang chỉnh (nếu còn thay đổi) rồi **khởi động lại về chế độ chạy thường**.

> Ngoài setting mode thang chạy lệnh từ server. Mỗi lần ESP32 khối nâng khởi động, máy yêu cầu backend xóa toàn bộ lệnh cơ khí PENDING của thiết bị đó. Xác nhận xóa thành công rồi mới nhận lệnh mới; thang đứng yên, không tự về 0.0. Lỗi mạng/backend thì đứng yên và thử lại. Mất Wi-Fi rồi kết nối lại trong cùng lần chạy không xóa hàng đợi lần nữa. Cần cập nhật và khởi động lại backend trước khi nạp bản firmware này.

### Cấu hình từng ô
12 ô `tầng.góc`: tầng 0 (trệt, `0.0` = cửa vào), 1, 2 × góc 0..3. Ví dụ `1.1` = tầng 1 góc 1.
Vị trí 12 ô là **tọa độ cố định**, tính trong `main_controller/src/park_coordinates.h` (không chỉnh/lưu theo ô nữa):

| Thông số | Giá trị |
|---|---|
| Xung | 3200 xung/vòng (1/16 bước), vít me 8 mm/vòng → **400 xung/mm** |
| THẤP tầng 0 / 1 / 2 | 0 / 85 / 170 mm (mỗi tầng cách 8,5 cm) = 0 / 34.000 / 68.000 xung |
| CAO | THẤP + 15 mm (+6.000 xung) |
| Hướng 0 / 1 / 2 / 3 | 0° / +90° / +180° / −90° = 0 / 800 / 1.600 / −800 xung |
| Pallet | xi lanh GPIO32: 0 = đẩy ra, 1 = thu vào; giữ 5 s mỗi lần |

**Góc di chuyển** = hướng 0: thang phải ở góc này mới được lên/xuống giữa các tầng.
Bàn xoay chỉ chạy trong −90°..+180° (hướng 2 → 3 quay ngược 270°).
Gốc tọa độ = ô 0.0 THẤP, hướng 0. Sau khi nạp firmware này lần đầu (từ bản lưu từng ô) board báo LỖI cho tới khi **ĐẶT GỐC**.
Nếu đo thực tế bị lệch, sửa số trong `park_coordinates.h` rồi nạp lại.

### Trang web setting mode (giao diện web v5)
| Phần | Tác dụng |
|---|---|
| DỪNG KHẨN CẤP (thanh dưới cùng) | Dừng ngay lift, bàn xoay và **khóa** lệnh mới (xi lanh tự chạy tới công tắc hành trình); bấm **Bỏ khóa dừng** để chạy tiếp (Serial: `stop` / `resume`) |
| 1. Căn gốc ô 0.0 | **Đã căn tay hướng 0**: xoay tay bàn xoay về hướng 0 rồi bấm. **↑ Lên / ↓ Xuống** (0,1 / 0,5 / 1 / 5 mm) rồi **Lưu vị trí này làm gốc nâng 0.0**. Mỗi mốc phải bấm Xác nhận. Đủ 2 mốc thì xóa LỖI |
| 2. Bấm ô | 9 vị trí (0.0 + tầng 1, 2): thang chạy tới THẤP; **Tới CAO** = +15 mm. Cần đủ 2 mốc |
| 3. Pallet | **Đưa ra** / **Thu vào** (giữ 5 giây) và **Đã thu pallet** (đặt GPIO32 = thu, giữ 5 giây) |
| Cấu hình Wi-Fi / backend | Trang `/wifi` |
| Thoát về chạy thường | Khởi động lại board |

Chưa thu pallet thì không lưu mốc được. Nạp từ bản lưu từng ô cũ lên: phải căn lại cả 2 mốc.

**Quy tắc chống kẹt:**
- **Lên/xuống**: chỉ khi pallet đã thu **và** bàn xoay ở góc di chuyển.
  Ngoại lệ: nâng/hạ trong khoảng THẤP↔CAO của ô đang đứng (đúng góc ô) – được cả khi pallet đang đẩy ra (bước nhặt/thả).
- **Xoay**: chỉ khi pallet đã thu.
- **Xoay** (không tick bỏ qua): chỉ trong −90°..+180°.

### Lệnh Serial trong setting mode
| Lệnh | Tác dụng | Ví dụ |
|---|---|---|
| `stop` | DỪNG KHẨN CẤP | `stop` |
| `o <tầng>.<góc>` | Chọn ô, chạy tới THẤP + góc | `o 1.1` |
| `oc` | Chạy tới CAO của ô đang chọn | `oc` |
| `nhap` | Xem tọa độ cố định của ô đang chọn | `nhap` |
| `nhat` / `tha` | Test NHẶT / THẢ tại ô đang chọn | `nhat` |
| `pdr` / `pdv` | Test đẩy ra / thu vào (5 giây) | `pdr` |
| `thoat` | Khởi động lại về chạy thường | `thoat` |
| `l<độ>` / `x<độ>` | Lift lên / xuống | `l50` |
| `t<độ>` / `p<độ>` | Bàn xoay trái / phải | `p90` |
| `!<lệnh jog>` | Bỏ qua chống kẹt – **CẨN THẬN** | `!x5` |
| `s` / `bang` | Trạng thái + bảng 12 ô | `bang` |
| `goc ok` | ĐẶT GỐC: chỗ đang đứng = ô 0.0 THẤP, hướng 0 (`xoahet ok` vẫn dùng được) | `goc ok` |

### Pallet (xi lanh GPIO32)
| Lệnh | Tác dụng | Ví dụ |
|---|---|---|
| `pe` | Đẩy ra: GPIO32 = 0, giữ 5 giây | `pe` |
| `pr` | Thu vào: GPIO32 = 1, giữ 5 giây | `pr` |
| `pok` | Đã thu pallet: GPIO32 = 1, giữ 5 giây, lưu trạng thái đã thu | `pok` |

Xi lanh không có lệnh dừng giữa chừng; nó tự dừng ở công tắc hành trình.

### Mạng / khác
| Lệnh | Tác dụng |
|---|---|
| `set ssid <tên>` | Tên WiFi |
| `set pass <mk>` | Mật khẩu WiFi |
| `set host <ip>` | IP server |
| `set port <n>` | Port server (mặc định 4000) |
| `set dev <mã>` | Mã thiết bị (khớp `PARK_DEVICE_CODE` ở server) |
| `net` | Xem cấu hình mạng (áp dụng sau RESET) |
| `portal` | Bật WiFi `PARK-SETUP-xxxx`, cấu hình qua web http://192.168.4.1 |
| `clr` | Xoá trạng thái LỖI (sau khi đã xử lý tay) để nhận lệnh server lại |
| `s` | Xem trạng thái (vị trí, bảng tầng/góc) |
| `h` | In lại menu |

---

## 3. Trình tự test đề xuất
1. Nạp firmware `main_controller` (COM18). Đấu xi lanh: S+ → GPIO32, S- → GND ESP32.
2. Main vào setting mode → mở http://192.168.4.1 → với từng ô: chọn ô → jog → Lấy vị trí THẤP/CAO/GÓC → Test NHẶT/THẢ → LƯU.
3. Lặp lại cho các ô còn lại, cuối cùng bấm **LƯU TẤT CẢ & THOÁT**.
4. Về chế độ thường → test check-in / checkout qua server.
