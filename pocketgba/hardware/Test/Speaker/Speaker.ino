#include <Arduino.h>
#include <math.h>
#include <driver/i2s.h>

// MAX98357A on PocketGBA ESP32-S3. Pin numbers are GPIO labels.
static const i2s_port_t AUDIO_PORT = I2S_NUM_0;
static const int SAMPLE_RATE = 22050;
static bool audioReady = false;

static bool setupAudio() {
  i2s_config_t config = {};
  config.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX);
  config.sample_rate = SAMPLE_RATE;
  config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  config.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
  config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  config.dma_buf_count = 4;
  config.dma_buf_len = 256;
  config.use_apll = false;
  config.tx_desc_auto_clear = true;
  config.fixed_mclk = 0;

  i2s_pin_config_t pins = {};
  pins.bck_io_num = 41;
  pins.ws_io_num = 42;
  pins.data_out_num = 47;
  pins.data_in_num = I2S_PIN_NO_CHANGE;

  if (i2s_driver_install(AUDIO_PORT, &config, 0, nullptr) != ESP_OK) return false;
  if (i2s_set_pin(AUDIO_PORT, &pins) != ESP_OK) {
    i2s_driver_uninstall(AUDIO_PORT);
    return false;
  }
  i2s_zero_dma_buffer(AUDIO_PORT);
  return true;
}

static void playTone(uint16_t frequency, uint16_t durationMs) {
  if (!audioReady) {
    Serial.println("I2S setup failed; check the ESP32 core and wiring.");
    return;
  }

  const size_t totalSamples = (size_t)SAMPLE_RATE * durationMs / 1000;
  const int16_t amplitude = (int32_t)INT16_MAX * 12 / 100;
  int16_t samples[256];
  for (size_t base = 0; base < totalSamples; base += 256) {
    const size_t count = min((size_t)256, totalSamples - base);
    for (size_t i = 0; i < count; ++i) {
      const float phase = 2.0f * PI * frequency * (base + i) / SAMPLE_RATE;
      samples[i] = (int16_t)(sinf(phase) * amplitude);
    }
    size_t bytesWritten = 0;
    if (i2s_write(AUDIO_PORT, samples, count * sizeof(int16_t), &bytesWritten, portMAX_DELAY) != ESP_OK ||
        bytesWritten != count * sizeof(int16_t)) {
      Serial.println("I2S write failed.");
      return;
    }
  }
  i2s_zero_dma_buffer(AUDIO_PORT);
  Serial.printf("Played %u Hz at 12%% level.\n", frequency);
}

void setup() {
  Serial.begin(115200);
  const unsigned long started = millis();
  while (!Serial && millis() - started < 2500) delay(10);
  audioReady = setupAudio();
  Serial.printf("Speaker test; I2S %s (BCLK 41, LRCLK 42, DIN 47).\n",
                audioReady ? "ready" : "FAILED");
  Serial.println("Send 't' for a 440 Hz tone, 's' for a short three-tone sweep.");
  Serial.println("MAX98357A SD/SD_MODE must be HIGH to enable the amplifier.");
}

void loop() {
  while (Serial.available()) {
    const char command = (char)Serial.read();
    if (command == 't' || command == 'T') playTone(440, 650);
    if (command == 's' || command == 'S') {
      playTone(440, 250); delay(120);
      playTone(660, 250); delay(120);
      playTone(880, 250);
    }
  }
}
