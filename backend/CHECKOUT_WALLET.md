# Thanh toán ví trước khi lấy xe

Khách app bấm **Lấy xe**: server tính phí theo số giờ làm tròn lên và đơn giá
hiện tại, khóa phiên đang ACTIVE và dòng ví trong transaction. Phí đặt chỗ và
gia hạn vẫn là các khoản riêng; phí gửi xe được ghi ledger `parking_fee`.

Nếu ví không đủ, trả HTTP 402 với `code=INSUFFICIENT_CHECKOUT_BALANCE`,
`required_topup`, `wallet_balance`, `total_fee` và thông báo tiếng Việt.
Ví dụ phí 40.000đ, ví 10.000đ: “Bạn phải nạp thêm 30.000đ để lấy được xe.”
Không trừ ví, không kết thúc phiên, không giải phóng ô và không tạo lệnh lấy xe.
Nếu dữ liệu cũ có ví âm, khoản âm cũng được cộng vào số tiền cần nạp.

App hiện hộp thoại **Nạp tiền**, điền sẵn khoản còn thiếu, cho phép nạp số tiền
nguyên từ 1đ. Sau khi nạp, khách bấm **Lấy xe** lại. Phí được tính lại tại thời
điểm đó, nên có thể tăng nếu đã bước sang giờ gửi tiếp theo. Server trừ phí và
tạo lệnh lấy xe trong cùng transaction; lỗi tạo lệnh sẽ rollback cả khoản trừ.

Quy tắc cũng áp dụng khi admin lấy xe hộ hoặc phiên gắn tài khoản được checkout
bằng RFID. Khách vãng lai không có tài khoản vẫn dùng cách thanh toán tại cổng.
Hủy/gia hạn đặt chỗ chỉ áp dụng cho phiên BOOKED, không dùng để giải phóng xe ACTIVE.

Database hiện có ràng buộc ví không âm; tính năng này báo khoản thiếu lúc lấy xe,
không tạo tác vụ tự trừ ví liên tục trong lúc đỗ và không cần migration.
Màn hình nạp tiền tiếp tục dùng API nạp ví của dự án, chưa bổ sung thanh toán
thật qua MoMo/ngân hàng.

Khởi động lại backend và app sau khi cập nhật. Không cần nạp ESP32.
Kiểm thử backend dùng `npm test`; app dùng
`flutter test test/checkout_payment_test.dart` (HTTP và nạp tiền giả lập).

## Giờ và phí đang đỗ

App hiển thị thời gian Việt Nam UTC+7, trong khi database tiếp tục lưu TIMESTAMPTZ
và API trả timestamp có múi giờ. Khi check-in đặt chỗ, backend xóa `exit_time`
(hạn giữ chỗ cũ). App cũng bỏ qua giá trị đó với các phiên ACTIVE/RETRIEVING cũ;
không cần chỉnh ngày giờ đã lưu hoặc chuyển lại múi giờ trong database.

Thẻ xe và chi tiết lịch sử cập nhật thời gian/phí tạm tính mỗi 30 giây. Phí tạm
tính dùng đơn giá `oto` đã tải, làm tròn lên từng giờ và giới hạn 999 giờ như
checkout hiện tại. Phí được chốt ở backend khi lấy xe; xem màn hình không trừ ví.
Kiểm thử hiển thị UTC+7, đỗ qua ngày, deadline cũ và phí theo giờ:
`flutter test test/parking_time_test.dart`.
