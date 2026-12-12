# Speaker test

Standalone ESP32-S3 Arduino sketch for the MAX98357A I2S amplifier.

## Wiring

- BCLK: GPIO41; LRC/LRCLK: GPIO42; DIN: GPIO47; GND: common system ground.
- Connect SD/SD_MODE to 3.3 V to enable the amplifier for this test. The
  normal firmware wiring guide leaves it grounded while audio is unimplemented.
- Connect a 4 or 8 ohm speaker across SPK+ and SPK-. Neither speaker lead goes
  to GND. Verify the breakout and supply labels before powering it.

## Run

Open `Speaker.ino` in Arduino IDE, select the ESP32-S3 board, upload, and open
Serial Monitor at 115200 baud. Send `t` for a 440 Hz tone or `s` for a short
440/660/880 Hz sweep. Signal amplitude is limited to 12% of full scale.

Requires an ESP32 Arduino core that provides `driver/i2s.h`.
