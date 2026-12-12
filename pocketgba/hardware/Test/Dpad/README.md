# D-pad test

Standalone ESP32-S3 Arduino sketch for the five-way switch module: Up GPIO4,
Down GPIO5, Left GPIO6, Right GPIO7, and Center GPIO15.

Connect the module COM to GND. The sketch enables internal pull-ups and expects
each active-low switch to connect its GPIO to COM when pressed. Leave SET and
RST unconnected; RST here is a module switch label, not the ESP32 reset pin.
Do not connect controls to 5 V. Upload `Dpad.ino` and open Serial Monitor at
115200 baud to see each press and release.
