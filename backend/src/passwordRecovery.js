const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const bcrypt = require('bcryptjs');

async function ensurePasswordRecoverySchema(pool) {
  await pool.query(fs.readFileSync(path.join(__dirname, '..', 'migrations', 'password_resets.sql'), 'utf8'));
}

const invalidCode = 'Số điện thoại hoặc mã khôi phục không hợp lệ, đã hết hạn hoặc đã dùng. Liên hệ admin để cấp mã mới.';

function hashCode(code) {
  return crypto.createHash('sha256').update(code).digest('hex');
}

async function rollbackAfterError(client) {
  if (!client) return;
  try {
    await client.query('ROLLBACK');
  } catch (err) {
    console.error('Rollback khôi phục mật khẩu thất bại:', err.code || err.name);
  }
}

// Per-process IP/account throttling, in addition to the durable five-try limit.
function recoveryRateLimit(limit = 20, windowMs = 15 * 60 * 1000, now = Date.now) {
  const buckets = new Map();
  return (req, res, next) => {
    const time = now();
    for (const [key, bucket] of buckets) {
      if (bucket.expires <= time) buckets.delete(key);
    }
    const key = req.userId || req.ip;
    let bucket = buckets.get(key);
    if (!bucket) {
      if (buckets.size >= 10000) {
        return res.status(429).json({ error: 'Quá nhiều yêu cầu. Vui lòng thử lại sau.' });
      }
      bucket = { count: 0, expires: time + windowMs };
      buckets.set(key, bucket);
    }
    bucket.count += 1;
    if (bucket.count > limit) {
      res.set('Retry-After', String(Math.ceil((bucket.expires - time) / 1000)));
      return res.status(429).json({ error: 'Quá nhiều yêu cầu. Vui lòng thử lại sau.' });
    }
    next();
  };
}

function issueRecoveryCode(pool) {
  return async (req, res) => {
    res.set('Cache-Control', 'no-store');
    let client;
    try {
      client = await pool.connect();
      await client.query('BEGIN');
      const { rows } = await client.query('SELECT id, role, is_active FROM users WHERE id = $1 FOR UPDATE', [req.params.id]);
      const user = rows[0];
      if (!user || user.role === 'ADMIN' || !user.is_active) {
        await client.query('ROLLBACK');
        return res.status(400).json({ error: 'Chỉ cấp mã cho tài khoản người dùng đang hoạt động.' });
      }
      const code = crypto.randomBytes(8).toString('hex').toUpperCase();
      const result = await client.query(
        `INSERT INTO password_resets (user_id, code_hash, issued_by, expires_at)
         VALUES ($1, $2, $3, now() + interval '15 minutes')
         ON CONFLICT (user_id) DO UPDATE SET code_hash = EXCLUDED.code_hash,
           issued_by = EXCLUDED.issued_by, expires_at = EXCLUDED.expires_at,
           attempts = 0, used_at = NULL, created_at = now()
         RETURNING expires_at`,
        [user.id, hashCode(code), req.userId]
      );
      await client.query('COMMIT');
      return res.json({ recovery_code: code.match(/.{4}/g).join('-'), expires_at: result.rows[0].expires_at });
    } catch (err) {
      await rollbackAfterError(client);
      console.error('Cấp mã khôi phục thất bại:', err.code || err.name);
      return res.status(500).json({ error: 'Không thể cấp mã khôi phục. Vui lòng thử lại.' });
    } finally {
      if (client) client.release();
    }
  };
}

function resetPassword(pool) {
  return async (req, res) => {
    res.set('Cache-Control', 'no-store');
    const { phone_number, recovery_code, new_password } = req.body || {};
    if (typeof phone_number !== 'string' || !/^\d{8,15}$/.test(phone_number.trim()) ||
        typeof recovery_code !== 'string' || recovery_code.length > 64 ||
        typeof new_password !== 'string') {
      return res.status(400).json({ error: 'Vui lòng nhập số điện thoại, mã khôi phục và mật khẩu mới.' });
    }
    if (new_password.length < 8 || Buffer.byteLength(new_password, 'utf8') > 72) {
      return res.status(400).json({ error: 'Mật khẩu mới cần ít nhất 8 ký tự và không vượt quá 72 byte.' });
    }
    const code = recovery_code.replace(/[-\s]/g, '').toUpperCase();
    let client;
    try {
      client = await pool.connect();
      await client.query('BEGIN');
      // Always lock the user before the code, including when admin replaces it.
      const { rows } = await client.query(
        'SELECT id, role, is_active FROM users WHERE phone_number = $1 FOR UPDATE', [phone_number.trim()]
      );
      const user = rows[0];
      if (!user || user.role === 'ADMIN' || !user.is_active) {
        await client.query('ROLLBACK');
        return res.status(401).json({ error: invalidCode });
      }
      const result = await client.query(
        `SELECT code_hash FROM password_resets WHERE user_id = $1
         AND used_at IS NULL AND expires_at > clock_timestamp() AND attempts < 5 FOR UPDATE`, [user.id]
      );
      const recovery = result.rows[0];
      if (!recovery) {
        await client.query('ROLLBACK');
        return res.status(401).json({ error: invalidCode });
      }
      if (!/^[A-F0-9]{16}$/.test(code) || !crypto.timingSafeEqual(
        Buffer.from(hashCode(code), 'hex'), Buffer.from(recovery.code_hash, 'hex')
      )) {
        await client.query('UPDATE password_resets SET attempts = attempts + 1 WHERE user_id = $1', [user.id]);
        await client.query('COMMIT');
        return res.status(401).json({ error: invalidCode });
      }
      const passwordHash = await bcrypt.hash(new_password, 10);
      // Recheck expiry after hashing: a code cannot succeed after its deadline.
      const consumed = await client.query(
        `UPDATE password_resets SET used_at = clock_timestamp() WHERE user_id = $1
         AND expires_at > clock_timestamp() RETURNING user_id`, [user.id]
      );
      if (!consumed.rows[0]) {
        await client.query('ROLLBACK');
        return res.status(401).json({ error: invalidCode });
      }
      await client.query(
        'UPDATE users SET password_hash = $1, auth_version = auth_version + 1 WHERE id = $2', [passwordHash, user.id]
      );
      await client.query('COMMIT');
      return res.json({ ok: true });
    } catch (err) {
      await rollbackAfterError(client);
      console.error('Đặt lại mật khẩu thất bại:', err.code || err.name);
      return res.status(500).json({ error: 'Không thể đặt lại mật khẩu. Vui lòng thử lại.' });
    } finally {
      if (client) client.release();
    }
  };
}

module.exports = { ensurePasswordRecoverySchema, recoveryRateLimit, issueRecoveryCode, resetPassword };
