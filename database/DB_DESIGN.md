# Thiết kế Database (PostgreSQL) — tài liệu tham khảo

> File này chỉ là **tài liệu mô tả**. File `.sql` chạy thật (nguồn duy nhất
> `npm run migrate` đọc) nằm ở `main_be/schema.sql`. Nếu 2 tài liệu lệch
> nhau, luôn tin `main_be/schema.sql`, cập nhật lại file này cho khớp.

9 bảng, thiết kế bám theo các field mà app Flutter cũ (Firestore) đã dùng để
không phải sửa lại UI/model khi chuyển sang REST API — chỉ đổi tầng gọi dữ
liệu (Firestore SDK → `ApiService` gọi HTTP).

## Sơ đồ quan hệ (rút gọn)

```
users ──< wallet_transactions
users ──< parking_sessions >── parking_slots ── floors
rfid_cards (độc lập, so khớp bằng rfid_uid = parking_sessions.card_id)
devices ──< gate_logs >── parking_sessions
devices >── devices (parent_device_code, tự tham chiếu)
```

## Chi tiết từng bảng

**users** — tài khoản người dùng app.
`id` (PK, dạng `users_0000`), `phone_number` (unique), `password_hash`,
`full_name`, `license_plate`, `wallet_balance` (>= 0), `created_at`.

**wallet_transactions** — sổ cái ví, KHÔNG có trong app cũ (app cũ chỉ ghi
đè `wallet_balance`). Thêm để có lịch sử nạp/trừ minh bạch.
`id`, `user_id` (FK users), `session_id`, `type` (`topup` / `booking_fee` /
`extend_fee` / `parking_fee` / `refund`), `amount` (dương = cộng, âm = trừ),
`balance_after`, `created_at`.

**rfid_cards** — thẻ RFID phát cho khách vãng lai.
`id`, `rfid_uid` (unique), `is_active`.

**floors** — tầng bãi đỗ. `floor_number` (PK), `description`.

**parking_slots** — ô đỗ. `id` (vd `slot_1-01`), `slot_code` (unique, vd
`1-01` = tầng-số), `floor_number` (FK floors), `status` (`AVAILABLE` /
`RESERVED` / `OCCUPIED` / `LOCKED`).

**devices** — mọi thiết bị phần cứng: ESP32-CAM cổng vào/ra, MCU controller
chính, MCU nâng hạ, MCU đưa xe, barrier. Bảng này CHƯA được app dùng trực
tiếp nhưng đã chuẩn bị sẵn cho khối cơ khí (`main_park`).
`device_code` (PK), `device_type` (`esp32cam_entry` / `esp32cam_exit` /
`mcu_main_controller` / `mcu_lift` / `mcu_shuttle` / `barrier_entry` /
`barrier_exit` / `other`), `parent_device_code` (tự tham chiếu — dùng để
gắn MCU nâng hạ / MCU đưa xe vào dưới MCU controller chính), `status`,
`last_seen_at`.

**parking_sessions** — bảng trung tâm, hợp nhất "đặt chỗ" + "phiên đỗ xe"
thành 1 dòng đi qua các trạng thái `BOOKED` → `ACTIVE` → `COMPLETED` (hoặc
`EXPIRED` nếu quá giờ giữ chỗ mà không vào, hoặc `RETRIEVING` khi đang lấy
xe qua app).
`id` (vd `130926000` = DDMMYY + số thứ tự), `user_id` (FK users, NULL =
khách vãng lai), `card_id` (rfid_uid nếu khách vãng lai), `slot_id` (FK
parking_slots), `plate_number`, `entry_time`, `request_time`, `exit_time`
(vừa là giờ hết hạn giữ chỗ khi BOOKED, vừa là giờ ra khi COMPLETED),
`total_fee`, `status`, `action_taken` (log ngắn, vd "Auto check-in (AI
plate match)"), cộng 3 cột denormalize để app đọc nhanh không cần join:
`slot_code`, `user_name`, `user_phone`.
Ràng buộc quan trọng: **chỉ 1 session ACTIVE/RETRIEVING cho mỗi ô đỗ**
(unique index `uq_sessions_active_slot`).

**gate_logs** — log mọi lượt quét/nhận diện tại cổng (vào lẫn ra).
`id`, `gate_type` (`ENTRY`/`EXIT`), `detected_plate`, `rfid_scanned`,
`image_url`, `device_code` (FK devices), `session_id` (FK
parking_sessions), `timestamp`.

**settings** — key-value dạng JSONB, hiện dùng cho cấu hình phí
(`booking_fee`, `extend_fee`, `default_car_fee`, ...).
`key` (PK), `data` (JSONB).

## Business logic quan trọng cần nhớ khi đọc code backend

- "Đặt chỗ qua app" **trừ tiền ngay lúc đặt** (không phải lúc vào bãi) —
  đây là hành vi giữ nguyên từ app cũ, không phải bug.
- Giữ chỗ (`BOOKED`) tự hết hạn sau `RESERVATION_HOLD_MINUTES` phút (job
  `src/jobs/expireReservations.js`, chạy mỗi 60s) — khả năng này KHÔNG tồn
  tại ở app cũ (trường tồn tại nhưng chưa ai dọn), là phần bổ sung mới.
- AI nhận diện biển số khớp với 1 session `BOOKED` → tự chuyển sang
  `ACTIVE` (check-in tự động, xem `POST /api/gate/plate-detected`) — đây
  cũng là năng lực MỚI so với app cũ (app cũ chỉ có checkout thủ công theo
  biển số).
