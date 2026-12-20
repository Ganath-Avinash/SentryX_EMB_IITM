# SentryX – Intelligent Two-Wheeler Post-Crash Detection and Emergency Response System

**IITM – Road Safety Hackathon 2027 | Team Obsidian | Card 02: Proof of Concept (PoC)**

![Status](https://img.shields.io/badge/Status-In%20Development-yellow?style=for-the-badge)
![Hardware](https://img.shields.io/badge/Hardware-ESP32-blue?style=for-the-badge)
![ML](https://img.shields.io/badge/ML-TinyML%20%7C%20Edge%20Impulse-green?style=for-the-badge)
![App](https://img.shields.io/badge/App-React%20%7C%20Vite-blue?style=for-the-badge)

## 1. Theme and Problem Definition

**Theme: Protecting Two-Wheeler Riders and Pedestrians**

In 2024, two-wheeler occupants accounted for 46.2% of road fatalities, pedestrians for 20.6%, and people aged 18–45 for 66.1%, according to the hackathon theme brief.

Following a two-wheeler crash, an injured or unconscious rider may be unable to communicate their location or request emergency assistance. Conventional threshold-based detection can also generate false alerts during pothole impacts and sudden braking. SentryX addresses delayed notification through intelligent crash classification and autonomous emergency messaging.

## 2. Solution Overview

SentryX combines ESP32, TinyML, GPS, GSM, voice assistance and a BLE-connected companion application for two-wheeler commuters, students, delivery riders and fleet operators.

- **Intelligent detection:** MPU6050 six-axis IMU and Edge Impulse TinyML classification.
- **Voice prompts:** DFPlayer Mini and speaker warn the rider of an impending SOS.
- **Rider verification:** Physical button or app cancellation within 10, 30 or 60 seconds.
- **Autonomous SOS:** SIM800L sends GPS coordinates to registered contacts without requiring an active smartphone connection, subject to network availability.
- **Companion app:** Live telemetry, emergency contacts, vehicle profiles and ride history.
- **Power efficiency:** ESP32 deep sleep and IMU wake-up interrupts are part of the design.

## 3. How It Works

### Overall workflow

```mermaid
flowchart TD
 A[MPU6050 motion sensing] --> B[ESP32 TinyML inference]
 B --> C{Crash detected?}
 C -->|No| A
 C -->|Yes| D[Voice alert and SOS countdown]
 D --> E{Rider cancels?}
 E -->|Yes| A
 E -->|No| F[Acquire GPS coordinates]
 F --> G[SIM800L sends emergency SMS]
 G --> H[Registered emergency contacts]
 B <-->|BLE| I[Companion app]
 I --> E
```

### Embedded architecture

```mermaid
flowchart LR
 A[MPU6050] -->|I2C| B[ESP32]
 C[Cancel button] -->|GPIO| B
 D[NEO-6M GPS] -->|UART| B
 B --> E[TinyML and emergency state machine]
 E -->|UART| F[SIM800L GSM]
 E -->|UART| G[DFPlayer Mini]
 G --> H[Speaker]
 B <-->|BLE| I[Companion app]
 J[Battery and power management] --> B
 J --> F
```

### Machine learning pipeline

```mermaid
flowchart LR
 A[Accelerometer data] --> B[Dataset preparation] --> C[Spectral analysis] --> D[Classifier training] --> E[Evaluation] --> F[Arduino library export] --> G[ESP32 deployment]
```

Edge Impulse extracts spectral frequencies and energy from time-series data. Neural network or Random Forest classifiers are candidate approaches for distinguishing crash and non-crash events. The final model is intended to run locally on the ESP32.

### Companion application

React, TypeScript and Vite provide the frontend; Firebase provides authentication and Web Bluetooth enables BLE communication.

| Module | Functionality |
|---|---|
| Authentication | Google OAuth and email/password |
| Dashboard | G-force, speed, pitch, roll, safety score, Leaflet map, ride sessions and BLE status |
| Emergency mode | Acoustic alarm, countdown, I'M OK cancellation and dispatch status |
| Contacts | Up to five contacts, categories and BLE synchronization |
| Garage | Vehicle profiles, driving licence upload and device information |
| Profile | Ride history, lifetime statistics, SOS timer, sound and theme settings |
| Simulator | Crash, pothole and braking events |

## 4. Setup and Run

### Clone repository

```bash
git clone https://github.com/Ganath-Avinash/SentryX_CTRL_EMB.git
cd SentryX_CTRL_EMB
```

### Repository structure

```text
SentryX_CTRL_EMB/
├── EMB-Dataset/           # Raw accelerometer CSV data
├── companion-app/         # React + Vite source
├── Roadmap_EMB_CAPS.pdf    # Roadmap and hardware guide
├── EMBEDDED PHASE 1.pdf    # Phase 1 specifications
└── README.md
```

### Hardware setup

Use Arduino IDE with ESP32 board support. Connect MPU6050 over I2C, GPS/GSM/DFPlayer over UART as specified in the hardware guide, the cancellation button over GPIO, and the speaker to the voice module. Assemble the battery and power circuit, validate modules independently, integrate the exported TinyML library and configure BLE. Refer to the repository PDFs for wiring and specifications. Verify the exact SIM800L EVB voltage and peak current requirements; do not connect a bare SIM800L directly to 5 V.

### Application setup

```bash
cd companion-app
npm install
```

Configure `src/services/firebaseConfig.ts` with your Firebase web application configuration. Enable Google and email/password authentication in Firebase Console.

```bash
npm run dev
```

Open the local URL displayed in the terminal. Use Chrome or Edge with Web Bluetooth support. The ESP32 should advertise as `SentryX` or `RIDE_CTRL`. Match the service and characteristic UUIDs in `src/services/bleService.ts` to the firmware. The app supports simulated mode when BLE is unavailable.

### TinyML setup

Import CSV data from `EMB-Dataset/` into Edge Impulse, configure time-series processing and spectral analysis, train and evaluate the classifier, export an Arduino library and integrate it into the firmware. Test inference using controlled sensor inputs.

## 5. Data and Components

| Component | Model / specification | Protocol | Estimated cost |
|---|---|---|---:|
| Microcontroller | ESP32 DevKit V1 | USB / BLE | ₹350–500 |
| IMU | GY-521 MPU6050 | I2C | ₹150–250 |
| GPS | U-blox NEO-6M | UART | ₹400–650 |
| GSM | SIM800L EVB | UART | ₹450–750 |
| Voice and alert | DFPlayer Mini, 3W 8Ω speaker, tactile button | UART / GPIO / audio | ₹100–250 |
| Power | 18650 Li-ion (3.7 V, 2000 mAh recommended), TP4056, MT3608 | DC | ₹350–600 |
| Assembly | Enclosure, mounting and wiring | — | ₹250–500 |
| **Total** | **Single prototype** | | **₹2,050–3,500** |

Costs are indicative estimates, not verified quotations.

**Dataset:** `EMB-Dataset/` contains raw accelerometer CSV data. Intended scenarios include normal riding, potholes, braking and crash-related motion. Dataset size, sampling rate, class distribution and train/test split remain to be documented.

## 6. Results and Validation

The project README documents hardware specifications, accelerometer datasets, application source code and a hardware simulator. Demonstration links are provided in Section 7. Numerical results should be added from actual test logs.

| Test | Condition | Expected outcome | Status |
|---|---|---|---|
| IMU | Controlled motion | Capture acceleration and angular velocity | Individual validation documented |
| GPS | Outdoor visibility | Obtain coordinates | Individual validation documented |
| GSM | Active SIM and coverage | Deliver SMS | Individual validation documented |
| Voice | Emergency trigger | Play audio prompt | Individual validation documented |
| App simulator | Crash, pothole, braking | Corresponding app behaviour | Simulator available |
| BLE | Compatible device and browser | Exchange telemetry and settings | Integration validation required |
| TinyML | Held-out samples | Classify crash/non-crash | Numerical results pending |
| End-to-end SOS | Controlled impact | Detect and deliver SMS | Numerical validation pending |
| Power | Active/sleep cycles | Reduced average current | Validation pending |

### Proposed performance targets (not measured results)

| Metric | Target | Measurement |
|---|---|---|
| Crash recall | ≥95% | Detected crashes / actual crashes |
| Accuracy | ≥90% | Correct predictions / test samples |
| False-positive rate | ≤5% | False crash predictions / non-crash samples |
| Detection latency | ≤2 seconds | Impact to classification |
| Cancellation | 10 / 30 / 60 seconds | Countdown timing |
| SMS success | ≥95% under supported network conditions | Delivered / attempted messages |
| GPS accuracy | ≤10 m in favourable outdoor conditions | Reported vs known position |
| Power | Below continuous active operation | Measured average current |

### Road safety impact and limitations

The intended impact is earlier emergency contact notification, improved location availability and fewer unnecessary alerts. GSM coverage, GPS visibility, battery condition, hardware damage, model generalization, browser compatibility and deep-sleep wake-up timing may affect reliability. Notification does not guarantee ambulance dispatch. Use controlled tests without exposing riders to dangerous crashes.

### Development roadmap

1. Hardware assembly and individual validation.
2. Custom data collection and ML finalization.
3. Firmware and emergency state machine integration.
4. BLE and companion application integration.
5. Field testing and deep sleep optimization.

## 7. Demo and Pitch Links

| Resource | Link |
|---|---|
| Project repository | [GitHub – SentryX](https://github.com/Ganath-Avinash/SentryX_CTRL_EMB) |
| Companion application | [Application source code](https://github.com/Ganath-Avinash/Ride_CTRL_EMB/tree/main/companion-app) |
| Pitch presentation | [Pitch Deck](https://drive.google.com/drive/folders/1nlOv9qL3Ei18FnbWS2NVO5ENhLYEOb_v?usp=drive_link)|
| Hardware | [Hardware demonstration](https://drive.google.com/file/d/1wURJPI0qZ4e6Y9DdiTDKzI65D_qS5o8v/view?usp=drive_link) |
| Software | [Software demonstration](https://drive.google.com/file/d/1uMnqGBdRQ9YP53ckR_fNPKR5PEfbhR12/view?usp=drive_link) |
| Crash in app | [Crash detection in companion app](https://drive.google.com/file/d/1UNbB7WVzPU7fT8mteu2v5KoUwN1dujcK/view?usp=drive_link) |
| Implementation | [System implementation](https://drive.google.com/file/d/1xPjCFxm43_7VJCLJEiZNSqn6UUnbclaD/view?usp=drive_link) |
| Working | [Working prototype demonstration](https://drive.google.com/file/d/1KVQdFOT5l2CXeDEjZ0E4z7lm3RKkclms/view?usp=drive_link) |
| Proof after crash | [Post-crash evidence](https://drive.google.com/file/d/166kasVLuzTf6brp4J-9Xc-L3wbCKi2yB/view?usp=drive_link) |
| SentryX product video | [Watch product video](https://drive.google.com/file/d/1N2SAi7S2cTch2ua8KHvNvLq8K4oclUY2/view?usp=drive_link) |

## 8. Team

### Team Obsidian

**IITM – Road Safety Hackathon 2027**

| Team member | Responsibility | Individual contribution |
|---|---|---|
| Member 1 – Ganath Avinash GR | Embedded systems | ESP32 firmware, hardware interfacing and power management |
| Member 2 – Deva Dharshini P | Machine learning | Dataset preparation, Edge Impulse training and model evaluation |
| Member 3 – Dhikshitha RG | Application development | React application, Firebase authentication and BLE integration |
| Member 4 – Shreya R | System integration and validation | Emergency workflow, testing, documentation and deployment |

Update the team table with actual member names and completed contributions before submission.

---

## License

MIT License — see the LICENSE file for details.

**SentryX – Intelligent Detection. Autonomous Notification. Safer Journeys.**
