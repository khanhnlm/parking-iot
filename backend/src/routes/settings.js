const express = require('express');
const { pool } = require('../db');
const { requireAuth, requireAdmin } = require('../auth');

const router = express.Router();
const DEFAULT_CAR_FEE = Number(process.env.DEFAULT_CAR_FEE || 20000);

// GET /api/settings/fees
router.get('/fees', async (req, res) => {
  const { rows } = await pool.query(`SELECT data FROM settings WHERE key = 'parking_fees'`);
  res.json(rows[0]?.data || { oto: DEFAULT_CAR_FEE });
});

// PUT /api/settings/fees  { oto: number }
router.put('/fees', requireAuth, requireAdmin, async (req, res) => {
  const data = req.body || {};
  const fee = Number(data.oto);
  if (!Number.isFinite(fee) || fee < 0) {
    return res.status(400).json({ error: 'Mức phí không hợp lệ' });
  }
  await pool.query(
    `INSERT INTO settings (key, data) VALUES ('parking_fees', $1)
     ON CONFLICT (key) DO UPDATE SET data = settings.data || EXCLUDED.data`,
    [JSON.stringify(data)]
  );
  res.json({ ok: true });
});

module.exports = router;
