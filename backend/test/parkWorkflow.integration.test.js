const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

test('PostgreSQL + HTTP: complete per-slot check-in/out and gate handshake', {
  skip: !process.env.PARK_TEST_DATABASE_URL
}, async () => {
  const { Client } = require('pg');
  const express = require('express');
  const db = new Client({ connectionString: process.env.PARK_TEST_DATABASE_URL });
  await db.connect();
  let server;
  const wrapper = { query: (...args) => db.query(...args), release() {} };
  function replace(name, exports) {
    const filename = require.resolve(name);
    require.cache[filename] = { id: filename, filename, loaded: true, exports };
  }
  try {
    // No public schema fallback. All DDL/data below lives in this connection's
    // TEMP schema and disappears when it closes; live parking data is untouched.
    await db.query('SET search_path TO pg_temp');
    await db.query(`CREATE TEMP TABLE parking_slots (id TEXT PRIMARY KEY, slot_code TEXT, status TEXT);
      CREATE TEMP TABLE parking_sessions (id TEXT PRIMARY KEY, slot_id TEXT REFERENCES parking_slots(id),
        slot_code TEXT, plate_number TEXT, card_id TEXT, status TEXT, action_taken TEXT,
        total_fee NUMERIC DEFAULT 0, exit_time TIMESTAMPTZ);
      CREATE TEMP TABLE settings (key TEXT PRIMARY KEY, data JSONB);`);
    const schema = fs.readFileSync(path.join(__dirname, '../schema.sql'), 'utf8');
    for (const name of ['gate_commands', 'park_commands', 'park_startup_resets']) {
      const ddl = schema.match(new RegExp(`CREATE TABLE IF NOT EXISTS ${name} \\([\\s\\S]*?\\n\\);`))[0];
      await db.query(ddl.replace('CREATE TABLE IF NOT EXISTS', 'CREATE TEMP TABLE'));
    }
    const migration = fs.readFileSync(path.join(__dirname, '../migrations/park_workflow_v2.sql'), 'utf8');
    await db.query(migration);
    await db.query(migration); // repeatable startup migration
    await db.query("INSERT INTO parking_slots VALUES ('slot1','1-01','OCCUPIED')");
    await db.query("INSERT INTO parking_sessions(id,slot_id,slot_code,plate_number,status) VALUES ('S1','slot1','1-01','TEST123','PARKING')");
    replace('../src/db', { pool: { query: wrapper.query, connect: async () => wrapper } });
    replace('../src/realtime', { emit() {} });
    const { enqueueStore, enqueueRetrieve } = require('../src/parkCommands');
    const app = express(); app.use(express.json());
    app.use('/api/park', require('../src/routes/park'));
    app.use('/api/gate', require('../src/routes/gate'));
    server = await new Promise(resolve => { const s = app.listen(0, '127.0.0.1', () => resolve(s)); });
    const base = `http://127.0.0.1:${server.address().port}`;
    async function http(url, body) {
      const r = await fetch(base + url, body === undefined ? {} : {
        method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body)
      });
      return { code: r.status, body: await r.json() };
    }
    assert.equal((await http('/api/park/command?device_code=OLD')).code, 426);
    assert.equal((await http('/api/gate/exit-command?device_code=OLD')).code, 426);
    const device = process.env.PARK_DEVICE_CODE || 'PARK-MAIN-1';
    const gate = 'GATE-TEST';
    const session = { id: 'S1', slot_code: '1-01' };
    const command = await enqueueStore(wrapper, session, { gateDeviceCode: gate });
    const storeId = String(command.id);
    assert.equal((await db.query('SELECT * FROM settings')).rowCount, 0); // no predicted location
    assert.equal((await http(`/api/gate/exit-command?workflow_version=2&device_code=${gate}`)).body.action, 'none');
    assert.equal((await http(`/api/park/command?workflow_version=2&device_code=${device}`)).body.workflow_version, 2);
    assert.equal((await http(`/api/park/command/${storeId}/complete`, { device_code: device, ok: true })).code, 409);
    assert.equal((await http(`/api/park/command/${storeId}/exchange`, { device_code: 'WRONG' })).code, 404);
    async function exchangeCycle(id, event) {
      const route = `/api/park/command/${id}/exchange`;
      const first = await http(route, { device_code: device });
      assert.equal(first.code, 200);
      assert.equal(first.body.opened, false); assert.equal(first.body.cleared, false);
      assert.deepEqual((await http(route, { device_code: device })).body, first.body);
      const polled = (await http(`/api/gate/exit-command?workflow_version=2&device_code=${gate}`)).body;
      assert.equal(polled.action, 'open_barrier'); assert.equal(polled.event_type, event);
      const gateRoute = `/api/gate/exit-command/${polled.command_id}`;
      assert.equal((await http(gateRoute + '/complete', { device_code: gate })).code, 404); // not opened yet
      assert.equal((await http(gateRoute + '/opened', { device_code: 'WRONG' })).code, 404);
      assert.equal((await http(gateRoute + '/opened', { device_code: gate })).code, 200);
      const openedAt = (await db.query('SELECT opened_at FROM gate_commands WHERE id = $1', [polled.command_id])).rows[0].opened_at;
      await http(gateRoute + '/opened', { device_code: gate });
      assert.equal((await db.query('SELECT opened_at FROM gate_commands WHERE id = $1', [polled.command_id])).rows[0].opened_at.getTime(), openedAt.getTime());
      assert.equal((await http(route, { device_code: device })).body.cleared, false);
      await http(gateRoute + '/complete', { device_code: gate });
      assert.equal((await http(route, { device_code: device })).body.cleared, false); // car passed too early: still 10s minimum
      await db.query("UPDATE gate_commands SET opened_at = now() - interval '11 seconds' WHERE id = $1", [polled.command_id]);
      assert.equal((await http(route, { device_code: device })).body.cleared, true);
      assert.equal((await db.query('SELECT COUNT(*)::int n FROM gate_commands WHERE park_command_id = $1', [id])).rows[0].n, 1);
    }
    await exchangeCycle(storeId, 'ENTRY');
    assert.equal((await db.query("SELECT status FROM parking_sessions WHERE id='S1'")).rows[0].status, 'PARKING');
    assert.equal((await http(`/api/park/command/${storeId}/complete`, { device_code: device, ok: true })).body.status, 'COMPLETED');
    assert.equal((await db.query("SELECT status FROM parking_sessions WHERE id='S1'")).rows[0].status, 'ACTIVE');
    // A late contradictory ACK cannot undo successful parking.
    assert.equal((await http(`/api/park/command/${storeId}/complete`, { device_code: device, ok: false })).body.status, 'COMPLETED');
    await db.query("UPDATE parking_sessions SET status='RETRIEVING' WHERE id='S1'");
    const retrieve = await enqueueRetrieve(wrapper, session, { gateDeviceCode: gate });
    await exchangeCycle(String(retrieve.id), 'EXIT');
    assert.equal((await db.query("SELECT status FROM parking_slots WHERE id='slot1'")).rows[0].status, 'OCCUPIED');
    await http(`/api/park/command/${retrieve.id}/complete`, { device_code: device, ok: true });
    assert.equal((await db.query("SELECT status FROM parking_slots WHERE id='slot1'")).rows[0].status, 'AVAILABLE');
    assert.equal((await db.query("SELECT status FROM parking_sessions WHERE id='S1'")).rows[0].status, 'COMPLETED');
    const settings = Object.fromEntries((await db.query('SELECT key,data FROM settings')).rows.map(r => [r.key, r.data.slot_code]));
    assert.deepEqual(settings, { park_entrance_pallet: null, park_lift_position: '1-01' });
    // A saved result from the previous firmware must not block all new polling.
    const legacy = await db.query("INSERT INTO park_commands(session_id,device_code,command_type,slot_code,target_floor,target_angle,status) VALUES (NULL,$1,'PREFETCH','1-01',1,0,'COMPLETED') RETURNING id", [device]);
    assert.equal((await http(`/api/park/command/${legacy.rows[0].id}/complete`, { device_code: device, ok: true })).body.status, 'COMPLETED');
    // Failure leaves occupancy intact and suppresses a queued gate command.
    await db.query("INSERT INTO parking_slots VALUES ('slot2','1-02','OCCUPIED')");
    await db.query("INSERT INTO parking_sessions(id,slot_id,slot_code,plate_number,status) VALUES ('S2','slot2','1-02','TEST456','PARKING')");
    const failed = await enqueueStore(wrapper, { id: 'S2', slot_code: '1-02' }, { gateDeviceCode: gate });
    await http(`/api/park/command/${failed.id}/exchange`, { device_code: device });
    await http(`/api/park/command/${failed.id}/complete`, { device_code: device, ok: false, error_code: 'VEHICLE_EXCHANGE_TIMEOUT' });
    assert.equal((await http(`/api/gate/exit-command?workflow_version=2&device_code=${gate}`)).body.action, 'none');
    assert.equal((await db.query('SELECT error_code FROM park_commands WHERE id=$1', [failed.id])).rows[0].error_code, 'VEHICLE_EXCHANGE_TIMEOUT');
    assert.equal((await db.query("SELECT status FROM parking_slots WHERE id='slot2'")).rows[0].status, 'OCCUPIED');
    assert.equal((await http(`/api/park/command/${failed.id}/exchange`, { device_code: device })).code, 409);
    assert.equal((await http(`/api/park/status?device_code=${device}`)).body.last_command.error_code, 'VEHICLE_EXCHANGE_TIMEOUT');
  } finally {
    if (server) await new Promise(resolve => server.close(resolve));
    await db.end();
  }
});
