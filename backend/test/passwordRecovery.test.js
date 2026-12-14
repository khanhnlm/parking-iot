const { test, describe, before, after } = require('node:test');
const assert = require('node:assert/strict');
const crypto = require('crypto');
const express = require('express');
const bcrypt = require('bcryptjs');
const jwt = require('jsonwebtoken');
const { Pool } = require('pg');
const { ensurePasswordRecoverySchema, recoveryRateLimit } = require('../src/passwordRecovery');

test('recovery throttling limits an IP and resets after the window', () => {
  let now = 0;
  let status;
  let retryAfter;
  let allowed = 0;
  const limit = recoveryRateLimit(2, 1000, () => now);
  const res = {
    status(code) { status = code; return this; },
    json() {},
    set(name, value) { if (name === 'Retry-After') retryAfter = value; }
  };
  const next = () => { allowed += 1; };
  limit({ ip: 'test-ip' }, res, next);
  limit({ ip: 'test-ip' }, res, next);
  limit({ ip: 'test-ip' }, res, next);
  assert.equal(allowed, 2);
  assert.equal(status, 429);
  assert.equal(retryAfter, '1');
  limit({ ip: 'other-ip' }, res, next);
  assert.equal(allowed, 3);
  now = 1001;
  limit({ ip: 'test-ip' }, res, next);
  assert.equal(allowed, 4);
});

// Opt in with RECOVERY_DB_TESTS=1. All fixtures live in a new temporary schema;
// no queries modify public.users or any existing parking data.
describe('password recovery HTTP/PostgreSQL integration', { skip: process.env.RECOVERY_DB_TESTS !== '1' }, () => {
  const schema = `recovery_test_${crypto.randomBytes(8).toString('hex')}`;
  let ownerPool;
  let pool;
  let server;
  let baseUrl;
  let signToken;
  let oldHash;
  let adminToken;
  let userToken;
  const phone = '0380000001';
  const newPassword = 'MatKhauMoi2026!';

  before(async () => {
    require('dotenv').config({ quiet: true });
    assert.ok(process.env.DATABASE_URL, 'DATABASE_URL is required');
    process.env.JWT_SECRET = 'isolated-recovery-test-secret';
    ownerPool = new Pool({ connectionString: process.env.DATABASE_URL });
    await ownerPool.query(`CREATE SCHEMA ${schema}`);
    pool = new Pool({ connectionString: process.env.DATABASE_URL, options: `-c search_path=${schema}` });
    await pool.query(`CREATE TABLE users (
      id TEXT PRIMARY KEY, phone_number VARCHAR(15) UNIQUE NOT NULL,
      password_hash TEXT NOT NULL, full_name TEXT NOT NULL,
      role TEXT NOT NULL DEFAULT 'USER', is_active BOOLEAN NOT NULL DEFAULT TRUE,
      wallet_balance NUMERIC NOT NULL DEFAULT 0, license_plate TEXT DEFAULT '',
      created_at TIMESTAMPTZ NOT NULL DEFAULT now()
    )`);
    await ensurePasswordRecoverySchema(pool);
    await ensurePasswordRecoverySchema(pool);
    oldHash = await bcrypt.hash('MatKhauCu2026!', 10);
    await pool.query(`INSERT INTO users (id, phone_number, password_hash, full_name, role, wallet_balance)
      VALUES ('admin', '0380000000', $1, 'Admin', 'ADMIN', 0),
             ('nhi', $2, $1, 'Nhi', 'USER', 123000)`, [oldHash, phone]);
    const filename = require.resolve('../src/db');
    require.cache[filename] = { id: filename, filename, loaded: true, exports: { pool } };
    ({ signToken } = require('../src/auth'));
    adminToken = signToken({ id: 'admin', role: 'ADMIN', auth_version: 0 });
    userToken = signToken({ id: 'nhi', role: 'USER', auth_version: 0 });
    const app = express();
    app.use(express.json());
    app.use('/api/auth', require('../src/routes/auth'));
    app.use('/api/admin', require('../src/routes/admin'));
    app.use('/api/users', require('../src/routes/users'));
    server = await new Promise(resolve => {
      const instance = app.listen(0, '127.0.0.1', () => resolve(instance));
    });
    baseUrl = `http://127.0.0.1:${server.address().port}/api`;
  });

  after(async () => {
    if (server) await new Promise(resolve => server.close(resolve));
    if (pool) await pool.end();
    if (ownerPool) {
      await ownerPool.query(`DROP SCHEMA IF EXISTS ${schema} CASCADE`);
      await ownerPool.end();
    }
  });

  async function request(path, body, token) {
    const response = await fetch(baseUrl + path, {
      method: body === undefined ? 'GET' : 'POST',
      headers: { 'Content-Type': 'application/json', ...(token ? { Authorization: `Bearer ${token}` } : {}) },
      ...(body === undefined ? {} : { body: JSON.stringify(body) })
    });
    return { status: response.status, body: await response.json(), headers: response.headers };
  }

  async function issue() {
    const result = await request('/admin/users/nhi/recovery-code', {}, adminToken);
    assert.equal(result.status, 200);
    assert.equal(result.headers.get('cache-control'), 'no-store');
    assert.match(result.body.recovery_code, /^[A-F0-9]{4}(-[A-F0-9]{4}){3}$/);
    return result.body.recovery_code;
  }

  function reset(code, password = newPassword, phoneNumber = phone) {
    return request('/auth/reset-password', { phone_number: phoneNumber, recovery_code: code, new_password: password });
  }

  test('only authenticated admin can issue codes, active non-admin targets only', async () => {
    assert.equal((await request('/admin/users/nhi/recovery-code', {})).status, 401);
    assert.equal((await request('/admin/users/nhi/recovery-code', {}, userToken)).status, 403);
    assert.equal((await request('/admin/users/admin/recovery-code', {}, adminToken)).status, 400);
    assert.equal((await request('/admin/users/missing/recovery-code', {}, adminToken)).status, 400);
    await pool.query("UPDATE users SET is_active = FALSE WHERE id = 'nhi'");
    assert.equal((await request('/admin/users/nhi/recovery-code', {}, adminToken)).status, 400);
    await pool.query("UPDATE users SET is_active = TRUE WHERE id = 'nhi'");
  });

  test('codes are hashed, expire in 15 minutes, replacement invalidates old code', async () => {
    const first = await issue();
    const { rows } = await pool.query("SELECT *, expires_at - created_at AS lifetime FROM password_resets WHERE user_id = 'nhi'");
    assert.equal(rows[0].code_hash, crypto.createHash('sha256').update(first.replaceAll('-', '')).digest('hex'));
    assert.equal(rows[0].lifetime.minutes, 15);
    assert.equal(rows[0].issued_by, 'admin');
    const second = await issue();
    assert.notEqual(first, second);
    assert.equal((await reset(first)).status, 401);
  });

  test('bad input and UTF-8 passwords over bcrypt limit are rejected', async () => {
    assert.equal((await reset('ABCD', 'short')).status, 400);
    assert.equal((await reset('ABCD', 'á'.repeat(37))).status, 400);
    assert.equal((await reset('ABCD', newPassword, 'abc')).status, 400);
    assert.equal((await request('/auth/reset-password', { phone_number: phone, recovery_code: [], new_password: newPassword })).status, 400);
  });

  test('unknown account, blocked account, admin and expired code cannot reset', async () => {
    const code = await issue();
    const unknown = await reset(code, newPassword, '0389999999');
    assert.equal(unknown.status, 401);
    assert.equal((await reset(code, newPassword, '0380000000')).status, 401);
    await pool.query("UPDATE users SET is_active = FALSE WHERE id = 'nhi'");
    assert.equal((await reset(code)).status, 401);
    await pool.query("UPDATE users SET is_active = TRUE WHERE id = 'nhi'");
    await pool.query("UPDATE password_resets SET expires_at = now() - interval '1 second' WHERE user_id = 'nhi'");
    const expired = await reset(code);
    assert.equal(expired.status, 401);
    assert.deepEqual(expired.body, unknown.body);
  });

  test('five incorrect guesses block even the correct code; reissue clears attempts', async () => {
    const code = await issue();
    for (let i = 0; i < 5; i++) assert.equal((await reset('ZZZZ-ZZZZ-ZZZZ-ZZZZ')).status, 401);
    assert.equal((await reset(code)).status, 401);
    const { rows } = await pool.query("SELECT attempts FROM password_resets WHERE user_id = 'nhi'");
    assert.equal(rows[0].attempts, 5);
    await issue();
    const cleared = await pool.query("SELECT attempts FROM password_resets WHERE user_id = 'nhi'");
    assert.equal(cleared.rows[0].attempts, 0);
  });

  test('changing a known password revokes any outstanding recovery code', async () => {
    const code = await issue();
    const changed = await request('/users/me/change-password', {
      current_password: 'MatKhauCu2026!', new_password: 'MatKhauThuong2026!'
    }, userToken);
    assert.equal(changed.status, 200);
    assert.equal((await reset(code)).status, 401);
    // Restore only this isolated fixture for the remaining recovery cases.
    await pool.query("UPDATE users SET password_hash = $1 WHERE id = 'nhi'", [oldHash]);
  });

  test('a password write failure rolls back code consumption and leaves the account unchanged', async () => {
    const code = await issue();
    await pool.query(`CREATE FUNCTION reject_password_write() RETURNS trigger LANGUAGE plpgsql AS $$
      BEGIN RAISE EXCEPTION 'intentional test failure'; END $$`);
    await pool.query(`CREATE TRIGGER reject_password_write BEFORE UPDATE OF password_hash ON users
      FOR EACH ROW EXECUTE FUNCTION reject_password_write()`);
    try {
      assert.equal((await reset(code)).status, 500);
      const recovery = await pool.query("SELECT used_at FROM password_resets WHERE user_id = 'nhi'");
      assert.equal(recovery.rows[0].used_at, null);
      const account = await pool.query("SELECT password_hash, auth_version FROM users WHERE id = 'nhi'");
      assert.equal(account.rows[0].password_hash, oldHash);
      assert.equal(account.rows[0].auth_version, 0);
    } finally {
      await pool.query('DROP TRIGGER reject_password_write ON users');
    }
  });

  test('concurrent reset consumes once, keeps wallet, rejects old sessions and allows new login', async () => {
    const code = await issue();
    const before = await request('/users/me', undefined, userToken);
    assert.equal(before.status, 200);
    const results = await Promise.all([reset(code.toLowerCase().replaceAll('-', ' ')), reset(code)]);
    assert.deepEqual(results.map(r => r.status).sort(), [200, 401]);
    const { rows } = await pool.query("SELECT * FROM users WHERE id = 'nhi'");
    assert.ok(await bcrypt.compare(newPassword, rows[0].password_hash));
    assert.equal(rows[0].wallet_balance, '123000');
    assert.equal(rows[0].auth_version, 1);
    assert.equal((await request('/users/me', undefined, userToken)).status, 401);
    const legacyToken = jwt.sign({ sub: 'nhi' }, process.env.JWT_SECRET);
    assert.equal((await request('/users/me', undefined, legacyToken)).status, 401);
    assert.equal((await request('/auth/login', { phone_number: phone, password: 'MatKhauCu2026!' })).status, 401);
    const login = await request('/auth/login', { phone_number: phone, password: newPassword });
    assert.equal(login.status, 200);
    assert.equal((await request('/users/me', undefined, login.body.token)).status, 200);
    assert.equal((await reset(code)).status, 401);
  });
});
