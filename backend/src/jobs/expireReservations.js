// Job nền: mỗi phút kiểm tra các đặt chỗ (status=BOOKED) đã quá giờ giữ chỗ
// (exit_time < now) mà khách chưa tới -> tự huỷ, trả ô đỗ về AVAILABLE.
// Đây là phần app Flutter cũ CHƯA làm (có field hết hạn nhưng không có gì
// tự động dọn dẹp).
const { pool } = require('../db');
const realtime = require('../realtime');

async function expireStaleReservations() {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const { rows } = await client.query(
      `SELECT * FROM parking_sessions WHERE status = 'BOOKED' AND exit_time < now() FOR UPDATE`
    );
    for (const session of rows) {
      await client.query(
        `UPDATE parking_sessions SET status = 'EXPIRED', action_taken = 'Expired (no-show)' WHERE id = $1`,
        [session.id]
      );
      if (session.slot_id) {
        await client.query(`UPDATE parking_slots SET status = 'AVAILABLE' WHERE id = $1`, [session.slot_id]);
      }
    }
    await client.query('COMMIT');
    if (rows.length > 0) {
      console.log(`Đã tự hết hạn ${rows.length} đặt chỗ quá giờ.`);
      realtime.emit('slots:update', {});
      realtime.emit('sessions:update', {});
    }
  } catch (err) {
    await client.query('ROLLBACK');
    console.error('Lỗi job expireStaleReservations:', err);
  } finally {
    client.release();
  }
}

function start() {
  setInterval(expireStaleReservations, 60 * 1000);
}

module.exports = { start, expireStaleReservations };
