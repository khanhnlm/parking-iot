require('dotenv').config();
const bcrypt = require('bcryptjs');
const { pool } = require('./db');
const { nextUserId } = require('./idgen');

async function main() {
  const phone = String(process.env.ADMIN_PHONE || '').trim();
  const password = String(process.env.ADMIN_PASSWORD || '');
  const fullName = String(process.env.ADMIN_FULL_NAME || 'Quản trị viên').trim();
  if (!phone || password.length < 8) {
    throw new Error('Hãy đặt ADMIN_PHONE và ADMIN_PASSWORD (tối thiểu 8 ký tự) trong file .env');
  }

  const existingAdmin = await pool.query(`SELECT id, phone_number FROM users WHERE role = 'ADMIN'`);
  const samePhone = await pool.query(`SELECT * FROM users WHERE phone_number = $1`, [phone]);
  if (existingAdmin.rows.length > 0 && existingAdmin.rows[0].phone_number !== phone) {
    throw new Error(`Hệ thống đã có admin ${existingAdmin.rows[0].phone_number}; không tạo admin thứ hai`);
  }

  const passwordHash = await bcrypt.hash(password, 10);
  let user;
  if (samePhone.rows[0]) {
    const { rows } = await pool.query(
      `UPDATE users SET role = 'ADMIN', password_hash = $1, full_name = $2, is_active = TRUE
       WHERE phone_number = $3 RETURNING *`,
      [passwordHash, fullName, phone]
    );
    user = rows[0];
  } else {
    const id = await nextUserId();
    const { rows } = await pool.query(
      `INSERT INTO users (id, phone_number, password_hash, full_name, role, is_active)
       VALUES ($1, $2, $3, $4, 'ADMIN', TRUE) RETURNING *`,
      [id, phone, passwordHash, fullName]
    );
    user = rows[0];
  }
  console.log(`Tài khoản admin đã sẵn sàng: ${user.phone_number}`);
}

main()
  .catch((err) => {
    console.error('Tạo admin thất bại:', err.message);
    process.exitCode = 1;
  })
  .finally(() => pool.end());
