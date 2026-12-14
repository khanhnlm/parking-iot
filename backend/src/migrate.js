// Chạy: npm run migrate
// Đọc schema.sql và thực thi trên DATABASE_URL hiện tại (idempotent nhờ IF NOT EXISTS).
require('dotenv').config();
const fs = require('fs');
const path = require('path');
const { pool } = require('./db');

async function main() {
  const sql = fs.readFileSync(path.join(__dirname, '..', 'schema.sql'), 'utf8');
  await pool.query(sql);
  console.log('Migrate schema thành công.');
  await pool.end();
}

main().catch((err) => {
  console.error('Migrate thất bại:', err);
  process.exit(1);
});
