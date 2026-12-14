-- Only adds the durable exit command queue; no parking records are changed.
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
