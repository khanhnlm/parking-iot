const express = require('express');
const bcrypt = require('bcryptjs');
const { pool } = require('../db');
const { requireAuth } = require('../auth');
const { toPublicUser } = require('../userUtils');

const router = express.Router();
router.use(requireAuth);

// GET /api/users/me
router.get('/me', async (req, res) => {
  const { rows } = await pool.query('SELECT * FROM users WHERE id = $1', [req.userId]);
  if (!rows[0]) return res.status(404).json({ error: 'Không tìm thấy user' });
  res.json(toPublicUser(rows[0]));
});

// PATCH /api/users/me  { full_name?, license_plate? }
router.patch('/me', async (req, res) => {
  const { full_name, license_plate } = req.body || {};
  const fields = [];
  const values = [];
  let i = 1;
  if (full_name !== undefined) { fields.push(`full_name = $${i++}`); values.push(full_name); }
  if (license_plate !== undefined) { fields.push(`license_plate = $${i++}`); values.push(license_plate); }
  if (fields.length === 0) return res.status(400).json({ error: 'Không có gì để cập nhật' });
  values.push(req.userId);
  const { rows } = await pool.query(
    `UPDATE users SET ${fields.join(', ')} WHERE id = $${i} RETURNING *`,
    values
  );
  res.json(toPublicUser(rows[0]));
});

// POST /api/users/me/change-password { current_password, new_password }
router.post('/me/change-password', async (req, res) => {
  const { current_password, new_password } = req.body || {};
  if (!current_password || !new_password) {
    return res.status(400).json({ error: 'Thiếu current_password/new_password' });
  }
  const { rows } = await pool.query('SELECT * FROM users WHERE id = $1', [req.userId]);
  const user = rows[0];
  const ok = await bcrypt.compare(current_password, user.password_hash);
  if (!ok) return res.status(401).json({ error: 'Mật khẩu hiện tại không đúng' });
  if (new_password.length < 6) {
    return res.status(400).json({ error: 'Mật khẩu mới quá yếu (tối thiểu 6 ký tự)' });
  }
  const newHash = await bcrypt.hash(new_password, 10);
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    // A reset may have changed the password while bcrypt was checking it.
    const updated = await client.query(
      'UPDATE users SET password_hash = $1 WHERE id = $2 AND password_hash = $3 RETURNING id',
      [newHash, req.userId, user.password_hash]
    );
    if (!updated.rows[0]) {
      await client.query('ROLLBACK');
      return res.status(409).json({ error: 'Mật khẩu đã thay đổi. Vui lòng đăng nhập lại.' });
    }
    await client.query('DELETE FROM password_resets WHERE user_id = $1', [req.userId]);
    await client.query('COMMIT');
    res.json({ ok: true });
  } catch (err) {
    try { await client.query('ROLLBACK'); } catch (_) { /* Connection already lost. */ }
    console.error('Đổi mật khẩu thất bại:', err.code || err.name);
    res.status(500).json({ error: 'Không thể đổi mật khẩu. Vui lòng thử lại.' });
  } finally {
    client.release();
  }
});

// POST /api/users/me/topup { amount }
router.post('/me/topup', async (req, res) => {
  const amount = Number(req.body?.amount);
  if (!Number.isFinite(amount) || amount <= 0) return res.status(400).json({ error: 'amount không hợp lệ' });

  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const { rows } = await client.query('SELECT * FROM users WHERE id = $1 FOR UPDATE', [req.userId]);
    const user = rows[0];
    const newBalance = Number(user.wallet_balance) + amount;
    await client.query('UPDATE users SET wallet_balance = $1 WHERE id = $2', [newBalance, req.userId]);
    await client.query(
      `INSERT INTO wallet_transactions (user_id, type, amount, balance_after) VALUES ($1, 'topup', $2, $3)`,
      [req.userId, amount, newBalance]
    );
    await client.query('COMMIT');
    res.json({ wallet_balance: newBalance });
  } catch (err) {
    await client.query('ROLLBACK');
    console.error(err);
    res.status(500).json({ error: 'Lỗi nạp tiền' });
  } finally {
    client.release();
  }
});

module.exports = router;
