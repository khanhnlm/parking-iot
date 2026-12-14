-- ============================================================================
-- Schema: Hệ thống bãi đỗ xe (Node.js + PostgreSQL)
-- Thiết kế bám sát các collection Firestore đang dùng trong app Flutter hiện
-- có (users, rfid_cards, parking_slots, parking_sessions, gate_logs, settings)
-- để việc chuyển đổi backend không phải viết lại toàn bộ UI/model, chỉ đổi
-- tầng gọi API. Có bổ sung: wallet_transactions (ledger ví), floors/devices
-- (chỗ để tích hợp MCU controller/ESP32-CAM sau này).
-- ============================================================================

BEGIN;

CREATE EXTENSION IF NOT EXISTS pgcrypto;

-- ----------------------------------------------------------------------------
-- users — mirror của model UserModel (Dart)
-- ----------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS users (
  id              TEXT PRIMARY KEY,             -- vd: users_0000 (giữ đúng format app cũ)
  phone_number    VARCHAR(15) NOT NULL UNIQUE,
  password_hash   VARCHAR(255) NOT NULL,
  full_name       VARCHAR(100) NOT NULL,
  license_plate   VARCHAR(20) DEFAULT '',
  wallet_balance  NUMERIC(12,2) NOT NULL DEFAULT 0 CHECK (wallet_balance >= 0),
  role            VARCHAR(10) NOT NULL DEFAULT 'USER'
                  CHECK (role IN ('USER','ADMIN')),
  is_active       BOOLEAN NOT NULL DEFAULT TRUE,
  created_at      TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- Nâng cấp an toàn cho database đã tồn tại trước khi có phân quyền.
ALTER TABLE users ADD COLUMN IF NOT EXISTS role VARCHAR(10) NOT NULL DEFAULT 'USER';
ALTER TABLE users ADD COLUMN IF NOT EXISTS is_active BOOLEAN NOT NULL DEFAULT TRUE;
ALTER TABLE users ADD COLUMN IF NOT EXISTS auth_version INTEGER NOT NULL DEFAULT 0;

CREATE TABLE IF NOT EXISTS password_resets (
  user_id TEXT PRIMARY KEY REFERENCES users(id) ON DELETE CASCADE,
  code_hash CHAR(64) NOT NULL,
  issued_by TEXT NOT NULL REFERENCES users(id),
  expires_at TIMESTAMPTZ NOT NULL,
  attempts SMALLINT NOT NULL DEFAULT 0 CHECK (attempts BETWEEN 0 AND 5),
  used_at TIMESTAMPTZ,
  created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

DO $$
BEGIN
  IF NOT EXISTS (
    SELECT 1 FROM pg_constraint WHERE conname = 'users_role_check'
  ) THEN
    ALTER TABLE users ADD CONSTRAINT users_role_check CHECK (role IN ('USER','ADMIN'));
  END IF;
END $$;

-- PostgreSQL chỉ cho phép duy nhất một dòng có role ADMIN.
CREATE UNIQUE INDEX IF NOT EXISTS uq_users_single_admin
  ON users (role) WHERE role = 'ADMIN';

-- ----------------------------------------------------------------------------
-- wallet_transactions — ledger ví (KHÔNG có trong app cũ, thêm để có lịch sử
-- nạp/trừ tiền minh bạch thay vì chỉ ghi đè wallet_balance)
-- ----------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS wallet_transactions (
  id              BIGSERIAL PRIMARY KEY,
  user_id         TEXT NOT NULL REFERENCES users(id) ON DELETE CASCADE,
  session_id      TEXT,
  type            VARCHAR(20) NOT NULL CHECK (type IN ('topup','booking_fee','extend_fee','parking_fee','refund','admin_adjustment')),
  amount          NUMERIC(12,2) NOT NULL,        -- dương = cộng, âm = trừ
  balance_after   NUMERIC(12,2) NOT NULL,
  created_at      TIMESTAMPTZ NOT NULL DEFAULT now()
);
CREATE INDEX IF NOT EXISTS idx_wallet_tx_user ON wallet_transactions(user_id);

-- Cho phép migration từ schema cũ bổ sung loại giao dịch do admin điều chỉnh.
ALTER TABLE wallet_transactions DROP CONSTRAINT IF EXISTS wallet_transactions_type_check;
ALTER TABLE wallet_transactions ADD CONSTRAINT wallet_transactions_type_check
  CHECK (type IN ('topup','booking_fee','extend_fee','parking_fee','refund','admin_adjustment'));

-- ----------------------------------------------------------------------------
-- rfid_cards — mirror của model RfidCard
-- ----------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS rfid_cards (
  id          TEXT PRIMARY KEY DEFAULT ('card_' || substr(md5(random()::text), 1, 10)),
  rfid_uid    VARCHAR(50) NOT NULL UNIQUE,
  is_active   BOOLEAN NOT NULL DEFAULT TRUE
);

-- ----------------------------------------------------------------------------
-- floors — tầng của bãi đỗ (mở rộng: hiện tại app dùng "zone" = số tầng dạng chuỗi)
-- ----------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS floors (
  floor_number  INT PRIMARY KEY,
  description   VARCHAR(100)
);

-- ----------------------------------------------------------------------------
-- parking_slots — mirror của model ParkingSlot
-- ----------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS parking_slots (
  id          TEXT PRIMARY KEY,              -- vd: slot_1-01
  slot_code   VARCHAR(20) NOT NULL UNIQUE,    -- vd: 1-01  (tầng-số)
  floor_number INT REFERENCES floors(floor_number),
  status      VARCHAR(20) NOT NULL DEFAULT 'AVAILABLE'
              CHECK (status IN ('AVAILABLE','RESERVED','OCCUPIED','LOCKED'))
);

-- ----------------------------------------------------------------------------
-- devices — ESP32-CAM / MCU controller chính / MCU nâng hạ / MCU đưa xe
-- (chưa được app dùng tới, nhưng chuẩn bị sẵn cho phần cơ khí sau này)
-- ----------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS devices (
  device_code       VARCHAR(50) PRIMARY KEY,
  device_type       VARCHAR(30) NOT NULL DEFAULT 'other' CHECK (device_type IN (
                      'esp32cam_entry','esp32cam_exit',
                      'mcu_main_controller','mcu_lift','mcu_shuttle',
                      'barrier_entry','barrier_exit','other'
                    )),
  parent_device_code VARCHAR(50) REFERENCES devices(device_code),
  status            VARCHAR(20) NOT NULL DEFAULT 'offline',
  last_seen_at      TIMESTAMPTZ
);

-- ----------------------------------------------------------------------------
-- parking_sessions — mirror của model ParkingSession (bảng trung tâm, hợp
-- nhất reservation + session như logic app cũ: 1 dòng đi từ BOOKED -> ACTIVE
-- -> COMPLETED)
-- ----------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS parking_sessions (
  id            TEXT PRIMARY KEY,          -- vd: 130926000 (DDMMYY + số thứ tự)
  user_id       TEXT REFERENCES users(id) ON DELETE SET NULL,     -- NULL = khách vãng lai
  card_id       TEXT,                                              -- rfid_uid nếu là khách vãng lai
  slot_id       TEXT REFERENCES parking_slots(id) ON DELETE SET NULL,
  plate_number  VARCHAR(30) NOT NULL,
  entry_time    TIMESTAMPTZ,
  request_time  TIMESTAMPTZ,
  exit_time     TIMESTAMPTZ,               -- vừa là "giờ hết hạn giữ chỗ" (khi BOOKED) vừa là "giờ ra" (khi COMPLETED)
  total_fee     NUMERIC(12,2) NOT NULL DEFAULT 0,
  status        VARCHAR(20) NOT NULL DEFAULT 'BOOKED'
                CHECK (status IN ('BOOKED','ACTIVE','RETRIEVING','COMPLETED','EXPIRED')),
  action_taken  VARCHAR(50) DEFAULT '',
  -- denormalized để đọc nhanh không cần join, giống app cũ
  slot_code     VARCHAR(20),
  user_name     VARCHAR(100),
  user_phone    VARCHAR(15)
);
CREATE INDEX IF NOT EXISTS idx_sessions_status ON parking_sessions(status);
CREATE INDEX IF NOT EXISTS idx_sessions_plate ON parking_sessions(plate_number);
CREATE INDEX IF NOT EXISTS idx_sessions_user ON parking_sessions(user_id);
CREATE INDEX IF NOT EXISTS idx_sessions_card ON parking_sessions(card_id);

-- Chỉ 1 session đang ACTIVE cho mỗi ô đỗ / mỗi biển số / mỗi thẻ RFID
CREATE UNIQUE INDEX IF NOT EXISTS uq_sessions_active_slot
  ON parking_sessions(slot_id) WHERE status IN ('ACTIVE','RETRIEVING') AND slot_id IS NOT NULL;

-- ----------------------------------------------------------------------------
-- gate_logs — mirror của model GateLog
-- ----------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS gate_logs (
  id              BIGSERIAL PRIMARY KEY,
  gate_type       VARCHAR(10) NOT NULL CHECK (gate_type IN ('ENTRY','EXIT')),
  detected_plate  VARCHAR(30) DEFAULT '',
  rfid_scanned    VARCHAR(50) DEFAULT '',
  image_url       VARCHAR(255) DEFAULT '',
  device_code     VARCHAR(50) REFERENCES devices(device_code),
  session_id      TEXT REFERENCES parking_sessions(id) ON DELETE SET NULL,
  timestamp       TIMESTAMPTZ NOT NULL DEFAULT now()
);
CREATE INDEX IF NOT EXISTS idx_gate_logs_timestamp ON gate_logs(timestamp DESC);

-- Durable app/RFID exit commands; completion is acknowledged by the ESP32
-- only after HC-SR04 sees the car pass and the barrier closes.
CREATE TABLE IF NOT EXISTS gate_commands (
  id BIGSERIAL PRIMARY KEY,
  session_id TEXT NOT NULL UNIQUE REFERENCES parking_sessions(id) ON DELETE CASCADE,
  device_code VARCHAR(50) NOT NULL,
  plate_number VARCHAR(30) NOT NULL,
  customer_type VARCHAR(10) NOT NULL CHECK (customer_type IN ('APP','RFID')),
  status VARCHAR(12) NOT NULL DEFAULT 'PENDING' CHECK (status IN ('PENDING','COMPLETED')),
  created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
  completed_at TIMESTAMPTZ
);
CREATE INDEX IF NOT EXISTS idx_gate_commands_pending
  ON gate_commands(device_code, id) WHERE status = 'PENDING';

-- Durable lift/rotate commands for main_park/main_controller (polled via
-- GET /api/park/command, acknowledged via POST /api/park/command/:id/complete).
CREATE TABLE IF NOT EXISTS park_commands (
  id BIGSERIAL PRIMARY KEY,
  session_id TEXT REFERENCES parking_sessions(id) ON DELETE CASCADE, -- NULL voi PREFETCH
  device_code VARCHAR(50) NOT NULL,
  command_type VARCHAR(10) NOT NULL CHECK (command_type IN ('STORE','RETRIEVE','PREFETCH')),
  slot_code VARCHAR(20) NOT NULL,
  target_floor SMALLINT NOT NULL,
  target_angle SMALLINT NOT NULL,
  status VARCHAR(12) NOT NULL DEFAULT 'PENDING' CHECK (status IN ('PENDING','COMPLETED','FAILED')),
  created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
  completed_at TIMESTAMPTZ,
  -- Pallet handling: prefetch = bring the target slot's pallet down first (entrance empty);
  -- refill_* = after storing, bring this slot's empty pallet down to the entrance;
  -- stash_*  = STORE: move the target empty pallet to this vacant slot before storing;
  --            RETRIEVE: return the entrance's empty pallet to this slot.
  prefetch BOOLEAN NOT NULL DEFAULT false,
  refill_slot_code VARCHAR(20),
  refill_floor SMALLINT,
  refill_angle SMALLINT,
  stash_slot_code VARCHAR(20),
  stash_floor SMALLINT,
  stash_angle SMALLINT,
  UNIQUE (session_id, command_type)
);
CREATE INDEX IF NOT EXISTS idx_park_commands_pending
  ON park_commands(device_code, id) WHERE status = 'PENDING';

CREATE TABLE IF NOT EXISTS park_startup_resets (
  device_code VARCHAR(50) NOT NULL,
  boot_id VARCHAR(32) NOT NULL CHECK (boot_id ~ '^[0-9a-f]{32}$'),
  deleted_count INTEGER NOT NULL CHECK (deleted_count >= 0),
  created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
  PRIMARY KEY (device_code, boot_id)
);

-- ----------------------------------------------------------------------------
-- settings — mirror của collection settings/parking_fees (key-value dạng jsonb)
-- ----------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS settings (
  key     TEXT PRIMARY KEY,
  data    JSONB NOT NULL
);


-- Per-slot pallets. Additive migration: existing motion commands stay version 1.
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS workflow_version SMALLINT NOT NULL DEFAULT 1;
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS gate_device_code VARCHAR(50);
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS phase VARCHAR(20) NOT NULL DEFAULT 'QUEUED';
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS error_code VARCHAR(64);
ALTER TABLE gate_commands ADD COLUMN IF NOT EXISTS event_type VARCHAR(5) NOT NULL DEFAULT 'EXIT';
ALTER TABLE gate_commands ADD COLUMN IF NOT EXISTS park_command_id BIGINT;
ALTER TABLE gate_commands ADD COLUMN IF NOT EXISTS opened_at TIMESTAMPTZ;
ALTER TABLE gate_commands DROP CONSTRAINT IF EXISTS gate_commands_session_id_key;
CREATE UNIQUE INDEX IF NOT EXISTS uq_gate_session_event ON gate_commands(session_id, event_type);
CREATE UNIQUE INDEX IF NOT EXISTS uq_gate_park_command ON gate_commands(park_command_id);
ALTER TABLE parking_sessions DROP CONSTRAINT IF EXISTS parking_sessions_status_check;
ALTER TABLE parking_sessions ADD CONSTRAINT parking_sessions_status_check
  CHECK (status IN ('BOOKED','PARKING','ACTIVE','RETRIEVING','COMPLETED','EXPIRED'));
DROP INDEX IF EXISTS uq_sessions_active_slot;
CREATE UNIQUE INDEX uq_sessions_active_slot ON parking_sessions(slot_id)
  WHERE status IN ('PARKING','ACTIVE','RETRIEVING') AND slot_id IS NOT NULL;

COMMIT;
