#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ===================== Wearable Fall Detector =====================
// MPU6050 (I2C, register-level) + SSD1306 OLED + button + LED + buzzer
// State machine: MONITORING -> FREEFALL -> CHECK_STILL -> ALARM -> ALERT_SENT
// Test mode: type 'f' in the Serial Monitor to inject a simulated fall.
// Strings use F() to keep them in flash: the Uno only has 2 KB RAM and the OLED buffer needs 1 KB.

// ---------- MPU6050 registers ----------
const uint8_t MPU_ADDR = 0x68;
const uint8_t REG_PWR_MGMT_1 = 0x6B;
const uint8_t REG_ACCEL_CONFIG = 0x1C;
const uint8_t REG_ACCEL_XOUT_H = 0x3B;
const float LSB_PER_G = 4096.0;          // +/-8g range

// ---------- Pins ----------
const uint8_t PIN_BUTTON = 2;
const uint8_t PIN_LED = 7;
const uint8_t PIN_BUZZER = 8;

// ---------- Detection thresholds ----------
const float FREEFALL_G = 0.5;
const float IMPACT_G = 1.5;
const float STILL_TOL_G = 0.3;
const unsigned long IMPACT_WINDOW_MS = 5000;
const unsigned long SETTLE_MS = 1000;
const unsigned long STILL_TIME_MS = 2000;
const unsigned long NO_FALL_MS = 30000;
const unsigned long CANCEL_TIME_MS = 10000;

enum State { MONITORING, FREEFALL, CHECK_STILL, ALARM, ALERT_SENT };
State state = MONITORING;
unsigned long stateStart = 0;
unsigned long stillSince = 0;

// ---------- Test injection ----------
bool simActive = false;
unsigned long simStart = 0;

volatile bool buttonPressed = false;
Adafruit_SSD1306 display(128, 64, &Wire, -1);

void onButton() { buttonPressed = true; }

bool cancelPressed() {
  return buttonPressed || digitalRead(PIN_BUTTON) == LOW;
}

void writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

float readAccelMagnitude() {
  uint8_t b[6];
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(REG_ACCEL_XOUT_H);
  Wire.endTransmission(false);
  Wire.requestFrom(MPU_ADDR, (uint8_t)6);
  for (uint8_t i = 0; i < 6 && Wire.available(); i++) b[i] = Wire.read();
  float ax = (int16_t)((b[0] << 8) | b[1]) / LSB_PER_G;
  float ay = (int16_t)((b[2] << 8) | b[3]) / LSB_PER_G;
  float az = (int16_t)((b[4] << 8) | b[5]) / LSB_PER_G;
  return sqrt(ax * ax + ay * ay + az * az);
}

// Simulated fall profile: free fall -> impact -> lying still
float simulatedG() {
  unsigned long s = millis() - simStart;
  if (s < 400)  return 0.2;   // free fall
  if (s < 600)  return 3.0;   // impact
  if (s < 8000) return 1.0;   // lying still
  simActive = false;          // end of test
  Serial.println(F("SIM,END"));
  return 1.0;
}

void changeState(State s, const __FlashStringHelper *name) {
  state = s;
  stateStart = millis();
  stillSince = 0;
  Serial.print(F("STATE,"));
  Serial.println(name);
}

void showScreen(const char *line1, const char *line2, float g) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  if (simActive) display.println(F("Fall Detector [TEST]"));
  else display.println(F("Fall Detector"));
  display.setCursor(0, 16);
  display.setTextSize(2);
  display.println(line1);
  display.setTextSize(1);
  display.setCursor(0, 40);
  display.println(line2);
  display.setCursor(0, 54);
  display.print(F("|a| = "));
  display.print(g, 2);
  display.print(F(" g"));
  display.display();
}

void setup() {
  Serial.begin(115200);
  Wire.begin();
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_BUTTON), onButton, FALLING);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println(F("OLED fail"));
    while (true);
  }

  writeReg(REG_PWR_MGMT_1, 0x00);     // wake up
  writeReg(REG_ACCEL_CONFIG, 0x10);   // +/-8g
  Serial.println(F("Type 'f' + Enter to simulate a fall"));
  changeState(MONITORING, F("MONITORING"));
}

void loop() {
  // Check for test command
  if (Serial.available()) {
    char c = Serial.read();
    if (c == 'f' || c == 'F') {
      simActive = true;
      simStart = millis();
      Serial.println(F("SIM,FALL_INJECTED"));
    }    
    if (c == 'c' || c == 'C') {
      buttonPressed = true;   // simulated button press for automated tests
      Serial.println(F("SIM,BUTTON"));
    }
  }

  static unsigned long lastSample = 0;
  if (millis() - lastSample < 20) return;   // 50 Hz
  lastSample = millis();

  float g = simActive ? simulatedG() : readAccelMagnitude();
  unsigned long t = millis() - stateStart;

  switch (state) {
    case MONITORING:
      showScreen("OK", "Monitoring...", g);
      if (g < FREEFALL_G) changeState(FREEFALL, F("FREEFALL"));
      break;

    case FREEFALL:
      showScreen("FALLING?", "Waiting for impact", g);
      if (g > IMPACT_G) {
        changeState(CHECK_STILL, F("IMPACT"));
      } else if (t > IMPACT_WINDOW_MS) {
        changeState(MONITORING, F("MONITORING"));
      }
      break;

    case CHECK_STILL: {
      char buf[24];
      if (stillSince > 0) {
        snprintf(buf, sizeof(buf), "Still... %lus", (millis() - stillSince) / 1000);
      } else {
        snprintf(buf, sizeof(buf), "Checking stillness");
      }
      showScreen("IMPACT", buf, g);

      if (t < SETTLE_MS) {
        stillSince = 0;
        break;
      }
      if (fabs(g - 1.0) <= STILL_TOL_G) {
        if (stillSince == 0) stillSince = millis();
        if (millis() - stillSince > STILL_TIME_MS) {
          buttonPressed = false;
          changeState(ALARM, F("ALARM"));
          break;
        }
      } else {
        stillSince = 0;
      }
      if (t > NO_FALL_MS) changeState(MONITORING, F("NO_FALL"));
      break;
    }

    case ALARM: {
      digitalWrite(PIN_LED, (millis() / 250) % 2);   // flash LED
      tone(PIN_BUZZER, 1000);                         // beep
      char buf[24];
      snprintf(buf, sizeof(buf), "Press to cancel %lus", (CANCEL_TIME_MS - t) / 1000);
      showScreen("FALL!", buf, g);
      if (cancelPressed()) {
        buttonPressed = false;
        noTone(PIN_BUZZER);
        digitalWrite(PIN_LED, LOW);
        changeState(MONITORING, F("CANCELLED"));
      } else if (t > CANCEL_TIME_MS) {
        noTone(PIN_BUZZER);
        changeState(ALERT_SENT, F("ALERT_SENT"));
      }
      break;
    }

    case ALERT_SENT:
      digitalWrite(PIN_LED, HIGH);                    // solid LED
      showScreen("ALERT", "Carer notified", g);
      if (cancelPressed()) {
        buttonPressed = false;
        digitalWrite(PIN_LED, LOW);
        changeState(MONITORING, F("RESET"));
      }
      break;
  }
}