// Phien dang "Dang lay xe"/"Dang dua xe vao" ma khong con lenh PENDING nao (lenh bi
// xoa khi main khoi dong lai giua chung) se ket mai -> tra ve ACTIVE de bam "Lay xe" lai.
// Chi dong vao phien KHONG co lenh dang cho, nen an toan khi goi nhieu lan.
const REPAIR_ORPHAN_SESSIONS_SQL =
  `UPDATE parking_sessions s SET status = 'ACTIVE', action_taken = 'Lift command cleared - ready to retry'
   WHERE s.status IN ('RETRIEVING', 'PARKING')
     AND NOT EXISTS (SELECT 1 FROM park_commands pc WHERE pc.session_id = s.id AND pc.status = 'PENDING')`;

async function repairOrphanSessions(db) {
  const result = await db.query(REPAIR_ORPHAN_SESSIONS_SQL);
  if (result.rowCount) console.log(`[park] Tra ${result.rowCount} phien ket ve trang thai dang do (co the bam Lay xe lai)`);
  return result.rowCount || 0;
}

// A retry for the same boot must never delete commands created after its first
// successful reset. Keep receipts in PostgreSQL, including across server restarts.
async function resetStartupQueue(pool, deviceCode, bootId) {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    await client.query('SELECT pg_advisory_xact_lock(hashtext($1))', [`park-startup:${deviceCode}`]);
    const { rows } = await client.query(
      'SELECT deleted_count FROM park_startup_resets WHERE device_code = $1 AND boot_id = $2',
      [deviceCode, bootId]);
    let deletedCount = rows[0]?.deleted_count;
    if (deletedCount === undefined) {
      const deleted = await client.query(
        "DELETE FROM park_commands WHERE device_code = $1 AND status = 'PENDING'", [deviceCode]);
      deletedCount = deleted.rowCount;
      await client.query(
        'INSERT INTO park_startup_resets (device_code, boot_id, deleted_count) VALUES ($1, $2, $3)',
        [deviceCode, bootId, deletedCount]);
    }
    await repairOrphanSessions(client);
    await client.query('COMMIT');
    return { ok: true, device_code: deviceCode, boot_id: bootId, deleted_count: deletedCount };
  } catch (err) {
    await client.query('ROLLBACK');
    throw err;
  } finally {
    client.release();
  }
}

module.exports = { resetStartupQueue, repairOrphanSessions };
