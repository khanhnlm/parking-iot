const express = require('express');
const { pool } = require('../db');
const realtime = require('../realtime');
const { chargeCheckoutWallet } = require('../checkoutWallet');
const { enqueueRetrieve, getEntranceSlot, setEntranceSlot, getLiftPosition, setLiftPosition, slotTarget } = require('../parkCommands');
const { requireAuth, requireAdmin } = require('../auth');
const { toPublicUser } = require('../userUtils');
const { issueRecoveryCode, recoveryRateLimit } = require('../passwordRecovery');

const router = express.Router();
router.use(requireAuth, requireAdmin);

router.post('/users/:id/recovery-code', recoveryRateLimit(30), issueRecoveryCode(pool));

// POST /api/admin/reset-data
// CHỈ dùng cho dev/test và chỉ admin được phép gọi.
router.post('/reset-data', async (req, res) => {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    await client.query('DELETE FROM parking_sessions');
    await client.query('DELETE FROM gate_logs');
    await client.query(`UPDATE parking_slots SET status = 'AVAILABLE'`);
    await client.query('COMMIT');
    realtime.emit('slots:update', {});
    realtime.emit('sessions:update', {});
    res.json({ ok: true });
  } catch (err) {
    await client.query('ROLLBACK');
    console.error(err);
    res.status(500).json({ error: 'Lỗi reset dữ liệu' });
  } finally {
    client.release();
  }
});

// GET /api/admin/users
router.get('/users', async (req, res) => {
  const { rows } = await pool.query(
    `SELECT id, phone_number, full_name, license_plate, wallet_balance, role, is_active, created_at
     FROM users ORDER BY role DESC, created_at DESC`
  );
  res.json(rows.map(toPublicUser));
});

// PATCH /api/admin/users/:id/status { is_active }
router.patch('/users/:id/status', async (req, res) => {
  if (typeof req.body?.is_active !== 'boolean') {
    return res.status(400).json({ error: 'is_active phải là true hoặc false' });
  }
  const target = await pool.query('SELECT * FROM users WHERE id = $1', [req.params.id]);
  if (!target.rows[0]) return res.status(404).json({ error: 'Không tìm thấy người dùng' });
  if (target.rows[0].role === 'ADMIN') {
    return res.status(400).json({ error: 'Không thể khóa tài khoản admin duy nhất' });
  }
  const { rows } = await pool.query(
    'UPDATE users SET is_active = $1 WHERE id = $2 RETURNING *',
    [req.body.is_active, req.params.id]
  );
  res.json(toPublicUser(rows[0]));
});

// POST /api/admin/users/:id/adjust-wallet { amount }
router.post('/users/:id/adjust-wallet', async (req, res) => {
  const amount = Number(req.body?.amount);
  if (!Number.isFinite(amount) || amount === 0) {
    return res.status(400).json({ error: 'Số tiền điều chỉnh không hợp lệ' });
  }
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const result = await client.query('SELECT * FROM users WHERE id = $1 FOR UPDATE', [req.params.id]);
    const user = result.rows[0];
    if (!user) {
      await client.query('ROLLBACK');
      return res.status(404).json({ error: 'Không tìm thấy người dùng' });
    }
    const newBalance = Number(user.wallet_balance) + amount;
    if (newBalance < 0) {
      await client.query('ROLLBACK');
      return res.status(400).json({ error: 'Số dư sau điều chỉnh không được âm' });
    }
    await client.query('UPDATE users SET wallet_balance = $1 WHERE id = $2', [newBalance, user.id]);
    await client.query(
      `INSERT INTO wallet_transactions (user_id, type, amount, balance_after)
       VALUES ($1, 'admin_adjustment', $2, $3)`,
      [user.id, amount, newBalance]
    );
    await client.query('COMMIT');
    res.json({ ...toPublicUser(user), wallet_balance: newBalance });
  } catch (err) {
    await client.query('ROLLBACK');
    console.error(err);
    res.status(500).json({ error: 'Lỗi điều chỉnh số dư' });
  } finally {
    client.release();
  }
});

// PATCH /api/admin/slots/:id/status { status: AVAILABLE|LOCKED }
router.patch('/slots/:id/status', async (req, res) => {
  const status = String(req.body?.status || '').toUpperCase();
  if (!['AVAILABLE', 'LOCKED'].includes(status)) {
    return res.status(400).json({ error: 'Admin chỉ có thể khóa hoặc mở một ô đang trống' });
  }
  const current = await pool.query('SELECT * FROM parking_slots WHERE id = $1', [req.params.id]);
  if (!current.rows[0]) return res.status(404).json({ error: 'Không tìm thấy ô đỗ' });
  if (!['AVAILABLE', 'LOCKED'].includes(current.rows[0].status)) {
    return res.status(409).json({ error: 'Không thể khóa ô đang được đặt hoặc đang có xe' });
  }
  const { rows } = await pool.query(
    'UPDATE parking_slots SET status = $1 WHERE id = $2 RETURNING *',
    [status, req.params.id]
  );
  realtime.emit('slots:update', {});
  res.json(rows[0]);
});

// GET /api/admin/gate-logs
router.get('/gate-logs', async (req, res) => {
  const { rows } = await pool.query(
    `SELECT * FROM gate_logs ORDER BY timestamp DESC LIMIT 200`
  );
  res.json(rows);
});

// POST /api/admin/sessions/:id/checkout
router.post('/sessions/:id/checkout', async (req, res) => {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const result = await client.query(
      `SELECT * FROM parking_sessions
       WHERE id = $1 AND status IN ('ACTIVE', 'PARKING') FOR UPDATE`,
      [req.params.id]
    );
    const session = result.rows[0];
    if (!session) {
      await client.query('ROLLBACK');
      return res.status(404).json({ error: 'Không tìm thấy phiên đang đỗ' });
    }
    const now = new Date();
    const durationMin = session.entry_time ? (now - new Date(session.entry_time)) / 60000 : 0;
    const hours = Math.min(999, Math.max(1, Math.ceil(durationMin / 60)));
    const feeResult = await client.query(`SELECT data FROM settings WHERE key = 'parking_fees'`);
    const feePerHour = Number(feeResult.rows[0]?.data?.oto ?? process.env.DEFAULT_CAR_FEE ?? 20000);
    const totalFee = hours * feePerHour;
    await chargeCheckoutWallet(client, session, totalFee);
    await client.query(
      `UPDATE parking_sessions SET status = 'RETRIEVING', request_time = $1,
       exit_time = NULL, total_fee = $2, action_taken = 'Checkout by Admin' WHERE id = $3`,
      [now, totalFee, session.id]
    );
    const command = await enqueueRetrieve(client, session);
    await client.query('COMMIT');
    realtime.emit('slots:update', {});
    realtime.emit('sessions:update', {});
    res.json({ ok: true, total_fee: totalFee, command_id: command.id });
  } catch (err) {
    await client.query('ROLLBACK');
    if (err.status) return res.status(err.status).json({ error: err.message, ...err.details });
    console.error(err);
    res.status(500).json({ error: 'Lỗi checkout phiên gửi xe' });
  } finally {
    client.release();
  }
});

// POST /api/admin/sessions/:id/cancel
router.post('/sessions/:id/cancel', async (req, res) => {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const result = await client.query(
      `SELECT * FROM parking_sessions WHERE id = $1 AND status = 'BOOKED' FOR UPDATE`,
      [req.params.id]
    );
    const session = result.rows[0];
    if (!session) {
      await client.query('ROLLBACK');
      return res.status(404).json({ error: 'Không tìm thấy đặt chỗ đang chờ' });
    }
    await client.query(
      `UPDATE parking_sessions SET status = 'COMPLETED', exit_time = now(),
       total_fee = 0, action_taken = 'Cancelled by Admin' WHERE id = $1`,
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
    console.error(err);
    res.status(500).json({ error: 'Lỗi hủy đặt chỗ' });
  } finally {
    client.release();
  }
});

// Ô có pallet đang nằm ở cửa vào thang máy (null = cửa vào trống). Chỉ đặt lại
// bằng tay khi dữ liệu lệch với thực tế (vd sau khi thang báo lỗi giữa chừng).
// GET /api/admin/park/entrance
router.get('/park/entrance', async (req, res) => {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const slotCode = await getEntranceSlot(client);
    await client.query('COMMIT');
    res.json({ slot_code: slotCode });
  } catch (err) {
    await client.query('ROLLBACK');
    console.error(err);
    res.status(500).json({ error: 'Không đọc được trạng thái pallet ở cửa vào' });
  } finally {
    client.release();
  }
});

// PUT /api/admin/park/entrance  { slot_code: "1-02" | null }
router.put('/park/entrance', async (req, res) => {
  const raw = req.body?.slot_code;
  const slotCode = raw === null || raw === undefined || raw === '' ? null : String(raw).trim();
  if (slotCode !== null && !slotTarget(slotCode)) {
    return res.status(400).json({ error: 'slot_code không hợp lệ (tầng 1-2, ô 01-04) hoặc null' });
  }
  try {
    await setEntranceSlot(pool, slotCode);
    res.json({ slot_code: slotCode });
  } catch (err) {
    console.error(err);
    res.status(500).json({ error: 'Không lưu được trạng thái pallet ở cửa vào' });
  }
});

// Vi tri thang duoc xac nhan tai moc trao xe/hoan tat gan nhat.
// slot_code null = o cua vao 0.0. Chi dat lai bang tay khi lech thuc te.
// GET /api/admin/park/lift
router.get('/park/lift', async (req, res) => {
  try {
    res.json({ slot_code: await getLiftPosition(pool) });
  } catch (err) {
    console.error(err);
    res.status(500).json({ error: 'Không đọc được vị trí thang' });
  }
});

// PUT /api/admin/park/lift  { slot_code: "1-02" | null }
router.put('/park/lift', async (req, res) => {
  const raw = req.body?.slot_code;
  const slotCode = raw === null || raw === undefined || raw === '' ? null : String(raw).trim();
  if (slotCode !== null && !slotTarget(slotCode)) {
    return res.status(400).json({ error: 'slot_code không hợp lệ (tầng 1-2, ô 01-04) hoặc null = cửa vào' });
  }
  try {
    await setLiftPosition(pool, slotCode);
    res.json({ slot_code: slotCode });
  } catch (err) {
    console.error(err);
    res.status(500).json({ error: 'Không lưu được vị trí thang' });
  }
});

module.exports = router;
