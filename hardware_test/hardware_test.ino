/*
  ============================================================
  TWO-WHEELER CRASH DETECTION - COMPLETE HARDWARE TEST
  ============================================================

  Tests:
    1. MPU6050 - I2C + acceleration + INT
    2. NEO-6M GPS - Latitude + Longitude
    3. Red LED
    4. Green LED
    5. Active Buzzer
    6. Push Button

  Serial Monitor:
    115200 baud

  Required Library:
    TinyGPSPlus by Mikal Hart
*/


#include <Wire.h>
#include <TinyGPSPlus.h>


// ============================================================
// PIN DEFINITIONS
// ============================================================

// ---------- MPU6050 ----------
#define SDA_PIN     21
#define SCL_PIN     22
#define MPU_INT     27

#define MPU_ADDR    0x68


// ---------- GPS ----------
#define GPS_RX      32     // ESP32 RX <- GPS TX
#define GPS_TX      33     // ESP32 TX -> GPS RX


// ---------- Other Hardware ----------
#define BTN_PIN     14
#define LED_RED     18
#define LED_GREEN   19
#define BUZZER_PIN  17


// ============================================================
// GPS OBJECT
// ============================================================

TinyGPSPlus gps;

HardwareSerial GPS(1);


// ============================================================
// MPU VARIABLES
// ============================================================

volatile uint32_t intCount = 0;

bool mpuPresent = false;


void IRAM_ATTR onMpuInt()
{
  intCount++;
}


// ============================================================
// BUZZER
// ============================================================

/*
  Your buzzer works when connected directly to 3.3V.

  Therefore we are treating it as an ACTIVE buzzer.

  HIGH = ON
  LOW  = OFF
*/

void beep(uint16_t ms)
{
  digitalWrite(BUZZER_PIN, HIGH);

  delay(ms);

  digitalWrite(BUZZER_PIN, LOW);
}


// ============================================================
// MPU WRITE
// ============================================================

void mpuWrite(uint8_t reg, uint8_t val)
{
  Wire.beginTransmission(MPU_ADDR);

  Wire.write(reg);
  Wire.write(val);

  Wire.endTransmission();
}


// ============================================================
// MPU READ
// ============================================================

bool mpuReadBytes(
  uint8_t reg,
  uint8_t *buf,
  uint8_t n
)
{
  Wire.beginTransmission(MPU_ADDR);

  Wire.write(reg);

  if (Wire.endTransmission(false) != 0)
    return false;

  if (Wire.requestFrom(
        (uint8_t)MPU_ADDR,
        n
      ) != n)
    return false;

  for (uint8_t i = 0; i < n; i++)
  {
    buf[i] = Wire.read();
  }

  return true;
}


// ============================================================
// MPU TEST
// ============================================================

void testMPU()
{
  Serial.println("\n[MPU6050] I2C scan...");

  int found = 0;


  // Scan I2C addresses
  for (uint8_t a = 1; a < 127; a++)
  {
    Wire.beginTransmission(a);

    if (Wire.endTransmission() == 0)
    {
      Serial.printf(
        "  Device found at 0x%02X\n",
        a
      );

      found++;
    }
  }


  if (!found)
  {
    Serial.println(
      "  FAIL: No I2C devices found."
    );

    Serial.println(
      "  Check MPU VCC, GND, SDA and SCL."
    );

    return;
  }


  // Read WHO_AM_I register
  uint8_t who = 0;


  if (!mpuReadBytes(
        0x75,
        &who,
        1
      ))
  {
    Serial.println(
      "  FAIL: MPU did not respond."
    );

    return;
  }


  Serial.printf(
    "  WHO_AM_I = 0x%02X\n",
    who
  );


  // Wake MPU
  mpuWrite(
    0x6B,
    0x00
  );


  // Digital Low Pass Filter
  mpuWrite(
    0x1A,
    0x03
  );


  // Sample rate:
  // 1000 / (1 + 7) = 125 Hz
  mpuWrite(
    0x19,
    0x07
  );


  // Accelerometer ±2g
  mpuWrite(
    0x1C,
    0x00
  );


  // Data-ready interrupt
  mpuWrite(
    0x38,
    0x01
  );


  mpuPresent = true;


  Serial.println(
    "  PASS: MPU6050 responding"
  );
}


// ============================================================
// GPS INFORMATION
// ============================================================

void printGPS()
{
  Serial.printf(
    "[GPS] Characters received: %lu\n",
    (unsigned long)gps.charsProcessed()
  );


  // Satellites
  if (gps.satellites.isValid())
  {
    Serial.printf(
      "[GPS] Satellites: %u\n",
      gps.satellites.value()
    );
  }
  else
  {
    Serial.println(
      "[GPS] Satellites: searching..."
    );
  }


  // Checksum
  Serial.printf(
    "[GPS] Valid sentences: %lu | "
    "Checksum failures: %lu\n",

    (unsigned long)gps.passedChecksum(),

    (unsigned long)gps.failedChecksum()
  );


  // ==========================================================
  // LOCATION
  // ==========================================================

  if (gps.location.isValid())
  {
    double latitude =
      gps.location.lat();

    double longitude =
      gps.location.lng();


    Serial.println(
      "\n========== GPS LOCATION =========="
    );


    Serial.printf(
      "Latitude : %.6f\n",
      latitude
    );


    Serial.printf(
      "Longitude: %.6f\n",
      longitude
    );


    // Speed
    if (gps.speed.isValid())
    {
      Serial.printf(
        "Speed    : %.1f km/h\n",
        gps.speed.kmph()
      );
    }


    // HDOP
    if (gps.hdop.isValid())
    {
      Serial.printf(
        "HDOP     : %.1f\n",
        gps.hdop.hdop()
      );
    }


    // Google Maps
    Serial.printf(
      "Map      : "
      "https://maps.google.com/?q=%.6f,%.6f\n",
      latitude,
      longitude
    );


    Serial.println(
      "==================================\n"
    );
  }

  else
  {
    Serial.println(
      "[GPS] No location fix yet."
    );

    Serial.println(
      "[GPS] Move outdoors / near a window "
      "and wait for satellites."
    );
  }
}


// ============================================================
// SETUP
// ============================================================

void setup()
{
  Serial.begin(115200);

  delay(1000);


  Serial.println(
    "\n======================================"
  );

  Serial.println(
    " TWO-WHEELER CRASH DETECTION TEST"
  );

  Serial.println(
    "======================================"
  );


  // ==========================================================
  // PIN CONFIGURATION
  // ==========================================================

  pinMode(
    LED_RED,
    OUTPUT
  );

  pinMode(
    LED_GREEN,
    OUTPUT
  );


  pinMode(
    BUZZER_PIN,
    OUTPUT
  );

  digitalWrite(
    BUZZER_PIN,
    LOW
  );


  pinMode(
    BTN_PIN,
    INPUT_PULLUP
  );


  pinMode(
    MPU_INT,
    INPUT
  );


  // ==========================================================
  // LED TEST
  // ==========================================================

  Serial.println(
    "\n[LED TEST]"
  );


  Serial.println(
    "Red LED ON"
  );

  digitalWrite(
    LED_RED,
    HIGH
  );

  delay(500);

  digitalWrite(
    LED_RED,
    LOW
  );


  Serial.println(
    "Green LED ON"
  );

  digitalWrite(
    LED_GREEN,
    HIGH
  );

  delay(500);

  digitalWrite(
    LED_GREEN,
    LOW
  );


  // ==========================================================
  // BUZZER TEST
  // ==========================================================

  Serial.println(
    "\n[BUZZER TEST]"
  );


  Serial.println(
    "Buzzer ON for 1 second"
  );

  beep(1000);


  // ==========================================================
  // MPU INITIALIZATION
  // ==========================================================

  Serial.println(
    "\n[MPU TEST]"
  );


  Wire.begin(
    SDA_PIN,
    SCL_PIN
  );


  testMPU();


  // Attach interrupt only if MPU detected
  if (mpuPresent)
  {
    attachInterrupt(
      digitalPinToInterrupt(MPU_INT),
      onMpuInt,
      RISING
    );
  }


  // ==========================================================
  // GPS INITIALIZATION
  // ==========================================================

  Serial.println(
    "\n[GPS TEST]"
  );


  GPS.begin(
    9600,
    SERIAL_8N1,
    GPS_RX,
    GPS_TX
  );


  Serial.println(
    "GPS started at 9600 baud."
  );


  Serial.println(
    "Waiting for GPS data..."
  );


  // ==========================================================
  // BUTTON
  // ==========================================================

  Serial.println(
    "\n[BUTTON]"
  );

  Serial.println(
    "Press button to test red LED + buzzer."
  );


  Serial.println(
    "\n======================================"
  );

  Serial.println(
    " LIVE STATUS EVERY 2 SECONDS"
  );

  Serial.println(
    "======================================\n"
  );
}


// ============================================================
// LOOP VARIABLES
// ============================================================

uint32_t lastPrint = 0;

uint32_t lastInt = 0;

bool lastBtn = HIGH;


// ============================================================
// LOOP
// ============================================================

void loop()
{
  // ==========================================================
  // READ GPS CONTINUOUSLY
  // ==========================================================

  while (GPS.available())
  {
    gps.encode(
      GPS.read()
    );
  }


  // ==========================================================
  // BUTTON
  // ==========================================================

  bool buttonState =
    digitalRead(BTN_PIN);


  if (
    buttonState == LOW &&
    lastBtn == HIGH
  )
  {
    Serial.println(
      "\n[BUTTON] PRESSED"
    );


    // Red LED
    digitalWrite(
      LED_RED,
      HIGH
    );


    // Buzzer
    beep(200);


    // LED OFF
    digitalWrite(
      LED_RED,
      LOW
    );


    delay(30);
  }


  lastBtn =
    buttonState;


  // ==========================================================
  // PRINT STATUS EVERY 2 SECONDS
  // ==========================================================

  if (
    millis() - lastPrint >= 2000
  )
  {
    uint32_t dt =
      millis() - lastPrint;


    lastPrint =
      millis();


    // ========================================================
    // MPU
    // ========================================================

    Serial.println(
      "------------------------------"
    );


    if (mpuPresent)
    {
      uint8_t d[6];


      if (
        mpuReadBytes(
          0x3B,
          d,
          6
        )
      )
      {
        int16_t ax =
          (d[0] << 8) | d[1];

        int16_t ay =
          (d[2] << 8) | d[3];

        int16_t az =
          (d[4] << 8) | d[5];


        float accelX =
          ax / 16384.0;

        float accelY =
          ay / 16384.0;

        float accelZ =
          az / 16384.0;


        float magnitude =
          sqrt(
            accelX * accelX +
            accelY * accelY +
            accelZ * accelZ
          );


        uint32_t currentInt =
          intCount;


        float rate =
          (currentInt - lastInt) *
          1000.0 /
          dt;


        lastInt =
          currentInt;


        Serial.printf(
          "[MPU] X=%.2f g | "
          "Y=%.2f g | "
          "Z=%.2f g | "
          "|A|=%.2f g | "
          "INT=%.0f Hz %s\n",

          accelX,
          accelY,
          accelZ,
          magnitude,
          rate,

          rate > 50
            ? "OK"
            : "CHECK GPIO27"
        );
      }

      else
      {
        Serial.println(
          "[MPU] Read failed."
        );
      }
    }

    else
    {
      Serial.println(
        "[MPU] NOT DETECTED"
      );
    }


    // ========================================================
    // GPS
    // ========================================================

    printGPS();


    Serial.println();
  }
}