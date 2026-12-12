#include <Arduino.h>

// Five-way switch module; GPIO numbers are labels, not header positions.
static const uint8_t PINS[] = {4, 5, 6, 7, 15};
static const char *NAMES[] = {"UP", "DOWN", "LEFT", "RIGHT", "CENTER"};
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
  Serial.println("D-pad test ready. Press/release each direction and center.");
  Serial.println("UP=4 DOWN=5 LEFT=6 RIGHT=7 CENTER=15; COM goes to GND.");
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
