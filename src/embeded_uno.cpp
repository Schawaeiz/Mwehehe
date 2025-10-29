#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

const int PIN_LDR = A0;
const int PIN_PIR = 7;
const int PIN_LED = LED_BUILTIN; // D13
#define LCD_ADDR 0x27
LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);

const unsigned long CALIBRATION_MS = 3000;
const float LOW_LIGHT_FACTOR = 0.60;
const int SMOOTH_N = 8;
const unsigned long HOLD_ON_MS = 10000;
const unsigned long PIR_RETRIGGER_GAP = 200;
const int ADC_MAX = 1023;

int ldrBuf[SMOOTH_N] = {0};
int ldrIdx = 0;
long ldrSum = 0;
int ldrBaseline = -1;
bool ledIsOn = false;
unsigned long lastMotionMs = 0;
unsigned long lastPirEdgeMs = 0;
int lastPirState = LOW;

int readLDRRaw() { return analogRead(PIN_LDR); }

int readLDRSmooth() {
  int raw = readLDRRaw();
  ldrSum -= ldrBuf[ldrIdx];
  ldrBuf[ldrIdx] = raw;
  ldrSum += raw;
  ldrIdx = (ldrIdx + 1) % SMOOTH_N;
  return (int)(ldrSum / SMOOTH_N);
}

void setLED(bool on) {
  digitalWrite(PIN_LED, on ? HIGH : LOW);
  ledIsOn = on;
}

void setup() {
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_LED, OUTPUT);
  analogReference(DEFAULT);

  Serial.begin(115200);
  Wire.begin();

  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcd.print("LDR+PIR System");

  delay(500);
  lcd.clear();
  lcd.print("Kalibrasi...");

  for (int i = 0; i < SMOOTH_N; i++) {
    int r = readLDRRaw();
    ldrBuf[i] = r;
    ldrSum += r;
    delay(10);
  }

  unsigned long t0 = millis();
  long accum = 0; int count = 0;
  while (millis() - t0 < CALIBRATION_MS) {
    accum += readLDRSmooth(); count++;
    delay(10);
  }
  ldrBaseline = accum / max(1, count);

  lcd.clear();
  lcd.print("Ready!");
}

void loop() {
  int ldr = readLDRSmooth();
  int threshold = (int)(ldrBaseline * LOW_LIGHT_FACTOR);
  bool isDark = ldr < threshold;
  int pirNow = digitalRead(PIN_PIR);
  unsigned long now = millis();

  if (pirNow == HIGH && lastPirState == LOW && (now - lastPirEdgeMs) > PIR_RETRIGGER_GAP) {
    lastPirEdgeMs = now;
    if (isDark) { setLED(true); lastMotionMs = now; }
  }
  lastPirState = pirNow;

  if (ledIsOn && (now - lastMotionMs) > HOLD_ON_MS) setLED(false);

  lcd.setCursor(0,0);
  lcd.print("LDR:"); lcd.print(ldr); lcd.print(" ");
  lcd.setCursor(0,1);
  lcd.print("PIR:"); lcd.print(pirNow ? "Gerak" : "Diam ");
  lcd.setCursor(10,1);
  lcd.print("LED:"); lcd.print(ledIsOn ? "ON " : "OFF");

  delay(100);
}
