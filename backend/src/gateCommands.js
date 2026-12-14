const fs = require('fs');
const path = require('path');

async function ensureGateCommandSchema(pool) {
  await pool.query(fs.readFileSync(path.join(__dirname, '..', 'migrations', 'gate_commands.sql'), 'utf8'));
}

// Called inside the same transaction as checkout: never lose the open command
// after charging/completing a session, even if the HTTP response is lost.
async function enqueueExit(client, session, customerType, deviceCode) {
  const target = deviceCode || process.env.GATE_EXIT_DEVICE_CODE || 'GATE-ENTRY-1';
  const { rows } = await client.query(
    `INSERT INTO gate_commands (session_id, device_code, plate_number, customer_type)
     VALUES ($1,$2,$3,$4)
     ON CONFLICT (session_id, event_type) DO UPDATE SET session_id = EXCLUDED.session_id
     RETURNING id, device_code`,
    [session.id, target, session.plate_number, customerType]
  );
  return rows[0];
}

module.exports = { ensureGateCommandSchema, enqueueExit };
