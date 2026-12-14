const { test, before, after } = require('node:test');
const assert = require('node:assert/strict');
const express = require('express');

// Exercise the real HTTP routes without touching the user's parking database.
let fixture;
const calls = [];
const client = {
  async query(sql, params = []) {
    calls.push({ sql, params });
    return fixture(sql, params);
  },
  release() { calls.push({ sql: 'RELEASE', params: [] }); }
};
function replaceDependency(name, exports) {
  const filename = require.resolve(name);
  require.cache[filename] = { id: filename, filename, loaded: true, exports };
}
replaceDependency('../src/db', { pool: { connect: async () => client, query: client.query } });
replaceDependency('../src/idgen', { nextSessionId: async () => 'S001' });
replaceDependency('../src/realtime', { emit() {} });
replaceDependency('../src/deviceUtils', { ensureDevice: async () => {} });
replaceDependency('../src/auth', {
  requireAuth(req, res, next) { req.userId = 'U001'; req.user = { role: 'ADMIN' }; next(); },
  requireAdmin(req, res, next) { next(); }
});

const { slotTarget } = require('../src/parkCommands');
const app = express();
app.use(express.json());
app.use('/api/park', require('../src/routes/park'));
app.use('/api/gate', require('../src/routes/gate'));
app.use('/api/sessions', require('../src/routes/sessions'));
app.use('/api/admin', require('../src/routes/admin'));
let server;
let baseUrl;
before(async () => {
  server = await new Promise(resolve => {
    const instance = app.listen(0, '127.0.0.1', () => resolve(instance));
  });
  baseUrl = `http://127.0.0.1:${server.address().port}`;
});
after(() => new Promise(resolve => server.close(resolve)));

const DEVICE = process.env.PARK_DEVICE_CODE || 'PARK-MAIN-1';

// options.entrance: slot_code of the pallet waiting at the lift entrance
//   (undefined = setting not stored yet, null = entrance empty).
// options.slots: { '1-02': 'AVAILABLE', ... } status of every slot in the lot.
function useFixture(options = {}) {
  calls.length = 0;
  const slots = options.slots || {};
  fixture = async (sql, params) => {
    if (sql.includes('INSERT INTO park_commands')) return { rows: [{ id: '7' }] };
    if (sql.includes('FROM park_commands')) return { rows: options.pending ? [options.pending] : [] };
    if (sql.includes('UPDATE park_commands')) {
      if (options.wrongDevice) return { rows: [] };
      return { rows: [{ id: params[0], status: options.storedStatus || params[2] }] };
    }
    if (sql.includes('SELECT data FROM settings WHERE key = $1') && params[0] === 'park_lift_position') {
      return { rows: options.lift === undefined ? [] : [{ data: { slot_code: options.lift } }] };
    }
    if (sql.includes('SELECT data FROM settings WHERE key = $1')) {
      return { rows: options.entrance === undefined ? [] : [{ data: { slot_code: options.entrance } }] };
    }
    if (sql.includes('SELECT data FROM settings')) return { rows: [{ data: { oto: 20000 } }] };
    if (sql.includes('FROM parking_slots WHERE slot_code = $1')) {
      return { rows: slots[params[0]] ? [{ id: `slot_${params[0]}`, slot_code: params[0], status: slots[params[0]] }] : [] };
    }
    if (sql.includes("FROM parking_slots WHERE status = 'AVAILABLE' AND NOT") && !sql.includes('ORDER BY')) {
      return { rows: Object.keys(slots).filter(c => slots[c] === 'AVAILABLE' && !params[0].includes(`slot_${c}`))
        .reverse().map(c => ({ id: `slot_${c}`, slot_code: c, status: 'AVAILABLE' })) };
    }
    if (sql.includes("FROM parking_slots WHERE status = 'AVAILABLE' AND NOT")) {
      const code = Object.keys(slots).sort()
        .find(c => slots[c] === 'AVAILABLE' && !params[0].includes(`slot_${c}`));
      return { rows: code ? [{ id: `slot_${code}`, slot_code: code, status: 'AVAILABLE' }] : [] };
    }
    if (sql.includes('INSERT INTO gate_commands')) return { rows: [{ id: '42', device_code: params[1] }] };
    if (sql.includes("user_id = $2 AND status = 'ACTIVE'") ||
        sql.includes("WHERE id = $1 AND status = 'ACTIVE'")) {
      return { rows: options.active ? [options.active] : [] };
    }
    if (sql.includes("status IN ('BOOKED','PARKING') LIMIT 1")) return { rows: options.booked ? [options.booked] : [] };
    if (sql.includes('WHERE card_id')) return { rows: options.active ? [options.active] : [] };
    return { rows: [] };
  };
}
async function request(path, body, method) {
  const response = await fetch(baseUrl + path, body === undefined ? {} : {
    method: method || 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body)
  });
  return { code: response.status, body: await response.json(), headers: response.headers };
}
function parkInsert() {
  const call = calls.find(c => c.sql.includes('INSERT INTO park_commands'));
  if (!call) return undefined;
  const [session_id, device_code, command_type, slot_code, target_floor, target_angle, gate_device_code] = call.params;
  return { session_id, device_code, command_type, slot_code, target_floor, target_angle, gate_device_code };
}
function liftWritten() {
  const writes = calls.filter(c => c.sql.includes('INSERT INTO settings') && c.params[0] === 'park_lift_position');
  return writes.length ? writes[writes.length - 1].params[1].slot_code : undefined;
}
// Last value written to the entrance-pallet setting during the request.
function entranceWritten() {
  const writes = calls.filter(c => c.sql.includes('INSERT INTO settings') && c.params[0] === 'park_entrance_pallet');
  return writes.length ? writes[writes.length - 1].params[1].slot_code : undefined;
}
function sqlIndex(pattern) {
  return calls.findIndex(c => (typeof pattern === 'string' ? c.sql === pattern : pattern.test(c.sql)));
}

test('slot_code maps to firmware floor/angle indices and rejects out-of-range codes', () => {
  assert.deepEqual(slotTarget('1-01'), { target_floor: 1, target_angle: 0 });
  assert.deepEqual(slotTarget('1-04'), { target_floor: 1, target_angle: 3 });
  assert.deepEqual(slotTarget('2-03'), { target_floor: 2, target_angle: 2 });
  // Floor 0 is the lift entrance, never a parking slot.
  for (const bad of ['0-01', '3-01', '1-05', '1-00', 'A-01', '', null, '1-01-2']) {
    assert.equal(slotTarget(bad), null, `expected ${bad} to be rejected`);
  }
});


test('v2 polling sends only the assigned target; legacy pallet movements are excluded', async () => {
  useFixture({ pending: { id: '7', command_type: 'STORE', slot_code: '2-03', target_floor: 2, target_angle: 2, workflow_version: 2 } });
  const result = await request(`/api/park/command?workflow_version=2&device_code=${DEVICE}`);
  assert.deepEqual(result.body, { action: 'move', command_id: '7', command_type: 'STORE', slot_code: '2-03', target_floor: 2, target_angle: 2, workflow_version: 2 });
  assert.match(calls[0].sql, /workflow_version = 2 ORDER BY id LIMIT 1/);
  assert.equal(result.headers.get('cache-control'), 'no-store');
});
test('empty polling and missing device never dispatch work', async () => {
  useFixture();
  assert.deepEqual((await request(`/api/park/command?workflow_version=2&device_code=${DEVICE}`)).body, { action: 'none' });
  assert.equal((await request('/api/park/command?workflow_version=2')).code, 400);
});
test('guest receives lowest free slot, independent of old entrance/lift settings', async () => {
  useFixture({ entrance: '2-03', lift: '2-04', slots: { '2-03': 'OCCUPIED', '2-01': 'AVAILABLE', '1-02': 'AVAILABLE', '1-01': 'RESERVED' } });
  const result = await request('/api/gate/rfid-scan', { rfid_uid: 'AA', plate_number: '92A123456', intent: 'checkin', device_code: 'GATE-ENTRY-1' });
  assert.equal(result.code, 201);
  assert.equal(result.body.slot_code, '1-02');
  assert.equal(result.body.action, 'wait_lift');
  assert.deepEqual(parkInsert(), { session_id: 'S001', device_code: DEVICE, command_type: 'STORE', slot_code: '1-02', target_floor: 1, target_angle: 1, gate_device_code: 'GATE-ENTRY-1' });
  assert.equal(liftWritten(), undefined);
  assert.equal(entranceWritten(), undefined);
  assert.ok(!calls.some(c => c.sql.includes('INSERT INTO gate_commands')));
});
test('app keeps booked slot and waits for its own pallet', async () => {
  useFixture({ booked: { id: 'B001', slot_id: 'slot_2-04', slot_code: '2-04' }, slots: { '1-01': 'AVAILABLE', '2-04': 'RESERVED' } });
  const result = await request('/api/gate/plate-detected', { plate_number: '92A123456' });
  assert.equal(result.body.matched, true);
  assert.equal(result.body.action, 'wait_lift');
  assert.equal(parkInsert().slot_code, '2-04');
  assert.ok(calls.some(c => c.sql.includes("SET status = 'PARKING'")));
  assert.equal(liftWritten(), undefined);
});
test('invalid booked slot is rejected before opening or creating motion', async () => {
  useFixture({ booked: { id: 'B001', slot_id: 'missing', slot_code: '1-01' }, slots: {} });
  assert.equal((await request('/api/gate/plate-detected', { plate_number: '92A123456' })).code, 409);
  assert.equal(parkInsert(), undefined);
});
test('repeated AI check-in while PARKING reuses the same workflow', async () => {
  useFixture({ booked: { id: 'B001', slot_code: '1-01', status: 'PARKING' } });
  assert.equal((await request('/api/gate/plate-detected', { plate_number: '92A123456' })).body.action, 'wait_lift');
  assert.equal(parkInsert(), undefined);
});
test('HC-SR04 prefetch is a no-op; it cannot move another slot pallet', async () => {
  useFixture({ slots: { '1-01': 'AVAILABLE' } });
  assert.deepEqual((await request('/api/park/prefetch', {})).body, { action: 'none', reason: 'pallet_requires_assigned_slot' });
  assert.equal(parkInsert(), undefined);
  assert.equal(liftWritten(), undefined);
});
test('all checkout paths queue RETRIEVE, keep the slot occupied, and do not open early', async () => {
  for (const [path, body] of [['/api/gate/rfid-scan', { rfid_uid: 'AA' }], ['/api/sessions/checkout', { plate_number: '92A123456' }], ['/api/admin/sessions/S009/checkout', {}]]) {
    useFixture({ active: { id: 'S009', status: 'ACTIVE', slot_code: '1-02', slot_id: 'slot_1-02', plate_number: '92A123456', entry_time: new Date().toISOString() } });
    const result = await request(path, body);
    assert.equal(result.code, 200, path);
    assert.equal(parkInsert().command_type, 'RETRIEVE');
    assert.equal(parkInsert().slot_code, '1-02');
    assert.equal(liftWritten(), undefined);
    assert.equal(entranceWritten(), undefined);
    assert.ok(!calls.some(c => c.sql.includes("SET status = 'AVAILABLE'") || c.sql.includes('INSERT INTO gate_commands')));
  }
});
test('bad slot cannot silently checkout without a lift command', async () => {
  useFixture({ active: { id: 'S009', plate_number: '92A123456', entry_time: new Date().toISOString() } });
  assert.equal((await request('/api/gate/rfid-scan', { rfid_uid: 'AA' })).code, 409);
  assert.equal(parkInsert(), undefined);
  assert.ok(calls.some(c => c.sql === 'ROLLBACK'));
});
test('malformed phase/result requests are rejected before any database work', async () => {
  useFixture();
  assert.equal((await request('/api/park/command/x/exchange', { device_code: DEVICE })).code, 400);
  assert.equal((await request('/api/park/command/7/complete', { device_code: DEVICE })).code, 400);
  assert.equal((await request('/api/park/command/7/complete', { device_code: DEVICE, ok: false, error_code: 'bad code' })).code, 400);
  assert.equal(calls.length, 0);
});
