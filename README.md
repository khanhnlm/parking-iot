# Mo hinh bai do xe o to tu dong nhieu tang ung dung IoT

| Thu muc | Noi dung |
|---|---|
| `backend/` | Backend Node.js + Express + Socket.IO, ket noi PostgreSQL (`npm install`, `npm run migrate`, `npm start`). Sao chep `.env.example` thanh `.env` truoc khi chay. |
| `database/` | `schema.sql` (13 bang), cac file migration va tai lieu thiet ke CSDL. |
| `firmware/main_controller/` | ESP32 DevKit V1: 2 DRV8825 (nang ha, xoay) + xi lanh dien, FreeRTOS, poll lenh STORE/RETRIEVE tu backend (PlatformIO). |
| `firmware/gate_controller/` | ESP32-S3 khoi cong: OV2640, HC-SR04, RC522, servo, LCD I2C (PlatformIO). |
| `firmware/tools/` | Chuong trinh thu cam bien HC-SR04. |
| `hardware/` | Ban ve KiCad (so do nguyen ly, PCB, PDF, anh 2D), thu vien linh kien rieng va file Gerber cua mach khoi cong va bo dieu khien chinh. |
