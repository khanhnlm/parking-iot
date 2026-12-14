const express = require('express');
const { pool } = require('../db');
const { requestPrefetch } = require('../parkCommands');
const { resetStartupQueue } = require('../parkStartup');
const { exchangeVehicle, completeWorkflow } = require('../parkWorkflow');
const realtime = require('../realtime');

const router = express.Router();

// Same conventions as gate.js: ESP32 HTTPClient is more stable with a closed
// connection, and polling responses must never be cached.
router.use((req, res, next) => {
  res.set('Connection', 'close');
  res.set('Cache-Control', 'no-store');
  next();
});

// Diagnostic snapshot, not a heartbeat or proof of the physical lift position.
router.get('/status', async (req, res) => {
  const device = String(req.query.device_code || '').trim();
  if (!device || device.length > 50) return res.status(400).json({ error: 'Thiếu device_code' });
  try {
    const { rows } = await pool.query(
      `SELECT id, command_type, slot_code, status, phase, error_code, created_at, completed_at
       FROM park_commands WHERE device_code = $1 ORDER BY id DESC LIMIT 1`, [device]);
    res.json({ device_code: device, last_command: rows[0] || null });
  } catch (err) { res.status(500).json({ error: 'Không đọc được trạng thái lệnh' }); }
});

// Called once per controller boot, before polling. The same boot_id is reused
// after a timeout so retries cannot erase newly queued commands.
router.post('/startup/reset', async (req, res) => {
  const deviceCode = req.body?.device_code;
  const bootId = req.body?.boot_id;
  if (typeof deviceCode !== 'string' || !deviceCode.trim() || deviceCode.length > 50 ||
      deviceCode !== deviceCode.trim() || typeof bootId !== 'string' || !/^[0-9a-f]{32}$/.test(bootId)) {
    return res.status(400).json({ error: 'device_code hoặc boot_id không hợp lệ' });
  }
  try {
    res.json(await resetStartupQueue(pool, deviceCode, bootId));
  } catch (err) {
    console.error('Lỗi xóa lệnh tồn khi khởi động:', err);
    res.status(500).json({ error: 'Chưa xóa được lệnh tồn, thiết bị cần thử lại trước khi chạy' });
  }
});

// Polling does not consume a command; the controller acknowledges via /complete
// after the lift and turntable reached the target.
router.get('/command', async (req, res) => {
  if (req.query.workflow_version !== '2') return res.status(426).json({ error: 'Cần firmware khối nâng workflow 2' });
  const deviceCode = String(req.query.device_code || '').trim();
  if (!deviceCode || deviceCode.length > 50) return res.status(400).json({ error: 'Thiếu device_code' });
  try {
    const { rows } = await pool.query(
      `SELECT id, command_type, slot_code, target_floor, target_angle, workflow_version
       FROM park_commands
       WHERE device_code = $1 AND status = 'PENDING' AND workflow_version = 2 ORDER BY id LIMIT 1`, [deviceCode]);
    const cmd = rows[0];
    res.json(cmd ? {
      action: 'move', command_id: String(cmd.id), command_type: cmd.command_type,
      slot_code: cmd.slot_code, target_floor: Number(cmd.target_floor), target_angle: Number(cmd.target_angle),
      workflow_version: cmd.workflow_version
    } : { action: 'none' });
  } catch (err) {
    console.error('Lỗi đọc lệnh bãi xe:', err);
    res.status(500).json({ error: 'Không đọc được lệnh bãi xe' });
  }
});

// Both requests are transactional and idempotent, scoped to the controller.
for (const stage of ['exchange', 'complete']) {
  router.post(`/command/:id/${stage}`, async (req, res) => {
    const device = req.body?.device_code;
    const ok = req.body?.ok;
    const error = req.body?.error_code;
    if (!/^\d{1,19}$/.test(req.params.id) || typeof device !== 'string' || !device.trim() || device.length > 50 ||
        (stage === 'complete' && typeof ok !== 'boolean') ||
        (error !== undefined && (typeof error !== 'string' || !/^[A-Z0-9_]{1,64}$/.test(error)))) {
      return res.status(400).json({ error: 'Lệnh không hợp lệ' });
    }
    let client;
    try {
      client = await pool.connect();
      await client.query('BEGIN');
      const result = stage === 'exchange'
        ? await exchangeVehicle(client, req.params.id, device)
        : await completeWorkflow(client, req.params.id, device, ok, error);
      await client.query('COMMIT');
      res.json(result);
      if (stage === 'complete') {
        realtime.emit('slots:update', {});
        realtime.emit('sessions:update', {});
      }
    } catch (err) {
      if (client) await client.query('ROLLBACK');
      res.status(err.status || 500).json({ error: err.message });
    } finally { if (client) client.release(); }
  });
}

// Cam bien HC-SR04 o cong vua thay xe toi (truoc khi chup anh nhan dien): neu
// cua vao chua co pallet thi cho thang di lay pallet o trong thap nhat xuong som.
// Goi lap lai (xe dung lau, thu lai mang) chi tao toi da 1 lenh.
// POST /api/park/prefetch  { device_code? }
router.post('/prefetch', async (req, res) => {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const result = await requestPrefetch(client);
    await client.query('COMMIT');
    if (result.action === 'prefetch') console.log(`[park] Xe toi cong - lay pallet o ${result.slot_code} xuong cua vao`);
    res.json(result);
  } catch (err) {
    await client.query('ROLLBACK');
    console.error('Lỗi tạo lệnh lấy pallet:', err);
    res.status(500).json({ error: 'Không tạo được lệnh lấy pallet' });
  } finally {
    client.release();
  }
});

module.exports = router;
