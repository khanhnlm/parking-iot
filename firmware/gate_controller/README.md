# Gateway ESP32-S3 — firmware 2.0.3

Bản 2.0.3 phân biệt **đọc được sensor** với **chụp được ảnh**. Boot chụp JPEG thử
trước khi bật servo/RFID, rồi chụp lại sau đó nếu lần đầu thành công. Chỉ báo
`Camera=OK` khi lấy được frame hợp lệ. Nếu mất frame ở 20 MHz, thử khởi tạo lại
với XCLK 10 MHz và giữ mức này cho các lần sau; đây là cấu hình thử giảm tốc độ
tín hiệu, chưa chứng minh phần cứng đã ổn định. Mỗi lượt vẫn chỉ phục hồi một lần.

Nếu thử ảnh thất bại, log `[CAMERA SIGNAL]` đếm thay đổi mức lấy mẫu 250 ms trên
GPIO15/XCLK, 13/PCLK, 6/VSYNC, 7/HREF. Đây **không phải số đo tần số**; 0 có thể
do cách lấy mẫu, không đủ kết luận dây đứt. Không thay đổi pinMode/interrupt của
camera để đo. Thông tin này cùng hai dòng `[CAMERA TEST]` giúp so sánh trước/sau
servo, thay vì tiếp tục khẳng định init thành công là camera hoạt động tốt.

Phần cứng người dùng: cáp FFC 24 chân, bước 0,5 mm, loại thuận. Nếu vẫn thất bại
ở cả hai mức xung, cần kiểm tra thực tế đầu khóa/tiếp xúc FFC, nguồn camera và
các tín hiệu; không tự đổi sang cáp ngược nếu chưa đối chiếu chân hai đầu nối.

Về “zoom xa”: firmware không crop/phóng to; VGA 640×480 dùng tỉ lệ 4:3. Không
thể lấy phần cảnh ngoài góc nhìn ống kính bằng thu nhỏ ảnh hoặc tăng độ phân giải.
Muốn trọn biển ở khoảng cách gần, lùi camera/biển hoặc dùng ống kính góc rộng
phù hợp; khoảng cách từ camera tới biển có thể khác khoảng cách xe tới HC-SR04.
Xem cách driver cấu hình khung ảnh trong
[OV2640 set_framesize](https://github.com/espressif/esp32-camera/blob/v2.0.16/sensors/ov2640.c).
Thông báo `gdma_disconnect` xuất hiện khi deinit: driver S3 cấu hình GDMA qua
thanh ghi rồi gọi disconnect lúc dọn dẹp, nên riêng dòng log này không xác định
được nguyên nhân mất ảnh. Xem
[driver S3](https://github.com/espressif/esp32-camera/blob/v2.0.16/target/esp32s3/ll_cam.c).

Bản 2.0.2 sửa chuỗi lấy ảnh có thể chờ 24–32 giây: trước đây bỏ hai frame rồi
lấy ảnh và thử lại dù các lần trước đã timeout. Nay dùng một buffer JPEG/VGA,
chỉ bỏ frame cũ dựa trên timestamp, dừng ngay khi một lần lấy trả `NULL`. Khi
lỗi, trả mọi frame đang giữ, deinit/init camera rồi thử thêm tối đa một lần.
Không gửi JPEG thiếu đầu/cuối sang AI, không tự lặp giao dịch nhận diện/backend.
Camera không khởi tạo được lúc boot cũng có thể thử phục hồi ở lượt xe tiếp theo.
Một lần lấy frame vẫn có thể chờ timeout bên trong driver; đây không phải cơ chế
timeout cứng hoặc cam kết camera vật lý đã ổn định. Nếu vẫn thấy
`Van khong co anh sau phuc hoi`, kiểm tra nguồn và dây camera, đặc biệt sau khi
đổi hướng lắp hoặc khi servo hoạt động. Không đổi chiều xoay trên server AI.

Bản 2.0.1 sửa kiểm tra servo quá sớm: sau khi ghi góc đóng, chờ PWM cập nhật
ở chu kỳ kế tiếp (50 Hz tương ứng 20 ms), giới hạn chờ 120 ms rồi kiểm tra
cả tần số và duty. Bản 2.0.0 đọc ngay nên có thể báo 0 Hz và khóa servo nhầm.
LCD/Serial cũng phân biệt chưa thấy biển số và có khung biển nhưng OCR chưa đọc
được chữ; Serial ghi tên ảnh trả về từ AI để đối chiếu đúng lượt chụp.

Mở lại `D:\parking\main_gate\gate_controller\gate_controller.ino` trong Arduino IDE
và nạp **cả sketch**, giữ tất cả file `.cpp`/`.h` cùng thư mục. File `.ino` giờ chỉ
gọi `setupGateway()` và `runGateway()`; không chép riêng file `.ino` sang thư mục khác.
Board: ESP32S3 Dev Module, PSRAM OPI, Flash 16 MB, partition 3MB APP/9.9MB FATFS.
Thư viện: ArduinoJson 7, MFRC522, LiquidCrystal I2C; ESP32 Arduino core 3.1.3.
Các cấu hình BOOT/Wi-Fi/IP đã lưu trong NVS vẫn được giữ.
Chạy backend và `main_AI_Parking/server_trigger_ai.py` trên laptop.
AI dùng `BACKEND_URL` để gọi `/api/gate/plate-detected`, mặc định là
`http://localhost:4000/api/gate/plate-detected` khi AI và backend cùng laptop.

## Tìm đúng module để sửa lỗi

| File | Trách nhiệm |
| --- | --- |
| `gate_config.h` | Chân GPIO, góc servo, cổng server, cấu hình mặc định |
| `gateway.cpp` | Chủ sở hữu trạng thái vào/ra, biển số chờ, NVS lệnh ra hoàn tất |
| `gate_flow.h` | Bộ lọc HC-SR04, thời hạn RFID và quy tắc nhận thẻ; không phụ thuộc phần cứng |
| `gate_sensor.cpp` | Phát TRIG, đo ECHO; không gọi mạng |
| `gate_camera.cpp` | OV2640 một buffer, chọn frame mới, phục hồi driver, gửi JPEG, kiểm tra phản hồi AI |
| `gate_backend.cpp` | POST biển số/RFID, task thăm dò lệnh ra/số ô, bộ nhớ đệm và xác nhận lệnh |
| `gate_polling.h` | Chu kỳ thăm dò, giãn thời gian thử lại khi lỗi |
| `gate_rfid.cpp` | Task RC522 chỉ đọc UID và đưa vào hàng đợi có thời điểm/chu kỳ |
| `gate_barrier.cpp` | PWM servo và kết quả mở/đóng |
| `gate_display.cpp` | LCD GPIO47/48, cuộn dòng, thử lại I2C và vẽ lại cảnh gần nhất |
| `gate_wifi.cpp` | NVS mạng, BOOT, Wi-Fi STA và portal iPhone |
| `gate_diagnostics.cpp` | Lệnh Serial và bật/tắt log chi tiết |

Chỉ task chính điều khiển LCD, camera, servo và trạng thái cổng. Task RFID không
chụp ảnh. Task backend không điều khiển phần cứng: nó trả bản sao dữ liệu qua
critical section ngắn; không giữ khóa trong lúc HTTP. Vì vậy thăm dò HTTP chậm
không ngắt quãng các mẫu HC-SR04. Phản hồi thăm dò bắt đầu trước lúc chuyển trạng
thái được loại bỏ; lệnh quá 10 giây/số ô quá 30 giây không được dùng như dữ liệu mới.

Các thay đổi chính trong 2.0.0:

- Khởi tạo `camera_config_t` về 0; bản 2.0.2 dùng timestamp để loại frame cũ.
- Phân biệt không có biển số, lỗi camera, mất Wi-Fi, lỗi mạng AI và JSON sai.
  HTTP AI giới hạn phản hồi 16 KiB; phản hồi thiếu dữ liệu không thành quyết định mở.
- Kiểm tra servo **sau** khi ghi xung đóng. Arduino core trả 0 Hz nếu duty còn 0,
  nên log 0 Hz ngay sau attach trong bản cũ chưa chứng minh servo lỗi. Giữ góc
  đóng 135°, mở 45° theo hướng quay đã chỉnh cho phần cứng hiện tại.
- Không tiếp tục như mở thành công khi lệnh điều khiển servo thất bại. PWM thành
  công chỉ xác nhận phát tín hiệu, không xác nhận cơ khí đã quay đúng.
- Thăm dò backend dùng connect timeout 2,5 giây/read timeout 5 giây; lỗi liên tiếp
  giãn nhịp 3/6/12 giây. Chỉ báo lỗi sau 3 lần liên tiếp, nhắc lại tối đa mỗi 60 giây.
- RFID checkout đang chờ lệnh ra không kích hoạt nhận dạng xe vào. Chờ quá 15 giây
  thì báo chưa nhận lệnh; vẫn tiếp tục thăm dò khi chờ xe rời.
- `0x82` của RC522 được hiển thị là mã phiên bản; không tự kết luận hỏng chỉ vì
  thư viện không biết tên chip. `0x00`/`0xFF` được báo lỗi kết nối.

## Luồng cổng vào

1. Sau reset, chờ HC-SR04 ổn định 2,5 giây rồi xác nhận vùng trống (trên 35 cm
   trong 1 giây hoặc mất echo 2 giây) trước khi bật nhận xe. Nếu xe đã che cảm
   biến lúc reset, đưa xe ra rồi đưa vào lại. Xe đến trong khoảng 2–17 cm phải
   ổn định 700 ms với ít nhất 6 mẫu liên tiếp; gián đoạn đo trên 250 ms làm bắt
   đầu lại bộ lọc. Mẫu ECHO đã HIGH trước TRIG, xung ngoài 2–400 cm được bỏ qua.
2. ESP32 chụp ảnh và POST sang AI với `check_booking=1`.
3. AI nhận diện biển số đầu tiên, gửi biển số sang backend **một lần**, rồi
   trả `gate_decision` cùng ảnh/kết quả OCR. ESP32 không POST lại biển số đó.
   Nếu chạy AI phiên bản cũ chưa trả `gate_decision`, ESP32 gọi backend như trước.
4. Backend so khớp biển số `BOOKED`, bỏ qua chữ thường, dấu chấm, dấu gạch và khoảng trắng.
   Nếu khớp: backend đổi phiên thành `ACTIVE`, ô thành `OCCUPIED`, ESP32 hiển thị
   khách đặt app và biển số trước khi mở cổng 5 giây.
5. Nếu không khớp: bắt đầu cửa sổ quét RFID **15 giây**. Quét hợp lệ gửi UID,
   biển số và `intent=checkin` trong một request để backend cấp ô và gán biển số.
   Chỉ mở cổng khi backend trả `open_barrier` với `event=checkin`.
6. Hết 15 giây mà chưa quét thành công: xóa biển số đang chờ, giữ cổng đóng,
   trở lại hiển thị số ô. Chờ xe rời vùng cảm biến trước khi nhận một lượt mới.
   Trong cửa sổ 15 giây, luôn giữ biển số đã nhận diện dù xe dịch chuyển hoặc
   HC-SR04 tạm mất echo. Không xóa biển số trước khi có thẻ hoặc hết thời hạn.

Thời hạn 15 giây tính từ khi nhận kết quả **không khớp** đến thời điểm đọc thẻ,
không tính thời gian AI xử lý. Một thẻ đọc trong thời hạn được phép chờ backend
trả kết quả sau thời hạn. Thẻ đọc trước khi so khớp xong, quá hạn hoặc thuộc lượt
xe trước đều không được dùng để check-in. RFID không kích hoạt camera.

Thẻ đang có phiên `ACTIVE` không được phép checkout trong cửa sổ check-in.
Checkout UID-only cũ được giữ khi cổng đang chờ xe; một thẻ mới quét khi chưa
có biển số không được lưu để gán cho xe đến sau.

## Lấy xe / cổng ra

- Nút **Lấy xe** của khách app và admin ghi lệnh vào `gate_commands` trong cùng
  transaction checkout. RFID của xe đang đỗ cũng ghi một lệnh và trả biển số.
  Khi khởi động lại backend, bảng lệnh được tạo tự động nếu chưa có; không sửa
  dữ liệu phiên gửi xe hiện có. Các lượt checkout cũ trước bản này không tự tạo
  lệnh mở lại.
- ESP32 đọc `GET /api/gate/exit-command?device_code=GATE-ENTRY-1` mỗi 2 giây khi
  chờ xe hoặc chờ xe rời sau khi AI thất bại. RFID trả xe được ưu tiên trước
  chụp ảnh, kể cả lúc cảm biến đang thấy vật gần.
- Khi nhận lệnh, servo mở và **giữ mở không giới hạn thời gian**. Xe chưa chạm
  cảm biến thì không tự đóng sau 5 giây. HC-SR04 thấy xe 2–17 cm ổn định 700 ms
  mới chuyển sang chờ xe đi hết; chỉ đóng sau khi vùng cảm biến trống ổn định.
  Đang ra xe không chụp ảnh hoặc gọi AI.
- Sau khi đóng, ESP lưu mã lệnh hoàn tất vào NVS rồi gọi
  `POST /api/gate/exit-command/:id/complete`. Mất phản hồi thì tiếp tục xác nhận,
  giữ cổng đóng; reset cũng không mở lại mã lệnh đã hoàn tất. Khi cổng đang mở,
  lệnh còn trong DB; reset board có thể nhận lại và tiếp tục đợi xe đi qua.
- `GATE_EXIT_DEVICE_CODE` trong `.env` backend mặc định `GATE-ENTRY-1`, phải
  trùng `DEVICE_CODE` của board. Lệnh RFID gửi đích theo board đọc thẻ.
- Luồng **vào bãi** vẫn mở 5 giây sau khi xác nhận đặt app/gán thẻ; chế độ giữ
  mở theo HC-SR04 áp dụng cho **lấy xe**.

`[EXIT POLL] HTTP=404` nghĩa là backend đang chạy chưa có route mới, hoặc ESP
đang trỏ sang IP/backend khác. Khởi động lại đúng `D:\parking\main_be` và kiểm tra
`http://<IP-laptop>:4000/api/gate/exit-command?device_code=GATE-ENTRY-1`: không có
lệnh phải trả HTTP 200 với `{"action":"none"}`. Không sửa mã 404 thành lệnh mở.

`[HC-SR04] distance=15.2cm, entry_armed=0` nghĩa là chưa thấy vùng trống sau
reset. Khi không có xe phải đưa cảm biến khỏi vật nền trong vùng gần: lớn hơn
35 cm ổn định hoặc không có echo. Nếu đưa/rút tay mà distance không thay đổi,
kiểm tra TRIG=GPIO1, ECHO=GPIO38 qua phân áp và GND chung; không bỏ khóa arming
để chữa lỗi vì sẽ chụp liên tục và có thể nhận nhầm xe qua cổng ra.

## LCD 16×2

Khi khách vãng lai lấy xe bằng RFID, LCD hiển thị `Khach vang lai ra` và biển số
trong 2 giây, sau đó `Tien gui xe` / `20000 VND` (ví dụ). Tiền lấy từ
`total_fee` đã lưu của phiên checkout qua API lệnh ra, không tính lại trên ESP32.
Vòng đo HC-SR04 vẫn chạy trong lúc chuyển màn hình; barrier chỉ đóng khi xe đi hết.
Cần khởi động lại backend và nạp cả sketch mới. Backend cũ/chưa có tiền sẽ hiện
`Chua co du lieu`, không tự coi là 0 đồng. Khi mới vào bãi chưa có tổng tiền cuối cùng.

LCD dùng chữ không dấu; dòng dài được cuộn để đọc đủ biển số và thông báo.
Màn hình xác nhận loại khách/biển số được giữ ít nhất 2 giây trước khi mở cổng.
LCD dùng SDA=GPIO47, SCL=GPIO48, bus 50 kHz, địa chỉ PCF8574/PCF8574A. Nếu
khởi tạo thất bại hoặc mất ACK khi đang chạy, tự thử lại mỗi 5 giây; lệnh Serial `LCD_RETRY`
thử ngay. Lỗi `Khong co ACK I2C` cần kiểm tra chân SDA/SCL, GND chung và nguồn.
Mỗi cảnh được ghi lên LCD ngay trong `lcdShow`; `loop()` cuộn dòng dài. Khi chờ
HTTP/camera/servo, nội dung vừa đổi đã hiện trước lúc chờ. Code giữ cảnh gần nhất
để vẽ lại sau khi I2C phục hồi. Camera SCCB dùng bus riêng theo ESP32 core.
Lỗi không có ACK chỉ báo một lần; các lần tự thử lại không in nội dung LCD
đang chờ. Gửi `LCD_STATUS` để xem GPIO47/48, địa chỉ, mức bus
và kết quả ACK. Đèn nền sáng chưa xác nhận được đường truyền I2C. Nếu có ACK
nhưng chưa thấy chữ, kiểm tra biến trở contrast trên backpack.

Log khoảng cách HC-SR04 mặc định **tắt**, chỉ giữ sự kiện trigger. Khi cần đo
riêng, gửi `HC_DEBUG_ON`; gửi `HC_DEBUG_OFF` để tắt lại. Nếu Arduino IDE đang
mở file từ trước khi cập nhật trên đĩa, đóng/mở lại đúng
`D:\parking\main_gate\gate_controller\gate_controller.ino` rồi nạp để tránh
biên dịch nội dung tab cũ.
Serial mặc định chỉ in khi số ô thay đổi, khi có trigger/kết quả AI/quét RFID,
servo mở đóng, hoặc lỗi cần xử lý. Lỗi thăm dò liên tiếp chỉ nhắc lại sau 60 giây;
không in toàn bộ JSON hay đếm ngược LCD. `LOG_DETAIL_ON` bật JSON, LCD và phase để
chẩn đoán, `LOG_DETAIL_OFF` trở lại chế độ gọn.

| Bước | Dòng 1 | Dòng 2 |
| --- | --- | --- |
| Chờ xe, hoàn tất mở/đóng cổng | `Bai xe con` | `x o do` |
| Phát hiện xe / xử lý ảnh / so khớp | `Phat hien xe` | `Dang kiem tra bien so` |
| Khớp đặt app | `Khach dat app` | `Bien: 92A123456` |
| Không khớp, chờ RFID | `Khach vang lai` / `Vui long quet the` | `Bien: 59V179379` / `Con n giay` (luân phiên mỗi 3 giây) |
| Gán thẻ và biển số thành công | `Khach vang lai` | `Bien: 92A123456` |
| Mở cổng | `Mo cong` | `Moi xe di qua` |
| App lấy xe / RFID trả xe | `Khach app lay xe` / `Khach vang lai ra` | `Bien: ...` |
| Xe ra đang qua cảm biến | `Xe dang qua cong` | `Cho xe di het` |
| Quá hạn RFID | `Het 15 giay` | `Chua check-in` |

Số ô lấy từ `GET /api/gate/status`, chỉ đếm trạng thái `AVAILABLE`; các ô
`RESERVED`, `OCCUPIED`, `LOCKED` không được tính. Cập nhật mỗi 10 giây khi chờ xe
và yêu cầu cập nhật sớm sau mở/đóng cổng. Nếu lần cập nhật thất bại hoặc dữ liệu
đã quá 30 giây, hiện `Chua ro so o do`
thay vì hiển thị số cũ. API chỉ đọc, không khởi tạo/xóa ô khi LCD thăm dò.

## Kiểm tra trên board

- Đặt app biển `92A123456`, đưa xe vào vùng HC-SR04: xác nhận khách đặt app,
  mở cổng, đóng lại và cập nhật số ô.
- Biển chưa đặt: quét thẻ mới trước 15 giây, kiểm tra phiên khách có cả UID và
  đúng biển số, xác nhận khách vãng lai rồi mở cổng.
- Không quét thẻ hoặc quét sau 15 giây: cổng giữ đóng. Xe còn che cảm biến
  không gây chụp/gán thẻ lại; rời cảm biến rồi đến lại mới tạo lượt mới.
- Quét thẻ trước khi xe đến, trong khi AI đang chạy hoặc thẻ từ lượt trước:
  không được gán sang lượt mới. Thẻ đang dùng trong bãi bị từ chối check-in.
- Backend lỗi/AI không đọc được biển: không mở cổng và không cấp ô khách vãng lai.
- Reset khi vùng cảm biến trống: không chụp ảnh. Nếu log `[HC-SR04]` vẫn báo
  2–17 cm khi không có xe, kiểm tra vật nền trước cảm biến, hướng lắp và dây
  ECHO/GND; không thể phân biệt xe với vật nền cho cùng khoảng cách chỉ bằng code.
- Bấm Lấy xe trên tài khoản khách hoặc admin: cổng mở, đợi hơn 5 giây chưa
  đưa xe qua thì vẫn mở. Che cảm biến ổn định rồi đưa xe ra: cổng mới đóng.
  Quét thẻ xe đang ACTIVE lặp lại kiểm tra tương tự; không có ảnh chụp khi lấy xe.

Kiểm tra tự động backend: `cd main_be` rồi `npm test` (mock DB, không đổi dữ liệu thật).
Kiểm tra cầu nối AI: `cd main_AI_Parking` rồi
`python -m unittest discover -s tests -p test_gate_booking.py -v` (mock OCR/HTTP).
Các kiểm tra C++ trong `tests/gate_flow_test.cpp` chạy trực tiếp trên máy với
compiler C++17 để kiểm tra deadline, chu kỳ xe và tràn `millis()`.

Sau khi hoàn tất hoặc hết hạn, camera chỉ nhận lượt mới khi khoảng cách lớn hơn
35 cm ổn định 1 giây, hoặc mất echo liên tục 2 giây. Mẫu nhiễu ngắn và khoảng cách
18–35 cm không làm hệ thống hiểu nhầm rằng xe cũ đã đi rồi.

`HTTP=-11` là timeout đọc, `HTTP=-1` là không kết nối được server. Timeout thăm
dò không còn chặn vòng đo cảm biến; vẫn cần cấu hình IP laptop/server đúng và
server có thể truy cập qua LAN. Các POST check-in không tự lặp khi mất phản hồi
để tránh tạo phiên/gán thẻ hai lần. `[LCD]`, `[FLOW]`, JSON và chi tiết request
chỉ có sau `LOG_DETAIL_ON`.

`tests/generate_host_flow_test.py` tạo chương trình kiểm tra từ chính các hàm
`runGateway`, xử lý RFID và chuyển trạng thái trong firmware, với camera/LCD/servo/HTTP
giả lập. Kiểm tra hồi quy dùng biển `59V179379`, làm mất echo rồi quét thẻ ở
giây thứ ba: request vẫn phải có UID + biển số + `intent=checkin`, và chỉ mở servo
sau phản hồi check-in thành công. Kiểm tra không truy cập board hoặc DB thật.
Kiểm tra còn mô phỏng boot có echo gần liên tục, nhiễu ngắn, lấy xe app/RFID,
giữ cổng mở 20 giây chưa có trigger, không đóng khi xe vẫn che, rồi đóng khi xe
đi hết. Backend test kiểm tra transaction hàng đợi, retry polling và xác nhận.

Chạy toàn bộ kiểm thử firmware trên Windows bằng:

```powershell
powershell -ExecutionPolicy Bypass -File D:\parking\main_gate\gate_controller\tests\run-tests.ps1
```

Cần Python và Visual Studio C++ Build Tools. Các chương trình kiểm thử tạo trong
`%TEMP%`, không truy cập board/DB. Gồm bộ lọc và tràn thời gian; luồng thật với
phần cứng giả; LCD thật với I2C giả; lịch thử lại và bộ nhớ đệm backend; truyền
JPEG thật với socket giả (ghi thiếu, phản hồi thiếu, quá lớn, chunked và timeout).
Kiểm thử trên máy không thay thế thử camera, chất lượng ảnh, LCD và cơ khí servo
trên board sau khi nạp.

## Cấu hình Wi-Fi bằng iPhone

ESP32 cũng tự mở Wi-Fi cấu hình nếu không kết nối được Wi-Fi, hoặc BE (4000)
**hay** AI (8000) không trả health check hợp lệ liên tục ít nhất 60 giây, với
ít nhất 3 lần kiểm tra thất bại. Tác vụ nền kiểm tra GET `/` khoảng mỗi 10 giây
(cộng thời gian chờ mạng); không chụp ảnh hay tạo phiên xe. Một lần timeout hoặc
AI trả “không tìm thấy biển số” không tự kích hoạt portal. Kết nối phục hồi sẽ
xóa chuỗi lỗi. Monitor bắt đầu lại sau mỗi lượt xử lý xe.

Để không reboot khi xe đang qua cổng, chỉ chuyển portal lúc chờ xe/chờ xe rời,
HC-SR04 xác nhận vùng trống và không còn lệnh lấy xe đang xử lý. LCD báo
`Loi ket noi server`, Serial `[CONFIG] BE/AI ...`; ESP32 lưu cờ rồi khởi động lại
vào portal AP-only hiện có, giữ Wi-Fi đến khi lưu cấu hình. Nếu xe đang chắn,
hãy đưa xe ra khỏi cảm biến. Nếu chỉ quên bật BE/AI hoặc firewall chặn, không
nhất thiết IP sai: bật server/mở kết nối LAN, lưu lại IP đúng trong portal.

Thử sau khi nạp: để vùng cảm biến trống và barrier đóng, tắt riêng AI (vẫn giữ
BE chạy), chờ khoảng 1–2 phút: phải thấy Wi-Fi cấu hình. Bật AI lại, kết nối
portal và lưu IP đúng để trở lại hoạt động. Thử tương tự với riêng BE hoặc
IP không tồn tại. Nếu tắt rồi bật lại server trước ngưỡng lỗi, board không
được tự reboot. Khi đang ở portal, server có phục hồi cũng không làm mất
Wi-Fi giữa lúc nhập; board chỉ trở lại chế độ thường sau khi lưu cấu hình.

Giữ BOOT 3 giây khi firmware đang chạy rồi thả. Board khởi động lại vào Wi-Fi mở
`SmartParking_Setup_XXXXXX`. Kết nối bằng iPhone, mở Safari `http://192.168.4.1`,
nhập Wi-Fi 2,4 GHz, mật khẩu và IP laptop chạy server, rồi lưu. Muốn dùng RESET:
giữ BOOT 3 giây để lưu yêu cầu, giữ RESET, thả BOOT trước rồi thả RESET. Nếu
GPIO0 vẫn thấp khi thả RESET, chip vào ROM download và firmware chưa chạy.

Lệnh Serial, baud 115200, gửi kèm newline:
`CONFIG`, `LCD_STATUS`, `LCD_RETRY`, `SERVO_OPEN`, `SERVO_CLOSE`, `SERVO_TEST`,
`HC_DEBUG_ON`, `HC_DEBUG_OFF`, `LOG_DETAIL_ON`, `LOG_DETAIL_OFF`.
