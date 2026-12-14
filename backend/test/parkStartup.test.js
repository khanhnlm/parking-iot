const { test, before, after } = require('node:test');
const assert = require('node:assert/strict');
const express = require('express');
const { resetStartupQueue } = require('../src/parkStartup');

const calls = [];
let failConnect = false;
const client = {
  async query(sql, params = []) {
    calls.push({ sql, params });
    if (sql.startsWith('DELETE')) return { rows: [], rowCount: 3 };
    return { rows: [] };
  },
  release() { calls.push({ sql: 'RELEASE' }); }
};
const dbPath = require.resolve('../src/db');
require.cache[dbPath] = { id: dbPath, filename: dbPath, loaded: true, exports: {
  pool: { connect: async () => {
    if (failConnect) throw new Error('Test database unavailable');
    return client;
  } }
} };
const app = express();
app.use(express.json());
app.use('/api/park', require('../src/routes/park'));
let server, url;
before(async () => {
  server = await new Promise(resolve => {
    const instance = app.listen(0, '127.0.0.1', () => resolve(instance));
  });
  url = `http://127.0.0.1:${server.address().port}/api/park/startup/reset`;
});
after(() => new Promise(resolve => server.close(resolve)));
const device = 'PARK-MAIN-1';
const boot = '1234567890abcdef1234567890abcdef';
async function request(body) {
  const response = await fetch(url, {
    method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body)
  });
  return { status: response.status, body: await response.json() };
}

test('startup reset validates identity before accessing the database', async () => {
  calls.length = 0;
  for (const body of [
    {}, { device_code: device }, { device_code: device, boot_id: 'bad' },
    { device_code: {}, boot_id: boot }, { device_code: ' ', boot_id: boot },
    { device_code: 'x'.repeat(51), boot_id: boot }, { device_code: device, boot_id: 123 },
    { device_code: ` ${device}`, boot_id: boot }
  ]) assert.equal((await request(body)).status, 400);
  assert.equal(calls.length, 0);
});

test('startup reset returns its committed receipt and deletes only pending commands of that device', async () => {
  calls.length = 0;
  const response = await request({ device_code: device, boot_id: boot });
  assert.equal(response.status, 200);
  assert.deepEqual(response.body, { ok: true, device_code: device, boot_id: boot, deleted_count: 3 });
  assert.deepEqual(calls.map(c => c.sql.split(' ')[0]), ['BEGIN', 'SELECT', 'SELECT', 'DELETE', 'INSERT', 'UPDATE', 'COMMIT', 'RELEASE']);
  const deletion = calls.find(c => c.sql.startsWith('DELETE'));
  assert.equal(deletion.sql, "DELETE FROM park_commands WHERE device_code = $1 AND status = 'PENDING'");
  assert.deepEqual(deletion.params, [device]);
});

test('database connection failure returns 500, never a successful reset', async () => {
  failConnect = true;
  try { assert.equal((await request({ device_code: device, boot_id: boot })).status, 500); }
  finally { failConnect = false; }
});

// Opt-in PostgreSQL verification. Only connection-local TEMP tables are written;
// the application's real queues, sessions, settings and schema are untouched.
test('PostgreSQL: durable retry receipt, later boots, device isolation and rollback', {
  skip: !process.env.PARK_TEST_DATABASE_URL
}, async () => {
  const { Client } = require('pg');
  const fs = require('node:fs');
  const path = require('node:path');
  const connection = new Client({ connectionString: process.env.PARK_TEST_DATABASE_URL });
  await connection.connect();
  let failReceipt = false;
  const isolatedPool = { connect: async () => ({
    query(sql, params) {
      if (failReceipt && sql.startsWith('INSERT INTO park_startup_resets')) throw new Error('Lost receipt write');
      return connection.query(sql, params);
    },
    release() {}
  }) };
  try {
    // Remove public from the search path: even a missing TEMP table cannot
    // accidentally resolve to the live application's table.
    await connection.query('SET search_path TO pg_temp');
    await connection.query(`CREATE TEMP TABLE park_commands (
      id INTEGER PRIMARY KEY, device_code VARCHAR(50), status VARCHAR(12), command_type VARCHAR(10))`);
    const migration = fs.readFileSync(path.join(__dirname, '../migrations/park_commands.sql'), 'utf8');
    const ddl = migration.match(/CREATE TABLE IF NOT EXISTS park_startup_resets \([\s\S]*?\n\);/)[0];
    await connection.query(ddl.replace('CREATE TABLE IF NOT EXISTS', 'CREATE TEMP TABLE'));
    await connection.query(`INSERT INTO park_commands VALUES
      (1, $1, 'PENDING', 'STORE'), (2, $1, 'PENDING', 'RETRIEVE'), (3, $1, 'PENDING', 'PREFETCH'),
      (4, $1, 'COMPLETED', 'STORE'), (5, $1, 'FAILED', 'STORE'), (6, 'OTHER', 'PENDING', 'STORE')`, [device]);
    const first = await resetStartupQueue(isolatedPool, device, boot);
    assert.equal(first.deleted_count, 3);
    const ids = async () => (await connection.query('SELECT id FROM park_commands ORDER BY id')).rows.map(r => r.id);
    assert.deepEqual(await ids(), [4, 5, 6]);
    await connection.query("INSERT INTO park_commands VALUES (7, $1, 'PENDING', 'STORE')", [device]);
    assert.deepEqual(await resetStartupQueue(isolatedPool, device, boot), first);
    assert.deepEqual(await ids(), [4, 5, 6, 7]); // retry after lost response preserves NEW command
    const secondBoot = 'a'.repeat(32);
    assert.equal((await resetStartupQueue(isolatedPool, device, secondBoot)).deleted_count, 1);
    await connection.query("INSERT INTO park_commands VALUES (8, $1, 'PENDING', 'STORE')", [device]);
    await resetStartupQueue(isolatedPool, device, boot); // late retry from an earlier boot
    assert.deepEqual(await ids(), [4, 5, 6, 8]);
    failReceipt = true;
    await assert.rejects(resetStartupQueue(isolatedPool, device, 'b'.repeat(32)), /Lost receipt write/);
    assert.deepEqual(await ids(), [4, 5, 6, 8]); // DELETE rolled back with failed receipt
    failReceipt = false;
    assert.equal((await resetStartupQueue(isolatedPool, device, 'b'.repeat(32))).deleted_count, 1);
    assert.equal((await resetStartupQueue(isolatedPool, device, 'c'.repeat(32))).deleted_count, 0);
    assert.deepEqual(await ids(), [4, 5, 6]);
  } finally {
    await connection.end(); // TEMP tables disappear here
  }
});
