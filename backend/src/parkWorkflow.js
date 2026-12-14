const { setEntranceSlot, setLiftPosition } = require('./parkCommands');

function fail(status, message) { throw Object.assign(new Error(message), { status }); }

async function commandForUpdate(client, id, deviceCode) {
  const { rows } = await client.query(
    'SELECT * FROM park_commands WHERE id = $1 AND device_code = $2 FOR UPDATE', [id, deviceCode]);
  if (!rows[0]) fail(404, 'Không tìm thấy lệnh của thiết bị');
  return rows[0];
}

// Called only after the lift has dropped the pallet at 0.0 and fully retracted.
// Retrying this request never opens a second gate command or advances a failed job.
async function exchangeVehicle(client, id, deviceCode) {
  const cmd = await commandForUpdate(client, id, deviceCode);
  if (cmd.workflow_version !== 2) fail(409, 'Lệnh thuộc quy trình cũ');
  if (cmd.status !== 'PENDING') fail(409, 'Chu trình không còn đang chạy');
  if (!['STORE', 'RETRIEVE'].includes(cmd.command_type)) fail(409, 'Loại lệnh không hợp lệ');
  if (cmd.phase === 'QUEUED') {
    await client.query(
      `INSERT INTO gate_commands (session_id, device_code, plate_number, customer_type, event_type, park_command_id)
       SELECT id, $2, plate_number, CASE WHEN card_id IS NULL THEN 'APP' ELSE 'RFID' END, $3, $4
       FROM parking_sessions WHERE id = $1
       ON CONFLICT (park_command_id) DO NOTHING`,
      [cmd.session_id, cmd.gate_device_code, cmd.command_type === 'STORE' ? 'ENTRY' : 'EXIT', cmd.id]);
    await client.query("UPDATE park_commands SET phase = 'EXCHANGE' WHERE id = $1", [cmd.id]);
    await setEntranceSlot(client, cmd.slot_code);
    await setLiftPosition(client, null);
  }
  const { rows } = await client.query(
    `SELECT opened_at, status,
       (opened_at IS NOT NULL AND now() >= opened_at + interval '10 seconds') AS dwell_elapsed
     FROM gate_commands WHERE park_command_id = $1`, [cmd.id]);
  const gate = rows[0];
  if (!gate) fail(409, 'Chưa có lệnh cổng cho chu trình');
  const cleared = gate.status === 'COMPLETED' && gate.dwell_elapsed;
  if (cleared) await client.query("UPDATE park_commands SET phase = 'RETURNING' WHERE id = $1", [cmd.id]);
  return { ok: true, command_id: String(cmd.id), opened: Boolean(gate.opened_at), cleared: Boolean(cleared) };
}

async function completeWorkflow(client, id, deviceCode, ok, errorCode) {
  const cmd = await commandForUpdate(client, id, deviceCode);
  if (cmd.status !== 'PENDING') return { ok: true, command_id: String(cmd.id), status: cmd.status };
  if (cmd.workflow_version !== 2) fail(409, 'Lệnh thuộc quy trình cũ');
  if (ok && cmd.phase !== 'RETURNING') fail(409, 'Chưa xác nhận xe qua cổng và chờ đủ 10 giây');
  const status = ok ? 'COMPLETED' : 'FAILED';
  await client.query(
    `UPDATE park_commands SET status = $2, phase = $3, error_code = $4, completed_at = now() WHERE id = $1`,
    [cmd.id, status, ok ? 'DONE' : 'FAULT', ok ? null : (errorCode || 'MOTION_FAILED')]);
  if (ok) {
    await setEntranceSlot(client, null);
    await setLiftPosition(client, cmd.slot_code);
    if (cmd.command_type === 'STORE') {
      await client.query("UPDATE parking_sessions SET status = 'ACTIVE', action_taken = 'Parked in assigned slot' WHERE id = $1 AND status = 'PARKING'", [cmd.session_id]);
    } else {
      await client.query("UPDATE parking_sessions SET status = 'COMPLETED', exit_time = now(), action_taken = 'Pallet returned to own slot' WHERE id = $1 AND status = 'RETRIEVING'", [cmd.session_id]);
      await client.query("UPDATE parking_slots SET status = 'AVAILABLE' WHERE id = (SELECT slot_id FROM parking_sessions WHERE id = $1)", [cmd.session_id]);
    }
  } else {
    // Neu gap su co, van giu phien o trang thai ACTIVE de nguoi dung luon co the lay xe ra
    if (cmd.command_type === 'STORE') {
      await client.query("UPDATE parking_sessions SET status = 'ACTIVE', action_taken = 'Parked in assigned slot' WHERE id = $1 AND status = 'PARKING'", [cmd.session_id]);
    } else {
      await client.query("UPDATE parking_sessions SET status = 'ACTIVE', action_taken = 'Parked in assigned slot' WHERE id = $1 AND status = 'RETRIEVING'", [cmd.session_id]);
    }
  }
  return { ok: true, command_id: String(cmd.id), status };
}

module.exports = { exchangeVehicle, completeWorkflow };
