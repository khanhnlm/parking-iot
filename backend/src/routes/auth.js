const express = require('express');
const bcrypt = require('bcryptjs');
const { pool } = require('../db');
const { signToken } = require('../auth');
const { nextUserId } = require('../idgen');
const { toPublicUser } = require('../userUtils');
const { resetPassword, recoveryRateLimit } = require('../passwordRecovery');

const router = express.Router();

// Public, but requires the one-time code issued by an authenticated admin.
router.post('/reset-password', recoveryRateLimit(), resetPassword(pool));

// POST /api/auth/register
router.post('/register', async (req, res) => {
  const { phone_number, password, full_name, license_plate } = req.body || {};
  if (!phone_number || !password || !full_name) {
    return res.status(400).json({ error: 'Thiếu phone_number/password/full_name' });
  }
  try {
    const existing = await pool.query('SELECT id FROM users WHERE phone_number = $1', [phone_number]);
    if (existing.rows.length > 0) {
      return res.status(409).json({ error: 'Số điện thoại đã được đăng ký' });
    }
    const passwordHash = await bcrypt.hash(password, 10);
    const id = await nextUserId();
    const { rows } = await pool.query(
      `INSERT INTO users (id, phone_number, password_hash, full_name, license_plate, wallet_balance, role)
       VALUES ($1, $2, $3, $4, $5, 0, 'USER') RETURNING *`,
      [id, phone_number, passwordHash, full_name, license_plate || '']
    );
    const user = rows[0];
    return res.status(201).json({ token: signToken(user), user: toPublicUser(user) });
  } catch (err) {
    console.error(err);
    return res.status(500).json({ error: 'Lỗi đăng ký' });
  }
});

// POST /api/auth/login
router.post('/login', async (req, res) => {
  const { phone_number, password } = req.body || {};
  if (!phone_number || !password) {
    return res.status(400).json({ error: 'Thiếu phone_number/password' });
  }
  try {
    const { rows } = await pool.query('SELECT * FROM users WHERE phone_number = $1', [phone_number]);
    const user = rows[0];
    if (!user) return res.status(401).json({ error: 'Không tìm thấy tài khoản' });
    if (!user.is_active) return res.status(403).json({ error: 'Tài khoản đã bị khóa' });
    const ok = await bcrypt.compare(password, user.password_hash);
    if (!ok) return res.status(401).json({ error: 'Mật khẩu không đúng' });
    return res.json({ token: signToken(user), user: toPublicUser(user) });
  } catch (err) {
    console.error(err);
    return res.status(500).json({ error: 'Lỗi đăng nhập' });
  }
});

module.exports = router;
