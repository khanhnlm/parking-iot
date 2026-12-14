const express = require('express');
const { pool } = require('../db');
const { requireAuth } = require('../auth');
const { nextSessionId } = require('../idgen');
const realtime = require('../realtime');
const { chargeCheckoutWallet } = require('../checkoutWallet');
const { enqueueRetrieve } = require('../parkCommands');

const router = express.Router();

const BOOKING_FEE = Number(process.env.BOOKING_FEE || 20000);
const EXTEND_FEE = Number(process.env.EXTEND_FEE || 10000);
const HOLD_MINUTES = Number(process.env.RESERVATION_HOLD_MINUTES || 30);
const DEFAULT_CAR_FEE = Number(process.env.DEFAULT_CAR_FEE || 20000);

async function getFeePerHour(client = pool) {
  const { rows } = await client.query(`SELECT data FROM settings WHERE key = 'parking_fees'`);
  if (rows[0]) return Number(rows[0].data.oto ?? DEFAULT_CAR_FEE);
  return DEFAULT_CAR_FEE;
}

// GET /api/sessions/active
router.get('/active', requireAuth, async (req, res) => {
  const isAdmin = req.user.role === 'ADMIN';
  const { rows } = await pool.query(
    `SELECT * FROM parking_sessions
     WHERE status IN ('PARKING','ACTIVE','BOOKED','RETRIEVING')
       AND ($1::boolean OR user_id = $2)
     ORDER BY entry_time DESC NULLS LAST`,
    [isAdmin, req.userId]
  );
  res.json(rows);
});

// GET /api/sessions/history?start=&end=
router.get('/history', requireAuth, async (req, res) => {
  const { start, end } = req.query;
  const conditions = [];
  const values = [];
  let i = 1;
  if (req.user.role !== 'ADMIN') {
    conditions.push(`user_id = $${i++}`);
    values.push(req.userId);
  }
  if (start) { conditions.push(`entry_time >= $${i++}`); values.push(new Date(start)); }
  if (end) {
    const endPlus1 = new Date(new Date(end).getTime() + 86400000);
    conditions.push(`entry_time < $${i++}`);
    values.push(endPlus1);
  }
  const where = conditions.length ? `WHERE ${conditions.join(' AND ')}` : '';
  const { rows } = await pool.query(
    `SELECT * FROM parking_sessions ${where} ORDER BY entry_time DESC LIMIT 100`,
    values
  );
  res.json(rows);
});

// POST /api/sessions/reserve  { plate_number }   (đặt chỗ qua app)
router.post('/reserve', requireAuth, async (req, res) => {
  const plateNumber = (req.body?.plate_number || '').trim().toUpperCase();
  if (!plateNumber) return res.status(400).json({ error: 'Biển số xe không hợp lệ' });

  const client = await pool.connect();
  try {
    await client.query('BEGIN');

    const userRes = await client.query('SELECT * FROM users WHERE id = $1 FOR UPDATE', [req.userId]);
    const user = userRes.rows[0];
    if (!user) throw httpError(404, 'Không tìm thấy user');

    const myReservations = await client.query(
      `SELECT COUNT(*)::int AS n FROM parking_sessions WHERE user_id = $1 AND status = 'BOOKED'`,
      [req.userId]
    );
    if (myReservations.rows[0].n >= 2) {
      throw httpError(400, 'Bạn chỉ được đặt tối đa 2 chỗ đỗ xe cùng lúc');
    }

    const dupPlate = await client.query(
      `SELECT 1 FROM parking_sessions WHERE UPPER(plate_number) = $1 AND status IN ('BOOKED','PARKING','ACTIVE','RETRIEVING') LIMIT 1`,
      [plateNumber]
    );
    if (dupPlate.rows.length > 0) {
      throw httpError(400, 'Biển số xe này đã được đặt hoặc đang ở trong bãi!');
    }

    if (Number(user.wallet_balance) < BOOKING_FEE) {
      throw httpError(400, 'INSUFFICIENT_BALANCE');
    }

    const slotRes = await client.query(
      `SELECT * FROM parking_slots WHERE status = 'AVAILABLE' ORDER BY slot_code LIMIT 1 FOR UPDATE SKIP LOCKED`
    );
    const slot = slotRes.rows[0];
    if (!slot) throw httpError(400, 'Không còn chỗ trống!');

    const newBalance = Number(user.wallet_balance) - BOOKING_FEE;
    await client.query('UPDATE users SET wallet_balance = $1 WHERE id = $2', [newBalance, req.userId]);

    const now = new Date();
    const exitTime = new Date(now.getTime() + HOLD_MINUTES * 60000);
    const sessionId = await nextSessionId(client);

    await client.query(
      `INSERT INTO parking_sessions
        (id, user_id, slot_id, plate_number, entry_time, exit_time, total_fee, status, action_taken, slot_code, user_name, user_phone)
       VALUES ($1,$2,$3,$4,$5,$6,$7,'BOOKED','Reserved via App',$8,$9,$10)`,
      [sessionId, req.userId, slot.id, plateNumber, now, exitTime, BOOKING_FEE, slot.slot_code, user.full_name, user.phone_number]
    );

    await client.query(`UPDATE parking_slots SET status = 'RESERVED' WHERE id = $1`, [slot.id]);

    await client.query(
      `INSERT INTO wallet_transactions (user_id, session_id, type, amount, balance_after) VALUES ($1,$2,'booking_fee',$3,$4)`,
      [req.userId, sessionId, -BOOKING_FEE, newBalance]
    );

    await client.query('COMMIT');
    realtime.emit('slots:update', {});
    realtime.emit('sessions:update', {});
    res.status(201).json({ session_id: sessionId, slot_code: slot.slot_code });
  } catch (err) {
    await client.query('ROLLBACK');
    handleError(res, err);
  } finally {
    client.release();
  }
});

// POST /api/sessions/:id/extend  (gia hạn 30 phút, phí EXTEND_FEE)
router.post('/:id/extend', requireAuth, async (req, res) => {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const sessRes = await client.query(
      'SELECT * FROM parking_sessions WHERE id = $1 AND user_id = $2 FOR UPDATE',
      [req.params.id, req.userId]
    );
    const session = sessRes.rows[0];
    if (!session) throw httpError(404, 'Không tìm thấy đặt chỗ');
    if (!session.exit_time) throw httpError(400, 'Đặt chỗ không hợp lệ');
    if (session.status !== 'BOOKED') throw httpError(400, 'Chỉ được gia hạn đặt chỗ chưa check-in');

    const userRes = await client.query('SELECT * FROM users WHERE id = $1 FOR UPDATE', [req.userId]);
    const user = userRes.rows[0];
    if (Number(user.wallet_balance) < EXTEND_FEE) throw httpError(400, 'INSUFFICIENT_BALANCE');

    const newBalance = Number(user.wallet_balance) - EXTEND_FEE;
    const newExitTime = new Date(new Date(session.exit_time).getTime() + HOLD_MINUTES * 60000);
    const newFee = Number(session.total_fee) + EXTEND_FEE;

    await client.query('UPDATE users SET wallet_balance = $1 WHERE id = $2', [newBalance, req.userId]);
    await client.query(
      'UPDATE parking_sessions SET exit_time = $1, total_fee = $2 WHERE id = $3',
      [newExitTime, newFee, session.id]
    );
    await client.query(
      `INSERT INTO wallet_transactions (user_id, session_id, type, amount, balance_after) VALUES ($1,$2,'extend_fee',$3,$4)`,
      [req.userId, session.id, -EXTEND_FEE, newBalance]
    );

    await client.query('COMMIT');
    realtime.emit('sessions:update', {});
    res.json({ ok: true, exit_time: newExitTime, total_fee: newFee });
  } catch (err) {
    await client.query('ROLLBACK');
    handleError(res, err);
  } finally {
    client.release();
  }
});

// POST /api/sessions/:id/cancel
router.post('/:id/cancel', requireAuth, async (req, res) => {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const sessRes = await client.query(
      'SELECT * FROM parking_sessions WHERE id = $1 AND user_id = $2 FOR UPDATE',
      [req.params.id, req.userId]
    );
    const session = sessRes.rows[0];
    if (!session) throw httpError(404, 'Không tìm thấy đặt chỗ');

    if (session.status !== 'BOOKED') throw httpError(400, 'Xe đã vào bãi phải dùng chức năng Lấy xe');

    await client.query(
      `UPDATE parking_sessions SET status = 'COMPLETED', action_taken = 'Cancelled by user', exit_time = now(), total_fee = 0 WHERE id = $1`,
      [session.id]
    );
    if (session.slot_id) {
      await client.query(`UPDATE parking_slots SET status = 'AVAILABLE' WHERE id = $1`, [session.slot_id]);
    }

    await client.query('COMMIT');
    realtime.emit('slots:update', {});
    realtime.emit('sessions:update', {});
    res.json({ ok: true });
  } catch (err) {
    await client.query('ROLLBACK');
    handleError(res, err);
  } finally {
    client.release();
  }
});

// POST /api/sessions/checkout  { plate_number }  (khách app bấm "Lấy xe")
router.post('/checkout', requireAuth, async (req, res) => {
  const plateNumber = (req.body?.plate_number || '').trim().toUpperCase();
  if (!plateNumber) return res.status(400).json({ error: 'Thiếu plate_number' });

  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const sessRes = await client.query(
      `SELECT * FROM parking_sessions
       WHERE UPPER(plate_number) = $1 AND user_id = $2 AND status IN ('ACTIVE', 'PARKING')
       LIMIT 1 FOR UPDATE`,
      [plateNumber, req.userId]
    );
    const session = sessRes.rows[0];
    if (!session) throw httpError(404, `Không tìm thấy xe "${plateNumber}" trong bãi`);

    const now = new Date();
    const durationMin = (now - new Date(session.entry_time)) / 60000;
    const hours = Math.min(999, Math.max(1, Math.ceil(durationMin / 60)));
    const feePerHour = await getFeePerHour(client);
    const totalFee = hours * feePerHour;
    const walletBalance = await chargeCheckoutWallet(client, session, totalFee);

    await client.query(
      `UPDATE parking_sessions SET request_time = $1, exit_time = NULL, total_fee = $2, status = 'RETRIEVING', action_taken = 'Waiting for lift' WHERE id = $3`,
      [now, totalFee, session.id]
    );
    await client.query(
      `INSERT INTO gate_logs (gate_type, detected_plate, session_id, timestamp) VALUES ('EXIT', $1, $2, $3)`,
      [plateNumber, session.id, now]
    );

    const command = await enqueueRetrieve(client, session);
    await client.query('COMMIT');
    realtime.emit('slots:update', {});
    realtime.emit('sessions:update', {});
    res.json({ session_id: session.id, total_fee: totalFee, request_time: now, wallet_balance: walletBalance,
      action: 'wait_lift', command_id: command.id });
  } catch (err) {
    await client.query('ROLLBACK');
    handleError(res, err);
  } finally {
    client.release();
  }
});

// GET /api/sessions/stats  (dashboard)
router.get('/stats', requireAuth, async (req, res) => {
  const slots = await pool.query('SELECT status FROM parking_slots');
  const total = slots.rows.length;
  const available = slots.rows.filter((s) => s.status === 'AVAILABLE').length;
  const occupied = slots.rows.filter((s) => s.status === 'OCCUPIED').length;
  const reserved = slots.rows.filter((s) => s.status === 'RESERVED').length;
  const locked = slots.rows.filter((s) => s.status === 'LOCKED').length;

  const isAdmin = req.user.role === 'ADMIN';
  const active = await pool.query(
    `SELECT COUNT(*)::int AS n FROM parking_sessions
     WHERE status IN ('PARKING','ACTIVE','BOOKED','RETRIEVING') AND ($1::boolean OR user_id = $2)`,
    [isAdmin, req.userId]
  );

  const vietnamNow = new Date(Date.now() + 7 * 3600000);
  const startOfDay = new Date(Date.UTC(vietnamNow.getUTCFullYear(), vietnamNow.getUTCMonth(), vietnamNow.getUTCDate()) - 7 * 3600000);
  const today = await pool.query(
    `SELECT status, total_fee FROM parking_sessions
     WHERE entry_time >= $1 AND ($2::boolean OR user_id = $3)`,
    [startOfDay, isAdmin, req.userId]
  );
  const todayRevenue = today.rows
    .filter((r) => r.status === 'COMPLETED')
    .reduce((sum, r) => sum + Number(r.total_fee || 0), 0);

  res.json({
    totalSlots: total,
    availableSlots: available,
    occupiedSlots: occupied,
    reservedSlots: reserved,
    lockedSlots: locked,
    activeVehicles: active.rows[0].n,
    totalCheckIns: today.rows.length,
    todayRevenue,
    occupancyRate: total > 0 ? ((total - available) / total) * 100 : 0,
  });
});

function httpError(status, message) {
  const err = new Error(message);
  err.status = status;
  return err;
}

function handleError(res, err) {
  if (err.status) return res.status(err.status).json({ error: err.message, ...err.details });
  console.error(err);
  return res.status(500).json({ error: 'Lỗi máy chủ' });
}

module.exports = router;
module.exports.getFeePerHour = getFeePerHour;
