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

const app = express();
app.use(express.json());
app.use('/api/gate', require('../src/routes/gate'));
app.use('/api/sessions', require('../src/routes/sessions'));
app.use('/api/admin', require('../src/routes/admin'));
let server;
let baseUrl;
before(async () => {
  server = await new Promise(resolve => {
    const instance = app.listen(0, '127.0.0.1', () => resolve(instance));
  });
  baseUrl = `http://127.0.0.1:${server.address().port}/api/gate`;
});
after(() => new Promise(resolve => server.close(resolve)));

function useFixture(options = {}) {
  calls.length = 0;
  fixture = async (sql, params) => {
    if (sql.includes('FROM users WHERE id = $1 FOR UPDATE')) {
      return { rows: [{ id: params[0], wallet_balance: options.balance ?? 100000 }] };
    }
    if (sql.includes('INSERT INTO park_commands')) {
      if (options.commandFailure) throw Error('command insert failed');
      return { rows: [{ id: '42', device_code: params[1] }] };
    }
    if (sql.includes('FROM gate_commands gc')) {
      return { rows: options.pending ? [options.pending] : [] };
    }
    if (sql.includes('UPDATE gate_commands')) return { rows: options.wrongDevice ? [] : [{ id: params[0] }] };
    if (sql.includes("user_id = $2 AND status = 'ACTIVE'") ||
        sql.includes('WHERE id = $1 AND user_id = $2 FOR UPDATE') ||
        sql.includes("WHERE id = $1 AND status = 'ACTIVE'")) {
      return { rows: options.active ? [{ user_id: 'U001', slot_code: '1-01', status: 'ACTIVE', ...options.active }] : [] };
    }
    if (sql.includes('COUNT(*) FILTER')) {
      if (options.statusError) throw Error('status unavailable');
      return { rows: [{ total_slots: 12, available_slots: 7 }] };
    }
    if (sql.includes("status IN ('BOOKED','PARKING')")) return { rows: options.booked ? [{ slot_code: '1-01', ...options.booked }] : [] };
    if (sql.includes('WHERE card_id')) return { rows: options.active ? [{ slot_code: '1-01', status: 'ACTIVE', ...options.active }] : [] };
    if (sql.includes("status IN ('PARKING','ACTIVE','RETRIEVING')")) return { rows: options.plateInUse ? [{ id: 'existing' }] : [] };
    if (sql.includes('FROM parking_slots WHERE slot_code = $1')) return { rows: [{ id: options.booked?.slot_id, slot_code: params[0], status: 'RESERVED' }] };
    if (sql.includes("FROM parking_slots WHERE status = 'AVAILABLE'")) {
      return { rows: options.full ? [] : [{ id: 'slot_1-01', slot_code: '1-01' }] };
    }
    if (sql.includes('SELECT data FROM settings')) return { rows: [{ data: { oto: 20000 } }] };
    if (options.failUpdate && sql.includes('UPDATE parking_sessions')) throw Error('update failed');
    return { rows: [] };
  };
}
async function request(path, body) {
  const target = path.startsWith('/api/') ? baseUrl.replace(/\/api\/gate$/, '') + path : baseUrl + path;
  const response = await fetch(target, body === undefined ? {} : {
    method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body)
  });
  return { code: response.status, body: await response.json(), headers: response.headers };
}

test('LCD status counts available slots and performs only one read', async () => {
  useFixture();
  const result = await request('/status');
  assert.equal(result.code, 200);
  assert.deepEqual(result.body, { total_slots: 12, available_slots: 7 });
  assert.equal(result.headers.get('cache-control'), 'no-store');
  assert.equal(calls.length, 1);
  assert.match(calls[0].sql, /WHERE status = 'AVAILABLE'/);
  assert.doesNotMatch(calls[0].sql, /DELETE|INSERT|UPDATE/);
});

test('status failure never reports a fabricated count', async t => {
  t.mock.method(console, 'error', () => {});
  useFixture({ statusError: true });
  const result = await request('/status');
  assert.equal(result.code, 500);
  assert.equal(result.body.available_slots, undefined);
});

test('app booking matches normalized plate and queues its reserved slot without opening the barrier', async () => {
  useFixture({ booked: { id: 'B001', slot_id: 'slot_2-02', slot_code: '2-02' } });
  const result = await request('/plate-detected', { plate_number: '92a-123.456', device_code: 'GATE-ENTRY-1' });
  assert.equal(result.body.matched, true);
  assert.equal(result.body.action, 'wait_lift');
  const lookup = calls.find(call => call.sql.includes("status IN ('BOOKED','PARKING')"));
  assert.deepEqual(lookup.params, ['92A123456']);
  assert.match(lookup.sql, /REGEXP_REPLACE/);
  const slotUpdate = calls.find(call => call.sql.includes('UPDATE parking_slots'));
  assert.deepEqual(slotUpdate.params, ['slot_2-02']);
  const activation = calls.find(call => call.sql.includes("SET status = 'PARKING'"));
  assert.match(activation.sql, /exit_time = NULL/);
  assert.ok(calls.some(call => call.sql === 'COMMIT'));
});

test('history calendar dates select complete Vietnam days regardless of server timezone', async () => {
  useFixture();
  const result = await request('/api/sessions/history?start=2026-10-07T00%3A00%3A00%2B07%3A00&end=2026-10-08T00%3A00%3A00%2B07%3A00');
  assert.equal(result.code, 200);
  const history = calls.find(call => call.sql.includes('ORDER BY entry_time DESC LIMIT 100'));
  assert.equal(history.params[0].toISOString(), '2026-10-06T17:00:00.000Z');
  assert.equal(history.params[1].toISOString(), '2026-10-08T17:00:00.000Z');
  assert.match(history.sql, /entry_time </);
});

test('unmatched plate requests RFID without occupying a slot or opening gate', async () => {
  useFixture();
  const result = await request('/plate-detected', { plate_number: '92A123456' });
  assert.equal(result.body.matched, false);
  assert.equal(result.body.action, undefined);
  assert.ok(!calls.some(call => /^\s*UPDATE/.test(call.sql)));
});

test('guest scan binds UID and AI plate and waits for the assigned pallet before gate opening', async () => {
  useFixture();
  const result = await request('/rfid-scan', {
    rfid_uid: 'aabbccdd', plate_number: '92A123456', intent: 'checkin', image_url: 'trigger_results/car.jpg'
  });
  assert.equal(result.code, 201);
  assert.equal(result.body.event, 'checkin');
  assert.equal(result.body.action, 'wait_lift');
  assert.equal(result.body.plate_number, '92A123456');
  const session = calls.find(call => call.sql.includes('INSERT INTO parking_sessions'));
  assert.equal(session.params[1], 'AABBCCDD');
  assert.equal(session.params[2], '92A123456');
  assert.equal(session.params[3], 'slot_1-01');
  assert.ok(calls.some(call => call.sql === 'COMMIT'));
});

test('active card cannot checkout during a guest check-in or a retry', async () => {
  useFixture({ active: { id: 'S009', slot_id: 'slot_1-01' } });
  const result = await request('/rfid-scan', { rfid_uid: 'AA', plate_number: '92A123456', intent: 'checkin' });
  assert.equal(result.code, 409);
  assert.equal(result.body.action, 'reject');
  assert.ok(!calls.some(call => /^\s*(UPDATE|INSERT)/.test(call.sql)));
});

test('full lot rejects a guest without creating a session', async () => {
  useFixture({ full: true });
  const result = await request('/rfid-scan', { rfid_uid: 'AA', plate_number: '92A123456', intent: 'checkin' });
  assert.equal(result.code, 400);
  assert.equal(result.body.action, 'reject');
  assert.ok(!calls.some(call => /^\s*(UPDATE|INSERT)/.test(call.sql)));
});

test('guest check-in requires a recognized plate', async () => {
  useFixture();
  const result = await request('/rfid-scan', { rfid_uid: 'AA', intent: 'checkin' });
  assert.equal(result.code, 400);
  assert.equal(result.body.action, 'reject');
  assert.equal(calls.length, 0);
});

test('plate already inside cannot get assigned to another guest card', async () => {
  useFixture({ plateInUse: true });
  const result = await request('/rfid-scan', { rfid_uid: 'BB', plate_number: '92A123456', intent: 'checkin' });
  assert.equal(result.code, 409);
  assert.equal(result.body.action, 'reject');
  assert.ok(!calls.some(call => /^\s*(UPDATE|INSERT)/.test(call.sql)));
});

test('legacy UID-only checkout remains available', async () => {
  useFixture({ active: {
    id: 'S009', slot_id: 'slot_1-01', plate_number: '92A123456',
    entry_time: new Date(Date.now() - 60000).toISOString()
  } });
  const result = await request('/rfid-scan', { rfid_uid: 'AA' });
  assert.equal(result.body.event, 'checkout');
  assert.equal(result.body.action, 'wait_lift');
  assert.equal(result.body.command_id, '42');
  assert.equal(result.body.plate_number, '92A123456');
  assert.ok(calls.some(call => call.sql.includes('INSERT INTO park_commands')));
  assert.ok(!calls.some(call => call.sql.includes("SET status = 'AVAILABLE'")));
});

test('app checkout atomically queues an exit command addressed to the ESP', async () => {
  useFixture({ active: { id: 'S001', plate_number: '92A123456', slot_id: 'slot_1-01', entry_time: new Date().toISOString() } });
  const result = await request('/api/sessions/checkout', { plate_number: '92A123456' });
  assert.equal(result.code, 200);
  assert.equal(result.body.action, 'wait_lift');
  assert.equal(result.body.command_id, '42');
  const enqueue = calls.findIndex(call => call.sql.includes('INSERT INTO park_commands'));
  const commit = calls.findIndex(call => call.sql === 'COMMIT');
  assert.ok(enqueue >= 0 && commit > enqueue);
  assert.deepEqual(calls[enqueue].params, ['S001', process.env.PARK_DEVICE_CODE || 'PARK-MAIN-1', 'RETRIEVE', '1-01', 1, 0, process.env.GATE_EXIT_DEVICE_CODE || 'GATE-ENTRY-1']);
});

test('admin app checkout also queues the lift command before any gate command', async () => {
  useFixture({ active: { id: 'S001', plate_number: '92A123456', entry_time: new Date().toISOString() } });
  const result = await request('/api/admin/sessions/S001/checkout', {});
  assert.equal(result.code, 200);
  assert.equal(result.body.command_id, '42');
  assert.ok(calls.some(call => call.sql.includes('INSERT INTO park_commands')));
});

test('unpaid parking keeps the slot and returns the exact topup; retry does not debit', async () => {
  const active = { id: 'S001', user_id: 'U001', plate_number: '92A123456',
    slot_id: 'slot_1-01', entry_time: new Date(Date.now()-90*60000).toISOString() };
  useFixture({ active, balance: 10000 });
  for (let i=0; i<2; i++) {
    const result = await request('/api/sessions/checkout', { plate_number: '92A123456' });
    assert.equal(result.code, 402);
    assert.equal(result.body.required_topup, 30000);
    assert.equal(result.body.error, 'Bạn phải nạp thêm 30.000đ để lấy được xe.');
    assert.equal(result.body.code, 'INSUFFICIENT_CHECKOUT_BALANCE');
  }
  assert.ok(calls.some(c => c.sql === 'ROLLBACK'));
  assert.ok(!calls.some(c => /^\s*(UPDATE|INSERT)/.test(c.sql)));
  // Nạp thiếu 1 đồng vẫn giữ xe; nạp đúng phần thiếu được lấy xe, ví còn 0.
  useFixture({ active, balance: 39999 });
  assert.equal((await request('/api/sessions/checkout', { plate_number: '92A123456' })).body.required_topup, 1);
  useFixture({ active, balance: 40000 });
  const success = await request('/api/sessions/checkout', { plate_number: '92A123456' });
  assert.equal(success.code, 200);
  assert.equal(success.body.wallet_balance, 0);
  const debit = calls.find(c => c.sql.includes('UPDATE users'));
  assert.deepEqual(debit.params, [0, 'U001']);
  const ledger = calls.filter(c => c.sql.includes('INSERT INTO wallet_transactions'));
  assert.equal(ledger.length, 1);
  assert.deepEqual(ledger[0].params, ['U001', 'S001', -40000, 0]);
  assert.match(calls.find(c => c.sql.includes('FROM users')).sql, /FOR UPDATE/);
  assert.ok(calls.findIndex(c => c.sql.includes('UPDATE users')) < calls.findIndex(c => c.sql.includes('INSERT INTO park_commands')));
  // Once completed it is no longer an ACTIVE session, so a replay cannot debit again.
  useFixture();
  assert.equal((await request('/api/sessions/checkout', { plate_number: '92A123456' })).code, 404);
  assert.ok(!calls.some(c => /^\s*(UPDATE|INSERT)/.test(c.sql)));
});

test('existing negative balance is included and alternate checkout paths cannot bypass payment', async () => {
  const active = { id: 'S001', user_id: 'U001', plate_number: '92A123456',
    entry_time: new Date(Date.now()-60000).toISOString() };
  for (const path of ['/api/sessions/checkout', '/api/admin/sessions/S001/checkout', '/rfid-scan']) {
    useFixture({ active, balance: -5000 });
    const result = await request(path, { plate_number: '92A123456', rfid_uid: 'AA' });
    assert.equal(result.code, 402);
    assert.equal(result.body.required_topup, 25000);
    assert.ok(!calls.some(c => /^\s*(UPDATE|INSERT)/.test(c.sql)));
  }
});

test('a queue failure rolls checkout back instead of completing without opening', async t => {
  t.mock.method(console, 'error', () => {});
  useFixture({ active: { id: 'S001', plate_number: '92A123456', entry_time: new Date().toISOString() }, commandFailure: true });
  const result = await request('/api/sessions/checkout', { plate_number: '92A123456' });
  assert.equal(result.code, 500);
  assert.ok(calls.some(call => call.sql.includes('INSERT INTO wallet_transactions')));
  assert.ok(calls.some(call => call.sql === 'ROLLBACK'));
  assert.ok(!calls.some(call => call.sql === 'COMMIT'));
});

test('cancel cannot release an active unpaid car without checkout', async () => {
  useFixture({ active: { id: 'S001', status: 'ACTIVE', slot_id: 'slot_1-01' } });
  const result = await request('/api/sessions/S001/cancel', {});
  assert.equal(result.code, 400);
  assert.ok(calls.some(c => c.sql === 'ROLLBACK'));
  assert.ok(!calls.some(c => /^\s*(UPDATE|INSERT)/.test(c.sql)));
});

test('exit command polling is read-only and retains pending commands across retries', async () => {
  useFixture({ pending: { id: '42', plate_number: '92A123456', customer_type: 'APP' } });
  const first = await request('/exit-command?workflow_version=2&device_code=GATE-ENTRY-1');
  const second = await request('/exit-command?workflow_version=2&device_code=GATE-ENTRY-1');
  assert.deepEqual(first.body, second.body);
  assert.equal(first.body.command_id, '42');
  assert.equal(first.headers.get('cache-control'), 'no-store');
  assert.equal(calls.length, 2);
  assert.ok(calls.every(call => /^\s*SELECT/.test(call.sql)));
  assert.deepEqual(calls[0].params, ['GATE-ENTRY-1']);
});

test('poll without device is rejected and an empty queue does not open', async () => {
  useFixture();
  assert.equal((await request('/exit-command?workflow_version=2')).code, 400);
  assert.equal(calls.length, 0);
  assert.deepEqual((await request('/exit-command?workflow_version=2&device_code=GATE-ENTRY-1')).body, { action: 'none' });
});

test('RFID exit poll supplies the saved checkout fee as a number, including zero', async () => {
  for (const fee of ['20000.00', '0.00', null]) {
    useFixture({ pending: { id: '42', plate_number: '92A123456', customer_type: 'RFID', total_fee: fee } });
    const result = await request('/exit-command?workflow_version=2&device_code=GATE-ENTRY-1');
    assert.equal(result.body.total_fee, fee == null ? null : Number(fee));
    assert.equal(result.body.customer_type, 'RFID');
    assert.match(calls[0].sql, /ps.id = gc.session_id/);
  }
});

test('completion is idempotent and constrained to the addressed device', async () => {
  useFixture();
  const first = await request('/exit-command/42/complete', { device_code: 'GATE-ENTRY-1' });
  const second = await request('/exit-command/42/complete', { device_code: 'GATE-ENTRY-1' });
  assert.deepEqual(first.body, second.body);
  assert.deepEqual(calls[0].params, ['42', 'GATE-ENTRY-1']);
  assert.match(calls[0].sql, /WHERE id = \$1 AND device_code = \$2/);
  useFixture({ wrongDevice: true });
  assert.equal((await request('/exit-command/42/complete', { device_code: 'OTHER' })).code, 404);
  assert.equal((await request('/exit-command/nope/complete', { device_code: 'OTHER' })).code, 400);
});

test('database failure rolls back app check-in and returns no open command', async t => {
  t.mock.method(console, 'error', () => {});
  useFixture({ booked: { id: 'B001', slot_id: 'slot_1-01' }, failUpdate: true });
  const result = await request('/plate-detected', { plate_number: '92A123456' });
  assert.equal(result.code, 500);
  assert.equal(result.body.action, undefined);
  assert.ok(calls.some(call => call.sql === 'ROLLBACK'));
});
