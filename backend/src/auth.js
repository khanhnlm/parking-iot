const jwt = require('jsonwebtoken');
const { pool } = require('./db');

function signToken(user) {
  return jwt.sign({ sub: user.id, phone: user.phone_number, role: user.role, v: user.auth_version ?? 0 }, process.env.JWT_SECRET, {
    expiresIn: '30d',
  });
}

async function requireAuth(req, res, next) {
  const header = req.headers.authorization || '';
  const token = header.startsWith('Bearer ') ? header.slice(7) : null;
  if (!token) return res.status(401).json({ error: 'Thiếu token đăng nhập' });
  try {
    const payload = jwt.verify(token, process.env.JWT_SECRET);
    const { rows } = await pool.query(
      'SELECT id, phone_number, role, is_active, auth_version FROM users WHERE id = $1',
      [payload.sub]
    );
    const user = rows[0];
    if (!user) return res.status(401).json({ error: 'Tài khoản không còn tồn tại' });
    if (!user.is_active) return res.status(403).json({ error: 'Tài khoản đã bị khóa' });
    if ((payload.v ?? 0) !== (user.auth_version ?? 0)) {
      return res.status(401).json({ error: 'Mật khẩu đã được đặt lại. Vui lòng đăng nhập lại.' });
    }
    req.userId = user.id;
    req.user = user;
    next();
  } catch (err) {
    return res.status(401).json({ error: 'Token không hợp lệ hoặc đã hết hạn' });
  }
}

function requireAdmin(req, res, next) {
  if (req.user?.role !== 'ADMIN') {
    return res.status(403).json({ error: 'Chỉ tài khoản admin được phép thực hiện thao tác này' });
  }
  next();
}

module.exports = { signToken, requireAuth, requireAdmin };
