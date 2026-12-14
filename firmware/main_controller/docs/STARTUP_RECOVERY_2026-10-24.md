> Cập nhật: trình tự vận hành hiện tại nằm trong [WORKFLOW_V2.md](WORKFLOW_V2.md). Tài liệu dưới đây ghi lại bản sửa trước.

# Xóa lệnh tồn khi khởi động và chạy pallet liên tục

## Nguyên nhân đã xác định

- C3 trước đây mặc định chạy 50 ms, nghỉ 450 ms. Cấu hình lưu trong LittleFS nên chỉ đổi thời gian lệnh trên ESP32 không tắt nhịp này.
- ESP32 tự poll lệnh PENDING khi có Wi-Fi. Trong lần kiểm tra database đã thấy các lệnh tồn #33 RETRIEVE, #34 STORE, #35 PREFETCH; #33 tạo từ 08/10. Đây là bằng chứng có hàng đợi cũ, không phải xác nhận từ Serial rằng một lệnh cụ thể đã gây lần chuyển động người dùng quan sát.
- Giật ngắn lúc vừa cấp điện là hiện tượng cần kiểm tra riêng. Code dùng L298N IN1=GPIO6, IN2=GPIO7, ENA gắn jumper luôn bật. Firmware chỉ kiểm soát GPIO sau khi bắt đầu chạy; chưa đo tín hiệu lúc reset để kết luận nguyên nhân điện.

## Thay đổi

1. ESP32 khối nâng bắt đầu đứng yên, chưa poll lệnh cơ khí. Khi có Wi-Fi, gửi `POST /api/park/startup/reset` với `device_code` và mã ngẫu nhiên `boot_id` riêng cho lần khởi động đó. Không có thao tác chạy về 0.0 hoặc tự thu pallet khi boot.
2. Backend xóa **tất cả lệnh PENDING của đúng thiết bị** trong `park_commands` (STORE, RETRIEVE, PREFETCH, bao gồm các bước pallet đi kèm). Giữ lịch sử COMPLETED/FAILED và lệnh của thiết bị khác. Mốc xóa là khi backend thực hiện yêu cầu: lệnh tạo trong lúc board chưa kết nối cũng bị xóa nếu đã tồn tại tại mốc này.
3. Backend lưu biên nhận vào `park_startup_resets` cùng giao dịch với việc xóa. Gửi lại cùng `boot_id` chỉ trả biên nhận, không xóa lệnh mới. Biên nhận được giữ qua cả lần backend khởi động lại; không tự dọn bảng này. Khi firmware nhận HTTP 200 và JSON khớp thiết bị/mã boot, máy chuyển sang nhận lệnh mới bình thường. Mất mạng, lỗi backend, thiếu endpoint hoặc phản hồi sai thì vẫn đứng yên và thử lại sau 3/6/12 giây. Kết nối lại Wi-Fi trong cùng lần chạy không xóa lần nữa. Bỏ cơ chế Serial `queue allow` của bản trước.
4. C3 mặc định chạy liên tục. Cấu hình cũ được chuyển một lần sang liên tục, giữ các thông số khác. Nếu người vận hành sau đó chủ động dùng `n<on> <off>`/`pn<on> <off>`, cấu hình mới vẫn được lưu qua reset; `n0`/`pn0` tắt nhịp.
5. Bỏ hẳn đoạn tùy chọn chạy thu bù khi boot. Đặt đầu ra GPIO/duty PWM về 0 trước khi bật chế độ output/gắn LEDC. Những thao tác này không bảo đảm ngăn xung điện xuất hiện trước firmware.

## Áp dụng

**Cập nhật và khởi động lại backend trước**, sau đó nạp **ESP32 khối nâng**. Backend tự chạy migration bổ sung bảng biên nhận khi khởi động qua `src/server.js`; không cần xóa lệnh bằng SQL thủ công. Không chạy thêm backend thứ hai trên cùng cổng nếu tiến trình cũ vẫn hoạt động.

```powershell
Set-Location D:\parking\main_be
npm start
```

Nếu chưa nạp bản sửa chạy liên tục của đợt trước, nạp thêm **ESP32-C3 cơ cấu trượt**. Nếu đã nạp bản đó, thay đổi xóa hàng đợi lần này không cần nạp lại C3. Khối cổng ESP32-S3 không thay đổi.

PowerShell, thay cổng COM theo thiết bị thật (cổng C3 chưa được xác định):

```powershell
$pio = "C:\Users\hung2\.platformio\penv\Scripts\platformio.exe"
& $pio device list
& $pio run -d D:\parking\main_park\main_controller -e esp32dev -t upload --upload-port COM_ESP32
& $pio run -d D:\parking\main_park\pallet_controller -e esp32-c3-devkitm-1 -t upload --upload-port COM_C3
```

Mở Serial của khối nâng, 115200 baud. Log thành công: `[net] Da xoa N lenh ton. Dung yen cho lenh moi; khong tu ve 0.0.` Khi chưa xóa được, log `Chua xac nhan xoa lenh ton` và máy tiếp tục chờ. Reset lại ESP32 sẽ tạo một mã boot mới và xóa các lệnh đang chờ tại thời điểm đó.

Việc xóa hàng đợi không tự đổi trạng thái phiên xe, ô đỗ, vị trí pallet hoặc lệnh barrier. Nếu ngắt điện giữa một chu trình, cần đối chiếu các trạng thái này với thực tế trước khi vận hành tiếp. Lỗi cơ khí đã lưu vẫn được giữ; reset không tự xóa lỗi hoặc xác lập lại tọa độ. Chỉ reset riêng C3 không yêu cầu backend xóa hàng đợi; cơ chế này chạy khi **ESP32 khối nâng** khởi động.

## Cú giật lúc cấp nguồn

Nếu vẫn giật trước khi có log firmware, kiểm tra mức IN1/IN2 và ENA khi reset/cấp nguồn, GND chung và nguồn motor. Thiết kế giữ ENA ở LOW bằng phần cứng khi MCU reset là cách khóa cầu H độc lập với tín hiệu điều khiển. Muốn áp dụng cần thay cách nối jumper/ENA và bổ sung điều khiển phù hợp; chưa đổi dây hoặc chỉ định chân ENA mới trong đợt sửa này.

[Datasheet ST L298, mô tả Enable A/B](https://www.st.com/resource/en/datasheet/l298.pdf) xác nhận mức LOW của enable vô hiệu hóa cầu H. Nguyên nhân điện cụ thể trên mô hình vẫn cần đo để xác nhận.

## Kiểm thử

- Host test motor: thứ tự nhặt/thả, không chồng pallet, chờ 10s sau khi đến 0.0, đẩy 20s/thu 22s và dừng khi BLE lỗi.
- Host test lấy hàm HTTP/reset/poll từ source thật: chưa xác nhận thì không poll/dispatch, lỗi mạng/404/500/JSON sai không mở khóa, giữ mã boot qua retry, không tự phát lệnh chuyển động sau reset, nhận lệnh mới bình thường, reboot yêu cầu mã mới.
- Backend HTTP test kiểm tra đầu vào, giao dịch, phạm vi xóa và lỗi kết nối. PostgreSQL test trên bảng TEMP kiểm tra xóa mọi loại lệnh tồn, giữ thiết bị khác/lịch sử, retry giữ lệnh mới, retry mã boot cũ sau boot mới và rollback khi ghi biên nhận lỗi. Không xóa hàng đợi thật trong quá trình kiểm thử.
- Host test C3 dùng các hàm từ source thật: boot không gọi chạy motor, chuyển cấu hình cũ một lần, chạy liên tục đủ 20/22s, cấu hình chủ động đặt được giữ sau reset.
- Build PlatformIO ESP32 và ESP32-C3 thành công ở đợt sửa chạy liên tục; bản thay đổi startup tiếp theo được build lại ESP32. Chưa nạp board hoặc chạy thử cơ khí.
