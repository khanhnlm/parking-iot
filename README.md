# AIoT Multi-Storey Smart Parking System

![ESP32](https://img.shields.io/badge/ESP32-FreeRTOS-blue)
![ESP32-S3](https://img.shields.io/badge/ESP32--S3-Gate%20unit-blue)
![Node.js](https://img.shields.io/badge/Node.js-Express-green)
![PostgreSQL](https://img.shields.io/badge/PostgreSQL-database-336791)
![KiCad](https://img.shields.io/badge/KiCad-2--layer%20PCB-orange)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

A working scale model of an automated car park with 2 parking levels and 8 slots. The gate identifies each car by license plate or RFID card. A lift with a rotating platform then stores the car in its slot and brings it back on request.

This is a graduation thesis project in Internet of Things at the Posts and Telecommunications Institute of Technology (PTIT), HCMC Campus.

[![Demo: the lift moving a car to its slot](docs/images/demo.jpg)](docs/VideoDemo.mp4)

**[Demo video](docs/VideoDemo.mp4)** | **[Thesis report (PDF, Vietnamese)](docs/BaoCao_DATN.pdf)**

## Contents

- [Features](#features)
- [System architecture](#system-architecture)
- [How it works](#how-it-works)
- [Hardware](#hardware)
- [Firmware](#firmware)
- [Results](#results)
- [Getting started](#getting-started)
- [Repository structure](#repository-structure)
- [Known limitations](#known-limitations)
- [Team](#team)
- [License](#license)

## Features

- **Automatic storage and retrieval:** the lift, rotating platform and pallet actuator move cars between the entrance and 8 slots.
- **Two ways to identify a car:** license plate recognition for customers with a booking, RFID cards for walk-in customers.
- **Safe gate sequence:** the barrier opens only after the pallet is ready at the entrance.
- **Booking and payment:** slot reservation, hourly fees and an in-app wallet.
- **On-site setup:** Wi-Fi configuration, position calibration and over-the-air (OTA) firmware updates from a phone browser.
- **State saved across restarts:** axis positions and actuator state are kept in flash, and the lift never moves on its own at startup. After a power loss during a cycle, an operator must check the real position first.

## System architecture

```mermaid
flowchart LR
    App["Mobile app<br/>(Flutter) *"]
    AI["Plate recognition service<br/>(YOLO11n + PaddleOCR) *"]
    BE["Backend<br/>(Node.js, Express, Socket.IO)"]
    DB[("PostgreSQL")]
    Gate["Gate unit<br/>(ESP32-S3)"]
    Main["Main controller<br/>(ESP32)"]

    App <-->|"HTTP, Socket.IO"| BE
    Gate -->|"JPEG image"| AI
    AI -->|"plate number"| BE
    Gate <-->|"RFID, gate commands"| BE
    Main <-->|"store / retrieve commands"| BE
    BE <--> DB
```

\* The mobile app and the plate recognition service are part of the thesis but are **not included in this repository**.

The two controllers never talk to each other directly. The backend coordinates them through command queues stored in PostgreSQL, and each device polls for its own commands over HTTP.

## How it works

Each slot has its own pallet. The entrance is kept empty between two operations.

**Storing a car**

1. The HC-SR04 sensor detects a car 2–17 cm from the gate, and the camera takes a photo.
2. The plate is read and compared with current bookings. If there is no match, the driver has 15 seconds to scan an RFID card.
3. The backend assigns a slot, and the lift brings that slot's empty pallet to the entrance.
4. The barrier opens, the car drives onto the pallet, and the barrier closes.
5. The lift stores the pallet and the car in the slot.

**Retrieving a car**

1. The customer requests the car in the app or scans the RFID card, and the backend calculates the fee.
2. The lift brings the pallet with the car to the entrance.
3. The barrier opens, and the car leaves.
4. The lift returns the empty pallet, and the slot becomes available again.

## Hardware

| Unit | Main components |
|---|---|
| **Main controller** | ESP32 DevKit (30 pins), 3 NEMA17 stepper motors, 2 DRV8825 drivers, 5 V electric linear actuator, 12 V 5 A adapter, 5 V buck converter |
| **Gate unit** | ESP32-S3-WROOM-1 N16R8, OV2640 camera, HC-SR04 ultrasonic sensor, RC522 RFID reader, barrier servo, 16x2 I2C LCD |

The lift uses two lead screws, each turned by its own NEMA17. These two motors are wired in parallel on one DRV8825, so they receive the same step pulses and stay in sync. The third motor rotates the platform and has its own driver.

<details>
<summary><b>Main controller pin map</b></summary>

| Signal | Lift driver | Rotation driver |
|---|---|---|
| STEP | GPIO26 | GPIO14 |
| DIR | GPIO27 | GPIO33 |
| EN (active low) | GPIO25 | GPIO13 |

| Signal | Pin | Logic |
|---|---|---|
| Linear actuator S+ | GPIO18 | Low = extend, High = retract |

MODE2 is tied to 3.3 V on both drivers, which selects 1/16 microstepping.
The source of truth is [`pinmap.h`](firmware/main_controller/src/pinmap.h). For the gate unit, see its [schematic](hardware/gate_controller/gate_controller.pdf).

</details>

### PCBs

Both boards are 2-layer designs made in KiCad.

| Board | Size | Input | Files |
|---|---|---|---|
| Main controller | 99 × 81.6 mm | 12 V | [Schematic and layout (PDF)](hardware/main_controller/main_controller.pdf), [KiCad](hardware/main_controller), [Gerber](hardware/gerber/main_controller_gerber.zip) |
| Gate unit | 99.5 × 99.5 mm | 5 V (USB-C) | [Schematic and layout (PDF)](hardware/gate_controller/gate_controller.pdf), [KiCad](hardware/gate_controller), [Gerber](hardware/gerber/gate_controller_gerber.zip) |

## Firmware

### Main controller (ESP32)

Two FreeRTOS tasks are pinned to separate cores, so a slow network does not disturb the step pulses.

```mermaid
flowchart LR
    BE["Backend"] <-->|HTTP| Net["net_task<br/>(core 0)"]
    Net -->|"store / retrieve queue"| Motor["motor_task<br/>(core 1)"]
    Net -->|"vehicle status queue"| Motor
    Motor -->|"result queue"| Net
    Motor --> Act["Lift, rotation, actuator"]
```

- **Motion:** 3200 pulses per revolution and 400 pulses per mm on the lift, with linear acceleration and deceleration.
- **Positions:** slots use fixed coordinates in [`park_coordinates.h`](firmware/main_controller/src/park_coordinates.h), measured from one calibrated origin.
- **Actuator timing:** a stroke takes about 2 seconds. The firmware waits 5 seconds so the mechanism can settle before the next move.
- **Setting mode:** a built-in web page for calibration, test moves, software emergency stop, network settings and OTA updates.

### Gate unit (ESP32-S3)

- The main loop runs the sensor, camera, barrier and gate sequence. RFID reading and backend polling run in separate tasks.
- A car is accepted only after at least 6 consecutive readings over 700 ms, which filters out noise.
- Completed gate commands are saved to flash, so a reset does not open the barrier twice for the same command.

## Results

These figures come from the [thesis report](docs/BaoCao_DATN.pdf), chapter 4, and were measured on the scale model unless noted.

| Test | Result |
|---|---|
| Full store and retrieve cycle, complete system | **28/30 runs (93.33%)** |
| Each store or retrieve use case, tested separately | 29/30 to 30/30 runs |
| Full plate read correctly | 28/30 runs (93.33%) |
| Car detection (HC-SR04) | 30/30 runs |
| RFID card reading | 30/30 runs |
| Plate detection model, validation set | 99.24% precision, 99.18% recall, 99.48% mAP50 |
| Plate recognition time | About 1 s per image (laptop CPU) |

One store or retrieve cycle takes about 2.5 minutes for level 1 and 3.5 minutes for level 2. These times are calculated from motion parameters with a 2-second actuator stroke. They do not include the extra settling time in the firmware.

## Getting started

### Requirements

- Node.js 18 or later
- PostgreSQL
- [PlatformIO](https://platformio.org/)
- All devices and the server on the same 2.4 GHz Wi-Fi network

### 1. Backend

Create an empty PostgreSQL database, then:

```bash
cd backend
npm install
cp .env.example .env
```

Edit `.env` before continuing. Set at least `DATABASE_URL`, `JWT_SECRET` and `ADMIN_PASSWORD` (8 characters or more).

```bash
npm run migrate        # create the tables
npm run admin:create   # create the admin account
npm start              # http://localhost:4000
```

### 2. Main controller

```bash
cd firmware/main_controller
pio run -t upload
```

1. Press and release **RESET**, then hold **BOOT** for about 1.5 seconds to enter setting mode.
2. Connect to the `PARK-SETUP-xxxx` Wi-Fi network and open `http://192.168.4.1`.
3. Set the Wi-Fi network, server address and device code. The code must match `PARK_DEVICE_CODE` in `.env`.
4. Move the lift to the entrance at the LOW position, direction 0, with the actuator retracted. Save this as the origin.
5. Test the movement **without a car** before normal use.

The Serial commands are listed in [`COMMANDS.md`](firmware/main_controller/docs/COMMANDS.md) (Vietnamese). Some notes in that folder describe earlier versions, so check pins and coordinates against the source code.

### 3. Gate unit

```bash
cd firmware/gate_controller
pio run -t upload
```

Hold **BOOT** for 3 seconds while the board is running, then connect to the `SmartParking_Setup` Wi-Fi network to set the network and server address. More details are in the [gate unit guide](firmware/gate_controller/README.md) (Vietnamese).

Checking in a car needs the plate recognition service, which is not in this repository.

### Running the tests

```bash
cd backend && npm test
```

Current backend status: 31 of 39 tests pass, 2 are skipped because they need a separate test database, and 6 checkout tests fail.

The firmware logic tests run on a Windows PC. They need Python and the Visual Studio C++ Build Tools. Build the main controller with PlatformIO once first, because its tests use the downloaded ArduinoJson library:

```powershell
.\firmware\main_controller\tests\run-tests.ps1
.\firmware\gate_controller\tests\run-tests.ps1
```

## Repository structure

```text
parking-iot/
├── backend/               Node.js backend, migrations and tests
├── database/              PostgreSQL schema (13 tables) and design notes
├── docs/                  Thesis report, demo video and images
├── firmware/
│   ├── main_controller/   ESP32: lift, rotation and pallet actuator
│   ├── gate_controller/   ESP32-S3: camera, RFID, barrier and LCD
│   └── tools/             HC-SR04 test sketch
└── hardware/              KiCad projects, component library and Gerber files
```

## Known limitations

- The axes and the actuator have no position feedback, so the system cannot detect lost steps or a jam.
- In automatic mode, a failed move is only logged as a warning. There is no hardware emergency stop, so an operator must supervise the model.
- Plate recognition depends on lighting and on where the car stops.
- The HC-SR04 5 V ECHO signal is wired directly to a 3.3 V ESP32-S3 pin. Add a voltage divider if you build this board.
- Communication between the devices and the server is not authenticated or encrypted. Use it only on a trusted local network.

## Team

| Member | Main responsibilities |
|---|---|
| **Nguyen Luu Minh Khanh** ([@khanhnlm](https://github.com/khanhnlm)) | Transport mechanism (lift, rotation, pallet), main controller, database design |
| **Nguyen Van Hung** | Gate unit, plate recognition service, backend, mobile app |

## License

Released under the [MIT License](LICENSE).
