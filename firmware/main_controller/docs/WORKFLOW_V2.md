# Chu trình pallet riêng cho từng ô — 24/10/2026

Tài liệu này thay thế phần trình tự vận hành trong `FLOW_UPDATE_2026-10-23.md`.

> **Cập nhật 29/11/2026:** bỏ board pallet ESP32-C3 và ESP-NOW. Main điều khiển
> trực tiếp xi lanh điện 5V qua **GPIO32** (0 = đẩy ra, 1 = thu vào), giữ mức 5s
> mỗi lần. Xem `README.md`. Các bước lỗi chỉ in cảnh báo và chạy tiếp; chỉ DỪNG
> KHẨN CẤP mới dừng chu trình.

Mỗi ô đỗ giữ một pallet riêng. Giữa hai chu trình, cửa vào 0.0 trống và thang
đứng tại vị trí THẤP của ô vừa thao tác, cơ cấu trượt đã thu hết.

## Trình tự

**Check-in app hoặc RFID:**

1. Backend giữ đúng ô đặt trên app; RFID được cấp ô trống thấp nhất. Phiên chuyển
   sang `PARKING`, ô được giữ, cổng chưa mở.
2. Thang đến THẤP của ô đó → đẩy 5s → nâng lên CAO → thu 5s để nhặt pallet rỗng.
3. Thang đến CAO của 0.0 → đẩy 5s → hạ xuống THẤP → thu 5s để đặt pallet xuống.
4. Thang báo backend đã đặt pallet và thu cơ cấu xong. Backend mới phát lệnh mở
   cổng ENTRY. Khối cổng mở servo rồi xác nhận `opened` qua tác vụ mạng nền.
5. Chờ tối thiểu 10s kể từ khi nhận xác nhận cổng mở. Chỉ tiếp tục khi khối cổng
   đã thấy xe kích hoạt HC-SR04, rời vùng cảm biến, và đã đóng cổng.
6. Nhặt pallet có xe tại 0.0 bằng THẤP → đẩy → CAO → thu.
7. Thả vào đúng ô bằng CAO → đẩy → THẤP → thu. Đứng yên tại đó.
8. Khi ESP32 báo thành công, backend mới chuyển phiên sang `ACTIVE`.

**Checkout app hoặc RFID:**

1. Backend tính phí theo cơ chế hiện có, chuyển phiên sang `RETRIEVING`; vẫn giữ ô.
2. Nhặt xe tại THẤP của ô cần lấy → đẩy 5s → CAO → thu 5s.
3. Đặt xe tại CAO của 0.0 → đẩy 5s → THẤP → thu 5s.
4. Backend mới phát lệnh mở cổng EXIT; RFID hiển thị số tiền.
5. Chờ tối thiểu 10s và xác nhận xe đã qua cảm biến, cổng đã đóng.
6. Nhặt pallet rỗng ở 0.0 và thả lại **đúng ô vừa lấy xe**, cùng quy tắc THẤP/CAO.
7. Thu cơ cấu xong, thang đứng yên tại THẤP của ô đó.
8. Backend mới kết thúc phiên và giải phóng ô sau khi nhận kết quả thành công.

Thời gian thực tế có thể dài hơn 10s nếu xe chưa qua cổng hoặc mạng chậm. Hết
180s chờ trao xe mà chưa đủ điều kiện thì báo `VEHICLE_EXCHANGE_TIMEOUT`, đứng yên
và giữ khóa lỗi. HC-SR04 ở cổng không phải cảm biến xác nhận xe nằm chính xác trên
pallet; vẫn cần kiểm tra vị trí và thời gian thực tế trên mô hình.

## Những phần đã thay

- Bỏ lấy pallet sớm khi HC-SR04 mới thấy xe. `/api/park/prefetch` trở thành no-op.
- Bỏ chuyển pallet giữa các ô (`stash`/`refill`) trong quy trình mới.
- Firmware chỉ nhận lệnh `workflow_version=2`; backend từ chối firmware poll không
  khai báo phiên bản này bằng HTTP 426, tránh trộn hai trình tự.
- Cổng dùng hàng đợi cho cả ENTRY và EXIT. Nhận diện/scan RFID trả `wait_lift`,
  không còn trực tiếp mở cổng. AI cũng chuyển tiếp phản hồi mới này.
- Backend lưu giai đoạn `QUEUED → EXCHANGE → RETURNING → DONE` hoặc `FAULT`.
  Gửi lại yêu cầu không tạo hai lệnh cổng, không chạy hai lần, không sửa kết quả cuối.
- Thông tin vị trí trong backend chỉ cập nhật tại mốc thả ở 0.0 và hoàn tất trả ô;
  đây không phải dữ liệu cảm biến liên tục về vị trí thang.
- Lỗi di chuyển, lỗi lưu cấu hình hoặc hết thời gian chờ trao xe chỉ in cảnh báo,
  chu trình vẫn chạy tiếp. Chỉ DỪNG KHẨN CẤP mới dừng.
- Vẫn giữ yêu cầu xóa toàn bộ lệnh cơ khí PENDING của thiết bị mỗi lần ESP32 khởi
  động, có biên nhận chống xóa lặp. Không tự chạy về gốc. Xóa lệnh không đồng nghĩa
  khôi phục được vị trí xe, pallet hoặc phiên bị gián đoạn.

## Áp dụng cho mô hình hiện tại

**Chưa nạp board, chưa khởi động lại dịch vụ và chưa chỉnh dữ liệu vận hành thật
trong quá trình sửa code.**

Trước lần chạy đầu của quy trình này, đưa xe đang chờ ở 0.0 ra, bố trí mỗi ô đúng
một pallet và để 0.0 trống. Đối chiếu các phiên lỗi/còn hoạt động của lần thử cũ
với thực tế; không tự coi chúng đã đỗ hoặc đã lấy xong. Căn mốc nâng/xoay khi thang
thực sự ở 0.0 THẤP, hướng 0 và cơ cấu đã thu. Không chạy `goc ok` ở vị trí khác.

Cần cập nhật đồng bộ:

1. **Backend Node:** khởi động lại với code mới. Startup tự chạy migration
   `park_workflow_v2.sql`. Giữ lịch sử lệnh cũ, không chuyển chúng thành lệnh v2.
2. **Server AI:** khởi động lại để dùng `gate_booking.py` mới.
3. **ESP32 khối nâng:** nạp firmware `main_controller` mới.
4. **ESP32-S3 khối cổng:** nạp firmware `gate_controller` mới.
5. **App:** cập nhật bản có trạng thái `PARKING` và thông báo lỗi nâng hạ.
6. **Xi lanh pallet:** đấu `S+` vào GPIO32, `S-` vào GND của ESP32 main (xem `README.md`).
   Không còn board C3, không còn ESP-NOW; chỉ cần nạp `main_controller`.

Cấu hình build cổng ghim thư viện RFID ở 1.4.12: bản 1.4.11 lỗi so sánh con trỏ
trong `MFRC522Extended.cpp` với compiler của ESP32-S3. Bản sửa có trong
[mã nguồn upstream 1.4.12](https://github.com/miguelbalboa/rfid/blob/1.4.12/src/MFRC522Extended.cpp).

Lệnh nạp PowerShell (nhập cổng thật khi được hỏi, ví dụ COM5/COM6):

```powershell
$pio = "C:\Users\hung2\.platformio\penv\Scripts\platformio.exe"
& $pio device list
$liftPort = Read-Host "Cong COM cua ESP32 khoi nang"
& $pio run -d D:\parking\main_park\main_controller -e esp32dev -t upload --upload-port $liftPort
$gatePort = Read-Host "Cong COM cua ESP32-S3 khoi cong"
& $pio run -d D:\parking\main_gate\gate_controller -e gate -t upload --upload-port $gatePort
```

## Xem trạng thái khi không mở Serial

```powershell
Invoke-RestMethod 'http://127.0.0.1:4000/api/park/status?device_code=PARK-MAIN-1' |
    ConvertTo-Json -Depth 5
```

Các lỗi đáng chú ý:

| Mã | Ý nghĩa |
|---|---|
| `PREVIOUS_FAULT_LOCKED` | Lần trước lỗi/gián đoạn; cần đối chiếu thực tế trước khi xóa khóa |
| `SHUTTLE_NOT_RETRACTED` | Khối nâng chưa xác nhận cơ cấu đã thu hết |
| `INVALID_COMMAND_OR_ORIGIN` | Ô/lệnh không hợp lệ hoặc chưa đủ mốc tọa độ |
| `MOTION_OR_PALLET_FAILED` | Di chuyển thất bại; xem Serial để biết bước cụ thể |
| `VEHICLE_EXCHANGE_TIMEOUT` | Hết thời gian chờ xe/cổng |
| `EXCHANGE_REJECTED` | Backend đã hủy hoặc từ chối chu trình |
| `CONFIG_SAVE_FAILED` | Không ghi được trạng thái vào flash |

Endpoint này trả kết quả/giai đoạn lệnh cuối, **không xác nhận board đang online**.
Một lệnh `FAILED` không được tự chạy lại khi xóa khóa lỗi; cần đối chiếu và xử lý
phiên, vị trí xe/pallet trước khi tạo lại một chu trình phù hợp.

## Kiểm thử

Đã build thành công cả ESP32 `esp32dev` (Flash 76,9%) và ESP32-S3 `gate`
(Flash 39,3%). Kiểm thử motor/cổng trên máy tính, backend, PostgreSQL TEMP,
AI và các kiểm thử app liên quan đã qua. Kiểm tra Dart ở các file sửa không có
error/warning; còn 2 gợi ý `use_null_aware_elements` có sẵn tại `api_service.dart`
dòng 92–93. Chưa chạy thử trên phần cứng thật.

- Hàm motor thật chạy trên mô hình giả lập: đủ 8 ô, check-in liên tiếp, checkout
  trả đúng pallet, không chồng pallet, đúng THẤP/CAO, xi lanh 5s, chờ đủ 10s và cổng.
- DỪNG KHẨN CẤP trong lúc chờ xe phải dừng chu trình, không nhặt pallet lần nữa.
- HTTP/PostgreSQL trên bảng TEMP: gate handshake, chống lặp, phiên/ô chỉ hoàn tất
  sau trả pallet, lỗi giữ ô, firmware cũ bị từ chối, kết quả cũ không chặn hàng đợi mới.
- Firmware cổng: check-in không mở sớm; mở khi có lệnh pallet sẵn sàng; giữ cổng
  đến khi xe kích hoạt/rời cảm biến; lỗi servo không xác nhận đã mở.
- App/AI: hiểu `PARKING`/`wait_lift`, hiển thị lỗi, không cho checkout lúc đang cất xe.

Các kiểm thử trên không thay thế việc chạy thử cơ khí không tải trước khi đưa xe vào.
