const express = require('express');
const { chargeCheckoutWallet } = require('../checkoutWallet');
const { pool } = require('../db');
const { nextSessionId } = require('../idgen');
const realtime = require('../realtime');
const { ensureDevice } = require('../deviceUtils');
const { assignCheckinSlot, enqueueStore, enqueueRetrieve } = require('../parkCommands');

const router = express.Router();
const DEFAULT_CAR_FEE = Number(process.env.DEFAULT_CAR_FEE || 20000);

async function getFeePerHour(client) {
  const { rows } = await client.query(`SELECT data FROM settings WHERE key = 'parking_fees'`);
  if (rows[0]) return Number(rows[0].data.oto ?? DEFAULT_CAR_FEE);
  return DEFAULT_CAR_FEE;
}

// ESP32 HTTPClient hoat dong on dinh hon khi moi request ket thuc bang mot
// ket noi dong, thay vi giu keep-alive sau khi da tra JSON.
router.use((req, res, next) => {
  res.set('Connection', 'close');
  next();
});

// Read-only count for the entrance LCD. RESERVED/OCCUPIED/LOCKED are not
// available for another vehicle; polling this endpoint never initializes slots.
router.get('/status', async (req, res) => {
  try {
    const { rows } = await pool.query(
      `SELECT COUNT(*)::int AS total_slots,
              COUNT(*) FILTER (WHERE status = 'AVAILABLE')::int AS available_slots
       FROM parking_slots`
    );
    res.set('Cache-Control', 'no-store');
    res.json(rows[0]);
  } catch (err) {
    console.error('Loi lay so o do:', err);
    res.status(500).json({ error: 'Không lấy được số ô đỗ' });
  }
});

// Polling does not consume a command. The ESP acknowledges after the car has
// triggered HC-SR04, cleared the sensor and the barrier has closed.
router.get('/exit-command', async (req, res) => {
  if (req.query.workflow_version !== '2') return res.status(426).json({ error: 'Cần firmware khối cổng workflow 2' });
  const deviceCode = String(req.query.device_code || '').trim();
  if (!deviceCode || deviceCode.length > 50) return res.status(400).json({ error: 'Thiếu device_code' });
  try {
    const { rows } = await pool.query(
      `SELECT gc.id, gc.plate_number, gc.customer_type, gc.event_type, ps.total_fee
       FROM gate_commands gc
       JOIN parking_sessions ps ON ps.id = gc.session_id
       JOIN park_commands pc ON pc.id = gc.park_command_id
       WHERE gc.device_code = $1 AND gc.status = 'PENDING' AND pc.status = 'PENDING'
         AND pc.workflow_version = 2 AND pc.phase = 'EXCHANGE' ORDER BY gc.id LIMIT 1`, [deviceCode]);
    res.set('Cache-Control', 'no-store');
    res.json(rows[0] ? { action: 'open_barrier', command_id: String(rows[0].id), event_type: rows[0].event_type,
      plate_number: rows[0].plate_number, customer_type: rows[0].customer_type,
      total_fee: rows[0].total_fee == null ? null : Number(rows[0].total_fee) } : { action: 'none' });
  } catch (err) {
    console.error('Lỗi đọc lệnh lấy xe:', err);
    res.status(500).json({ error: 'Không đọc được lệnh lấy xe' });
  }
});

// Acknowledged only after the servo has reached OPEN. Sensor handling stays
// local; this durable timestamp starts the minimum vehicle-transfer dwell.
router.post('/exit-command/:id/opened', async (req, res) => {
  const device = req.body?.device_code;
  if (!/^\d{1,19}$/.test(req.params.id) || typeof device !== 'string' || !device.trim()) {
    return res.status(400).json({ error: 'Lệnh không hợp lệ' });
  }
  try {
    const { rows } = await pool.query(
      `UPDATE gate_commands gc SET opened_at = COALESCE(gc.opened_at, now())
       FROM park_commands pc WHERE gc.id = $1 AND gc.device_code = $2
         AND pc.id = gc.park_command_id
         AND (gc.opened_at IS NOT NULL OR (pc.status = 'PENDING' AND pc.phase = 'EXCHANGE'))
       RETURNING gc.id`, [req.params.id, device]);
    if (!rows[0]) return res.status(404).json({ error: 'Lệnh cổng không còn hiệu lực' });
    res.json({ ok: true, command_id: String(rows[0].id) });
  } catch (err) { res.status(500).json({ error: 'Chưa xác nhận được cổng mở' }); }
});

router.post('/exit-command/:id/complete', async (req, res) => {
  const deviceCode = String(req.body?.device_code || '').trim();
  if (!/^\d{1,19}$/.test(req.params.id) || !deviceCode) return res.status(400).json({ error: 'Lệnh không hợp lệ' });
  try {
    const { rows } = await pool.query(
      `UPDATE gate_commands SET status = 'COMPLETED', completed_at = COALESCE(completed_at, now())
       WHERE id = $1 AND device_code = $2 AND opened_at IS NOT NULL RETURNING id`, [req.params.id, deviceCode]);
    if (!rows[0]) return res.status(404).json({ error: 'Không tìm thấy lệnh của thiết bị' });
    res.json({ ok: true, command_id: String(rows[0].id) });
  } catch (err) {
    console.error('Lỗi xác nhận xe đã ra:', err);
    res.status(500).json({ error: 'Không xác nhận được lệnh' });
  }
});

// ESP32 chi truy cap cong backend 4000. Backend nhan anh JPEG va chuyen noi bo
// sang AI server tren localhost:8000, tranh phu thuoc firewall cho cong 8000.
router.post(
  '/detect-image',
  express.raw({ type: ['image/jpeg', 'application/octet-stream'], limit: '10mb' }),
  async (req, res) => {
    if (!Buffer.isBuffer(req.body) || req.body.length < 1000) {
      return res.status(400).json({ status: 'error', message: 'Anh khong hop le' });
    }

    try {
      const deviceCode = String(req.query?.device_code || '').trim();
      const query = deviceCode ? `?device_code=${encodeURIComponent(deviceCode)}` : '';
      const aiResponse = await fetch(`http://127.0.0.1:8000/api/detect${query}`, {
        method: 'POST',
        headers: { 'Content-Type': 'image/jpeg' },
        body: req.body,
        signal: AbortSignal.timeout(60000)
      });
      const responseBody = Buffer.from(await aiResponse.arrayBuffer());
      res.status(aiResponse.status);
      res.type(aiResponse.headers.get('content-type') || 'application/json');
      return res.send(responseBody);
    } catch (err) {
      console.error('Loi chuyen anh sang AI server:', err);
      return res.status(502).json({
        status: 'error',
        message: 'Khong ket noi duoc AI server'
      });
    }
  }
);

// POST /api/gate/rfid-scan
//   Lan 1: { rfid_uid, device_code? }
//     - Neu the dang ACTIVE: checkout ngay.
//     - Neu chua ACTIVE: tra action=await_plate, chua cap o. Camera duoc
//       HC-SR04 kich hoat rieng; RFID khong yeu cau chup them.
//   Lan 2: { rfid_uid, plate_number, image_url?, device_code? }
//     - Tao phien khach vang lai voi bien so AI vua nhan dien.
// Thay thế cho việc ESP32-S3 ghi thẳng vào Firestore collection
// "rfid_scans_queue" + app Flutter lắng nghe và tự xử lý. Giờ ESP32 gọi
// thẳng endpoint này, xử lý xong ngay trên server, có gì thay đổi thì
// realtime.emit('sessions:update') để app cập nhật UI.
router.post('/rfid-scan', async (req, res) => {
  const rfidUid = (req.body?.rfid_uid || '').trim().toUpperCase();
  const plateNumber = String(req.body?.plate_number || '')
    .trim()
    .toUpperCase()
    .replace(/[^A-Z0-9]/g, '');
  const imageUrl = String(req.body?.image_url || '').trim().slice(0, 255);
  const checkinOnly = req.body?.intent === 'checkin';
  if (!rfidUid) return res.status(400).json({ error: 'Thiếu rfid_uid' });
  if (checkinOnly && (plateNumber.length < 4 || plateNumber.length > 15)) {
    return res.status(400).json({ action: 'reject', error: 'Thiếu biển số hợp lệ để check-in' });
  }

  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    await ensureDevice(client, req.body?.device_code);

    // 1. Thẻ đang có phiên ACTIVE: lần quét này là checkout.
    const activeRes = await client.query(
      `SELECT * FROM parking_sessions
       WHERE card_id = $1 AND status IN ('PARKING','ACTIVE','RETRIEVING')
       ORDER BY entry_time DESC LIMIT 1 FOR UPDATE`,
      [rfidUid]
    );
    if (activeRes.rows.length > 0) {
      const existing = activeRes.rows[0];
      if (existing.status === 'PARKING' || existing.status === 'RETRIEVING') {
        if (checkinOnly && (existing.status !== 'PARKING' ||
            String(existing.plate_number).replace(/[^A-Z0-9]/gi, '').toUpperCase() !== plateNumber)) {
          await client.query('COMMIT');
          return res.status(409).json({ action: 'reject', error: 'Thẻ đang được sử dụng' });
        }
        await client.query('COMMIT');
        return res.json({ action: 'wait_lift', event: existing.status === 'PARKING' ? 'checkin' : 'checkout',
          session_id: existing.id, slot_code: existing.slot_code, total_fee: existing.total_fee });
      }

      // A guest scan (or a retry after a lost check-in response) must never
      // turn into checkout and free the slot of a car already in the lot.
      if (checkinOnly) {
        await client.query('COMMIT');
        return res.status(409).json({
          action: 'reject',
          error: 'Thẻ đang được sử dụng trong bãi, vui lòng dùng thẻ khác'
        });
      }
      const session = activeRes.rows[0];
      const now = new Date();
      const durationMin = (now - new Date(session.entry_time)) / 60000;
      const hours = Math.min(999, Math.max(1, Math.ceil(durationMin / 60)));
      const feePerHour = await getFeePerHour(client);
      const totalFee = hours * feePerHour;
      await chargeCheckoutWallet(client, session, totalFee);

      await client.query(
        `UPDATE parking_sessions
         SET request_time = $1, exit_time = NULL, total_fee = $2,
             status = 'RETRIEVING', action_taken = 'Checkout (RFID Guest)'
         WHERE id = $3`,
        [now, totalFee, session.id]
      );
      await client.query(
        `INSERT INTO gate_logs
          (gate_type, detected_plate, rfid_scanned, device_code, session_id, timestamp)
         VALUES ('EXIT', $1, $2, $3, $4, $5)`,
        [session.plate_number, rfidUid, req.body?.device_code || null, session.id, now]
      );

      const command = await enqueueRetrieve(client, session, { gateDeviceCode: req.body?.device_code });
      await client.query('COMMIT');
      res.json({
        action: 'wait_lift',
        event: 'checkout',
        command_id: String(command.id),
        plate_number: session.plate_number,
        session_id: session.id,
        slot_code: session.slot_code,
        total_fee: totalFee,
        request_time: now
      });
      setImmediate(() => {
        realtime.emit('slots:update', {});
        realtime.emit('sessions:update', {});
      });
      return;
    }

    // 2. Thẻ chưa có phiên ACTIVE: yêu cầu firmware chụp + nhận diện biển số
    // trước. Chưa cấp ô ở request này để không tạo phiên GUEST_<UID> giả.
    if (!plateNumber) {
      await client.query('COMMIT');
      return res.json({
        action: 'await_plate',
        event: 'checkin_pending',
        message: 'Chờ biển số đã chụp bởi HC-SR04 để check-in'
      });
    }

    if (plateNumber.length < 4 || plateNumber.length > 15) {
      await client.query('COMMIT');
      return res.status(400).json({
        action: 'reject',
        error: 'Biển số nhận diện không hợp lệ'
      });
    }

    // Không cho hai thẻ khác nhau cùng nhận một xe đang ở trong bãi.
    const plateInUseRes = await client.query(
      `SELECT id, card_id FROM parking_sessions
       WHERE REGEXP_REPLACE(UPPER(plate_number), '[^A-Z0-9]', '', 'g') = $1
         AND status IN ('PARKING','ACTIVE','RETRIEVING')
       ORDER BY entry_time DESC LIMIT 1 FOR UPDATE`,
      [plateNumber]
    );
    if (plateInUseRes.rows.length > 0) {
      await client.query('COMMIT');
      return res.status(409).json({
        action: 'reject',
        error: `Xe ${plateNumber} đã có trong bãi`
      });
    }

    // 3. Đã có biển số: check-in và cấp ô trống thấp nhất.
    const { slot } = await assignCheckinSlot(client, null);
    if (!slot) {
      await client.query('COMMIT');
      return res.status(400).json({ error: 'Hết chỗ đỗ', action: 'reject' });
    }

    await client.query(`UPDATE parking_slots SET status = 'OCCUPIED' WHERE id = $1`, [slot.id]);

    const sessionId = await nextSessionId(client);
    const now = new Date();
    await client.query(
      `INSERT INTO parking_sessions
        (id, card_id, plate_number, slot_id, entry_time, status, action_taken, slot_code)
       VALUES ($1,$2,$3,$4,$5,'PARKING','Check-in (RFID Guest)',$6)`,
      [sessionId, rfidUid, plateNumber, slot.id, now, slot.slot_code]
    );
    await client.query(
      `INSERT INTO gate_logs
        (gate_type, detected_plate, rfid_scanned, image_url, device_code, session_id, timestamp)
       VALUES ('ENTRY', $1, $2, $3, $4, $5, $6)`,
      [plateNumber, rfidUid, imageUrl, req.body?.device_code || null, sessionId, now]
    );
    await enqueueStore(client, { id: sessionId, slot_id: slot.id, slot_code: slot.slot_code }, { gateDeviceCode: req.body?.device_code });

    await client.query('COMMIT');
    res.status(201).json({
      action: 'wait_lift',
      event: 'checkin',
      session_id: sessionId,
      slot_code: slot.slot_code,
      plate_number: plateNumber
    });
    setImmediate(() => {
      realtime.emit('slots:update', {});
      realtime.emit('sessions:update', {});
    });
  } catch (err) {
    await client.query('ROLLBACK');
    if (err.status) return res.status(err.status).json({ action: 'reject', error: err.message, ...err.details });
    console.error(err);
    res.status(500).json({ error: 'Lỗi xử lý quét thẻ RFID' });
  } finally {
    client.release();
  }
});

// POST /api/gate/plate-detected  { plate_number, device_code?, image_url? }
// Endpoint MỚI — nhận kết quả từ AI server (server_trigger_ai.py) khi
// ESP32-CAM chụp được biển số tại cổng. Đây chính là bước "so khớp biển số
// với đặt chỗ trên app" mà thiết kế ban đầu yêu cầu nhưng app Flutter cũ
// chưa nối tới (app cũ chỉ có checkout thủ công theo biển số, chưa có
// check-in tự động).
router.post('/plate-detected', async (req, res) => {
  const plateNumber = String(req.body?.plate_number || '').trim().toUpperCase()
    .replace(/[^A-Z0-9]/g, '');
  if (!plateNumber) return res.status(400).json({ error: 'Thiếu plate_number' });

  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    await ensureDevice(client, req.body?.device_code);

    const bookedRes = await client.query(
      `SELECT * FROM parking_sessions
       WHERE REGEXP_REPLACE(UPPER(plate_number), '[^A-Z0-9]', '', 'g') = $1
         AND status IN ('BOOKED','PARKING') LIMIT 1 FOR UPDATE`,
      [plateNumber]
    );
    const booked = bookedRes.rows[0];

    if (!booked) {
      // Không khớp đặt chỗ nào -> khách vãng lai, log lại và trả về để
      // nhân viên xử lý cấp thẻ RFID (theo đúng luồng vãng lai đã thiết kế).
      await client.query(
        `INSERT INTO gate_logs (gate_type, detected_plate, image_url, device_code, timestamp)
         VALUES ('ENTRY', $1, $2, $3, now())`,
        [plateNumber, req.body?.image_url || '', req.body?.device_code || null]
      );
      await client.query('COMMIT');
      return res.json({ matched: false, message: 'Không khớp đặt chỗ nào — cần nhân viên cấp thẻ RFID' });
    }

    if (booked.status === 'PARKING') {
      await client.query('COMMIT');
      return res.json({ matched: true, action: 'wait_lift', session_id: booked.id, slot_code: booked.slot_code });
    }

    // Giữ nguyên ô đã cấp lúc đặt app; bố trí lại pallet rỗng nếu cần.
    const { slot } = await assignCheckinSlot(client, booked);
    const now = new Date();
    await client.query(
      `UPDATE parking_sessions SET status = 'PARKING', entry_time = $1, exit_time = NULL, action_taken = 'Auto check-in (AI plate match)',
         slot_id = $3, slot_code = $4 WHERE id = $2`,
      [now, booked.id, slot.id, slot.slot_code]
    );
    await client.query(`UPDATE parking_slots SET status = 'OCCUPIED' WHERE id = $1`, [slot.id]);
    await client.query(
      `INSERT INTO gate_logs (gate_type, detected_plate, image_url, device_code, session_id, timestamp)
       VALUES ('ENTRY', $1, $2, $3, $4, $5)`,
      [plateNumber, req.body?.image_url || '', req.body?.device_code || null, booked.id, now]
    );
    await enqueueStore(client, { id: booked.id, slot_id: slot.id, slot_code: slot.slot_code }, { gateDeviceCode: req.body?.device_code });

    await client.query('COMMIT');
    realtime.emit('slots:update', {});
    realtime.emit('sessions:update', {});
    res.json({ matched: true, action: 'wait_lift', session_id: booked.id, slot_code: slot.slot_code });
  } catch (err) {
    await client.query('ROLLBACK');
    console.error(err);
    if (err.status) return res.status(err.status).json({ action: 'reject', error: err.message });
    res.status(500).json({ error: 'Lỗi xử lý biển số nhận diện' });
  } finally {
    client.release();
  }
});

module.exports = router;
