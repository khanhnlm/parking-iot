// Tự động đăng ký thiết bị lần đầu thấy device_code (ESP32-CAM/RFID reader
// gửi lên) để không bị chặn bởi khóa ngoại gate_logs.device_code khi chưa có
// ai khai báo thiết bị đó trước qua một API quản trị riêng (chưa cần thiết ở
// giai đoạn này).
async function ensureDevice(client, deviceCode) {
  if (!deviceCode) return;
  await client.query(
    `INSERT INTO devices (device_code, status, last_seen_at) VALUES ($1, 'online', now())
     ON CONFLICT (device_code) DO UPDATE SET status = 'online', last_seen_at = now()`,
    [deviceCode]
  );
}

module.exports = { ensureDevice };
