
#include <SPI.h>

// ESP32-S3 pin connections
#define TFT_DC    8
#define TFT_CS    10
#define TFT_SCK   12
#define TFT_MOSI  11
#define TFT_RST   9

#define TFT_WIDTH  480
#define TFT_HEIGHT 320

SPIClass *tftSPI = &SPI;

void writeCommand(uint8_t cmd) {
  digitalWrite(TFT_DC, LOW);
  digitalWrite(TFT_CS, LOW);
  tftSPI->transfer(cmd);
  digitalWrite(TFT_CS, HIGH);
}

void writeData(uint8_t data) {
  digitalWrite(TFT_DC, HIGH);
  digitalWrite(TFT_CS, LOW);
  tftSPI->transfer(data);
  digitalWrite(TFT_CS, HIGH);
}

void writeData16(uint16_t data) {
  digitalWrite(TFT_DC, HIGH);
  digitalWrite(TFT_CS, LOW);
  tftSPI->transfer(data >> 8);
  tftSPI->transfer(data & 0xFF);
  digitalWrite(TFT_CS, HIGH);
}

void setAddressWindow(uint16_t x0, uint16_t y0,
                      uint16_t x1, uint16_t y1) {
  writeCommand(0x2A);
  writeData16(x0);
  writeData16(x1);

  writeCommand(0x2B);
  writeData16(y0);
  writeData16(y1);

  writeCommand(0x2C);
}

void fillScreen(uint16_t color) {
  setAddressWindow(0, 0, TFT_WIDTH - 1, TFT_HEIGHT - 1);

  digitalWrite(TFT_DC, HIGH);
  digitalWrite(TFT_CS, LOW);

  for (int i = 0; i < TFT_WIDTH * TFT_HEIGHT; i++) {
    tftSPI->transfer(color >> 8);
    tftSPI->transfer(color & 0xFF);
  }

  digitalWrite(TFT_CS, HIGH);
}

void initDisplay() {
  digitalWrite(TFT_RST, HIGH);
  delay(10);
  digitalWrite(TFT_RST, LOW);
  delay(120);
  digitalWrite(TFT_RST, HIGH);
  delay(120);

  writeCommand(0x01); // Software reset
  delay(120);

  writeCommand(0x11); // Sleep out
  delay(120);

  writeCommand(0x3A); // Pixel format
  writeData(0x66);    // 18-bit RGB

  writeCommand(0x36); // Memory access control
  writeData(0x28);    // Landscape orientation

  writeCommand(0x13); // Normal display mode
  writeCommand(0x29); // Display ON

  delay(100);
}

void setup() {
  Serial.begin(115200);

  pinMode(TFT_DC, OUTPUT);
  pinMode(TFT_CS, OUTPUT);
  pinMode(TFT_RST, OUTPUT);

  digitalWrite(TFT_CS, HIGH);

  tftSPI->begin(TFT_SCK, -1, TFT_MOSI, TFT_CS);
  tftSPI->beginTransaction(
    SPISettings(10000000, MSBFIRST, SPI_MODE0)
  );

  Serial.println("Initializing ILI9488...");

  initDisplay();

  Serial.println("Drawing test colors...");

  fillScreen(0xF800); // RED
  delay(1000);

  fillScreen(0x07E0); // GREEN
  delay(1000);

  fillScreen(0x001F); // BLUE
  delay(1000);

  fillScreen(0xFFFF); // WHITE
  delay(1000);

  fillScreen(0x0000); // BLACK

  Serial.println("Display test complete!");
}

void loop() {
}
