# SentryX: crash detection and emergency alerts for two-wheelers

**A small box on the bike that notices a crash, gives the rider time to cancel, and then sends their location to the people they trust.**

[![CI](https://github.com/Ganath-Avinash/SentryX_EMB_IITM/actions/workflows/ci.yml/badge.svg)](https://github.com/Ganath-Avinash/SentryX_EMB_IITM/actions/workflows/ci.yml)
![Hardware](https://img.shields.io/badge/Hardware-ESP32-blue)
![Model](https://img.shields.io/badge/Model-decision%20tree%20on%20device-green)
![App](https://img.shields.io/badge/App-React%20%7C%20Capacitor-blue)

IITM Road Safety Hackathon 2027 · Team Obsidian · Card 02: Proof of Concept

## The problem

In 2024, two-wheeler riders made up 46.2% of road deaths, according to the hackathon's theme brief. After a crash, a hurt or unconscious rider may not be able to call for help or say where they are. Simple shock sensors don't solve this, because potholes and hard braking set them off too.

## How it works

```mermaid
flowchart TD
 A[MPU6050 motion sensor, 200 Hz] --> B[ESP32: features and decision tree]
 B --> C{Crash?}
 C -->|No| A
 C -->|Yes| D[Stillness check]
 D --> E[Buzzer and countdown: 10, 30 or 60 s]
 E -->|Button or app: I'm OK| A
 E -->|No answer| F[GPS location]
 F --> G[SMS to saved contacts through SIM800L]
 B <-->|Bluetooth| H[Companion app]
 H --> E
```

- **Everything needed for an alert runs on the ESP32.** The phone is optional.
- **Two steps cut false alarms.** After the model says "crash", the firmware checks that the bike has gone still before it starts the countdown.
- **Contacts and countdown length** are set in the app and stored on the device, so they survive a power cut.

## Results of the crash model

A single decision tree, tested on a fall scenario and rides it had never seen (157 two-second windows):

| Measure | Result | Our target |
|---|---|---|
| Accuracy | **83.4%** | 90% |
| Crashes caught (recall) | **78.1%** (57 of 73) | 95% |
| Crash alerts that were right (precision) | **85.1%** | |
| Normal riding left alone (specificity) | **88.1%** (74 of 84) | 95% |

**It is not yet good enough for real use:** it missed 16 of 73 crash windows. These numbers are for the model alone, on recorded data. The stillness check and the complete device have not been measured in the same way. Rough roads were handled best (129 of 131 windows ignored, over all the data), and hard cornering worst (10 false alarms in 46).

Full report: [model evaluation](Model/embedded%20sys2/BINARY_CRASH_DETECTION_MODEL_EVALUATION.md).

## Status

| Part | State |
|---|---|
| Motion sensor, GPS, buzzer, LEDs, cancel button | Working in the firmware, with a separate test sketch |
| Crash model on the ESP32 | Built in |
| Bluetooth: live data, contacts, settings | Built in |
| SMS through SIM800L | Written, but **switched off by default**. Set `SIM800L_ENABLED` to `1` when the module and a SIM card are fitted |
| Companion app | Working, with a simulator for use without hardware |
| Full test, from impact to received SMS | Not measured yet |
| Power saving with deep sleep | Planned |

## Companion app

| Module | Functionality |
|---|---|
| Authentication | Google OAuth and email/password |
| Dashboard | G-force, speed, pitch, roll, safety score, Leaflet map, ride sessions and BLE status |
| Emergency mode | Acoustic alarm, countdown, I'M OK cancellation and dispatch status |
| Contacts | Up to five contacts, categories and BLE synchronization |
| Garage | Vehicle profiles, driving licence upload and device information |
| Profile | Ride history, lifetime statistics, SOS timer, sound and theme settings |
| Simulator | Crash, pothole and braking events |

## Run it

```bash
git clone https://github.com/Ganath-Avinash/SentryX_EMB_IITM.git
cd SentryX_EMB_IITM
```

**App** (Node 22). Web Bluetooth needs Chrome or Edge. Without hardware, use the built-in simulator.

```bash
cd companion-app
npm install
npm run dev
```

Sign-in uses Firebase: put your own project's settings in `src/services/firebaseConfig.ts`.

**App server** (Express and MongoDB)

```bash
cd companion-app/server
npm install
cp .env.example .env      # then set MONGODB_URI
npm run dev               # http://localhost:5001
```

To use the server from a phone, enter your computer's Wi-Fi address in the app under Profile → Backend API Server.

**Firmware.** Open `hardware_test/SentryX/SentryX.ino` in the Arduino IDE, choose *ESP32 Dev Module*, and install NimBLE-Arduino, ArduinoJson and TinyGPSPlus. The wiring is listed at the top of the file. Run `hardware_test/hardware_test.ino` first to check each part.

**Model** (Python). The training steps are in [`Model/embedded sys2/README.md`](Model/embedded%20sys2/README.md).

## What is where

```text
hardware_test/SentryX/   final ESP32 firmware (v4.0) with the model built in
hardware_test/           an earlier firmware version and the hardware test sketch
companion-app/           React + Capacitor app (web and Android)
companion-app/server/    Express + MongoDB server
Model/embedded sys2/     data cleaning, training, evaluation and the ESP32 export
EMB-Dataset/             accelerometer recordings
Roadmap_EMB_CAPS.pdf     roadmap and hardware guide
```

## Hardware

| Part | Model | Connection | Rough cost |
|---|---|---|---:|
| Controller | ESP32 DevKit V1 | USB, Bluetooth | ₹350–500 |
| Motion sensor | GY-521 (MPU6050) | I2C | ₹150–250 |
| GPS | NEO-6M | UART | ₹400–650 |
| Mobile network | SIM800L EVB | UART | ₹450–750 |
| Alerts | Active buzzer, two LEDs, push button | GPIO | |
| Power | 18650 cell, TP4056, MT3608 | DC | ₹350–600 |

Do not connect a bare SIM800L directly to 5 V. Check your board's voltage and peak current first.

## Limits

Alerts depend on mobile coverage, GPS signal, battery and the box surviving the crash. An SMS to a contact does not mean an ambulance is on its way. Test only in controlled conditions, never by risking a rider.

## Demo and pitch

| Resource | Link |
|---|---|
| Pitch presentation | [Pitch Deck](https://drive.google.com/drive/folders/1nlOv9qL3Ei18FnbWS2NVO5ENhLYEOb_v?usp=drive_link)|
| Hardware | [Hardware demonstration](https://drive.google.com/file/d/1wURJPI0qZ4e6Y9DdiTDKzI65D_qS5o8v/view?usp=drive_link) |
| Software | [Software demonstration](https://drive.google.com/file/d/1uMnqGBdRQ9YP53ckR_fNPKR5PEfbhR12/view?usp=drive_link) |
| Crash in app | [Crash detection in companion app](https://drive.google.com/file/d/1UNbB7WVzPU7fT8mteu2v5KoUwN1dujcK/view?usp=drive_link) |
| Implementation | [System implementation](https://drive.google.com/file/d/1xPjCFxm43_7VJCLJEiZNSqn6UUnbclaD/view?usp=drive_link) |
| Working | [Working prototype demonstration](https://drive.google.com/file/d/1KVQdFOT5l2CXeDEjZ0E4z7lm3RKkclms/view?usp=drive_link) |
| Proof after crash | [Post-crash evidence](https://drive.google.com/file/d/166kasVLuzTf6brp4J-9Xc-L3wbCKi2yB/view?usp=drive_link) |
| SentryX product video | [Watch product video](https://drive.google.com/file/d/1N2SAi7S2cTch2ua8KHvNvLq8K4oclUY2/view?usp=drive_link) |

## Team Obsidian

| Team member | Responsibility | Individual contribution |
|---|---|---|
| Member 1 – Ganath Avinash GR | Embedded systems | ESP32 firmware, hardware interfacing and power management |
| Member 2 – Deva Dharshini P | Machine learning | Dataset preparation, Edge Impulse training and model evaluation |
| Member 3 – Dhikshitha RG | Application development | React application, Firebase authentication and BLE integration |
| Member 4 – Shreya R | System integration and validation | Emergency workflow, testing, documentation and deployment |

## Licence

© 2026 Team Obsidian. No open-source licence has been agreed yet.
