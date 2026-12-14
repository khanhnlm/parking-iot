# main_park — khối cơ khí bãi đỗ xe

- `main_controller`: ESP32 (esp32dev) điều khiển thang nâng, bàn xoay **và xi lanh pallet**, nhận lệnh từ backend qua Wi-Fi.
- Không còn board pallet riêng (ESP32-C3) và không còn ESP-NOW/BLE. Code cũ chuyển vào `D:\parking\old\main_park\` (`pallet_controller`, `shared_espnow`, `shared_ble`, `mx1508_test`).

## Xi lanh pallet (xi lanh điện 5V, có công tắc hành trình)

| Chân xi lanh | Nối vào |
|---|---|
| `+` | 5V nguồn ngoài |
| `-` (2 chân) | GND nguồn ngoài (chung GND với ESP32) |
| `S+` | **GPIO32** của ESP32 main |
| `S-` | GND của ESP32 main |

Điều khiển theo mức: **GPIO32 = 0 → đẩy ra**, **GPIO32 = 1 → thu vào** (`ACTUATOR_EXTEND_LEVEL` trong `pinmap.h`).
Xi lanh tự dừng ở công tắc hành trình; main giữ mức và chờ **5 s** (`PARK_EXTEND_S` / `PARK_RETRACT_S` trong `park_coordinates.h`) rồi mới làm bước tiếp.
Trạng thái ra/vào được lưu flash; khi khởi động main xuất lại đúng mức đã lưu nên xi lanh không tự chạy.

Xem [COMMANDS.md](COMMANDS.md) để thao tác Serial và [WORKFLOW_V2.md](WORKFLOW_V2.md) để xem trình tự vận hành.
