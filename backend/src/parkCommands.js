const fs = require('fs');
const path = require('path');

// Must match PARK_FLOOR_COUNT / PARK_ANGLE_COUNT in main_park/main_controller/src/config_store.h.
const PARK_FLOOR_COUNT = 3;
const PARK_ANGLE_COUNT = 4;

// Actual confirmed position only. Each slot keeps its own pallet.
const ENTRANCE_KEY = 'park_entrance_pallet';
const LIFT_KEY = 'park_lift_position';

function parkDeviceCode() {
  return process.env.PARK_DEVICE_CODE || 'PARK-MAIN-1';
}

async function ensureParkCommandSchema(pool) {
  await pool.query(fs.readFileSync(path.join(__dirname, '..', 'migrations', 'park_commands.sql'), 'utf8'));
  await pool.query(fs.readFileSync(path.join(__dirname, '..', 'migrations', 'park_workflow_v2.sql'), 'utf8'));
}

// The only place a slot_code ("<floor>-<number>", e.g. "2-03") becomes firmware
// indices. Firmware floor 0 / angle 0 is the entrance, not a parking slot, so
// slots live on floors 1..2: floor = <floor>, angle = <number>-1 (0..3 = 0/90/180/270 deg).
// Out-of-range -> null.
function slotTarget(slotCode) {
  const match = /^(\d+)-(\d+)$/.exec(String(slotCode || '').trim());
  if (!match) return null;
  const targetFloor = Number(match[1]);
  const targetAngle = Number(match[2]) - 1;
  if (targetFloor < 1 || targetFloor >= PARK_FLOOR_COUNT) return null;
  if (targetAngle < 0 || targetAngle >= PARK_ANGLE_COUNT) return null;
  return { target_floor: targetFloor, target_angle: targetAngle };
}

async function setEntranceSlot(client, slotCode) {
  await client.query(
    `INSERT INTO settings (key, data) VALUES ($1, $2)
     ON CONFLICT (key) DO UPDATE SET data = EXCLUDED.data`,
    [ENTRANCE_KEY, { slot_code: slotCode || null }]
  );
}

// Read the last confirmed entrance pallet. Fresh installations start empty.
// This value is diagnostic; command planning always uses the assigned slot.
async function getEntranceSlot(client) {
  const { rows } = await client.query(`SELECT data FROM settings WHERE key = $1 FOR UPDATE`, [ENTRANCE_KEY]);
  if (rows[0]) {
    const code = rows[0].data?.slot_code;
    return slotTarget(code) ? code : null;
  }
  const initial = String(process.env.PARK_INITIAL_ENTRANCE_SLOT ?? 'none').trim();
  const code = slotTarget(initial) ? initial : null;
  await setEntranceSlot(client, code);
  return code;
}

async function setLiftPosition(client, slotCode) {
  await client.query(
    `INSERT INTO settings (key, data) VALUES ($1, $2)
     ON CONFLICT (key) DO UPDATE SET data = EXCLUDED.data`,
    [LIFT_KEY, { slot_code: slotCode || null }]
  );
}

// null = thang o cua vao 0.0 (ca khi chua tung luu).
async function getLiftPosition(client) {
  const { rows } = await client.query(`SELECT data FROM settings WHERE key = $1`, [LIFT_KEY]);
  const code = rows[0]?.data?.slot_code;
  return slotTarget(code) ? code : null;
}

async function lockSlotByCode(client, slotCode) {
  const { rows } = await client.query(`SELECT * FROM parking_slots WHERE slot_code = $1 FOR UPDATE`, [slotCode]);
  return rows[0] || null;
}

async function firstAvailableSlot(client, excludeIds = []) {
  const { rows } = await client.query(
    `SELECT * FROM parking_slots WHERE status = 'AVAILABLE' AND NOT (id = ANY($1::text[]))
     ORDER BY slot_code LIMIT 1 FOR UPDATE SKIP LOCKED`,
    [excludeIds]
  );
  return rows[0] || null;
}

// App keeps the reserved slot; walk-ins receive the lowest available slot.
// No speculative writes to pallet/lift position when queuing work.
async function assignCheckinSlot(client, booked) {
  const slot = booked
    ? await lockSlotByCode(client, booked.slot_code)
    : await firstAvailableSlot(client);
  if (booked && (!slot || slot.id !== booked.slot_id || slot.status !== 'RESERVED')) {
    throw Object.assign(new Error('Ô đặt trước không còn hợp lệ'), { status: 409 });
  }
  return { slot };
}

async function insertCommand(client, session, commandType, { gateDeviceCode } = {}) {
  const target = slotTarget(session.slot_code);
  if (!target || !session.id) {
    throw Object.assign(new Error('Phiên xe hoặc ô đỗ không hợp lệ'), { status: 409 });
  }
  const { rows } = await client.query(
    `INSERT INTO park_commands
       (session_id, device_code, command_type, slot_code, target_floor, target_angle,
        workflow_version, gate_device_code)
     VALUES ($1,$2,$3,$4,$5,$6,2,$7)
     ON CONFLICT (session_id, command_type) DO UPDATE SET device_code = EXCLUDED.device_code, slot_code = EXCLUDED.slot_code, target_floor = EXCLUDED.target_floor, target_angle = EXCLUDED.target_angle, gate_device_code = EXCLUDED.gate_device_code, status = 'PENDING', phase = 'QUEUED', error_code = NULL, completed_at = NULL, created_at = now()
     RETURNING id, status`,
    [session.id, parkDeviceCode(), commandType, session.slot_code, target.target_floor, target.target_angle,
      gateDeviceCode || process.env.GATE_EXIT_DEVICE_CODE || 'GATE-ENTRY-1']);
  return rows[0];
}

async function enqueueStore(client, session, options = {}) {
  return insertCommand(client, session, 'STORE', options);
}
async function enqueueRetrieve(client, session, options = {}) {
  return insertCommand(client, session, 'RETRIEVE', options);
}
// Compatibility with older gate firmware: detecting a car alone never moves a pallet.
async function requestPrefetch() {
  return { action: 'none', reason: 'pallet_requires_assigned_slot' };
}

module.exports = { ensureParkCommandSchema, slotTarget, parkDeviceCode, assignCheckinSlot,
  enqueueStore, enqueueRetrieve, requestPrefetch, getEntranceSlot, setEntranceSlot, ENTRANCE_KEY,
  getLiftPosition, setLiftPosition, LIFT_KEY,
  PARK_FLOOR_COUNT, PARK_ANGLE_COUNT };
