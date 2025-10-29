#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

/* =========================
   Konfigurasi Pin Per Board
   ========================= */
#if defined(ARDUINO_AVR_UNO)
// Arduino UNO
  const int PIN_LDR = A0;
  const int PIN_PIR = 7;
  #ifndef LED_BUILTIN
    const int PIN_LED = 9;
  #else
    const int PIN_LED = LED_BUILTIN; // D13
  #endif
  // I2C: SDA=A4, SCL=A5 (default Wire)

#elif defined(ARDUINO_ARCH_STM32)
// STM32 Blue Pill (F103C8) - Arduino Core STM32
  const int PIN_LDR = A0;        // PA0
  const int PIN_PIR = PB1;
  #ifdef LED_BUILTIN
    const int PIN_LED = LED_BUILTIN; // PC13, aktif LOW
  #else
    const int PIN_LED = PB0;
  #endif
  // I2C: SDA=PB7, SCL=PB6 (default Wire)

#elif defined(ARDUINO_ARCH_ESP32)
// ESP32 DevKit
  const int PIN_LDR = 34;   // ADC input-only
  const int PIN_PIR = 27;
  const int PIN_LED = 2;    // on-board LED
  const int ESP32_SDA = 21; // I2C
  const int ESP32_SCL = 22;
#else
  #error "Board tidak dikenali. Gunakan UNO / STM32 (Arduino Core) / ESP32."
#endif

/* =========================
   Parameter Sistem
   ========================= */
const unsigned long CALIBRATION_MS = 3000;   // durasi kalibrasi awal (ms)
const float         LOW_LIGHT_FACTOR = 0.60; // ambang gelap = 60% baseline
const int           SMOOTH_N = 8;            // moving average window
const unsigned long HOLD_ON_MS = 10000;      // nyala minimal setelah gerak (ms)
const unsigned long PIR_RETRIGGER_GAP = 200; // anti-bounce PIR (ms)

#if defined(ARDUINO_ARCH_ESP32)
  const int ADC_MAX = 4095;
#else
  const int ADC_MAX = 1023;
#endif

/* =========================
   LCD
   ========================= */
// Ganti ke 0x3F jika LCD Anda pakai alamat itu
#define LCD_ADDR 0x27
LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);

/* =========================
   Variabel Global
   ========================= */
int ldrBuf[SMOOTH_N] = {0};
int ldrIdx = 0;
long ldrSum = 0;

int    ldrBaseline = -1;
bool   ledIsOn = false;
unsigned long lastMotionMs = 0;
unsigned long lastPirEdgeMs = 0;
int    lastPirState = LOW;

/* =========================
   Utilitas
   ========================= */
int readLDRRaw() {
  return analogRead(PIN_LDR);
}

int readLDRSmooth() {
  int raw = readLDRRaw();
  ldrSum -= ldrBuf[ldrIdx];
  ldrBuf[ldrIdx] = raw;
  ldrSum += raw;
  ldrIdx = (ldrIdx + 1) % SMOOTH_N;
  return (int)(ldrSum / SMOOTH_N);
}

void setLED(bool on) {
  #if defined(ARDUINO_ARCH_STM32)
    // PC13 aktif LOW
    if (PIN_LED == LED_BUILTIN) {
      digitalWrite(PIN_LED, on ? LOW : HIGH);
      ledIsOn = on;
      return;
    }
  #endif
  digitalWrite(PIN_LED, on ? HIGH : LOW);
  ledIsOn = on;
}

void lcdPrintCentered(uint8_t row, const String &text) {
  String t = text;
  if (t.length() > 16) t = t.substring(0,16);
  int col = (16 - t.length()) / 2;
  lcd.setCursor(col, row);
  lcd.print(t);
}

/* =========================
   Setup
   ========================= */
void setup() {
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_LED, OUTPUT);
  setLED(false);

  #if defined(ARDUINO_AVR_UNO)
    analogReference(DEFAULT);
  #endif

  Serial.begin(115200);
  delay(200);

  // I2C begin (ESP32 perlu spesifik SDA/SCL)
  #if defined(ARDUINO_ARCH_ESP32)
    Wire.begin(ESP32_SDA, ESP32_SCL);
  #else
    Wire.begin();
  #endif

  // Init LCD
  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcdPrintCentered(0, "LDR+PIR System");
  lcdPrintCentered(1, "Init...");

  Serial.println("\n=== Lampu Otomatis LDR+PIR + LCD ===");
  Serial.println("Kalibrasi terang (±3 detik), jangan tutupi LDR.");

  // Inisialisasi smoothing buffer
  for (int i = 0; i < SMOOTH_N; i++) {
    int r = readLDRRaw();
    ldrBuf[i] = r;
    ldrSum += r;
    delay(10);
  }

  // Progress kalibrasi di LCD
  unsigned long t0 = millis();
  long accum = 0;
  int count = 0;
  while (millis() - t0 < CALIBRATION_MS) {
    int val = readLDRSmooth();
    accum += val;
    count++;

    // progress bar sederhana
    float p = (millis() - t0) / (float)CALIBRATION_MS;
    int bars = (int)(p * 16);
    lcd.setCursor(0,0);
    lcd.print("Kalibrasi Terang");
    lcd.setCursor(0,1);
    for (int i=0;i<16;i++) lcd.print(i<bars ? (char)255 : ' ');
    delay(50);
  }
  ldrBaseline = (int)(accum / max(1, count));
  int threshold = (int)(ldrBaseline * LOW_LIGHT_FACTOR);

  lcd.clear();
  lcd.setCursor(0,0);
  lcd.print("Base:");
  lcd.print(ldrBaseline);
  lcd.setCursor(10,0);
  lcd.print("Thr:");
  lcd.print(threshold);
  lcd.setCursor(0,1);
  lcd.print("Ready!");

  Serial.print("Baseline terang: "); Serial.println(ldrBaseline);
  Serial.print("Threshold gelap: "); Serial.println(threshold);
}

/* =========================
   Loop
   ========================= */
void loop() {
  int ldr = readLDRSmooth();
  int threshold = (int)(ldrBaseline * LOW_LIGHT_FACTOR);
  bool isDark = ldr < threshold;

  int pirNow = digitalRead(PIN_PIR);
  unsigned long now = millis();

  // Rising edge PIR
  if (pirNow == HIGH && lastPirState == LOW && (now - lastPirEdgeMs) > PIR_RETRIGGER_GAP) {
    lastPirEdgeMs = now;
    if (isDark) {
      setLED(true);
      lastMotionMs = now;
      Serial.println("[PIR] Gerakan & gelap -> LED ON");
    } else {
      Serial.println("[PIR] Gerakan tapi terang -> LED OFF");
    }
  }
  lastPirState = pirNow;

  // Matikan setelah HOLD_ON_MS jika tidak perlu menyala
  if (ledIsOn) {
    if ((now - lastMotionMs) > HOLD_ON_MS) {
      if (!isDark || pirNow == LOW) {
        setLED(false);
        Serial.println("[LED] OFF (timeout / tidak gelap)");
      } else {
        lastMotionMs = now; // perpanjang jika masih gelap & PIR HIGH
      }
    }
  }

  // ====== Tampilkan di LCD (refresh ~10 Hz) ======
  static unsigned long lastLCD = 0;
  if (now - lastLCD > 100) {
    lastLCD = now;

    // Baris 0: LDR raw + status Terang/Gelap
    lcd.setCursor(0,0);
    lcd.print("LDR:");
    lcd.print(ldr);
    int spaces = 4 - String(ldr).length();
    for (int i=0;i<spaces;i++) lcd.print(' ');

    lcd.setCursor(8,0);
    lcd.print(isDark ? "Gelap " : "Terang");

    // Baris 1: PIR & LED
    lcd.setCursor(0,1);
    lcd.print("PIR:");
    lcd.print(pirNow ? "Gerak " : "Diam  ");
    lcd.setCursor(10,1);
    lcd.print("LED:");
    lcd.print(ledIsOn ? "ON " : "OFF");
  }

  // Debug di Serial tiap 1 s
  static unsigned long lastDbg = 0;
  if (now - lastDbg > 1000) {
    lastDbg = now;
    Serial.print("LDR="); Serial.print(ldr);
    Serial.print(" thr="); Serial.print(threshold);
    Serial.print(" dark="); Serial.print(isDark ? "Y" : "N");
    Serial.print(" PIR="); Serial.print(pirNow);
    Serial.print(" LED="); Serial.println(ledIsOn ? "ON" : "OFF");
  }

  delay(10);
}
