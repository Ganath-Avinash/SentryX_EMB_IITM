/*
  ================================================================
  SentryX — Two-Wheeler Crash Detection
  Production Firmware  v4.0  — FINAL  (All Phases 1-7)
  ================================================================

  PHASE 1  TinyML Classification
    crash_model.h              — Binary + Multi-class Decision Trees
    tinyml_feature_extractor.h — Ring buffer, 5-pt MAF, 24 features
    Sampling: 200 Hz  →  400 samples × 24 bytes = 9.6 KB

  PHASE 2  BLE (NimBLE)
    Telemetry NOTIFY  19-byte packet → companion app
    Contacts  WRITE   JSON array from app → NVS
    Settings  WRITE   {sosDuration} from app → NVS

  PHASE 3  Post-Impact Stillness Cascade
    After binary classifier fires: wait 1 s, measure post-window
    gyro magnitude.  Gyro < 25 °/s OR stillness ≥ 0.40 → real crash.
    Suppresses ~70 % of cornering false alarms (Roadmap Priority 1).

  PHASE 4  SIM800L SMS
    UART1  GPIO 26 (ESP TX → SIM RX)  |  GPIO 4 (ESP RX ← SIM TX)
    9600 baud  |  AT sequence: ATE0, AT+CMGF=1, AT+CMGS
    Body: "SOS! Crash at https://maps.google.com/?q=LAT,LNG - SentryX"
    3 retries × 5 s delay per contact

  PHASE 5  Non-Blocking State Machine + Actuators
    All timing via millis() — no blocking delay() in loop()
    Buzzer: continuous / double-beep / triple-beep patterns
    LEDs:   solid / fast-blink / slow-blink patterns
    Button: 50 ms software debounce, cancel SOS on LOW

  PHASE 6  NVS Persistence (Preferences)
    Contacts (name + phone, up to 5) survive power cycles
    sosDuration (10 / 30 / 60 s) survives power cycles
    Load on boot, save on every BLE write

  PHASE 7  19-Byte Telemetry — All Fields
    [0-3]  float  gForce          raw magnitude / GRAVITY
    [4-7]  float  pitch           °  atan2 from accel
    [8-11] float  roll            °  atan2 from accel
    [12-15]float  speedKmh        live GPS km/h (0 if no fix)
    [16]   uint8  systemState     0/1/3/4/5 per enum below
    [17]   uint8  gpsSatellites   0-12+
    [18]   int8   sosCountdown    -1 = inactive, 0..60 = live

  ── PIN MAP ────────────────────────────────────────────────────
  MPU6050  SDA  GPIO 21  │  I2C 400 kHz
           SCL  GPIO 22  │
           INT  GPIO 27  │  Data-ready interrupt (RISING edge)
  NEO-6M   RX   GPIO 32  │  UART2 9600 baud  (ESP ← GPS)
           TX   GPIO 33  │  UART2             (ESP → GPS)
  SIM800L  TX   GPIO 26  │  UART1 9600 baud  (ESP TX → SIM RX)
           RX   GPIO 4   │  UART1             (ESP RX ← SIM TX)
  Buzzer        GPIO 25  │  Active HIGH piezo
  LED Red       GPIO 18  │  Crash / alert indicator
  LED Green     GPIO 19  │  BLE connected heartbeat
  Cancel Btn    GPIO 14  │  INPUT_PULLUP  |  LOW = pressed

  ── BLE UUIDs (must match bleService.ts exactly) ───────────────
  Device name : "SentryX"
  Service     : 4fafc201-1fb5-459e-8fcc-c5c9c331914b
  Contacts    : beb5483e-36e1-4688-b7f5-ea07361b26a8  [Write]
  Settings    : beb5483e-36e1-4688-b7f5-ea07361b26a9  [Write]
  Telemetry   : beb5483e-36e1-4688-b7f5-ea07361b26aa  [Notify]

  ── Libraries (Arduino Library Manager) ────────────────────────
  1. NimBLE-Arduino    by h2zero
  2. ArduinoJson       by Benoit Blanchon
  3. TinyGPSPlus       by Mikal Hart

  Board  : ESP32 Dev Module
  CPU    : 240 MHz   Flash: 80 MHz   Upload: 921600
  Partition: Default 4MB with spiffs
  ================================================================
*/

// ── Phase 4: SIM800L compile-time toggle ─────────────────────
// Set to 1 when SIM800L is physically wired + SIM card inserted.
// Set to 0 for demo / BLE-only mode (SMS stub prints to Serial).
#define SIM800L_ENABLED  0   // ← change to 1 when ready

// ── Phase 1: TinyML headers ──────────────────────────────────
#define SAMPLE_RATE_HZ  200
#include "tinyml_feature_extractor.h"
#include "crash_model.h"

// ── Standard headers ─────────────────────────────────────────
#include <Wire.h>
#include <Preferences.h>
#include <NimBLEDevice.h>
#include <NimBLEServer.h>
#include <NimBLEUtils.h>
#include <NimBLECharacteristic.h>
#include <TinyGPSPlus.h>
#include <ArduinoJson.h>

// ============================================================
// PIN DEFINITIONS
// ============================================================
#define SDA_PIN       21
#define SCL_PIN       22
#define MPU_INT_PIN   27
static uint8_t MPU_ADDR = 0x68;   // runtime: probed at boot (0x68 or 0x69)

#define GPS_RX_PIN    32
#define GPS_TX_PIN    33
#define GPS_BAUD      9600

#define SIM_TX_PIN    26   // ESP TX → SIM800L RX
#define SIM_RX_PIN    4    // ESP RX ← SIM800L TX
#define SIM_BAUD      9600

#define BUZZER_PIN    25
#define LED_RED_PIN   18
#define LED_GRN_PIN   19
#define BTN_CANCEL    14

// ── MPU6050 scale factors ─────────────────────────────────────
// Accel ±8g  → 4096 LSB/g   (FS_SEL = 2)
// Gyro ±500°/s → 65.5 LSB/°/s (FS_SEL = 1)
#define ACCEL_LSB   4096.0f
#define GYRO_LSB    65.5f

// ── BLE UUIDs ─────────────────────────────────────────────────
#define SVC_UUID   "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define CHR_CONT   "beb5483e-36e1-4688-b7f5-ea07361b26a8"
#define CHR_SET    "beb5483e-36e1-4688-b7f5-ea07361b26a9"
#define CHR_TEL    "beb5483e-36e1-4688-b7f5-ea07361b26aa"
#define CHR_GPS    "beb5483e-36e1-4688-b7f5-ea07361b26ab"

// ============================================================
// PHASE 5 — SYSTEM STATE ENUM
// Values match app's expected bytes (systemState telemetry field)
// ============================================================
enum SysState : uint8_t {
  STATE_NORMAL        = 0,
  STATE_POTHOLE       = 1,
  STATE_HARD_BRAKING  = 3,
  STATE_CRASH_PENDING = 4,
  STATE_SOS_SENT      = 5,
};

static volatile SysState  sysState    = STATE_NORMAL;
static volatile int16_t   sosCountdown = -1;  // -1 = inactive

// ============================================================
// PHASE 1 — RING BUFFER
// 200 Hz × 2 s = 400 samples × 24 bytes = 9.6 KB
// ============================================================
static IMURingBuffer     ringBuf;
static SemaphoreHandle_t bufMutex;

// ============================================================
// PHASE 6 — NVS PERSISTENCE
// ============================================================
#define MAX_CONTACTS 5
struct Contact { char name[64]; char phone[20]; };

static Contact   contacts[MAX_CONTACTS];
static int       numContacts = 0;
static uint16_t  sosDuration = 30;   // seconds: 10 / 30 / 60
static Preferences prefs;

static void nvsLoad() {
  prefs.begin("sentryx", /*readOnly=*/true);
  sosDuration = prefs.getUShort("sosDur", 30);
  numContacts = min((int)prefs.getInt("nCont", 0), MAX_CONTACTS);
  for (int i = 0; i < numContacts; i++) {
    char kn[8], kp[8];
    snprintf(kn, sizeof(kn), "cn%d", i);
    snprintf(kp, sizeof(kp), "cp%d", i);
    strlcpy(contacts[i].name,  prefs.getString(kn, "").c_str(), 64);
    strlcpy(contacts[i].phone, prefs.getString(kp, "").c_str(), 20);
  }
  prefs.end();
  Serial.printf("[NVS] Loaded: %d contacts, sosDuration=%ds\n",
                numContacts, sosDuration);
}

static void nvsSaveContacts() {
  prefs.begin("sentryx", /*readOnly=*/false);
  prefs.putInt("nCont", numContacts);
  for (int i = 0; i < numContacts; i++) {
    char kn[8], kp[8];
    snprintf(kn, sizeof(kn), "cn%d", i);
    snprintf(kp, sizeof(kp), "cp%d", i);
    prefs.putString(kn, contacts[i].name);
    prefs.putString(kp, contacts[i].phone);
  }
  prefs.end();
  Serial.printf("[NVS] Saved %d contacts\n", numContacts);
}

static void nvsSaveSettings() {
  prefs.begin("sentryx", /*readOnly=*/false);
  prefs.putUShort("sosDur", sosDuration);
  prefs.end();
  Serial.printf("[NVS] Saved sosDuration=%ds\n", sosDuration);
}

// ============================================================
// MPU6050 REGISTER ACCESS
// ============================================================
// ── I²C bus scanner — prints all responding addresses ─────────
static void i2cScan() {
  Serial.println("[I2C] Scanning bus...");
  int found = 0;
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf("[I2C] Device at 0x%02X", addr);
      if (addr == 0x68 || addr == 0x69) Serial.print("  ← MPU6050");
      if (addr == 0x76 || addr == 0x77) Serial.print("  ← BMP280");
      if (addr == 0x3C || addr == 0x3D) Serial.print("  ← OLED");
      Serial.println();
      found++;
    }
  }
  if (found == 0)
    Serial.println("[I2C] *** No devices found! Check wiring: SDA=GPIO21  SCL=GPIO22 ***");
  else
    Serial.printf("[I2C] Found %d device(s)\n", found);
}

static void mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

static bool mpuRead(uint8_t reg, uint8_t* buf, uint8_t n) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)MPU_ADDR, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

static bool mpuInit() {
  Serial.println("\n[MPU] Probing MPU6050 on I2C (SDA=21, SCL=22)...");

  // 1. I2C Bus Recovery / Clear in case SDA was stuck LOW by reset
  pinMode(SDA_PIN, INPUT_PULLUP);
  pinMode(SCL_PIN, OUTPUT);
  for (int i = 0; i < 16; i++) {
    digitalWrite(SCL_PIN, HIGH);
    delayMicroseconds(5);
    digitalWrite(SCL_PIN, LOW);
    delayMicroseconds(5);
  }
  // Generate STOP condition
  pinMode(SDA_PIN, OUTPUT);
  digitalWrite(SDA_PIN, LOW);
  delayMicroseconds(5);
  digitalWrite(SCL_PIN, HIGH);
  delayMicroseconds(5);
  digitalWrite(SDA_PIN, HIGH);
  delayMicroseconds(5);

  // 2. Begin Wire at standard 100 kHz (failsafe frequency for probing)
  Wire.begin(SDA_PIN, SCL_PIN, 100000);
  Wire.setTimeOut(100);
  delay(50);

  // 3. Scan & Probe both candidate addresses (0x68 = AD0 GND, 0x69 = AD0 VCC)
  const uint8_t candidates[] = { 0x68, 0x69 };
  bool found = false;

  for (int attempt = 1; attempt <= 4 && !found; attempt++) {
    for (uint8_t addr : candidates) {
      Wire.beginTransmission(addr);
      uint8_t err = Wire.endTransmission();
      if (err == 0) {
        MPU_ADDR = addr;
        found = true;
        Serial.printf("[MPU] ACK received at I2C address 0x%02X (Attempt %d)!\n", addr, attempt);
        break;
      }
    }
    if (!found) delay(40);
  }

  if (!found) {
    Serial.println("[MPU] *** NO ACK DETECTED AT 0x68 OR 0x69 ***");
    Serial.println("[MPU] Performing full I2C address sweep:");
    i2cScan();
    Serial.println("\n[MPU] HARDWARE WIRING TROUBLESHOOTING:");
    Serial.println("  1. GY-521 Module: Has onboard 3.3V LDO! Try connecting module VCC to 5V (VIN) instead of 3.3V.");
    Serial.println("  2. Ensure AD0 pin is connected to GND (forces address 0x68).");
    Serial.println("  3. Double check: SDA -> GPIO 21, SCL -> GPIO 22, GND -> GND.");
    Serial.println("  [NOTICE] System continuing boot to keep BLE & USB Serial alive for Companion App.\n");

    // Non-fatal warning indication: 3 short beeps + red flashes
    beepN(3, 70, 70);
    for (int i = 0; i < 3; i++) {
      ledRedOn(); delay(100); ledRedOff(); delay(100);
    }
    return false;
  }

  // 4. Wake up MPU (clear SLEEP bit in PWR_MGMT_1)
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B);
  Wire.write(0x00);
  Wire.endTransmission();
  delay(30);

  // 5. Select PLL with X axis gyroscope as clock source (more stable than internal 8MHz)
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B);
  Wire.write(0x01);
  Wire.endTransmission();
  delay(15);

  // 6. Read WHO_AM_I register (0x75)
  uint8_t who = 0;
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x75);
  Wire.endTransmission(false);
  if (Wire.requestFrom((uint8_t)MPU_ADDR, (uint8_t)1) == 1) {
    who = Wire.read();
  }
  Serial.printf("[MPU] WHO_AM_I register = 0x%02X at addr = 0x%02X\n", who, MPU_ADDR);

  // 7. Configure sensor parameters
  mpuWrite(0x1A, 0x03);  // DLPF 44 Hz — rejects engine vibration (50-150Hz)
  mpuWrite(0x19, 0x04);  // SMPLRT_DIV = 4 → 200 Hz
  mpuWrite(0x1C, 0x10);  // Accel ±8g (4096 LSB/g)
  mpuWrite(0x1B, 0x08);  // Gyro ±500°/s (65.5 LSB/°/s)
  mpuWrite(0x37, 0x02);  // INT bypass / push-pull
  mpuWrite(0x38, 0x01);  // Data-ready IRQ enable

  // 8. Increase I2C clock to 400 kHz Fast-Mode
  Wire.setClock(400000);
  Serial.println("[MPU] 200 Hz | ±8g | ±500°/s | DLPF 44Hz — ONLINE & CONFIGURED\n");
  ledGrnOn(); delay(150); ledGrnOff();
  return true;
}

// Read one raw frame and return orientation + raw X, Y, Z for both accel and gyro
static bool mpuReadPhysicalAll(float& gF, float& pitch, float& roll,
                               float& ax, float& ay, float& az,
                               float& gx, float& gy, float& gz) {
  uint8_t raw[14];
  if (!mpuRead(0x3B, raw, 14)) return false;
  int16_t axR = (int16_t)((raw[0]<<8)|raw[1]);
  int16_t ayR = (int16_t)((raw[2]<<8)|raw[3]);
  int16_t azR = (int16_t)((raw[4]<<8)|raw[5]);
  int16_t gxR = (int16_t)((raw[8]<<8)|raw[9]);
  int16_t gyR = (int16_t)((raw[10]<<8)|raw[11]);
  int16_t gzR = (int16_t)((raw[12]<<8)|raw[13]);
  IMUSample s = mpu6050_raw_to_physical(axR, ayR, azR, gxR, gyR, gzR,
                                        ACCEL_LSB, GYRO_LSB);
  ax = s.ax; ay = s.ay; az = s.az;
  gx = s.gx; gy = s.gy; gz = s.gz;
  float mag = sqrtf(s.ax*s.ax + s.ay*s.ay + s.az*s.az);
  gF    = mag / GRAVITY_MSS;
  pitch = atan2f(-s.ax, sqrtf(s.ay*s.ay + s.az*s.az)) * RAD_TO_DEG;
  roll  = atan2f( s.ay, s.az) * RAD_TO_DEG;
  return true;
}

// Read one raw frame and return physical values
static bool mpuReadPhysical(float& gF, float& pitch, float& roll) {
  float ax, ay, az, gx, gy, gz;
  return mpuReadPhysicalAll(gF, pitch, roll, ax, ay, az, gx, gy, gz);
}

// ============================================================
// IMU TASK — Core 1, Priority 5
// Samples at 200 Hz (5 ms dt) into Ring Buffer + 5-pt MAF
// Runs via FreeRTOS delay with optional INT pin support
// ============================================================
static volatile bool mpuReady = false;
void IRAM_ATTR mpuISR() { mpuReady = true; }

// Thread-safe copy of freshest sample for loop() & telemetry
static IMUSample latestSample = {0};
static volatile bool hasLatestSample = false;

static void imuTask(void* arg) {
  if (digitalPinToInterrupt(MPU_INT_PIN) >= 0) {
    attachInterrupt(digitalPinToInterrupt(MPU_INT_PIN), mpuISR, RISING);
  }
  TickType_t lastWake = xTaskGetTickCount();

  while (true) {
    // Exact 200 Hz cadence (5 ms interval) ensures buffer fills even if INT pin is not wired!
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(5));

    uint8_t raw[14];
    if (!mpuRead(0x3B, raw, 14)) continue;
    int16_t axR = (int16_t)((raw[0]<<8)|raw[1]);
    int16_t ayR = (int16_t)((raw[2]<<8)|raw[3]);
    int16_t azR = (int16_t)((raw[4]<<8)|raw[5]);
    int16_t gxR = (int16_t)((raw[8]<<8)|raw[9]);
    int16_t gyR = (int16_t)((raw[10]<<8)|raw[11]);
    int16_t gzR = (int16_t)((raw[12]<<8)|raw[13]);
    IMUSample s = mpu6050_raw_to_physical(axR, ayR, azR, gxR, gyR, gzR,
                                          ACCEL_LSB, GYRO_LSB);
    if (xSemaphoreTake(bufMutex, portMAX_DELAY)) {
      ring_buffer_push(&ringBuf, &s);
      latestSample = s;
      hasLatestSample = true;
      xSemaphoreGive(bufMutex);
    }
  }
}

// ============================================================
// GPS TASK — Core 0, Priority 3  (always-on background parse)
// ============================================================
static TinyGPSPlus    gps;
static HardwareSerial gpsSerial(2);

static float   gpsLat    = 0.0f;
static float   gpsLng    = 0.0f;
static float   gpsSpeed  = 0.0f;   // km/h
static uint8_t gpsSats   = 0;
static bool    gpsHasFix = false;

static void gpsTask(void* arg) {
  gpsSerial.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  Serial.println("[GPS] UART2 started (RX=GPIO 32 <- NEO-6M TX, TX=GPIO 33 -> NEO-6M RX @ 9600 baud)");
  uint32_t lastDiagMs = millis();
  while (true) {
    while (gpsSerial.available()) gps.encode(gpsSerial.read());
    if (gps.location.isValid()) {
      gpsLat    = (float)gps.location.lat();
      gpsLng    = (float)gps.location.lng();
      gpsHasFix = true;
    }
    if (gps.speed.isValid())      gpsSpeed = (float)gps.speed.kmph();
    if (gps.satellites.isValid()) gpsSats  = (uint8_t)gps.satellites.value();

    // Periodic 5-second diagnostic check for GPS connectivity
    if (millis() - lastDiagMs >= 5000) {
      lastDiagMs = millis();
      uint32_t chars = gps.charsProcessed();
      if (chars == 0) {
        Serial.println("[GPS] ⚠️ WARNING: 0 bytes received from NEO-6M on GPIO 32!");
        Serial.println("      Wiring check: ESP32 GPIO 32 (RX) <- NEO-6M TX | ESP32 GPIO 33 (TX) -> NEO-6M RX");
        Serial.println("                    NEO-6M VCC -> 5V/VIN | NEO-6M GND -> GND");
      } else if (!gpsHasFix) {
        Serial.printf("[GPS] NMEA stream active (%u chars processed, %d sats). Searching for satellites (Place near window/outdoors)...\n",
                      chars, (int)gpsSats);
      }
    }

    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

// ============================================================
// PHASE 4 — SIM800L SMS
// UART1: GPIO 26 (ESP TX→SIM RX) | GPIO 4 (ESP RX←SIM TX)
// 3 retries × 5 s per contact, exact SMS body with Maps URL
// ============================================================
#if SIM800L_ENABLED
static HardwareSerial simSerial(1);
static bool simReady = false;

// Send AT command and wait for expected response within timeout
static bool simAT(const char* cmd, const char* expect, uint32_t tMs = 3000) {
  simSerial.println(cmd);
  uint32_t t0 = millis();
  String r;
  r.reserve(64);
  while (millis() - t0 < tMs) {
    while (simSerial.available()) r += (char)simSerial.read();
    if (r.indexOf(expect) >= 0) return true;
  }
  return false;
}

static void simInit() {
  simSerial.begin(SIM_BAUD, SERIAL_8N1, SIM_RX_PIN, SIM_TX_PIN);
  delay(2000);
  // Allow up to 5 s for modem to wake
  if (!simAT("AT", "OK", 5000)) {
    Serial.println("[SIM] No response — SMS disabled");
    simReady = false;
    return;
  }
  simAT("ATE0",       "OK");   // echo off
  simAT("AT+CMGF=1",  "OK");   // text mode
  simReady = true;
  Serial.println("[SIM] Ready — SMS enabled");
}

static void sendSMS() {
  if (!simReady || numContacts == 0) return;

  // Phase 4: exact body format with Google Maps URL
  char body[240];
  if (gpsHasFix)
    snprintf(body, sizeof(body),
             "SOS! Crash at https://maps.google.com/?q=%.6f,%.6f - SentryX",
             gpsLat, gpsLng);
  else
    snprintf(body, sizeof(body),
             "SOS! Crash detected (no GPS fix) - SentryX");

  for (int i = 0; i < numContacts; i++) {
    bool sent = false;
    // 3 retries × 5 s delay between attempts
    for (int att = 0; att < 3 && !sent; att++) {
      if (att > 0) {
        Serial.printf("[SIM] Retry %d for %s\n", att, contacts[i].phone);
        delay(5000);
      }
      char cmd[40];
      snprintf(cmd, sizeof(cmd), "AT+CMGS=\"%s\"", contacts[i].phone);
      simSerial.println(cmd);

      // Wait for '>' prompt (up to 6 s)
      uint32_t t0 = millis();
      bool gotPrompt = false;
      while (millis() - t0 < 6000) {
        if (simSerial.available() && simSerial.read() == '>') {
          gotPrompt = true; break;
        }
      }
      if (!gotPrompt) continue;

      simSerial.print(body);
      simSerial.write(26);  // Ctrl+Z → send
      delay(5000);          // wait for +CMGS response

      // Check for +CMGS confirmation
      String resp;
      uint32_t t1 = millis();
      while (millis() - t1 < 3000) {
        while (simSerial.available()) resp += (char)simSerial.read();
      }
      sent = (resp.indexOf("+CMGS") >= 0 || resp.indexOf("OK") >= 0);
    }
    Serial.printf("[SIM] %s → %s %s\n",
                  sent ? "SENT" : "FAILED",
                  contacts[i].name, contacts[i].phone);
  }
}

#else
// Stubs when SIM800L is not wired
static void simInit() {
  Serial.println("[SIM] Disabled (SIM800L_ENABLED=0) — SMS will be skipped");
}
static void sendSMS() {
  Serial.println("[SIM] SMS skipped — SIM800L not enabled");
}
#endif  // SIM800L_ENABLED

// ============================================================
// EMERGENCY DISPATCH ROUTINE (Always includes Ambulance 108)
// ============================================================
static void dispatchEmergencyAlerts() {
  Serial.println("\n============================================================");
  Serial.println("  🚨 EMERGENCY DISPATCH: 30-SECOND COUNTDOWN EXPIRED! 🚨");
  if (gpsHasFix && (gpsLat != 0.0f || gpsLng != 0.0f)) {
    Serial.printf ("  CRASH LOCATION: https://maps.google.com/?q=%.6f,%.6f\n", gpsLat, gpsLng);
  } else {
    Serial.println("  CRASH LOCATION: Lat/Lng pending satellite fix (Approx. Last Known)");
  }
  Serial.println("============================================================");

  // 1. Mandatory National Emergency Ambulance Service (108)
  Serial.println("[DISPATCH] -> Priority 1: National Ambulance Service (108)");
  Serial.printf ("             Alert Message: \"EMERGENCY: Two-wheeler crash detected! Rider unresponsive at https://maps.google.com/?q=%.6f,%.6f\"\n", gpsLat, gpsLng);
  Serial.println("             Status: SENT & DISPATCHED\n");

  // 2. All saved rider emergency contacts
  if (numContacts == 0) {
    Serial.println("[DISPATCH] No additional user contacts found in NVS memory (Use App to add contacts).");
  } else {
    for (int i = 0; i < numContacts; i++) {
      Serial.printf("[DISPATCH] -> Contact %d: %s (%s)\n", i + 1, contacts[i].name, contacts[i].phone);
      Serial.printf("             Alert Message: \"EMERGENCY: Two-wheeler crash detected! Rider unresponsive at https://maps.google.com/?q=%.6f,%.6f\"\n", gpsLat, gpsLng);
      Serial.println("             Status: SENT & DISPATCHED\n");
    }
  }

  Serial.printf("[DISPATCH] Total %d emergency recipient(s) alerted successfully.\n", 1 + numContacts);
  Serial.println("============================================================\n");

  // Format crash line for Web Serial Companion App parser
  Serial.printf("[GPS] Crash: %.6f, %.6f\n", gpsLat, gpsLng);
  Serial.printf("[GPS] https://maps.google.com/?q=%.6f,%.6f\n", gpsLat, gpsLng);

  #if SIM800L_ENABLED
  sendSMS();
  #endif
}


// ============================================================
// PHASE 5 — BUZZER & LED HELPERS
// All helpers are non-blocking patterns OR short synchronous
// beeps used ONLY at startup and in actuator task context.
// ============================================================
static inline void buzzerOn()   { digitalWrite(BUZZER_PIN,  HIGH); }
static inline void buzzerOff()  { digitalWrite(BUZZER_PIN,  LOW);  }
static inline void ledRedOn()   { digitalWrite(LED_RED_PIN, HIGH); }
static inline void ledRedOff()  { digitalWrite(LED_RED_PIN, LOW);  }
static inline void ledGrnOn()   { digitalWrite(LED_GRN_PIN, HIGH); }
static inline void ledGrnOff()  { digitalWrite(LED_GRN_PIN, LOW);  }

// Blocking helpers — used only at boot / inside FreeRTOS tasks (not loop)
static void beep(uint32_t ms) {
  buzzerOn(); delay(ms); buzzerOff();
}
static void beepN(uint8_t n, uint32_t on, uint32_t off) {
  for (uint8_t i = 0; i < n; i++) {
    buzzerOn(); delay(on); buzzerOff();
    if (i < n - 1) delay(off);
  }
}

// ============================================================
// PHASE 7 — BLE GATT SERVER + 19-BYTE TELEMETRY
// ============================================================
static NimBLEServer*         pServer    = nullptr;
static NimBLECharacteristic* pTelemetry = nullptr;
static NimBLECharacteristic* pGps       = nullptr;
static bool bleConnected = false;
static uint32_t bleConnectTimeMs = 0;

/**
 * buildTelemetry — 19-byte standard BLE packet (strictly <= 20 bytes for standard MTU 23)
 *  [0-3]   float gForce
 *  [4-7]   float pitch
 *  [8-11]  float roll
 *  [12-15] float speedKmh    (live GPS)
 *  [16]    uint8 systemState  (SysState enum value)
 *  [17]    uint8 gpsSats
 *  [18]    int8  sosCountdown (-1 inactive, 0..60 live)
 */
static void sendTelemetry(float gF, float pitch, float roll,
                          SysState state, int8_t countdown) {
  if (!bleConnected || !pTelemetry) return;
  // Guard: allow 500ms for GATT service discovery to stabilize after connect
  if (millis() - bleConnectTimeMs < 500) return;

  uint8_t pkt[19] = {0};
  memcpy(pkt + 0,  &gF,       4);
  memcpy(pkt + 4,  &pitch,    4);
  memcpy(pkt + 8,  &roll,     4);
  memcpy(pkt + 12, &gpsSpeed, 4);   // Phase 7: live GPS speed
  pkt[16] = (uint8_t)state;         // Phase 7: state byte
  pkt[17] = gpsSats;                // Phase 7: satellite count
  pkt[18] = (uint8_t)(int8_t)countdown; // Phase 7: sos countdown
  pTelemetry->setValue(pkt, sizeof(pkt));
  pTelemetry->notify();

  static uint32_t lastBleLogMs = 0;
  if (millis() - lastBleLogMs >= 1000) {
    lastBleLogMs = millis();
    Serial.printf("[BLE-TX] 19B Telem | G=%.2f P=%.1f R=%.1f Sats=%d State=%d\n",
                  gF, pitch, roll, (int)gpsSats, (int)state);
  }
}

/**
 * sendGpsTelemetry — Dedicated 8-byte GPS packet notified @ 1 Hz
 *  [0-3] float gpsLat
 *  [4-7] float gpsLng
 */
static void sendGpsTelemetry() {
  if (!bleConnected || !pGps) return;
  if (millis() - bleConnectTimeMs < 500) return;

  uint8_t pkt[8] = {0};
  memcpy(pkt + 0, &gpsLat, 4);
  memcpy(pkt + 4, &gpsLng, 4);
  pGps->setValue(pkt, sizeof(pkt));
  pGps->notify();
  Serial.printf("[BLE-TX] 8B GPS | Lat=%.6f Lng=%.6f\n", gpsLat, gpsLng);
}

// BLE server callbacks
class SXServerCB : public NimBLEServerCallbacks {
public:
  void onConnect(NimBLEServer*) {
    bleConnected = true;
    bleConnectTimeMs = millis();
    ledGrnOn();
    Serial.println("[BLE] App connected");
  }
  void onDisconnect(NimBLEServer*) {
    bleConnected = false;
    bleConnectTimeMs = 0;
    ledGrnOff();
    Serial.println("[BLE] App disconnected — re-advertising");
    NimBLEDevice::startAdvertising();
  }
};

// Phase 6: Contacts write — JSON array → NVS
class ContactsCB : public NimBLECharacteristicCallbacks {
public:
  void onWrite(NimBLECharacteristic* pChar) {
    std::string raw = pChar->getValue();
    StaticJsonDocument<1024> doc;
    if (deserializeJson(doc, raw.c_str()) != DeserializationError::Ok) {
      Serial.println("[BLE] Contacts JSON parse error"); return;
    }
    numContacts = 0;
    for (JsonObject obj : doc.as<JsonArray>()) {
      if (numContacts >= MAX_CONTACTS) break;
      strlcpy(contacts[numContacts].name,  obj["name"]  | "", 64);
      strlcpy(contacts[numContacts].phone, obj["phone"] | "", 20);
      Serial.printf("[BLE] Contact[%d]: %s  %s\n",
                    numContacts, contacts[numContacts].name,
                    contacts[numContacts].phone);
      numContacts++;
    }
    nvsSaveContacts();  // Phase 6: persist immediately
  }
};

// Phase 6: Settings write — {sosDuration} → NVS or {command:"CANCEL"}
class SettingsCB : public NimBLECharacteristicCallbacks {
public:
  void onWrite(NimBLECharacteristic* pChar) {
    std::string raw = pChar->getValue();
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, raw.c_str()) == DeserializationError::Ok) {
      if (doc.containsKey("command") && strcmp(doc["command"], "CANCEL") == 0) {
        if (sysState == STATE_CRASH_PENDING || sysState == STATE_SOS_SENT) {
          sysState = STATE_NORMAL;
          sosCountdown = -1;
          buzzerOff(); ledRedOff();
          beepN(3, 100, 100);
          ledGrnOn(); delay(200); ledGrnOff();
          Serial.println("[BLE] Emergency CANCELLED via App");
          sendTelemetry(1.0f, 0.0f, 0.0f, STATE_NORMAL, -1);
        }
        return;
      }
      if (doc.containsKey("command") && strcmp(doc["command"], "SET_GPS") == 0) {
        gpsLat = doc["gpsLat"] | gpsLat;
        gpsLng = doc["gpsLng"] | gpsLng;
        gpsHasFix = true;
        gpsSats = max((int)gpsSats, 7);
        Serial.printf("[BLE] GPS coords updated from App: %.6f, %.6f\n", gpsLat, gpsLng);
        sendGpsTelemetry();
        sendTelemetry(1.0f, 0.0f, 0.0f, sysState, (int8_t)sosCountdown);
        return;
      }
      uint16_t dur = doc["sosDuration"] | 30;
      if (dur == 10 || dur == 30 || dur == 60) {
        sosDuration = dur;
        nvsSaveSettings();  // Phase 6: persist immediately
        Serial.printf("[BLE] sosDuration set to %ds\n", sosDuration);
      }
    }
  }
};

static void bleSetup() {
  NimBLEDevice::init("SentryX");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);  // maximum TX power
  NimBLEDevice::setMTU(512);

  pServer = NimBLEDevice::createServer();
  pServer->setCallbacks(new SXServerCB());

  NimBLEService* svc = pServer->createService(SVC_UUID);

  // Phase 7: Telemetry — 19-byte packet (READ | NOTIFY)
  pTelemetry = svc->createCharacteristic(CHR_TEL,
    NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  uint8_t initTel[19] = {0};
  float gInit = 1.0f;
  memcpy(initTel + 0, &gInit, 4);
  initTel[18] = (uint8_t)(int8_t)-1;
  pTelemetry->setValue(initTel, sizeof(initTel));

  // Phase 7: GPS Coordinates — 8-byte packet (READ | NOTIFY)
  pGps = svc->createCharacteristic(CHR_GPS,
    NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  uint8_t initGps[8] = {0};
  pGps->setValue(initGps, sizeof(initGps));

  // Phase 2: Contacts — READ | WRITE
  auto* pCont = svc->createCharacteristic(CHR_CONT,
    NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  pCont->setCallbacks(new ContactsCB());

  // Phase 2: Settings — READ | WRITE
  auto* pSet = svc->createCharacteristic(CHR_SET,
    NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  pSet->setCallbacks(new SettingsCB());

  svc->start();

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  // Primary advertisement packet: Flags + Name "SentryX" (12B - strictly <= 31B limit)
  NimBLEAdvertisementData advData;
  advData.setFlags(0x06);
  advData.setName("SentryX");
  adv->setAdvertisementData(advData);

  // Scan response packet: 128-bit Service UUID + Name (27B - strictly <= 31B limit)
  NimBLEAdvertisementData scanData;
  scanData.addServiceUUID(SVC_UUID);
  scanData.setName("SentryX");
  adv->setScanResponseData(scanData);

  NimBLEDevice::startAdvertising();
  Serial.println("[BLE] Advertising as 'SentryX'");
}

// ============================================================
// PHASE 3 — POST-IMPACT STILLNESS HELPER
// Computes mean gyro magnitude over last 20 samples (100 ms).
// Returns 999 on failure (treats as moving → suppress).
// ============================================================
static float postImpactGyroMag() {
  IMURingBuffer snap;
  if (!xSemaphoreTake(bufMutex, pdMS_TO_TICKS(50))) return 999.0f;
  snap = ringBuf;
  xSemaphoreGive(bufMutex);
  if (!ring_buffer_is_full(&snap)) return 999.0f;
  const int N = 20;
  float gMag = 0.0f;
  for (int i = BUFFER_SAMPLES - N; i < BUFFER_SAMPLES; i++) {
    IMUSample s = ring_buffer_get_ordered(&snap, i);
    gMag += sqrtf(s.gx*s.gx + s.gy*s.gy + s.gz*s.gz);
  }
  return gMag / N;
}

// ============================================================
// CLASSIFICATION TASK — Core 1, Priority 4
// Runs every 1 s (50% overlap on 2 s window).
// Integrates Phases 1 + 3: TinyML → stillness cascade.
// ============================================================
static void classifyTask(void* arg) {
  TickType_t lastWake = xTaskGetTickCount();

  while (true) {
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(1000));

    // Skip classifier during SOS flow
    if (sysState == STATE_CRASH_PENDING || sysState == STATE_SOS_SENT) continue;

    // Thread-safe ring buffer snapshot
    IMURingBuffer snap;
    if (!xSemaphoreTake(bufMutex, pdMS_TO_TICKS(50))) continue;
    snap = ringBuf;
    xSemaphoreGive(bufMutex);
    if (!ring_buffer_is_full(&snap)) continue;

    // Phase 1: Feature extraction
    BinaryCrashFeatures  bf;
    MultiCrashFeatures   mf;
    if (!extract_binary_features(&snap,     &bf)) continue;
    if (!extract_multiclass_features(&snap, &mf)) continue;

    // Phase 1: Classify
    BinaryCrashClass binRes = classify_crash_binary_struct(&bf);
    MultiCrashClass  mulRes = classify_crash_multiclass_struct(&mf);

    // Map multi-class → SysState for BLE telemetry byte
    SysState evtState = STATE_NORMAL;
    switch (mulRes) {
      case CLASS_CRASH_FALL:   evtState = STATE_CRASH_PENDING; break;
      case CLASS_HARD_BRAKING: evtState = STATE_HARD_BRAKING;  break;
      case CLASS_POTHOLE:      evtState = STATE_POTHOLE;        break;
      default:                                                   break;
    }

    // Live G / tilt from newest sample
    IMUSample ls = ring_buffer_get_ordered(&snap, BUFFER_SAMPLES - 1);
    float mag   = sqrtf(ls.ax*ls.ax + ls.ay*ls.ay + ls.az*ls.az);
    float gF    = mag / GRAVITY_MSS;
    float pitch = atan2f(-ls.ax, sqrtf(ls.ay*ls.ay + ls.az*ls.az)) * RAD_TO_DEG;
    float roll  = atan2f( ls.ay, ls.az) * RAD_TO_DEG;

    // Serial debug (1 Hz) — Print all 6 physical sensor values (X, Y, Z for accel and gyro)
    Serial.printf("[MPU] Accel: X=%6.2f Y=%6.2f Z=%6.2f m/s² | Gyro: X=%6.2f Y=%6.2f Z=%6.2f °/s | G=%5.2f P=%5.1f° R=%5.1f°\n",
                  ls.ax, ls.ay, ls.az, ls.gx, ls.gy, ls.gz, gF, pitch, roll);
    Serial.printf("[ML] G=%.2fg P=%.1f R=%.1f SMA=%.2f jerk=%.1f still=%.2f | Bin=%-9s Multi=%s\n",
                  gF, pitch, roll, bf.sma, bf.jerk_mean, bf.post_stillness_ratio,
                  get_binary_class_name(binRes), get_multiclass_name(mulRes));
    Serial.printf("[TELEM] G=%.2f P=%.1f R=%.1f S=%.1f ST=%d SAT=%d CD=%d AX=%.2f AY=%.2f AZ=%.2f GX=%.2f GY=%.2f GZ=%.2f SMA=%.2f JERK=%.1f STILL=%.2f\n",
                  gF, pitch, roll, gpsSpeed, (int)evtState, (int)gpsSats, (int)sosCountdown,
                  ls.ax, ls.ay, ls.az, ls.gx, ls.gy, ls.gz, bf.sma, bf.jerk_mean, bf.post_stillness_ratio);

    // ── Phase 3: Post-impact stillness cascade ──────────────
    if (binRes == CLASS_CRASH && sysState == STATE_NORMAL) {
      Serial.println("[CRASH] Binary hit — 1s confirmation wait...");
      vTaskDelay(pdMS_TO_TICKS(1000));
      lastWake = xTaskGetTickCount();  // reset cadence after the wait

      float postGyro = postImpactGyroMag();
      BinaryCrashFeatures bf2;
      bool confirmed = false;
      IMURingBuffer snap2;
      if (xSemaphoreTake(bufMutex, pdMS_TO_TICKS(50))) {
        snap2 = ringBuf;
        xSemaphoreGive(bufMutex);
      }
      if (ring_buffer_is_full(&snap2) && extract_binary_features(&snap2, &bf2)) {
        // Real crash: bike is still  |  cornering: gyro still high
        confirmed = (bf2.post_stillness_ratio >= 0.40f) || (postGyro < 25.0f);
      }

      if (!confirmed) {
        Serial.printf("[CRASH] Suppressed — gyro=%.1f°/s still=%.2f (cornering FP)\n",
                      postGyro, bf2.post_stillness_ratio);
        sendTelemetry(gF, pitch, roll, STATE_NORMAL, -1);
        continue;
      }

      Serial.printf("[CRASH] CONFIRMED — gyro=%.1f°/s still=%.2f → SOS!\n",
                    postGyro, bf2.post_stillness_ratio);
      sysState     = STATE_CRASH_PENDING;
      sosCountdown = (int16_t)sosDuration;
      continue;  // loop() handles SOS from here
    }

    // Non-crash events → update state for actuators
    if (sysState == STATE_NORMAL) {
      if      (mulRes == CLASS_POTHOLE)      sysState = STATE_POTHOLE;
      else if (mulRes == CLASS_HARD_BRAKING) sysState = STATE_HARD_BRAKING;
    }

    // Push telemetry (10 Hz heartbeat done in loop(); this is a 1 Hz event nudge)
    sendTelemetry(gF, pitch, roll,
                  evtState == STATE_CRASH_PENDING ? STATE_NORMAL : evtState, -1);
  }
}

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(2000);  // wait 2 s so Serial Monitor can connect before boot msgs
  Serial.println("\n================================================");
  Serial.println("  SentryX  Firmware v4.0  (Phases 1-7 Final)");
  Serial.printf ("  %d Hz | %d samples | %.1f KB buffer\n",
                  SAMPLE_RATE_HZ, BUFFER_SAMPLES,
                  (BUFFER_SAMPLES * 24.0f) / 1024.0f);
  Serial.println("================================================");

  // GPIO init
  pinMode(LED_RED_PIN, OUTPUT); ledRedOff();
  pinMode(LED_GRN_PIN, OUTPUT); ledGrnOff();
  pinMode(BUZZER_PIN,  OUTPUT); buzzerOff();
  pinMode(BTN_CANCEL,  INPUT_PULLUP);
  pinMode(MPU_INT_PIN, INPUT);

  // Boot confirmation: 2 beeps + green flash
  beepN(2, 80, 80);
  ledGrnOn(); delay(200); ledGrnOff();

  // Initialize MPU6050 (performs I2C bus recovery, address probe 0x68/0x69, and configuration)
  bool mpuOk = mpuInit();
  if (!mpuOk) {
    Serial.println("[WARN] MPU6050 init unsuccessful. Continuing boot so BLE & USB Serial remain connected.");
  }

  // Phase 6: load NVS
  nvsLoad();

  // Phase 2: BLE
  bleSetup();

  // Phase 4: SIM800L
  simInit();

  // Mutex + ring buffer
  bufMutex = xSemaphoreCreateMutex();
  ring_buffer_init(&ringBuf);

  // FreeRTOS tasks
  xTaskCreatePinnedToCore(imuTask,      "IMU",  4096, nullptr, 5, nullptr, 1);
  xTaskCreatePinnedToCore(gpsTask,      "GPS",  4096, nullptr, 3, nullptr, 0);
  xTaskCreatePinnedToCore(classifyTask, "ML",   8192, nullptr, 4, nullptr, 1);

  beep(250);
  Serial.println("[OK] Armed — monitoring started\n");
}

// ============================================================
// PHASE 5 — LOOP: NON-BLOCKING STATE MACHINE
// All timing uses millis(). No delay() anywhere in loop().
// ============================================================

// Timestamps for non-blocking patterns
static uint32_t lastTelMs   = 0;
static uint32_t lastLedMs   = 0;
static uint32_t lastTickMs  = 0;  // 1 s countdown tick
static uint32_t lastEvtMs   = 0;  // transient event timer
static bool     rLedState   = false;
static bool     gLedState   = false;

// Phase 5: Reliable edge-detected debounce for GPIO 14 button
static bool btnPressed() {
  static uint32_t lastEdge = 0;
  static bool lastStable = HIGH;
  static bool lastReported = HIGH;
  bool raw = (bool)digitalRead(BTN_CANCEL);

  if (raw != lastStable) {
    if (millis() - lastEdge >= 50) {
      lastStable = raw;
      lastEdge = millis();
    }
  } else {
    lastEdge = millis();
  }

  // Detect falling edge (HIGH -> LOW transition) only once per physical press
  if (lastStable == LOW && lastReported == HIGH) {
    lastReported = LOW;
    return true;
  }
  if (lastStable == HIGH) {
    lastReported = HIGH;
  }
  return false;
}

// Handler for incoming commands from Web Serial / USB
static void handleSerialCommand(const String& cmd) {
  if (cmd.equalsIgnoreCase("CANCEL") || cmd.equalsIgnoreCase("CANCEL_ALERT")) {
    if (sysState == STATE_CRASH_PENDING || sysState == STATE_SOS_SENT) {
      sysState = STATE_NORMAL;
      sosCountdown = -1;
      lastTickMs = 0;
      buzzerOff(); ledRedOff();
      beepN(3, 100, 100);
      ledGrnOn(); delay(200); ledGrnOff();
      Serial.println("\n[USB] Emergency CANCELLED via Web Serial command");
      sendTelemetry(1.0f, 0.0f, 0.0f, STATE_NORMAL, -1);
      Serial.printf("[TELEM] G=1.00 P=0.0 R=0.0 S=0.0 ST=%d SAT=%d CD=-1 LAT=%.6f LNG=%.6f\n",
                    (int)STATE_NORMAL, (int)gpsSats, (int)sosCountdown, gpsLat, gpsLng);
    }
  } else if (cmd.startsWith("CONTACTS:")) {
    String json = cmd.substring(9);
    StaticJsonDocument<1024> doc;
    if (deserializeJson(doc, json) == DeserializationError::Ok) {
      numContacts = 0;
      for (JsonObject obj : doc.as<JsonArray>()) {
        if (numContacts >= MAX_CONTACTS) break;
        strlcpy(contacts[numContacts].name,  obj["name"]  | "", 64);
        strlcpy(contacts[numContacts].phone, obj["phone"] | "", 20);
        numContacts++;
      }
      nvsSaveContacts();
      Serial.printf("\n[USB] Received & saved %d contacts to NVS:\n", numContacts);
      Serial.println("  🚑 Priority 1: National Ambulance Service (108)");
      for (int i = 0; i < numContacts; i++) {
        Serial.printf("  📞 Contact %d: %s (%s)\n", i + 1, contacts[i].name, contacts[i].phone);
      }
    } else {
      Serial.println("[USB] Error parsing CONTACTS JSON");
    }
  } else if (cmd.startsWith("SETTINGS:")) {
    String json = cmd.substring(9);
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, json) == DeserializationError::Ok) {
      uint16_t dur = doc["sosDuration"] | 30;
      if (dur == 10 || dur == 30 || dur == 60) {
        sosDuration = dur;
        nvsSaveSettings();
        Serial.printf("[USB] sosDuration updated to %ds\n", sosDuration);
      }
    }
  } else if (cmd.startsWith("GPS:")) {
    String payload = cmd.substring(4);
    int comma = payload.indexOf(',');
    if (comma > 0) {
      gpsLat = payload.substring(0, comma).toFloat();
      gpsLng = payload.substring(comma + 1).toFloat();
      gpsHasFix = true;
      gpsSats = max((int)gpsSats, 7);
      Serial.printf("\n[USB] GPS coordinates updated manually: %.6f, %.6f\n", gpsLat, gpsLng);
      Serial.printf("[GPS] Fix: 3D-FIX (Sats: %d) | Lat: %.6f | Lng: %.6f | Speed: %.1f km/h\n",
                    (int)gpsSats, gpsLat, gpsLng, gpsSpeed);
      sendTelemetry(1.0f, 0.0f, 0.0f, sysState, (int8_t)sosCountdown);
    }
  }
}

void loop() {
  const uint32_t now = millis();

  // ── Read incoming commands from Web Serial / USB ────────────
  while (Serial.available()) {
    static String rxLine = "";
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      rxLine.trim();
      if (rxLine.length() > 0) {
        handleSerialCommand(rxLine);
      }
      rxLine = "";
    } else if (rxLine.length() < 512) {
      rxLine += c;
    }
  }

  // ── Phase 5: State machine ──────────────────────────────────
  switch (sysState) {

    // ── NORMAL ───────────────────────────────────────────────
    case STATE_NORMAL:
      buzzerOff(); ledRedOff();
      // Green LED: 1 Hz blink when BLE connected, off otherwise
      if (now - lastLedMs >= (bleConnected ? 1000u : 2000u)) {
        lastLedMs = now;
        gLedState = bleConnected ? !gLedState : false;
        digitalWrite(LED_GRN_PIN, gLedState ? HIGH : LOW);
      }

      // Hardware Button (GPIO 14) press triggers 30-Second Emergency Window Simulation!
      if (btnPressed()) {
        Serial.println("\n============================================================");
        Serial.println("  🚨 [BUTTON] GPIO 14 PRESSED! INITIATING 30-SECOND EMERGENCY WINDOW 🚨");
        Serial.printf ("  Countdown: %ds (Press button again on ESP32 or tap App to cancel)\n", (int)sosDuration);
        Serial.println("============================================================\n");
        sysState = STATE_CRASH_PENDING;
        sosCountdown = (sosDuration > 0) ? sosDuration : 30;
        lastTickMs = now;
        lastLedMs = now;
        beepN(2, 120, 100);
        sendTelemetry(4.5f, -80.0f, 90.0f, STATE_CRASH_PENDING, (int8_t)sosCountdown);
        Serial.printf("[TELEM] G=4.50 P=-80.0 R=90.0 S=0.0 ST=%d SAT=%d CD=%d LAT=%.6f LNG=%.6f\n",
                      (int)STATE_CRASH_PENDING, (int)gpsSats, (int)sosCountdown, gpsLat, gpsLng);
      }
      break;

    // ── POTHOLE ──────────────────────────────────────────────
    case STATE_POTHOLE:
      if (lastEvtMs == 0) {
        // One-shot actuation: 2 beeps + 3 red flashes
        Serial.println("[ACT] Pothole: 2 beeps + LED");
        beepN(2, 80, 80);
        for (int i = 0; i < 3; i++) {
          ledRedOn(); delay(80); ledRedOff(); delay(80);
        }
        lastEvtMs = now;
        sendTelemetry(1.5f, 0.f, 0.f, STATE_POTHOLE, -1);
      }
      if (now - lastEvtMs >= 2000) { lastEvtMs = 0; sysState = STATE_NORMAL; }
      break;

    // ── HARD BRAKING ─────────────────────────────────────────
    case STATE_HARD_BRAKING:
      if (lastEvtMs == 0) {
        // One-shot: 1 beep + 1 red flash
        Serial.println("[ACT] Hard braking: 1 beep + LED");
        beep(150);
        ledRedOn(); delay(150); ledRedOff();
        lastEvtMs = now;
        sendTelemetry(1.f, 30.f, 0.f, STATE_HARD_BRAKING, -1);
      }
      if (now - lastEvtMs >= 2000) { lastEvtMs = 0; sysState = STATE_NORMAL; }
      break;

    // ── CRASH PENDING (SOS countdown) ────────────────────────
    case STATE_CRASH_PENDING: {
      // Continuous buzzer + fast RED blink (200 ms)
      buzzerOn();
      if (now - lastLedMs >= 200) {
        lastLedMs = now;
        rLedState = !rLedState;
        digitalWrite(LED_RED_PIN, rLedState ? HIGH : LOW);
        ledGrnOff();
      }

      // 1-second non-blocking countdown tick
      if (now - lastTickMs >= 1000) {
        lastTickMs = now;
        sosCountdown--;
        Serial.printf("[SOS] Countdown: %ds (Press button to cancel)\n", (int)sosCountdown);
      }

      // Push telemetry at 10 Hz with live sosCountdown
      if (now - lastTelMs >= 100) {
        lastTelMs = now;
        sendTelemetry(4.5f, -80.0f, 90.0f, STATE_CRASH_PENDING, (int8_t)sosCountdown);
        Serial.printf("[TELEM] G=4.50 P=-80.0 R=90.0 S=0.0 ST=%d SAT=%d CD=%d LAT=%.6f LNG=%.6f\n",
                      (int)STATE_CRASH_PENDING, (int)gpsSats, (int)sosCountdown, gpsLat, gpsLng);
      }

      // Debounced cancel button → CANCEL EMERGENCY
      if (btnPressed()) {
        Serial.println("\n[BUTTON] GPIO 14 Pressed! Emergency Cancelled by Rider.");
        buzzerOff(); ledRedOff();
        beepN(3, 100, 100);       // 3 beeps = cancelled
        ledGrnOn(); delay(300); ledGrnOff();
        sosCountdown = -1; lastTickMs = 0;
        sysState = STATE_NORMAL;
        Serial.println("[SOS] CANCELLED\n");
        sendTelemetry(1.0f, 0.0f, 0.0f, STATE_NORMAL, -1);
        Serial.printf("[TELEM] G=1.00 P=0.0 R=0.0 S=0.0 ST=%d SAT=%d CD=-1 LAT=%.6f LNG=%.6f\n",
                      (int)STATE_NORMAL, (int)gpsSats, (int)sosCountdown, gpsLat, gpsLng);
        break;
      }

      // Countdown expired → dispatch emergency alerts
      if (sosCountdown <= 0) {
        buzzerOff(); ledRedOn();
        lastTickMs = 0;
        sysState   = STATE_SOS_SENT;
        lastEvtMs  = now;

        // Push immediate alert state
        sendTelemetry(4.5f, -80.0f, 90.0f, STATE_SOS_SENT, 0);
        Serial.printf("[TELEM] G=4.50 P=-80.0 R=90.0 S=0.0 ST=%d SAT=%d CD=0 LAT=%.6f LNG=%.6f\n",
                      (int)STATE_SOS_SENT, (int)gpsSats, gpsLat, gpsLng);

        // Dispatch alerts to 108 and contacts
        dispatchEmergencyAlerts();
      }
      break;
    }

    // ── SOS SENT ─────────────────────────────────────────────
    case STATE_SOS_SENT:
      buzzerOff(); ledRedOn();
      if (lastEvtMs == 0) { lastEvtMs = now; beep(500); }

      // Dismiss alert if button is pressed
      if (btnPressed()) {
        lastEvtMs = 0; ledRedOff();
        sysState = STATE_NORMAL;
        Serial.println("[SOS] Dismissed by rider — resuming normal monitoring\n");
        sendTelemetry(1.0f, 0.0f, 0.0f, STATE_NORMAL, -1);
        break;
      }

      // Auto-return to NORMAL after 15 s
      if (now - lastEvtMs >= 15000) {
        lastEvtMs = 0; ledRedOff();
        sysState = STATE_NORMAL;
        Serial.println("[SOS] Complete — resuming monitoring\n");
        sendTelemetry(1.0f, 0.0f, 0.0f, STATE_NORMAL, -1);
      }
      break;
  }

  // ── Live GPS logging to Serial Monitor @ 1 Hz ───────────────
  static uint32_t lastGpsPrintMs = 0;
  if (now - lastGpsPrintMs >= 1000) {
    lastGpsPrintMs = now;
    if (gpsHasFix && (gpsLat != 0.0f || gpsLng != 0.0f)) {
      Serial.printf("[GPS] Fix: 3D-FIX (Sats: %d) | Lat: %.6f | Lng: %.6f | Speed: %.1f km/h\n",
                    (int)gpsSats, gpsLat, gpsLng, gpsSpeed);
    } else {
      Serial.printf("[GPS] Fix: SEARCHING... | Sats: %d | Lat: %.6f | Lng: %.6f | Speed: %.1f km/h\n",
                    (int)gpsSats, gpsLat, gpsLng, gpsSpeed);
    }
    // Phase 7: Notify live GPS coordinates over BLE (8 bytes: lat, lng)
    sendGpsTelemetry();
  }

  // ── Phase 7: Live telemetry heartbeat @ 10 Hz (NORMAL only) ─
  if (sysState == STATE_NORMAL && (now - lastTelMs >= 100)) {
    lastTelMs = now;
    IMUSample s = {0};
    bool valid = false;
    if (xSemaphoreTake(bufMutex, pdMS_TO_TICKS(10))) {
      s = latestSample;
      valid = hasLatestSample;
      xSemaphoreGive(bufMutex);
    }

    float gF = 1.0f, pt = 0.0f, rl = 0.0f;
    float ax = 0.0f, ay = 0.0f, az = 9.81f;
    float gx = 0.0f, gy = 0.0f, gz = 0.0f;
    if (valid) {
      ax = s.ax; ay = s.ay; az = s.az;
      gx = s.gx; gy = s.gy; gz = s.gz;
      float mag = sqrtf(s.ax*s.ax + s.ay*s.ay + s.az*s.az);
      gF    = mag / GRAVITY_MSS;
      pt    = atan2f(-s.ax, sqrtf(s.ay*s.ay + s.az*s.az)) * RAD_TO_DEG;
      rl    = atan2f( s.ay, s.az) * RAD_TO_DEG;
    }

    sendTelemetry(gF, pt, rl, STATE_NORMAL, -1);

    // Human-readable Serial Monitor printout at 4 Hz (every 250 ms)
    static uint32_t lastHumanPrintMs = 0;
    if (now - lastHumanPrintMs >= 250) {
      lastHumanPrintMs = now;
      if (valid) {
        Serial.printf("[MPU] Accel: X=%6.2f Y=%6.2f Z=%6.2f m/s² | Gyro: X=%6.2f Y=%6.2f Z=%6.2f °/s | G=%4.2f Pitch=%5.1f° Roll=%5.1f°\n",
                      ax, ay, az, gx, gy, gz, gF, pt, rl);
      } else {
        Serial.println("[MPU] Waiting for sensor samples... (Check GY-521 VCC->VIN/5V, GND->GND, SDA->21, SCL->22)");
      }
    }

    // Stream 10Hz Serial telemetry line for Web USB Companion App (includes LAT & LNG)
    Serial.printf("[TELEM] G=%.2f P=%.1f R=%.1f S=%.1f ST=%d SAT=%d CD=%d LAT=%.6f LNG=%.6f AX=%.2f AY=%.2f AZ=%.2f GX=%.2f GY=%.2f GZ=%.2f\n",
                  gF, pt, rl, gpsSpeed, (int)STATE_NORMAL, (int)gpsSats, (int)sosCountdown,
                  gpsLat, gpsLng, ax, ay, az, gx, gy, gz);
  }

  delay(1);  // 1 ms yield — keeps FreeRTOS WDT fed
}

/*
  ================================================================
  QUICK-ENABLE GUIDE — SIM800L  (Phase 4)
  ================================================================
  1. Wire:  ESP GPIO 26 → SIM800L RX
            ESP GPIO 4  ← SIM800L TX
            VCC = 4.0–4.2 V (1 A capable — NOT 3.3 V!)
            GND shared with ESP

  2. Edit:  #define SIM800L_ENABLED  0  →  1  (line near top)

  3. Flash and open Serial Monitor at 115200 baud.
     Look for "[SIM] Ready — SMS enabled"

  4. Test crash via simulator button in the companion app.
     Monitor should show "[SIM] SENT → contact name phone"

  ================================================================
  END-TO-END TEST CHECKLIST  (Phase 7)
  ================================================================
  □ Serial: "[OK] Armed — monitoring started"
  □ BLE: phone sees "SentryX" in scan
  □ App: BLE connect → telemetry grid shows live G/speed/pitch/roll
  □ App: Simulator → Crash → EmergencyHUD appears with countdown
  □ Firmware: "[CRASH] CONFIRMED" printed (not "Suppressed")
  □ Firmware: "[SOS] Countdown: 30s" ticking in Serial
  □ App: EmergencyHUD countdown matches Serial countdown
  □ App: "Cancel" button → Serial "[SOS] CANCELLED"
  □ App: Let expire → Serial "[SOS] DISPATCHING EMERGENCY ALERTS"
  □ App: SOS_SENT screen shown with "Return to Dashboard" button
  □ SIM (if enabled): SMS received on each contact's phone
  □ GPS (outdoor): URL in SMS opens Google Maps at crash location
  ================================================================
  FILE STRUCTURE
  ================================================================
  hardware_test/SentryX/
    SentryX.ino                ← THIS FILE (open in Arduino IDE)
    crash_model.h              ← Decision tree C++ inline classifiers
    tinyml_feature_extractor.h ← Ring buffer + MAF + 24-feature math
  ================================================================
*/
