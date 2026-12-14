-- Durable lift/rotate commands for main_park/main_controller; no parking records are changed.
CREATE TABLE IF NOT EXISTS park_commands (
  id BIGSERIAL PRIMARY KEY,
  session_id TEXT NOT NULL REFERENCES parking_sessions(id) ON DELETE CASCADE,
  device_code VARCHAR(50) NOT NULL,
  command_type VARCHAR(10) NOT NULL CHECK (command_type IN ('STORE','RETRIEVE')),
  slot_code VARCHAR(20) NOT NULL,
  target_floor SMALLINT NOT NULL,
  target_angle SMALLINT NOT NULL,
  status VARCHAR(12) NOT NULL DEFAULT 'PENDING' CHECK (status IN ('PENDING','COMPLETED','FAILED')),
  created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
  completed_at TIMESTAMPTZ,
  UNIQUE (session_id, command_type)
);
CREATE INDEX IF NOT EXISTS idx_park_commands_pending
  ON park_commands(device_code, id) WHERE status = 'PENDING';

-- Durable startup receipts: never prune while old requests may be retried.
CREATE TABLE IF NOT EXISTS park_startup_resets (
  device_code VARCHAR(50) NOT NULL,
  boot_id VARCHAR(32) NOT NULL CHECK (boot_id ~ '^[0-9a-f]{32}$'),
  deleted_count INTEGER NOT NULL CHECK (deleted_count >= 0),
  created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
  PRIMARY KEY (device_code, boot_id)
);

-- Pallet handling (interchangeable pallets; one empty pallet waits at the lift entrance):
-- prefetch = entrance was empty, bring the target slot's pallet down first;
-- refill_* = after storing, bring this slot's empty pallet down to the entrance;
-- stash_*  = STORE: move the target empty pallet to this vacant slot before storing;
--            RETRIEVE: put the entrance's empty pallet back into this slot.
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS prefetch BOOLEAN NOT NULL DEFAULT false;
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS refill_slot_code VARCHAR(20);
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS refill_floor SMALLINT;
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS refill_angle SMALLINT;
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS stash_slot_code VARCHAR(20);
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS stash_floor SMALLINT;
ALTER TABLE park_commands ADD COLUMN IF NOT EXISTS stash_angle SMALLINT;

-- PREFETCH: chi mang pallet cua o slot_code xuong cua vao (khi cam bien cong
-- thay xe toi ma cua vao chua co pallet) - khong gan voi phien do nao.
ALTER TABLE park_commands ALTER COLUMN session_id DROP NOT NULL;
ALTER TABLE park_commands DROP CONSTRAINT IF EXISTS park_commands_command_type_check;
ALTER TABLE park_commands ADD CONSTRAINT park_commands_command_type_check
  CHECK (command_type IN ('STORE','RETRIEVE','PREFETCH'));
