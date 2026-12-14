> Cập nhật: trình tự vận hành hiện tại nằm trong [WORKFLOW_V2.md](WORKFLOW_V2.md). Tài liệu dưới đây ghi lại bản sửa trước.

# Cập nhật luồng ngày 23/10/2026

Phạm vi: các mục 1, 4, 6, 7 được yêu cầu sau báo cáo đối chiếu.

- Bỏ chế độ demo/bỏ qua BLE trong main_controller. Đẩy hoặc thu thất bại dừng chu trình; cờ pallet chưa thu được giữ lại. Lệnh tự động lỗi vẫn giữ khóa fault để kiểm tra trong setting mode.
- Khách app giữ nguyên ô đã cấp khi đặt. RFID và yêu cầu chuẩn bị pallet chọn ô AVAILABLE theo thứ tự mã `1-01` … `1-04`, `2-01` … `2-04`; không ưu tiên vị trí thang, không chuyển đặt chỗ của khách khác.
- Theo xác nhận mới của người dùng, giữ thứ tự **đến 0.0 THẤP → chờ 10 giây → nhặt**.
- Đẩy **20 giây**, thu **22 giây**, áp dụng cả tự động và nút/lệnh test trong setting mode.

## Khi pallet cửa vào không thuộc ô đã cấp

Gọi D là ô đích, H là ô đang thiếu pallet vì pallet được đưa xuống 0.0.
Nếu D khác H, D vẫn có pallet rỗng. STORE thực hiện:

1. Nhặt pallet rỗng D: thấp → đẩy 20s → cao → thu 22s.
2. Thả pallet đó vào H đang khuyết: cao → đẩy 20s → thấp → thu 22s.
3. Đến 0.0 thấp, chờ 10s, nhặt xe rồi thả vào D bằng cùng quy tắc thấp/cao.
4. Kết thúc tại D thấp; không tự đưa pallet khác xuống cửa vào.

Pallet được luân chuyển giữa các ô có cùng cơ cấu. Đặt chỗ của H vẫn giữ nguyên; chỉ pallet rỗng được bổ sung vào vị trí đang khuyết. Backend từ chối nhận xe nếu H báo OCCUPIED/LOCKED hoặc không tồn tại, thay vì đoán một vị trí trống để thả.

Trường `stash_*` của lệnh STORE mang H. Với RETRIEVE, `stash_*` giữ ý nghĩa cũ: cất pallet rỗng cửa vào trước khi lấy xe. Không thay đổi cấu trúc database hoặc giao thức BLE tới pallet_controller.

## Áp dụng và kiểm tra

Cần cập nhật **cả firmware main_controller và backend** trong đợt bảo trì, khi không có lệnh đang chạy/chờ. Nạp main_controller mới trước khi bật backend mới nhận xe: firmware cũ bỏ qua `stash_*` trong STORE nên không thực hiện bước dời pallet rỗng. Các lệnh đã xếp hàng vẫn chứa kế hoạch cũ, cần xử lý xong trước khi chuyển phiên bản.

- `node --test` trong `main_be`: test chọn ô, giữ đặt chỗ, kế hoạch luân chuyển pallet và các route hiện có.
- `main_park/main_controller/tests/run-tests.ps1`: chạy các hàm motor từ source thật với giả lập BLE/chuyển động; kiểm tra không chồng pallet, đúng thấp/cao, mốc 10s, thời gian 20/22s và dừng tại từng bước BLE thất bại.
- `platformio run` trong `main_park/main_controller`: biên dịch firmware ESP32, không nạp thiết bị.

Các vấn đề barrier mở sớm, xác nhận pallet cửa vào sẵn sàng, kết thúc phiên/trả ô sớm và thời điểm hiển thị phí RFID trong báo cáo trước chưa thuộc đợt sửa này. Chưa kiểm thử trên cơ khí thực tế; không coi bộ test host là xác nhận toàn bộ hệ thống vận hành an toàn.
