const express = require('express');
const { pool } = require('../db');

const router = express.Router();

// Tang 0 cua thang may la cua vao, khong de xe: chi tang 1, 2 co o do.
const ZONES = (process.env.ZONES || '1,2').split(',');
const SLOTS_PER_ZONE = Number(process.env.SLOTS_PER_ZONE || 4);

// Khởi tạo ô đỗ nếu bảng đang trống hoặc lệch cấu hình (giống initializeSlots() cũ)
async function ensureSlotsInitialized() {
  const { rows } = await pool.query('SELECT COUNT(*)::int AS n FROM parking_slots');
  const expectedTotal = ZONES.length * SLOTS_PER_ZONE;
  if (rows[0].n === expectedTotal) return;

  for (const zone of ZONES) {
    await pool.query(
      `INSERT INTO floors (floor_number, description) VALUES ($1, $2) ON CONFLICT DO NOTHING`,
      [Number(zone) || 0, `Tầng ${zone}`]
    );
  }

  await pool.query('DELETE FROM parking_slots');
  for (const zone of ZONES) {
    for (let i = 1; i <= SLOTS_PER_ZONE; i++) {
      const code = `${zone}-${String(i).padStart(2, '0')}`;
      await pool.query(
        `INSERT INTO parking_slots (id, slot_code, floor_number, status)
         VALUES ($1, $2, $3, 'AVAILABLE') ON CONFLICT (id) DO NOTHING`,
        [`slot_${code}`, code, Number(zone) || null]
      );
    }
  }
}

// GET /api/slots
router.get('/', async (req, res) => {
  await ensureSlotsInitialized();
  const { rows } = await pool.query('SELECT * FROM parking_slots ORDER BY slot_code');
  res.json(rows);
});

module.exports = router;
module.exports.ensureSlotsInitialized = ensureSlotsInitialized;
