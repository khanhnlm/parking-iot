# Automated Multi-Storey Car Parking Model Using IoT

Automated multi-storey car parking model (2 levels, 8 slots). A lift with a rotating platform stores and retrieves cars, and vehicles are identified by license plate recognition and RFID.

[![Demo video](docs/images/demo.jpg)](docs/VideoDemo.mp4)

- **Demo video:** [docs/VideoDemo.mp4](docs/VideoDemo.mp4)
- **Thesis report (Vietnamese):** [docs/BaoCao_DATN.pdf](docs/BaoCao_DATN.pdf)

## Repository structure

| Folder | Contents |
|---|---|
| `backend/` | Node.js + Express + Socket.IO backend connected to PostgreSQL (`npm install`, `npm run migrate`, `npm start`). Copy `.env.example` to `.env` before running. |
| `database/` | `schema.sql` (13 tables), migration files and database design notes. |
| `firmware/main_controller/` | ESP32 DevKit V1: two DRV8825 drivers (lift and rotation) plus an electric linear actuator, FreeRTOS, polls STORE/RETRIEVE commands from the backend (PlatformIO). |
| `firmware/gate_controller/` | ESP32-S3 gate unit: OV2640 camera, HC-SR04, RC522, servo, I2C LCD (PlatformIO). |
| `firmware/tools/` | HC-SR04 sensor test sketch. |
| `hardware/` | KiCad designs (schematics, PCB, PDF, 2D renders), custom component library and Gerber files for the gate board and the main controller board. |
| `docs/` | Thesis report (PDF, in Vietnamese) and demo video. |
