# Wearable Fall Detector (Arduino, MPU6050, State Machine)

A wearable fall-detection prototype built in C++ on an Arduino Uno and simulated in Wokwi.
It reads an MPU6050 accelerometer at register level over I2C, detects the pattern of a fall
(free fall → impact → lying still), and raises an alarm that the wearer can cancel before a
carer is "notified".

**Live simulation:** https://wokwi.com/projects/482938254551038977

![Demo](demo.gif)

## How it works

The device samples acceleration at **50 Hz** and calculates the total magnitude
|a| = √(ax² + ay² + az²). At rest this is about 1 g. A fall shows a recognisable signature:

| Phase | What the sensor sees | Threshold |
|---|---|---|
| Free fall | \|a\| drops well below 1 g | < 0.5 g |
| Impact | a sharp spike | > 1.5 g, within 5 s of free fall |
| Lying still | \|a\| settles back near 1 g and stays there | 1 g ± 0.3 g for 2 s |

## State machine

```
MONITORING ──(|a| < 0.5 g)──► FREEFALL ──(|a| > 1.5 g)──► CHECK_STILL ──(still 2 s)──► ALARM ──(10 s, no cancel)──► ALERT_SENT
     ▲                            │                           │                          │                              │
     └──────── no impact in 5 s ──┘        moving for 30 s ───┘          button pressed ─┘               button pressed ┘
```

- **ALARM:** LED flashes and buzzer sounds, with a 10-second countdown to cancel.
- **ALERT_SENT:** solid LED and "Carer notified" on screen (simulated; no network link yet).
- Every state change is printed over serial (`STATE,<name>`) so it can be logged and tested.

## Hardware (Wokwi)

| Part | Connection |
|---|---|
| Arduino Uno | — |
| MPU6050 accelerometer | I2C (SDA A4, SCL A5), address 0x68 |
| SSD1306 128×64 OLED | I2C, address 0x3C |
| Push button (cancel) | Pin 2 (interrupt, internal pull-up) |
| LED | Pin 7 |
| Buzzer | Pin 8 |

## Technical details

- **Register-level I2C:** wakes the MPU6050 (`PWR_MGMT_1` 0x6B = 0x00), sets ±8 g range
  (`ACCEL_CONFIG` 0x1C = 0x10, 4096 LSB/g) and burst-reads 6 bytes from `ACCEL_XOUT_H` (0x3B),
  without using a sensor library.
- **Non-blocking timing:** `millis()` throughout, no `delay()`, so the loop never stalls.
- **Cancel button:** an interrupt flag *and* a direct pin read, so a press is never missed.
- **Memory:** all fixed strings use the `F()` macro to stay in flash, because the Uno has only
  2 KB of RAM and the OLED buffer alone takes 1 KB.
- **Test mode:** type `f` in the Serial Monitor to inject a simulated fall profile
  (0.2 g free fall → 3 g impact → 1 g still), so the full sequence can be tested repeatably.

## Problems I hit and how I fixed them

| Problem | Cause | Fix |
|---|---|---|
| Button always read as pressed | Wired across the internally joined pins (1.l/1.r), shorting pin 2 to GND | Rewired across the two separate sides of the button |
| Buzzer silent | Polarity reversed, and one leg shorted to pin 8 | Corrected wiring in `diagram.json` |
| Alarm triggered too early or never | Stillness was measured while the impact was still settling | Added a 1 s settle window and a `stillSince` timer that resets on movement |
| Hard to test by dragging sliders | Timing a free fall + impact by hand was unreliable | Added serial test injection (`f`) with a fixed fall profile |
| "OLED fail" on start-up | RAM exhausted: strings stored in RAM plus the 1 KB display buffer | Moved strings to flash with `F()` |
## Automated testing

`test_fall_detector.py` is a Python test harness that drives the device over serial
(Wokwi for VS Code exposes a virtual serial port via RFC2217; the same script works on a real Uno over USB).

| Test | What it checks | Result |
|---|---|---|
| No false alarm at rest | No state change in 5 s with no input | PASS |
| Full fall sequence | FREEFALL → IMPACT → ALARM → ALERT_SENT in order; alarm 2.5–5 s after fall (measured 3.65 s); 10 s cancel window (measured 10.05 s) | PASS |
| Cancel during alarm | CANCELLED within 0.5 s (measured 94 ms); alert never sent | PASS |

**12/12 checks passing.** Each run saves `test_report.txt` with results and a timestamped serial log.

Run it: compile with `arduino-cli compile --fqbn arduino:avr:uno --output-dir build .`,
start the simulator in VS Code, then `python3 test_fall_detector.py`.
## Next steps

- Port to ESP32 and send a real phone notification on ALERT_SENT
- Tune thresholds with real-world movement data

## Author

Tatenda Mkaratigwa, BEng Electronic Engineering, University of Portsmouth
[LinkedIn](https://linkedin.com/in/tatenda-mkaratigwa-bb290626a)
