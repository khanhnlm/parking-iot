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
