// Sinh ID theo đúng format mà app Flutter cũ đã dùng khi còn ghi thẳng vào
// Firestore, để dữ liệu cũ (nếu import lại) và các màn hình hiển thị ID vẫn
// nhất quán.
const { pool } = require('./db');

// users_0000, users_0001, ...
async function nextUserId(client = pool) {
  const { rows } = await client.query(
    `SELECT id FROM users WHERE id LIKE 'users\\_%' ORDER BY id DESC LIMIT 1`
  );
  let next = 0;
  if (rows.length > 0) {
    const num = parseInt(rows[0].id.slice(6), 10);
    if (!Number.isNaN(num)) next = num + 1;
  }
  return `users_${String(next).padStart(4, '0')}`;
}

// parking_sessions: DDMMYY + số thứ tự trong ngày (3 chữ số), vd 130926000
async function nextSessionId(client = pool) {
  const now = new Date();
  const dd = String(now.getDate()).padStart(2, '0');
  const mm = String(now.getMonth() + 1).padStart(2, '0');
  const yy = String(now.getFullYear() % 100).padStart(2, '0');
  const prefix = `${dd}${mm}${yy}`;

  const { rows } = await client.query(
    `SELECT id FROM parking_sessions WHERE id LIKE $1 ORDER BY id DESC LIMIT 1`,
    [`${prefix}%`]
  );
  let next = 0;
  if (rows.length > 0 && rows[0].id.length >= 9) {
    const num = parseInt(rows[0].id.slice(6, 9), 10);
    if (!Number.isNaN(num)) next = num + 1;
  }
  return `${prefix}${String(next).padStart(3, '0')}`;
}

module.exports = { nextUserId, nextSessionId };
