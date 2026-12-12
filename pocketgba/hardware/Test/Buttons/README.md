# Button test

Standalone ESP32-S3 Arduino sketch for the six independent game buttons:
A GPIO16, B GPIO17, C/L GPIO18, D/R GPIO21, Start GPIO1, and Select GPIO2.

Wire one side of each switch to its GPIO and the other side to GND. The sketch
uses internal pull-ups and expects active-low switches. Do not connect a button
to 5 V. Upload `Buttons.ino`, then open Serial Monitor at 115200 baud; every
press and release is printed with its button name and GPIO.
