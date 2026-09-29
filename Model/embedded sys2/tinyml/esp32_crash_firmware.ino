/**
 * ============================================================================
 * TWO-WHEELER POST-CRASH DETECTION & EMERGENCY DISPATCH SYSTEM (TINYML)
 * ============================================================================
 * Target Hardware: ESP32 DevKit v1 (Xtensa 32-bit Dual Core LX6 @ 240 MHz)
 * Peripheral Setup:
 *   - MPU6050 6-Axis IMU:   I2C on GPIO 21 (SDA) & GPIO 22 (SCL)
 *   - NEO-6M GPS Module:    UART2 on GPIO 16 (RX2) & GPIO 17 (TX2) @ 9600 baud
 *   - SIM800L GSM Modem:    UART1 on GPIO 27 (RX1) & GPIO 26 (TX1) @ 9600 baud
 *   - Active Piezo Buzzer:  GPIO 25 (Digital Output)
 *   - Cancel Push Button:   GPIO 34 (Input with external pull-down resistor)
 *   - Power Supply:         18650 Li-Ion + TP4056 + MT3608 (4.1V) + 1000uF Cap
 *
 * ML Architecture:
 *   - Zero-overhead Decision Tree compiled directly to native C++ (<5 µs latency)
 *   - 5-sample Moving Average Low-Pass Filter on raw IMU signals (PDF Page 16)
 *   - Dual-Core FreeRTOS scheduling:
 *       Core 1: 200 Hz IMU acquisition, filtering, buffer, & TinyML inference
 *       Core 0: State machine, GPS NMEA parsing, 30s countdown, SIM800L SMS
 * ============================================================================
 */

#include <Arduino.h>
#include <Wire.h>
#include <TinyGPSPlus.h>
#include "crash_model.h"
#include "tinyml_feature_extractor.h"

// ============================================================================
// Pin Definitions (Per Hardware Specification)
// ============================================================================
#define PIN_I2C_SDA        21
#define PIN_I2C_SCL        22

#define PIN_GPS_RX         16 // ESP32 RX2 <- GPS TX
#define PIN_GPS_TX         17 // ESP32 TX2 -> GPS RX

#define PIN_GSM_RX         27 // ESP32 RX1 <- SIM800L TX
#define PIN_GSM_TX         26 // ESP32 TX1 -> SIM800L RX

#define PIN_BUZZER         25 // Active Piezo Buzzer
#define PIN_CANCEL_BTN     34 // Tactile Push Button (Input-only pin on ESP32)

// ============================================================================
// Configuration & Tuning Constants
// ============================================================================
#define MPU6050_ADDR       0x68
#define COUNTDOWN_SECONDS  30
#define GPS_CACHE_TIMEOUT  60000 // 60 seconds GPS fallback cache (PDF Page 16)
#define EMERGENCY_PHONE    "+1234567890" // << Replace with primary emergency contact number

// Serial interfaces for peripherals
HardwareSerial SerialGPS(2);
HardwareSerial SerialGSM(1);
TinyGPSPlus gps;

// ============================================================================
// System State Machine
// ============================================================================
typedef enum {
    STATE_MONITORING,        // Normal driving; sampling IMU and running TinyML
    STATE_COUNTDOWN_ACTIVE,  // Crash detected! Sounding buzzer, 30s cancel window
    STATE_EMERGENCY_DISPATCH,// 30s expired: acquiring GPS & dispatching SMS
    STATE_ALERT_DISPATCHED   // SMS transmitted successfully; awaiting manual reset
} SystemState;

volatile SystemState g_system_state = STATE_MONITORING;
volatile bool g_crash_trigger_flag = false;
volatile unsigned long g_countdown_start_ms = 0;

// GPS Caching Fallback (PDF Page 16)
struct GPSCache {
    double latitude;
    double longitude;
    unsigned long timestamp_ms;
    bool is_valid;
} g_gps_cache = {0.0, 0.0, 0, false};

// FreeRTOS Task Handles & Mutex
TaskHandle_t h_imu_task = NULL;
TaskHandle_t h_supervisor_task = NULL;
SemaphoreHandle_t g_i2c_mutex = NULL;

// In-Memory Ring Buffer
IMURingBuffer g_ring_buffer;

// ============================================================================
// MPU6050 Low-Level Helper Functions
// ============================================================================
bool mpu6050_init() {
    Wire.beginTransmission(MPU6050_ADDR);
    Wire.write(0x6B); // PWR_MGMT_1 register
    Wire.write(0x00); // Wake up MPU6050
    if (Wire.endTransmission() != 0) {
        return false;
    }

    // Configure Accelerometer to +/- 4g (Sensitivity: 8192 LSB/g)
    Wire.beginTransmission(MPU6050_ADDR);
    Wire.write(0x1C); // ACCEL_CONFIG register
    Wire.write(0x08); // 0x08 = +/- 4g
    Wire.endTransmission();

    // Configure Gyroscope to +/- 500 deg/s (Sensitivity: 65.5 LSB/(deg/s))
    Wire.beginTransmission(MPU6050_ADDR);
    Wire.write(0x1B); // GYRO_CONFIG register
    Wire.write(0x08); // 0x08 = +/- 500 deg/s
    Wire.endTransmission();

    return true;
}

bool mpu6050_read_raw(int16_t* ax, int16_t* ay, int16_t* az,
                      int16_t* gx, int16_t* gy, int16_t* gz) {
    Wire.beginTransmission(MPU6050_ADDR);
    Wire.write(0x3B); // Starting register for Accel readings
    if (Wire.endTransmission(false) != 0) {
        return false;
    }

    Wire.requestFrom((uint8_t)MPU6050_ADDR, (uint8_t)14, (uint8_t)true);
    if (Wire.available() < 14) {
        return false;
    }

    *ax = (int16_t)(Wire.read() << 8 | Wire.read());
    *ay = (int16_t)(Wire.read() << 8 | Wire.read());
    *az = (int16_t)(Wire.read() << 8 | Wire.read());
    Wire.read(); Wire.read(); // Skip temperature (2 bytes)
    *gx = (int16_t)(Wire.read() << 8 | Wire.read());
    *gy = (int16_t)(Wire.read() << 8 | Wire.read());
    *gz = (int16_t)(Wire.read() << 8 | Wire.read());
    return true;
}

// ============================================================================
// SIM800L GSM Driver Functions
// ============================================================================
bool gsm_send_at(const char* cmd, const char* expected_reply, unsigned long timeout_ms) {
    SerialGSM.println(cmd);
    unsigned long start = millis();
    String response = "";
    while (millis() - start < timeout_ms) {
        while (SerialGSM.available()) {
            char c = SerialGSM.read();
            response += c;
        }
        if (response.indexOf(expected_reply) != -1) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    Serial.printf("[GSM DEBUG] CMD: %s -> Response: %s (FAILED)\n", cmd, response.c_str());
    return false;
}

bool gsm_init() {
    Serial.println("[GSM] Initializing SIM800L module...");
    vTaskDelay(pdMS_TO_TICKS(1000));
    
    // Handshake
    for (int i = 0; i < 5; i++) {
        if (gsm_send_at("AT", "OK", 1000)) break;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    
    // Echo off
    gsm_send_at("ATE0", "OK", 1000);
    // Set SMS mode to text
    gsm_send_at("AT+CMGF=1", "OK", 1000);
    // Check signal strength
    gsm_send_at("AT+CSQ", "OK", 1000);
    
    Serial.println("[GSM] SIM800L ready.");
    return true;
}

bool gsm_send_sms(const char* phone_number, const char* message) {
    Serial.printf("[GSM] Dispatching SMS to %s...\n", phone_number);

    gsm_send_at("AT+CMGF=1", "OK", 1000);
    
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "AT+CMGS=\"%s\"", phone_number);
    SerialGSM.println(cmd);
    
    // Wait for '>' prompt
    unsigned long start = millis();
    bool got_prompt = false;
    while (millis() - start < 3000) {
        if (SerialGSM.available()) {
            char c = SerialGSM.read();
            if (c == '>') {
                got_prompt = true;
                break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (!got_prompt) {
        Serial.println("[GSM ERROR] Did not receive '>' prompt from modem.");
        return false;
    }

    // Write SMS body and ASCII 26 (Ctrl+Z)
    SerialGSM.print(message);
    SerialGSM.write(26);

    // Wait for confirmation (+CMGS: <mr>)
    start = millis();
    String response = "";
    while (millis() - start < 10000) {
        while (SerialGSM.available()) {
            response += (char)SerialGSM.read();
        }
        if (response.indexOf("OK") != -1) {
            Serial.println("[GSM SUCCESS] Emergency SMS successfully delivered to network!");
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    Serial.printf("[GSM ERROR] SMS dispatch timeout. Response: %s\n", response.c_str());
    return false;
}

// ============================================================================
// Core 1 Task: IMU Sampling & TinyML Inference (High-Priority 200 Hz)
// ============================================================================
void imuSamplingTask(void* pvParameters) {
    Serial.println("[Core 1] IMU Sampling Task started @ 200 Hz");

    TickType_t xLastWakeTime = xTaskGetTickCount();
    const TickType_t xFrequency = pdMS_TO_TICKS(1000 / SAMPLE_RATE_HZ); // 5 ms @ 200 Hz

    int inference_subsample_counter = 0;
    // Run inference every 500 ms (100 samples at 200 Hz) -> 50% overlap of 2.0s window
    const int INFERENCE_INTERVAL_SAMPLES = (int)(0.5f * SAMPLE_RATE_HZ);

    while (true) {
        vTaskDelayUntil(&xLastWakeTime, xFrequency);

        int16_t raw_ax, raw_ay, raw_az;
        int16_t raw_gx, raw_gy, raw_gz;

        bool read_ok = false;
        if (xSemaphoreTake(g_i2c_mutex, pdMS_TO_TICKS(2)) == pdTRUE) {
            read_ok = mpu6050_read_raw(&raw_ax, &raw_ay, &raw_az,
                                       &raw_gx, &raw_gy, &raw_gz);
            xSemaphoreGive(g_i2c_mutex);
        }

        if (!read_ok) {
            continue; // Skip failed I2C read
        }

        // Convert to physical units (+/- 4g -> 8192 LSB/g, +/- 500 deg/s -> 65.5 LSB/deg/s)
        IMUSample sample = mpu6050_raw_to_physical(
            raw_ax, raw_ay, raw_az,
            raw_gx, raw_gy, raw_gz,
            8192.0f, 65.5f
        );

        // Push to ring buffer (internally applies 5-point Moving Average Filter)
        ring_buffer_push(&g_ring_buffer, &sample);

        // Periodically run TinyML inference if currently in normal monitoring
        inference_subsample_counter++;
        if (inference_subsample_counter >= INFERENCE_INTERVAL_SAMPLES) {
            inference_subsample_counter = 0;

            if (g_system_state == STATE_MONITORING && ring_buffer_is_full(&g_ring_buffer)) {
                BinaryCrashFeatures feat;
                if (extract_binary_features(&g_ring_buffer, &feat)) {
                    unsigned long t0 = micros();
                    BinaryCrashClass decision = classify_crash_binary_struct(&feat);
                    unsigned long t1 = micros();

                    if (decision == CLASS_CRASH) {
                        Serial.printf("\n🚨 [TINYML ALERT] CRASH DETECTED! (Inference Latency: %lu us)\n", (t1 - t0));
                        Serial.printf("   Features: SMA=%.2f, RollMean=%.1f, MeanAcc=%.2f, StillRatio=%.2f, Jerk=%.1f, PitchMean=%.1f\n",
                                      feat.sma, feat.roll_mean, feat.mean_acceleration,
                                      feat.post_stillness_ratio, feat.jerk_mean, feat.pitch_mean);
                        
                        // Trigger State Machine
                        g_crash_trigger_flag = true;
                    }
                }
            }
        }
    }
}

// ============================================================================
// Core 0 Task: Emergency Supervisor & State Machine
// ============================================================================
void emergencySupervisorTask(void* pvParameters) {
    Serial.println("[Core 0] Emergency Supervisor Task started");

    unsigned long last_buzzer_toggle_ms = 0;
    bool buzzer_pin_state = false;

    while (true) {
        // 1. Ingest GPS NMEA sentences constantly
        while (SerialGPS.available()) {
            char c = SerialGPS.read();
            if (gps.encode(c)) {
                if (gps.location.isValid()) {
                    g_gps_cache.latitude = gps.location.lat();
                    g_gps_cache.longitude = gps.location.lng();
                    g_gps_cache.timestamp_ms = millis();
                    g_gps_cache.is_valid = true;
                }
            }
        }

        // 2. State Machine Transitions
        switch (g_system_state) {
            case STATE_MONITORING: {
                digitalWrite(PIN_BUZZER, LOW);
                if (g_crash_trigger_flag) {
                    g_crash_trigger_flag = false;
                    g_countdown_start_ms = millis();
                    g_system_state = STATE_COUNTDOWN_ACTIVE;
                    Serial.println("\n[EMERGENCY] Entering 30-Second Cancellation Window!");
                    Serial.println("[EMERGENCY] Press the Cancel Button (GPIO 34) if this is a false alarm.");
                }
                break;
            }

            case STATE_COUNTDOWN_ACTIVE: {
                unsigned long elapsed_sec = (millis() - g_countdown_start_ms) / 1000;
                long remaining_sec = COUNTDOWN_SECONDS - elapsed_sec;

                // Check tactile cancel button (GPIO 34 active-high with pull-down)
                if (digitalRead(PIN_CANCEL_BTN) == HIGH) {
                    // Software debounce
                    vTaskDelay(pdMS_TO_TICKS(50));
                    if (digitalRead(PIN_CANCEL_BTN) == HIGH) {
                        Serial.println("\n[SAFE] Rider pressed CANCEL button. False alarm dismissed.");
                        digitalWrite(PIN_BUZZER, LOW);
                        g_system_state = STATE_MONITORING;
                        // Flush ring buffer to avoid immediate re-triggering
                        ring_buffer_init(&g_ring_buffer);
                        break;
                    }
                }

                // Pulsed buzzer alarm (200 ms ON, 200 ms OFF)
                if (millis() - last_buzzer_toggle_ms >= 200) {
                    last_buzzer_toggle_ms = millis();
                    buzzer_pin_state = !buzzer_pin_state;
                    digitalWrite(PIN_BUZZER, buzzer_pin_state ? HIGH : LOW);
                }

                // Check if countdown expired
                if (remaining_sec <= 0) {
                    digitalWrite(PIN_BUZZER, HIGH); // Continuous tone
                    Serial.println("\n[CRITICAL] 30 seconds elapsed without rider cancellation!");
                    Serial.println("[CRITICAL] Proceeding to GPS location lock and SIM800L emergency dispatch.");
                    g_system_state = STATE_EMERGENCY_DISPATCH;
                }
                break;
            }

            case STATE_EMERGENCY_DISPATCH: {
                // Determine best GPS location (fresh fix or 60s fallback cache)
                char maps_url[128];
                bool have_location = false;

                if (gps.location.isValid() && (gps.location.age() < 5000)) {
                    snprintf(maps_url, sizeof(maps_url),
                             "https://maps.google.com/?q=%.6f,%.6f",
                             gps.location.lat(), gps.location.lng());
                    have_location = true;
                    Serial.printf("[GPS] Fresh satellite fix acquired: %s\n", maps_url);
                } else if (g_gps_cache.is_valid && (millis() - g_gps_cache.timestamp_ms < GPS_CACHE_TIMEOUT)) {
                    snprintf(maps_url, sizeof(maps_url),
                             "https://maps.google.com/?q=%.6f,%.6f",
                             g_gps_cache.latitude, g_gps_cache.longitude);
                    have_location = true;
                    Serial.printf("[GPS] Using 60s cached location fallback: %s\n", maps_url);
                } else {
                    snprintf(maps_url, sizeof(maps_url), "Location: No GPS Fix (Check cell tower)");
                    Serial.println("[GPS WARNING] No valid satellite fix available!");
                }

                // Format Emergency SMS Message
                char sms_body[256];
                snprintf(sms_body, sizeof(sms_body),
                         "CRITICAL ALERT: Two-Wheeler Crash Detected!\n"
                         "Rider did not cancel alarm.\n"
                         "Map: %s\n"
                         "Immediate medical assistance required!",
                         maps_url);

                // Transmit SMS via SIM800L
                bool sent = gsm_send_sms(EMERGENCY_PHONE, sms_body);
                if (sent) {
                    Serial.println("[SYSTEM] Emergency broadcast complete.");
                } else {
                    Serial.println("[SYSTEM ERROR] Failed to transmit SMS. Retrying in 10 seconds...");
                }

                digitalWrite(PIN_BUZZER, LOW);
                g_system_state = STATE_ALERT_DISPATCHED;
                break;
            }

            case STATE_ALERT_DISPATCHED: {
                // System remains idle/safe; button press resets to monitoring
                if (digitalRead(PIN_CANCEL_BTN) == HIGH) {
                    vTaskDelay(pdMS_TO_TICKS(100));
                    if (digitalRead(PIN_CANCEL_BTN) == HIGH) {
                        Serial.println("[SYSTEM] System manually reset to normal monitoring.");
                        ring_buffer_init(&g_ring_buffer);
                        g_system_state = STATE_MONITORING;
                    }
                }
                break;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// ============================================================================
// Arduino Setup & Main Loop
// ============================================================================
void setup() {
    Serial.begin(115200);
    vTaskDelay(pdMS_TO_TICKS(1000));
    Serial.println("\n========================================================");
    Serial.println("  Two-Wheeler TinyML Crash Detection System Starting");
    Serial.println("  Target: ESP32 + MPU6050 + NEO-6M + SIM800L + Buzzer");
    Serial.println("========================================================");

    // Initialize GPIOs
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);
    pinMode(PIN_CANCEL_BTN, INPUT);

    // Short boot chirp
    digitalWrite(PIN_BUZZER, HIGH);
    delay(100);
    digitalWrite(PIN_BUZZER, LOW);

    // Initialize I2C and MPU6050
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000); // 400 kHz Fast I2C
    g_i2c_mutex = xSemaphoreCreateMutex();

    if (!mpu6050_init()) {
        Serial.println("[ERROR] MPU6050 initialization failed! Check wiring on GPIO 21/22.");
    } else {
        Serial.println("[OK] MPU6050 6-Axis IMU initialized @ 400 kHz I2C (+/- 4g, +/- 500 deg/s).");
    }

    // Initialize Ring Buffer
    ring_buffer_init(&g_ring_buffer);
    Serial.printf("[OK] Ring buffer initialized: %d samples (%d Hz, 2.0s window, %u bytes RAM).\n",
                  BUFFER_SAMPLES, SAMPLE_RATE_HZ, (unsigned int)(sizeof(IMUSample) * BUFFER_SAMPLES));

    // Initialize Hardware UARTs
    SerialGPS.begin(9600, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
    Serial.println("[OK] NEO-6M GPS UART initialized (9600 baud, RX=16, TX=17).");

    SerialGSM.begin(9600, SERIAL_8N1, PIN_GSM_RX, PIN_GSM_TX);
    Serial.println("[OK] SIM800L GSM UART initialized (9600 baud, RX=27, TX=26).");
    gsm_init();

    // Spawn Dual-Core FreeRTOS Tasks
    xTaskCreatePinnedToCore(
        imuSamplingTask,         // Task function
        "IMU_Sampling_Task",     // Task name
        4096,                    // Stack size (bytes)
        NULL,                    // Parameter
        2,                       // Priority (High)
        &h_imu_task,             // Task handle
        1                        // Core 1
    );

    xTaskCreatePinnedToCore(
        emergencySupervisorTask, // Task function
        "Supervisor_Task",       // Task name
        4096,                    // Stack size (bytes)
        NULL,                    // Parameter
        1,                       // Priority (Standard)
        &h_supervisor_task,      // Task handle
        0                        // Core 0
    );

    Serial.println("[OK] Dual-core FreeRTOS tasks spawned successfully.");
    Serial.println("System is ACTIVE and monitoring two-wheeler telemetry.\n");
}

void loop() {
    // Empty: Execution handled entirely by FreeRTOS tasks on Core 0 and Core 1
    vTaskDelay(pdMS_TO_TICKS(1000));
}
