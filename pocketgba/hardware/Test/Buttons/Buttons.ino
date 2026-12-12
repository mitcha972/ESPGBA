#include <Arduino.h>

// Active-low independent game buttons; GPIO numbers are labels, not header positions.
static const uint8_t PINS[] = {16, 17, 18, 15, 1, 2};
static const char *NAMES[] = {"A", "B", "C / GBA L", "D / GBA R", "START", "SELECT"};
static const size_t COUNT = sizeof(PINS) / sizeof(PINS[0]);
static bool previous[COUNT] = {};

void setup() {
  Serial.begin(115200);
  const unsigned long started = millis();
  while (!Serial && millis() - started < 2500) delay(10);
  for (size_t i = 0; i < COUNT; ++i) {
    pinMode(PINS[i], INPUT_PULLUP);
    previous[i] = digitalRead(PINS[i]) == LOW;
  }
  Serial.println("Button test ready. Press/release each button; changes print below.");
  Serial.println("A=16 B=17 C/L=18 D/R=21 START=1 SELECT=2");
}

void loop() {
  for (size_t i = 0; i < COUNT; ++i) {
    const bool pressed = digitalRead(PINS[i]) == LOW;
    if (pressed != previous[i]) {
      delay(8);
      const bool settled = digitalRead(PINS[i]) == LOW;
      if (settled != previous[i]) {
        previous[i] = settled;
        Serial.printf("%s %s (GPIO %u)\n", NAMES[i], settled ? "PRESSED" : "released", PINS[i]);
      }
    }
  }
  delay(1);
}
