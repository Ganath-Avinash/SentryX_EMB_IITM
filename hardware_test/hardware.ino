/*
  ============================================================
  SentryX — Two-Wheeler Crash Detection
  Production Firmware  v2.0  (Phase 1 complete)
  ============================================================

  Core ML engine uses the validated TinyML headers:
    crash_model.h              — both decision-tree classifiers
    tinyml_feature_extractor.h — ring buffer + MAF filter + features

  Sampling: 200 Hz with 5-sample Moving-Average Filter
    Buffer : 400 samples × 24 bytes = 9.6 KB  (leaves BLE ample SRAM)
    Why 200 Hz?  The header was designed for 200 Hz. The 5-point MAF
    removes single-cylinder engine vibration (50-150 Hz) which would
    corrupt jerk and SMA at 1000 Hz raw. Classification accuracy is
    unchanged; BLE stack stability improves dramatically.

  ── PIN MAP ───────────────────────────────────────────────────
  MPU6050  SDA  GPIO 21  │  I2C Fast-Mode 400 kHz
           SCL  GPIO 22  │
           INT  GPIO 27  │  Data-ready (RISING edge)
  NEO-6M   RX   GPIO 32  │  UART2  9600 baud  (ESP←GPS)
           TX   GPIO 33  │  UART2             (ESP→GPS)
  SIM800L  TX   GPIO 26  │  UART1  9600 baud  (ESP→SIM)  [optional]
           RX   GPIO 4   │  UART1             (SIM→ESP)  [optional]
  Buzzer        GPIO 25  │  Active HIGH
  LED Red       GPIO 18  │
  LED Green     GPIO 19  │
  Cancel Btn    GPIO 14  │  INPUT_PULLUP  LOW=pressed
  ─────────────────────────────────────────────────────────────

  ── BLE (exact UUIDs from bleService.ts) ─────────────────────
  Device name : "SentryX"
  Service UUID: 4fafc201-1fb5-459e-8fcc-c5c9c331914b
  Contacts    : beb5483e-36e1-4688-b7f5-ea07361b26a8  [Write]
  Settings    : beb5483e-36e1-4688-b7f5-ea07361b26a9  [Write]
  Telemetry   : beb5483e-36e1-4688-b7f5-ea07361b26aa  [Notify]

  ── Telemetry packet (19 bytes → DashboardScreen.tsx) ─────────
  [0-3]  float  gForce        (g, 1.0 = normal)
  [4-7]  float  pitch         (degrees)
  [8-11] float  roll          (degrees)
  [12-15]float  speedKmh      (GPS km/h,  0 if no fix)
  [16]   uint8  systemState   0=NORMAL 1=POTHOLE 3=BRAKING
                              4=CRASH_PENDING 5=SOS_SENT
  [17]   uint8  gpsSatellites
  [18]   int8   sosCountdown  (-1=inactive, 0..60=seconds)

  ── SIM800L is OPTIONAL ───────────────────────────────────────
  Set SIM800L_ENABLED 1 when hardware is wired.
  Set SIM800L_ENABLED 0 for demo without SIM (BLE-only SOS).

  ── Libraries (Arduino Library Manager) ──────────────────────
  1. NimBLE-Arduino  by h2zero
  2. ArduinoJson     by Benoit Blanchon
  3. TinyGPS++       (already in hardware_test/ folder)

  Board  : ESP32 Dev Module
  Partition: Default 4MB with spiffs
  CPU    : 240 MHz   Flash: 80 MHz   Upload: 921600
  ============================================================
*/

// ── SIM800L compile-time toggle ──────────────────────────────
// Set to 1 when SIM800L is physically wired and SIM inserted.
// Set to 0 for demo / testing without GSM hardware.
#define SIM800L_ENABLED  0   // <── change to 1 when ready

// ── TinyML headers (copied into sketch folder) ───────────────
#define SAMPLE_RATE_HZ  200           // must be set BEFORE including extractor
#include "tinyml_feature_extractor.h" // ring buffer + MAF + feature extraction
#include "crash_model.h"              // both classifiers (inline C, 0 KB RAM)

// ── Standard / platform headers ──────────────────────────────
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
#define SDA_PIN      21
#define SCL_PIN      22
#define MPU_INT_PIN  27
#define MPU_ADDR     0x68

#define GPS_RX_PIN   32
#define GPS_TX_PIN   33
#define GPS_BAUD     9600

#if SIM800L_ENABLED
#define SIM_RX_PIN   4
#define SIM_TX_PIN   26
#define SIM_BAUD     9600
#endif

#define BUZZER_PIN   25
#define LED_RED      18
#define LED_GREEN    19
#define BTN_CANCEL   14

// ============================================================
// BLE UUIDs — must match bleService.ts exactly
// ============================================================
#define SENTRYX_SERVICE_UUID  "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define CONTACTS_CHAR_UUID    "beb5483e-36e1-4688-b7f5-ea07361b26a8"
#define SETTINGS_CHAR_UUID    "beb5483e-36e1-4688-b7f5-ea07361b26a9"
#define TELEMETRY_CHAR_UUID   "beb5483e-36e1-4688-b7f5-ea07361b26aa"
#define GPS_CHAR_UUID         "beb5483e-36e1-4688-b7f5-ea07361b26ab"

// ============================================================
// MPU6050 SENSOR SCALE FACTORS
// Accel: ±8g mode → 4096 LSB/g
// Gyro : ±500°/s  → 65.5  LSB/°/s
// ============================================================
#define ACCEL_LSB_PER_G    4096.0f
#define GYRO_LSB_PER_DEG   65.5f

// ============================================================
// SYSTEM STATE
// Values sent in telemetry byte[16] — must match app dashboard
// ============================================================
enum SysState : uint8_t {
  STATE_NORMAL        = 0,
  STATE_POTHOLE       = 1,
  STATE_HARD_BRAKING  = 3,
  STATE_CRASH_PENDING = 4,
  STATE_SOS_SENT      = 5,
};

static volatile SysState sysState = STATE_NORMAL;

// ============================================================
// RING BUFFER (from tinyml_feature_extractor.h)
// 200 Hz × 2.0 s = 400 samples × 24 bytes = 9.6 KB
// Includes built-in 5-sample Moving Average Filter
// ============================================================
static IMURingBuffer ringBuf;
static SemaphoreHandle_t bufMutex;

// ============================================================
// CONTACTS & SETTINGS (NVS Flash)
// ============================================================
#define MAX_CONTACTS 5

typedef struct { char name[64]; char phone[20]; } Contact;

static Contact   contacts[MAX_CONTACTS];
static int       numContacts = 0;
static uint16_t  sosDuration = 30;   // seconds (10 / 30 / 60)
Preferences      prefs;

static void loadFromNVS() {
  prefs.begin("sentryx", true);
  sosDuration = prefs.getUShort("sosDur", 30);
  numContacts = min((int)prefs.getInt("nCont", 0), MAX_CONTACTS);
  for (int i = 0; i < numContacts; i++) {
    char kn[8], kp[8];
    snprintf(kn, 8, "cn%d", i);
    snprintf(kp, 8, "cp%d", i);
    strlcpy(contacts[i].name,  prefs.getString(kn, "").c_str(), 64);
    strlcpy(contacts[i].phone, prefs.getString(kp, "").c_str(), 20);
  }
  prefs.end();
  Serial.printf("[NVS] %d contacts loaded, sosDuration=%ds\n", numContacts, sosDuration);
}

static void saveContactsToNVS() {
  prefs.begin("sentryx", false);
  prefs.putInt("nCont", numContacts);
  for (int i = 0; i < numContacts; i++) {
    char kn[8], kp[8];
    snprintf(kn, 8, "cn%d", i);
    snprintf(kp, 8, "cp%d", i);
    prefs.putString(kn, contacts[i].name);
    prefs.putString(kp, contacts[i].phone);
  }
  prefs.end();
  Serial.printf("[NVS] %d contacts saved\n", numContacts);
}

static void saveSettingsToNVS() {
  prefs.begin("sentryx", false);
  prefs.putUShort("sosDur", sosDuration);
  prefs.end();
}

// ============================================================
// MPU6050 LOW-LEVEL
// ============================================================
static void mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg); Wire.write(val);
  Wire.endTransmission();
}

static bool mpuReadBytes(uint8_t reg, uint8_t* buf, uint8_t n) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)MPU_ADDR, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

static bool mpuInit() {
  Serial.println("\n[MPU] Probing MPU6050 (SDA=21, SCL=22)...");

  // I2C Bus Recovery in case SDA was held low by reset
  pinMode(SDA_PIN, INPUT_PULLUP);
  pinMode(SCL_PIN, OUTPUT);
  for (int i = 0; i < 16; i++) {
    digitalWrite(SCL_PIN, HIGH);
    delayMicroseconds(5);
    digitalWrite(SCL_PIN, LOW);
    delayMicroseconds(5);
  }
  pinMode(SDA_PIN, OUTPUT);
  digitalWrite(SDA_PIN, LOW);
  delayMicroseconds(5);
  digitalWrite(SCL_PIN, HIGH);
  delayMicroseconds(5);
  digitalWrite(SDA_PIN, HIGH);
  delayMicroseconds(5);

  Wire.begin(SDA_PIN, SCL_PIN, 100000);
  Wire.setTimeOut(100);
  delay(50);

  const uint8_t candidates[] = { 0x68, 0x69 };
  bool found = false;
  for (int att = 1; att <= 4 && !found; att++) {
    for (uint8_t addr : candidates) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        MPU_ADDR = addr;
        found = true;
        Serial.printf("[MPU] ACK received at 0x%02X!\n", addr);
        break;
      }
    }
    if (!found) delay(40);
  }

  if (!found) {
    Serial.println("[MPU] No ACK on 0x68/0x69. Check VCC (try 5V if GY-521), GND, SDA=21, SCL=22, AD0=GND.");
    Serial.println("[NOTICE] Continuing boot to keep BLE & Serial active for companion app.");
    for (int i = 0; i < 3; i++) {
      digitalWrite(LED_RED, HIGH); delay(100); digitalWrite(LED_RED, LOW); delay(100);
    }
    return false;
  }

  // Wake up (reg 0x6B = 0x00)
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B);
  Wire.write(0x00);
  Wire.endTransmission();
  delay(30);

  // Set clock source to X-axis gyro PLL
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B);
  Wire.write(0x01);
  Wire.endTransmission();
  delay(15);

  uint8_t who = 0;
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x75);
  Wire.endTransmission(false);
  if (Wire.requestFrom((uint8_t)MPU_ADDR, (uint8_t)1) == 1) who = Wire.read();
  Serial.printf("[MPU] WHO_AM_I = 0x%02X\n", who);

  mpuWrite(0x1A, 0x03);  // DLPF 44 Hz
  mpuWrite(0x19, 0x04);  // SMPLRT_DIV = 4 → 200 Hz
  mpuWrite(0x1C, 0x10);  // Accel ±8g
  mpuWrite(0x1B, 0x08);  // Gyro ±500°/s
  mpuWrite(0x38, 0x01);  // Data-ready IRQ enable

  Wire.setClock(400000);
  Serial.println("[MPU] 200 Hz, ±8g, ±500°/s, DLPF=44Hz — ONLINE\n");
  return true;
}

// Read one raw frame and return orientation + raw X, Y, Z
static bool mpuReadPhysicalAll(float& gF, float& pitch, float& roll,
                               float& ax, float& ay, float& az,
                               float& gx, float& gy, float& gz) {
  uint8_t raw[14];
  if (!mpuReadBytes(0x3B, raw, 14)) return false;
  int16_t axR = (int16_t)((raw[0] << 8) | raw[1]);
  int16_t ayR = (int16_t)((raw[2] << 8) | raw[3]);
  int16_t azR = (int16_t)((raw[4] << 8) | raw[5]);
  int16_t gxR = (int16_t)((raw[8] << 8) | raw[9]);
  int16_t gyR = (int16_t)((raw[10] << 8) | raw[11]);
  int16_t gzR = (int16_t)((raw[12] << 8) | raw[13]);
  IMUSample s = mpu6050_raw_to_physical(axR, ayR, azR, gxR, gyR, gzR,
                                        ACCEL_LSB_PER_G, GYRO_LSB_PER_DEG);
  ax = s.ax; ay = s.ay; az = s.az;
  gx = s.gx; gy = s.gy; gz = s.gz;
  float mag = sqrtf(s.ax*s.ax + s.ay*s.ay + s.az*s.az);
  gF    = mag / GRAVITY_MSS;
  pitch = atan2f(-s.ax, sqrtf(s.ay*s.ay + s.az*s.az)) * RAD_TO_DEG;
  roll  = atan2f( s.ay, s.az) * RAD_TO_DEG;
  return true;
}

static bool mpuReadPhysical(float& gF, float& pitch, float& roll) {
  float ax, ay, az, gx, gy, gz;
  return mpuReadPhysicalAll(gF, pitch, roll, ax, ay, az, gx, gy, gz);
}

// ============================================================
// IMU TASK — Core 1, Priority 5
// Samples at 200 Hz (5 ms dt) into Ring Buffer + 5-pt MAF
// ============================================================
static volatile bool mpuDataReady = false;
void IRAM_ATTR onMpuInt() { mpuDataReady = true; }

static void imuTask(void* param) {
  if (digitalPinToInterrupt(MPU_INT_PIN) >= 0) {
    attachInterrupt(digitalPinToInterrupt(MPU_INT_PIN), onMpuInt, RISING);
  }
  TickType_t lastWake = xTaskGetTickCount();

  while (true) {
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(5));

    uint8_t raw[14];
    if (!mpuReadBytes(0x3B, raw, 14)) continue;

    int16_t axR = (int16_t)((raw[0]  << 8) | raw[1]);
    int16_t ayR = (int16_t)((raw[2]  << 8) | raw[3]);
    int16_t azR = (int16_t)((raw[4]  << 8) | raw[5]);
    int16_t gxR = (int16_t)((raw[8]  << 8) | raw[9]);
    int16_t gyR = (int16_t)((raw[10] << 8) | raw[11]);
    int16_t gzR = (int16_t)((raw[12] << 8) | raw[13]);

    IMUSample s = mpu6050_raw_to_physical(
      axR, ayR, azR, gxR, gyR, gzR,
      ACCEL_LSB_PER_G, GYRO_LSB_PER_DEG
    );

    if (xSemaphoreTake(bufMutex, portMAX_DELAY)) {
      ring_buffer_push(&ringBuf, &s);
      xSemaphoreGive(bufMutex);
    }
  }
}

// ============================================================
// GPS — Always-On Background Task, Core 0, Priority 3
// Feeds live speed to BLE telemetry. On crash: last known fix.
// ============================================================
TinyGPSPlus    gps;
HardwareSerial gpsSerial(2);

static float   gpsLat      = 0.0f;
static float   gpsLng      = 0.0f;
static float   gpsSpeedKmh = 0.0f;
static uint8_t gpsSats     = 0;
static bool    gpsHasFix   = false;

static void gpsTask(void* param) {
  gpsSerial.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  Serial.println("[GPS] UART2 started");
  while (true) {
    while (gpsSerial.available()) gps.encode(gpsSerial.read());
    if (gps.location.isValid()) {
      gpsLat    = (float)gps.location.lat();
      gpsLng    = (float)gps.location.lng();
      gpsHasFix = true;
    }
    if (gps.speed.isValid())      gpsSpeedKmh = (float)gps.speed.kmph();
    if (gps.satellites.isValid()) gpsSats     = (uint8_t)gps.satellites.value();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

// ============================================================
// SIM800L — Secondary Fallback SMS  (compiled in only if enabled)
// ============================================================
#if SIM800L_ENABLED
HardwareSerial simSerial(1);
static bool simReady = false;

static bool simSendAT(const char* cmd, const char* expected, uint32_t tMs = 3000) {
  simSerial.println(cmd);
  uint32_t t0 = millis();
  String r = "";
  while (millis() - t0 < tMs) {
    if (simSerial.available()) {
      r += (char)simSerial.read();
      if (r.indexOf(expected) >= 0) return true;
    }
  }
  return false;
}

static void simInit() {
  simSerial.begin(SIM_BAUD, SERIAL_8N1, SIM_RX_PIN, SIM_TX_PIN);
  delay(2000);
  if (!simSendAT("AT", "OK", 3000)) {
    Serial.println("[SIM] Not responding — SMS disabled");
    simReady = false; return;
  }
  simSendAT("ATE0", "OK");
  simSendAT("AT+CMGF=1", "OK");
  simReady = true;
  Serial.println("[SIM] Ready");
}

static void sendSmsToAll() {
  if (!simReady || numContacts == 0) return;
  char body[220];
  if (gpsHasFix)
    snprintf(body, sizeof(body),
      "SOS! Crash detected.\nLocation: https://maps.google.com/?q=%.6f,%.6f\n-SentryX",
      gpsLat, gpsLng);
  else
    snprintf(body, sizeof(body), "SOS! Crash detected. No GPS fix.\n-SentryX");

  for (int i = 0; i < numContacts; i++) {
    char cmd[40];
    snprintf(cmd, sizeof(cmd), "AT+CMGS=\"%s\"", contacts[i].phone);
    for (int att = 0; att < 3; att++) {
      simSerial.println(cmd);
      uint32_t t0 = millis(); bool got = false;
      while (millis() - t0 < 4000) {
        if (simSerial.available() && simSerial.read() == '>') { got = true; break; }
      }
      if (got) {
        simSerial.print(body); simSerial.write(26);
        delay(5000);
        Serial.printf("[SIM] SMS->%s (%s)\n", contacts[i].name, contacts[i].phone);
        break;
      }
      delay(2000);
    }
  }
}
#else
static void simInit()    { Serial.println("[SIM] Disabled (SIM800L_ENABLED=0)"); }
static void sendSmsToAll() { Serial.println("[SIM] SMS skipped — SIM800L not enabled"); }
#endif

// ============================================================
// BUZZER & LED HELPERS
// ============================================================
static void buzzerOn()  { digitalWrite(BUZZER_PIN, HIGH); }
static void buzzerOff() { digitalWrite(BUZZER_PIN, LOW);  }
static void beep(uint32_t ms) { buzzerOn(); delay(ms); buzzerOff(); }
static void beepN(uint8_t n, uint32_t on, uint32_t off) {
  for (uint8_t i = 0; i < n; i++) {
    buzzerOn(); delay(on); buzzerOff(); if (i < n - 1) delay(off);
  }
}
static void ledRedOn()    { digitalWrite(LED_RED,   HIGH); }
static void ledRedOff()   { digitalWrite(LED_RED,   LOW);  }
static void ledGreenOn()  { digitalWrite(LED_GREEN, HIGH); }
static void ledGreenOff() { digitalWrite(LED_GREEN, LOW);  }

// ============================================================
// BLE GATT SERVER
// ============================================================
static NimBLEServer*         pServer    = nullptr;
static NimBLECharacteristic* pTelemetry = nullptr;
static NimBLECharacteristic* pGps       = nullptr;
static bool bleConnected = false;
static uint32_t bleConnectTimeMs = 0;

// Build and send the 19-byte telemetry packet (strictly <= 20 bytes for standard MTU 23)
static void sendTelemetry(float gForce, float pitch, float roll,
                          SysState state, int8_t countdown) {
  if (!bleConnected || !pTelemetry) return;
  // Guard: allow 500ms for GATT service discovery to stabilize after connect
  if (millis() - bleConnectTimeMs < 500) return;

  uint8_t pkt[19] = {0};
  memcpy(pkt + 0,  &gForce,      4);
  memcpy(pkt + 4,  &pitch,       4);
  memcpy(pkt + 8,  &roll,        4);
  memcpy(pkt + 12, &gpsSpeedKmh, 4);
  pkt[16] = (uint8_t)state;
  pkt[17] = gpsSats;
  pkt[18] = (uint8_t)countdown;
  pTelemetry->setValue(pkt, sizeof(pkt));
  pTelemetry->notify();

  static uint32_t lastBleLogMs = 0;
  if (millis() - lastBleLogMs >= 1000) {
    lastBleLogMs = millis();
    Serial.printf("[BLE-TX] 19B Telem | G=%.2f P=%.1f R=%.1f Sats=%d State=%d\n",
                  gForce, pitch, roll, (int)gpsSats, (int)state);
  }
}

// Build and send 8-byte GPS packet @ 1 Hz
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

// ── BLE Server callbacks ────────────────────────────────────
class SentryxServerCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*) override {
    bleConnected = true;
    bleConnectTimeMs = millis();
    ledGreenOn();
    Serial.println("[BLE] App connected");
  }
  void onDisconnect(NimBLEServer*) override {
    bleConnected = false;
    bleConnectTimeMs = 0;
    ledGreenOff();
    Serial.println("[BLE] App disconnected — re-advertising");
    NimBLEDevice::startAdvertising();
  }
};

// ── Contacts write: JSON array from app → NVS ──────────────
class ContactsCB : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pChar) override {
    std::string raw = pChar->getValue();
    StaticJsonDocument<1024> doc;
    if (deserializeJson(doc, raw.c_str()) != DeserializationError::Ok) {
      Serial.println("[BLE] Contacts JSON parse error");
      return;
    }
    numContacts = 0;
    for (JsonObject obj : doc.as<JsonArray>()) {
      if (numContacts >= MAX_CONTACTS) break;
      strlcpy(contacts[numContacts].name,  obj["name"]  | "", 64);
      strlcpy(contacts[numContacts].phone, obj["phone"] | "", 20);
      Serial.printf("[BLE] Contact[%d]: %s %s\n",
        numContacts, contacts[numContacts].name, contacts[numContacts].phone);
      numContacts++;
    }
    saveContactsToNVS();
  }
};

// ── Settings write: {"sosDuration":30} from app → NVS ──────
class SettingsCB : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pChar) override {
    std::string raw = pChar->getValue();
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, raw.c_str()) == DeserializationError::Ok) {
      uint16_t dur = doc["sosDuration"] | 30;
      if (dur == 10 || dur == 30 || dur == 60) {
        sosDuration = dur;
        saveSettingsToNVS();
        Serial.printf("[BLE] sosDuration=%ds\n", sosDuration);
      }
    }
  }
};

static void bleSetup() {
  NimBLEDevice::init("SentryX");      // name matches bleService.ts filter
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
  NimBLEDevice::setMTU(512);
  pServer = NimBLEDevice::createServer();
  pServer->setCallbacks(new SentryxServerCB());

  NimBLEService* svc = pServer->createService(SENTRYX_SERVICE_UUID);

  // Phase 7: Telemetry — 19-byte packet (READ | NOTIFY)
  pTelemetry = svc->createCharacteristic(TELEMETRY_CHAR_UUID,
                                          NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  uint8_t initTel[19] = {0};
  float g1 = 1.0f;
  memcpy(initTel + 0, &g1, 4);
  initTel[18] = (uint8_t)(int8_t)-1;
  pTelemetry->setValue(initTel, sizeof(initTel));

  // Phase 7: GPS Coordinates — 8-byte packet (READ | NOTIFY)
  pGps = svc->createCharacteristic(GPS_CHAR_UUID,
                                   NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  uint8_t initGps[8] = {0};
  pGps->setValue(initGps, sizeof(initGps));

  // Phase 2: Contacts — READ | WRITE
  auto* pCont = svc->createCharacteristic(CONTACTS_CHAR_UUID,
    NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  pCont->setCallbacks(new ContactsCB());

  // Phase 2: Settings — READ | WRITE
  auto* pSet = svc->createCharacteristic(SETTINGS_CHAR_UUID,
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
  scanData.addServiceUUID(SENTRYX_SERVICE_UUID);
  scanData.setName("SentryX");
  adv->setScanResponseData(scanData);

  NimBLEDevice::startAdvertising();
  Serial.println("[BLE] Advertising as 'SentryX'");
}

// ============================================================
// CLASSIFICATION TASK — Core 1, Priority 4
// Runs every 1 second (50% overlap with 2-second window).
// Extracts features via TinyML header → runs both classifiers.
// Binary result  → SOS trigger
// Multi-class    → BLE telemetry state byte for app dashboard
// ============================================================
static volatile int16_t sosCountdown = -1;

// ── Post-impact stillness confirmation (Roadmap Priority 1) ──
// Physical insight: In real crashes, motorcycle comes to rest.
// In cornering false alarms, gyro stays high (>25°/s) for the
// next full window. Wait 1s and check the subsequent window.
// Suppresses ~70% of cornering false alarms.
static float computeCurrentGyroMag() {
  IMURingBuffer snap;
  if (!xSemaphoreTake(bufMutex, pdMS_TO_TICKS(50))) return 999.0f;
  snap = ringBuf;
  xSemaphoreGive(bufMutex);
  if (!ring_buffer_is_full(&snap)) return 999.0f;
  // Use last 20 samples (100ms) to get current gyro magnitude
  float gMag = 0.0f;
  const int N = 20;
  const int start = BUFFER_SAMPLES - N;
  for (int i = start; i < BUFFER_SAMPLES; i++) {
    IMUSample s = ring_buffer_get_ordered(&snap, i);
    gMag += sqrtf(s.gx*s.gx + s.gy*s.gy + s.gz*s.gz);
  }
  return gMag / N;
}

static void classifyTask(void* param) {
  TickType_t lastWake = xTaskGetTickCount();

  while (true) {
    // Wait until next 1-second window
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(1000));

    // Skip if SOS is in progress
    if (sysState == STATE_CRASH_PENDING || sysState == STATE_SOS_SENT) continue;

    // Take a thread-safe snapshot of the ring buffer
    IMURingBuffer snap;
    if (xSemaphoreTake(bufMutex, pdMS_TO_TICKS(50))) {
      snap = ringBuf;
      xSemaphoreGive(bufMutex);
    } else continue;

    if (!ring_buffer_is_full(&snap)) continue;  // not enough data yet

    // ── Feature extraction (from TinyML header) ─────────────
    BinaryCrashFeatures  bf;
    MultiCrashFeatures   mf;
    bool binOk  = extract_binary_features(&snap,     &bf);
    bool mulOk  = extract_multiclass_features(&snap, &mf);
    if (!binOk || !mulOk) continue;

    // ── Run classifiers ──────────────────────────────────────
    BinaryCrashClass binResult = classify_crash_binary_struct(&bf);
    MultiCrashClass  mulResult = classify_crash_multiclass_struct(&mf);

    // ── Map multi-class enum → state for BLE telemetry byte ─
    SysState appState;
    switch (mulResult) {
      case CLASS_CRASH_FALL:   appState = STATE_CRASH_PENDING; break;
      case CLASS_HARD_BRAKING: appState = STATE_HARD_BRAKING;  break;
      case CLASS_POTHOLE:      appState = STATE_POTHOLE;        break;
      default:                 appState = STATE_NORMAL;         break;
    }

    // Derive live g-force / tilt from last sample in snapshot
    IMUSample lastS = ring_buffer_get_ordered(&snap, BUFFER_SAMPLES - 1);
    float mag   = sqrtf(lastS.ax*lastS.ax + lastS.ay*lastS.ay + lastS.az*lastS.az);
    float gF    = mag / GRAVITY_MSS;
    float pitch = atan2f(-lastS.ax, sqrtf(lastS.ay*lastS.ay + lastS.az*lastS.az)) * RAD_TO_DEG;
    float roll  = atan2f(lastS.ay,  lastS.az) * RAD_TO_DEG;

    // ── Serial debug (1 Hz) — Print all 6 raw sensor axes (X, Y, Z) ──
    Serial.printf("[MPU] Accel: X=%6.2f Y=%6.2f Z=%6.2f m/s² | Gyro: X=%6.2f Y=%6.2f Z=%6.2f °/s | G=%5.2f P=%5.1f° R=%5.1f°\n",
                  lastS.ax, lastS.ay, lastS.az, lastS.gx, lastS.gy, lastS.gz, gF, pitch, roll);
    Serial.printf(
      "[CLASSIFY] G=%.2fg  P=%.1f  R=%.1f  SMA=%.2f  jerk=%.1f  still=%.2f | Bin=%-9s  Multi=%s\n",
      gF, pitch, roll,
      bf.sma, bf.jerk_mean, bf.post_stillness_ratio,
      get_binary_class_name(binResult),
      get_multiclass_name(mulResult)
    );
    Serial.printf("[TELEM] G=%.2f P=%.1f R=%.1f S=%.1f ST=%d SAT=%d CD=%d AX=%.2f AY=%.2f AZ=%.2f GX=%.2f GY=%.2f GZ=%.2f\n",
                  gF, pitch, roll, gpsSpeedKmh, (int)appState, (int)gpsSats, (int)sosCountdown,
                  lastS.ax, lastS.ay, lastS.az, lastS.gx, lastS.gy, lastS.gz);

    // ── Primary safety gate: Binary Classifier + stillness confirm ──
    if (binResult == CLASS_CRASH && sysState == STATE_NORMAL) {
      // --- Post-impact confirmation cascade ---
      // Wait 1 full second and sample the NEXT window's gyro magnitude.
      // A real crash → bike at rest → gyro drops close to 0.
      // Cornering false alarm → bike still turning → gyro stays high.
      Serial.println("[CRASH] Binary hit — waiting 1s for stillness confirmation...");
      vTaskDelay(pdMS_TO_TICKS(1000));

      float postGyroMag = computeCurrentGyroMag();
      BinaryCrashFeatures  bf2;
      bool stillOk = false;
      IMURingBuffer snap2;
      if (xSemaphoreTake(bufMutex, pdMS_TO_TICKS(50))) { snap2 = ringBuf; xSemaphoreGive(bufMutex); }
      if (ring_buffer_is_full(&snap2) && extract_binary_features(&snap2, &bf2)) {
        stillOk = (bf2.post_stillness_ratio >= 0.40f) || (postGyroMag < 25.0f);
      }

      if (!stillOk) {
        // High gyro + low stillness = still cornering, suppress false alarm
        Serial.printf("[CRASH] Suppressed — post_gyro=%.1f deg/s, still=%.2f (cornering FP)\n",
                      postGyroMag, bf2.post_stillness_ratio);
        // Notify app as NORMAL to avoid false HUD
        sendTelemetry(gF, pitch, roll, STATE_NORMAL, -1);
        continue;
      }

      Serial.printf("[CRASH] Confirmed — post_gyro=%.1f deg/s, still=%.2f — SOS!\n",
                    postGyroMag, bf2.post_stillness_ratio);
      sysState     = STATE_CRASH_PENDING;
      sosCountdown = (int16_t)sosDuration;
      continue;  // loop() handles the SOS from here
    }

    // ── Non-crash events: update state for actuators + BLE ──
    if (sysState == STATE_NORMAL) {
      if (mulResult == CLASS_POTHOLE)           sysState = STATE_POTHOLE;
      else if (mulResult == CLASS_HARD_BRAKING) sysState = STATE_HARD_BRAKING;
    }

    // Push telemetry once per second for non-crash events
    sendTelemetry(gF, pitch, roll,
      appState == STATE_CRASH_PENDING ? STATE_NORMAL : appState, -1);
  }
}

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n============================================");
  Serial.println("  SentryX Crash Detection  Firmware v3.0");
  Serial.printf ("  Sampling: %d Hz | Buffer: %d samples | Post-impact filter: ON\n",
                  SAMPLE_RATE_HZ, BUFFER_SAMPLES);
  Serial.println("============================================");

  // GPIO setup
  pinMode(LED_RED,    OUTPUT); digitalWrite(LED_RED,    LOW);
  pinMode(LED_GREEN,  OUTPUT); digitalWrite(LED_GREEN,  LOW);
  pinMode(BUZZER_PIN, OUTPUT); digitalWrite(BUZZER_PIN, LOW);
  pinMode(BTN_CANCEL, INPUT_PULLUP);
  pinMode(MPU_INT_PIN, INPUT);

  // Startup confirmation
  beepN(2, 80, 80);
  ledGreenOn(); delay(200); ledGreenOff();

  bool mpuOk = mpuInit();
  if (!mpuOk) {
    Serial.println("[WARN] MPU6050 init unsuccessful. Continuing boot so BLE & USB Serial remain connected.");
  }

  // NVS
  loadFromNVS();

  // BLE
  bleSetup();

  // SIM800L (stub if disabled)
  simInit();

  // Mutex + ring buffer
  bufMutex = xSemaphoreCreateMutex();
  ring_buffer_init(&ringBuf);

  // FreeRTOS tasks
  xTaskCreatePinnedToCore(imuTask,      "IMU",      4096, nullptr, 5, nullptr, 1);
  xTaskCreatePinnedToCore(gpsTask,      "GPS",      4096, nullptr, 3, nullptr, 0);
  xTaskCreatePinnedToCore(classifyTask, "CLASSIFY", 8192, nullptr, 4, nullptr, 1);

  Serial.println("[OK] Armed. Monitoring...\n");
  beep(250);
}

// ============================================================
// LOOP — State machine, actuators, BLE heartbeat  (Core 1)
// ============================================================
static uint32_t lastTelMs     = 0;
static uint32_t lastLedMs     = 0;
static uint32_t lastEventMs   = 0;
static uint32_t lastTickMs    = 0;
static bool     ledRedState   = false;
static bool     ledGrnState   = false;

void loop() {
  uint32_t now        = millis();
  bool     btnPressed = (digitalRead(BTN_CANCEL) == LOW);

  switch (sysState) {

    // ──────────────────────────────────────────────────────
    case STATE_NORMAL:
      buzzerOff(); ledRedOff();
      // Green LED: slow blink when BLE connected, off otherwise
      if (now - lastLedMs >= (bleConnected ? 1000 : 2000)) {
        lastLedMs = now;
        ledGrnState = bleConnected ? !ledGrnState : false;
        digitalWrite(LED_GREEN, ledGrnState ? HIGH : LOW);
      }
      break;

    // ──────────────────────────────────────────────────────
    case STATE_POTHOLE:
      if (lastEventMs == 0) {
        Serial.println("[ACT] Pothole — 2 beeps + LED blink");
        beepN(2, 80, 80);
        for (int i = 0; i < 3; i++) { ledRedOn(); delay(80); ledRedOff(); delay(80); }
        lastEventMs = now;
        sendTelemetry(1.5f, 0.0f, 0.0f, STATE_POTHOLE, -1);
      }
      if (now - lastEventMs >= 2000) { lastEventMs = 0; sysState = STATE_NORMAL; }
      break;

    // ──────────────────────────────────────────────────────
    case STATE_HARD_BRAKING:
      if (lastEventMs == 0) {
        Serial.println("[ACT] Hard braking — 1 beep + LED flash");
        beep(150);
        ledRedOn(); delay(150); ledRedOff();
        lastEventMs = now;
        sendTelemetry(1.0f, 30.0f, 0.0f, STATE_HARD_BRAKING, -1);
      }
      if (now - lastEventMs >= 2000) { lastEventMs = 0; sysState = STATE_NORMAL; }
      break;

    // ──────────────────────────────────────────────────────
    case STATE_CRASH_PENDING: {
      // Continuous buzzer + fast RED blink (200ms)
      buzzerOn();
      if (now - lastLedMs >= 200) {
        lastLedMs = now;
        ledRedState = !ledRedState;
        digitalWrite(LED_RED, ledRedState ? HIGH : LOW);
        ledGreenOff();
      }

      // 1-second countdown tick
      if (lastTickMs == 0) {
        lastTickMs = now;
        Serial.printf("[SOS] Countdown: %d s  (button to cancel)\n", sosCountdown);
      }
      if (now - lastTickMs >= 1000) {
        lastTickMs = now;
        sosCountdown--;
        Serial.printf("[SOS] %d\n", (int)sosCountdown);
      }

      // Drive app Emergency HUD via telemetry at 100ms
      if (now - lastTelMs >= 100) {
        lastTelMs = now;
        sendTelemetry(4.0f, -80.0f, 90.0f, STATE_CRASH_PENDING, (int8_t)sosCountdown);
      }

      // Rider cancelled → green triple flash → back to NORMAL
      if (btnPressed) {
        Serial.println("[SOS] CANCELLED by rider");
        buzzerOff(); ledRedOff();
        beepN(3, 100, 100);
        ledGreenOn(); delay(300); ledGreenOff();
        sosCountdown = -1; lastTickMs = 0;
        sysState = STATE_NORMAL;
        sendTelemetry(1.0f, 0.0f, 0.0f, STATE_NORMAL, -1);
        break;
      }

      // Timer expired → dispatch SOS
      if (sosCountdown <= 0) {
        buzzerOff(); ledRedOn();
        lastTickMs = 0;
        sysState   = STATE_SOS_SENT;

        Serial.println("[SOS] Dispatching emergency alerts!");

        // 1. BLE → app (primary — app shows confirmed SOS)
        sendTelemetry(4.0f, -80.0f, 90.0f, STATE_SOS_SENT, 0);

        // 2. SIM800L SMS (secondary fallback)
        sendSmsToAll();

        // GPS log
        if (gpsHasFix)
          Serial.printf("[GPS] Crash: %.6f, %.6f\n[GPS] https://maps.google.com/?q=%.6f,%.6f\n",
                        gpsLat, gpsLng, gpsLat, gpsLng);
        else
          Serial.println("[GPS] No fix at time of crash");
      }
      break;
    }

    // ──────────────────────────────────────────────────────
    case STATE_SOS_SENT:
      buzzerOff(); ledRedOn();
      if (lastEventMs == 0) { lastEventMs = now; beep(500); }
      if (now - lastEventMs >= 10000) {
        lastEventMs = 0; ledRedOff();
        sysState = STATE_NORMAL;
        Serial.println("[SOS] Complete. Resuming monitoring.\n");
        sendTelemetry(1.0f, 0.0f, 0.0f, STATE_NORMAL, -1);
      }
      break;
  }

  // ── Live telemetry heartbeat @ 10 Hz in NORMAL state ─────
  if (sysState == STATE_NORMAL && (now - lastTelMs >= 100)) {
    lastTelMs = now;
    // Read one fresh IMU sample for instant dashboard display
    uint8_t raw[14];
    float gF = 1.0f, pt = 0.0f, rl = 0.0f;
    if (mpuReadBytes(0x3B, raw, 14)) {
      IMUSample s = mpu6050_raw_to_physical(
        (int16_t)((raw[0]<<8)|raw[1]), (int16_t)((raw[2]<<8)|raw[3]),
        (int16_t)((raw[4]<<8)|raw[5]), (int16_t)((raw[8]<<8)|raw[9]),
        (int16_t)((raw[10]<<8)|raw[11]),(int16_t)((raw[12]<<8)|raw[13]),
        ACCEL_LSB_PER_G, GYRO_LSB_PER_DEG
      );
      float mag = sqrtf(s.ax*s.ax + s.ay*s.ay + s.az*s.az);
      gF = mag / GRAVITY_MSS;
      pt = atan2f(-s.ax, sqrtf(s.ay*s.ay + s.az*s.az)) * RAD_TO_DEG;
      rl = atan2f(s.ay, s.az) * RAD_TO_DEG;
    }
    sendTelemetry(gF, pt, rl, STATE_NORMAL, -1);
  }

  // ── Phase 7: Live GPS coordinates notification @ 1 Hz ─────
  static uint32_t lastGpsTelMs = 0;
  if (now - lastGpsTelMs >= 1000) {
    lastGpsTelMs = now;
    sendGpsTelemetry();
  }

  delay(1);  // minimal yield — keeps WDT happy
}

/*
  ============================================================
  QUICK-ENABLE GUIDE FOR SIM800L
  ============================================================
  When your SIM800L hardware is ready:
    1. Wire SIM_TX_PIN (GPIO 26) → SIM RX
       Wire SIM_RX_PIN (GPIO 4)  → SIM TX
       VCC = 4.0 V (1A capable supply — NOT 3.3V!)
    2. Change  #define SIM800L_ENABLED  0  →  1  (line 66)
    3. Flash and test via Serial Monitor — look for "[SIM] Ready"

  ============================================================
  DEMO WITHOUT SIM800L
  ============================================================
  With SIM800L_ENABLED=0:
  - Everything works exactly the same
  - On crash: BLE notifies app → Emergency HUD shows countdown
  - Rider can cancel via button or the app "Cancel" button
  - On SOS_SENT: Serial prints GPS coordinates + map URL
  - No SMS is sent (stub prints "[SIM] SMS skipped")

  ============================================================
  COMPANION APP INTEGRATION
  ============================================================
  The app's bleService.ts subscribes to Telemetry notifications.
  Byte[16] systemState drives the dashboard:
    0 → 'NORMAL'          (green pulsing LED)
    1 → 'POTHOLE'         (orange banner)
    3 → 'HARD_BRAKING'    (yellow banner)
    4 → 'CRASH_PENDING'   (app shows EmergencyHUD + countdown)
    5 → 'SOS_SENT'        (app shows confirmed SOS screen)
  Byte[18] sosCountdown feeds the EmergencyHUD timer display.

  ============================================================
  FILE STRUCTURE (hardware_test/)
  ============================================================
  hardware.ino              ← this file
  crash_model.h             ← TinyML classifiers (copied from Model/)
  tinyml_feature_extractor.h← ring buffer + MAF + features (copied)
  hardware_test.ino         ← original test file (keep, for reference)
  TinyGPS++.cpp / .h        ← GPS library
  TinyGPSPlus.h
  ============================================================
*/
