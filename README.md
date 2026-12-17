# ESP32 Car Voltmeter (round display, LVGL)

A small voltmeter for a 12 V car battery, built on an ESP32 and a 240×240 round GC9A01 display. It reads the voltage with a cheap 0–25 V sensor module, shows it as a big number, keeps track of min and max, and draws the last 60 seconds as a scrolling graph.

<p align="center"><img src="images/screen_normal.png" alt="Voltmeter showing 14.7 V while charging" width="360"></p>

| Welcome | Normal | Warning | Sensor error |
|:---:|:---:|:---:|:---:|
| <img src="images/screen_welcome.png" width="180"> | <img src="images/screen_normal.png" width="180"> | <img src="images/screen_warning.png" width="180"> | <img src="images/screen_error.png" width="180"> |
| Startup animation | Engine started, charging at 14.7 V | Overvoltage above 15.2 V, ring blinks red | No voltage on the sensor pin |

*These pictures are rendered by running the sketch's own display code on a computer, so they show exactly what the round screen draws.*

> **About the code:** All the code in this project was written by AI. It has been tested and works on real hardware.

This guide takes you from a pile of parts to a working voltmeter on your desk: what to buy, how to wire it, how to set up the Arduino IDE, how to upload and how to calibrate it. No soldering or coding experience needed, just follow the steps in order.

---

## Contents

1. [Features](#features)
2. [What you need](#what-you-need)
3. [Wiring](#wiring)
4. [Set up the Arduino IDE](#set-up-the-arduino-ide)
5. [Upload the sketch](#upload-the-sketch)
6. [Test it on the bench](#test-it-on-the-bench)
7. [Calibration](#calibration)
8. [Troubleshooting](#troubleshooting)
9. [How the measurement works](#how-the-measurement-works)

---

## Features

- **Big center reading** in volts. It is green in the normal range and turns **red below 11.8 V or above 15.2 V**. A running car charges at about 14.8 V, which counts as normal.
- **MIN / MAX** at the top, red if they ever went outside the normal range.
- **Scrolling 60 second graph** (11–16 V) with dotted reference lines at 12.6 V and 14.8 V (normal) and 11.8 V and 15.2 V (warning).
- **Status ring** around the screen edge that blinks red on a warning.
- **SENSOR ERROR** message if no voltage reaches the sensor (loose wire or no power).
- **Welcome animation** at startup (about 3.5 s).
- Averaged readings (32 samples each) for a steady number.

---

## What you need

### Parts

| Part | Notes |
|---|---|
| **ESP32 Dev Module** (ESP32-WROOM DevKit) | Any common 30 or 38 pin DevKit board works |
| **1.28" round display, 240×240, GC9A01** (SPI) | The common cheap round module with 7 pins |
| **0–25 V voltage sensor module** | The small blue board with `S`, `+`, `−` pins and a 2-pin screw terminal. It divides the voltage by 5 |
| **DC-DC converter, 12 V → 5 V** | A small buck converter module or a USB car charger. Powers the ESP32 from 12 V so it doesn't need a PC |
| **Relay** (12 V coil, or a 5 V relay module) | Switches the voltmeter on and off, for example so it only runs when the car's ignition is on and doesn't drain the battery when parked |
| **Inline fuse holder + 1 A fuse** | Goes on the 12 V wire, as close to the 12 V source as possible |
| Jumper wires (female-female and male-female) | For connecting everything |
| Breadboard (optional) | Makes testing easier |
| USB cable for the ESP32 | Must be a **data** cable, not a charge-only one |

### Tools

| Tool | Why |
|---|---|
| **Multimeter** | For checking wiring and for calibration |
| **12 V power source** for testing | A bench power supply is best. A 12 V adapter or a car battery also works. A 9 V battery is fine to see that it reads something |
| Small screwdriver | For the sensor's screw terminal and the DC-DC converter's adjust screw |
| A computer with **Arduino IDE 2.x** | Free from [arduino.cc](https://www.arduino.cc/en/software) |

---

## Wiring

> **Tip:** Wire one thing at a time and test it. First the display (see [Upload the sketch](#upload-the-sketch)), then the sensor, then the 12 V power.

### Overview

```
 12 V source ──[ 1 A fuse ]──┬──────────────► Sensor module screw terminal VCC (+)
                             │
                             └──[ relay ]───► DC-DC converter IN+  ──► OUT+ 5 V ──► ESP32 5V / VIN
 12 V ground ────────────────┬──────────────► Sensor module screw terminal GND (−)
                             └──────────────► DC-DC converter IN−  ──► OUT− ─────► ESP32 GND

 Sensor module  S ──► ESP32 GPIO 34
 Sensor module  − ──► ESP32 GND
 Display ─────────► ESP32 (see table below)
```

Everything shares **one common ground**: the 12 V ground, the converter, the sensor and the ESP32.

### 1. Display → ESP32

| Display pin | ESP32 pin | Notes |
|---|---|---|
| VCC | 3V3 | Most GC9A01 modules run on 3.3 V. Check the label on yours |
| GND | GND | Any GND pin |
| SCL / SCK | GPIO 18 | Hardware SPI clock |
| SDA / MOSI | GPIO 23 | Hardware SPI data |
| CS | GPIO 5 | Set in the sketch (`TFT_CS`) |
| DC | GPIO 2 | Set in the sketch (`TFT_DC`) |
| RST / RES | GPIO 4 | Set in the sketch (`TFT_RST`) |
| BL / BLK (if your module has it) | 3V3 | Keeps the backlight on. Can also be left unconnected on most modules |

If you want to use other pins for CS, DC or RST, change these lines at the top of `car_voltmeter_lvgl/car_voltmeter_lvgl.ino`:

```cpp
#define TFT_CS   5
#define TFT_DC   2
#define TFT_RST  4
```

### 2. Voltage sensor → ESP32

The sensor module divides the voltage by 5, so 15 V at its input becomes 3.0 V at the `S` pin, which the ESP32 can read.

| Sensor module pin | Connect to |
|---|---|
| `S` (signal) | ESP32 **GPIO 34** |
| `−` | ESP32 **GND** |
| `+` | Leave empty (not used on these modules) |
| Screw terminal **VCC** (input) | **12 V**, after the fuse |
| Screw terminal **GND** (input) | **12 V ground** |

If you want a different pin than GPIO 34, use one of **32, 33, 35, 36 or 39** and change `SENSOR_PIN` in the sketch. Don't use other pins: the ADC2 pins don't work properly together with the ESP32's Wi-Fi hardware, and GPIO 5, 2, 4, 18 and 23 are taken by the display.

### 3. Power: DC-DC converter

The ESP32 must **never** get 12 V directly. The DC-DC converter steps 12 V down to 5 V.

1. **Before connecting the ESP32**, connect the converter's input to 12 V and measure its output with the multimeter.
2. If it's an adjustable module, turn the small screw until the output reads **5.0 V**.
3. Connect converter **OUT+** to the ESP32 **5V** (sometimes labelled **VIN**) pin and **OUT−** to **GND**.

If you use a USB car charger instead, just plug the ESP32's USB cable into it.

> While the ESP32 is plugged into your computer over USB, you don't need the converter. Don't power it from the converter and USB at the same time.

### 4. Relay

The relay switches the 12 V going to the DC-DC converter, so the voltmeter can be turned on and off by a separate signal (in a car this is usually a wire that only has 12 V when the ignition is on).

| Relay terminal | Connect to |
|---|---|
| COM | 12 V after the fuse |
| NO (normally open) | DC-DC converter IN+ |
| Coil + (or module IN / VCC) | The switch signal (for example a 12 V ignition-switched wire) |
| Coil − (or module GND) | Ground |

For testing on the desk you can skip the relay and connect the converter straight to the fused 12 V, or just tie the coil to 12 V so it's always on.

### 5. Fuse

Put the **1 A inline fuse** on the 12 V wire, right at the 12 V source, before it splits to the sensor and the relay. Then a short circuit anywhere in your wiring just blows the fuse.

---

## Set up the Arduino IDE

You only do this once.

### 1. Install the ESP32 board package

1. Open Arduino IDE.
2. Go to **Tools → Board → Boards Manager**.
3. Search for **esp32** and install **esp32 by Espressif Systems**.
4. Go to **Tools → Board → esp32** and select **ESP32 Dev Module**.

### 2. Install the libraries

Go to **Tools → Manage Libraries** (Library Manager), search for each one and click **Install**:

| Library | Version |
|---|---|
| **lvgl** | 9.x (built with 9.6) |
| **Adafruit GFX Library** | latest |
| **Adafruit GC9A01A** | latest |

If the IDE asks to install dependencies (like Adafruit BusIO), click **Install all**.

> **LVGL 8 will not work.** Make sure the version you install starts with 9.

### 3. Copy `lv_conf.h` into your libraries folder

LVGL needs a settings file called `lv_conf.h`. This repository already has one that is set up for this project (40 KB memory pool and the three fonts the display uses), so you just need to put it in the right place. This is the step most people get stuck on, so take it slowly.

1. Find your Arduino `libraries` folder. On Windows it's usually `Documents\Arduino\libraries`. (You can check under **File → Preferences → Sketchbook location**, the `libraries` folder is inside it.)
2. Copy **`lv_conf.h`** from this repository into that `libraries` folder, so it sits **next to** the `lvgl` folder:

   ```
   Arduino/
   └── libraries/
       ├── lvgl/
       └── lv_conf.h   ← here, next to the lvgl folder, NOT inside it
   ```

That's it, you don't need to edit anything in it.

---

## Upload the sketch

1. Download this repository (green **Code** button → **Download ZIP**) and unzip it.
2. Copy `lv_conf.h` into your `libraries` folder if you haven't yet (see the step above).
3. Open `car_voltmeter_lvgl/car_voltmeter_lvgl.ino` in Arduino IDE.
4. Connect the ESP32 to your computer with the USB cable.
5. Under **Tools → Port**, pick the port that appeared (on Windows something like `COM3`). If nothing shows up, try another cable or install the USB driver for your board (usually **CP210x** or **CH340**).
6. Click **Upload** (the → arrow).

> **The first compile is slow.** LVGL is a big library, so the first upload can take several minutes. Later uploads are much faster.

If the upload hangs on `Connecting...`, hold the **BOOT** button on the ESP32 until the upload starts.

Prefer the command line? With `arduino-cli` it's:

```
arduino-cli compile --fqbn esp32:esp32:esp32 car_voltmeter_lvgl
arduino-cli upload  --fqbn esp32:esp32:esp32 -p COM3 car_voltmeter_lvgl
```

When it's done, open **Tools → Serial Monitor** and set it to **115200 baud**. You should see something like:

```
LVGL draw buffer OK
Free heap: ... bytes, largest block: ... bytes
12.61 V  heap ...  flushes ...
```

---

## Test it on the bench

1. **Display only** (sensor not connected): after upload you should see the welcome animation, then `SENSOR ERROR`. That's correct: there's no voltage on the sensor yet. Your display wiring works.
2. **Add the sensor:** wire the sensor to the ESP32 and connect its screw terminal to your 12 V source (through the fuse). The screen should now show the voltage in green.
3. **Compare with the multimeter:** measure the 12 V source with the multimeter. If the display is off by more than about 0.1 V, do the [calibration](#calibration).
4. **Run on its own power:** unplug the USB cable and power the ESP32 from the DC-DC converter (and relay, if you use one). It should start up and show the voltage without the computer.
5. **Try the warnings** (bench supply only): turn the voltage down below 11.8 V or up above 15.2 V. The number turns red and the ring blinks.

---

## Calibration

The ESP32's ADC and the resistors on the sensor module are never perfectly accurate, so the reading can be off by a few tenths of a volt. You fix this with one number in the sketch:

```cpp
const float CAL_FACTOR   = 1.021f;
```

The value `1.021` is what worked for the original build. Yours may be a bit different.

**Calibrate with the ESP32 powered the way you'll actually use it** (from the DC-DC converter, not USB from your PC). The reading changes slightly depending on how it's powered.

1. Measure the 12 V source at the sensor's screw terminal with your **multimeter**. Say it reads **12.62 V**.
2. Look at what the voltmeter shows. Say it shows **12.40 V**.
3. Calculate the new value:

   ```
   new CAL_FACTOR = old CAL_FACTOR × multimeter ÷ display
                  = 1.021 × 12.62 ÷ 12.40
                  = 1.039
   ```

4. Change the line in the sketch to `const float CAL_FACTOR = 1.039f;` and upload again.
5. Check again. If you have a bench supply, also check at around 14 V to make sure it's right across the range.

---

## Troubleshooting

| Problem | What to try |
|---|---|
| No port shows up in **Tools → Port** | Try another USB cable (many are charge-only). Install the **CP210x** or **CH340** driver for your board. |
| Upload stuck on `Connecting...` | Hold the **BOOT** button on the ESP32 while uploading. |
| `lv_conf.h: No such file` | `lv_conf.h` must be in the `libraries` folder **next to** the `lvgl` folder, not inside it. |
| LVGL settings seem ignored | Use the `lv_conf.h` from this repository. If you made your own from LVGL's template, change `#if 0` to `#if 1` at the top. |
| `lv_font_montserrat_XX was not declared` | You're using a different `lv_conf.h`. Use the one from this repository, or set `LV_FONT_MONTSERRAT_12`, `_20` and `_48` to `1` in yours. |
| Lots of compile errors in LVGL functions | You have LVGL 8. Install **LVGL 9.x** in Library Manager. |
| Compile takes forever | Normal the first time, LVGL is big. Wait it out. |
| Screen stays black | Check VCC, GND and backlight (BL) wiring. Check CS/DC/RST go to GPIO 5/2/4. Check the serial monitor for messages. |
| Garbled or noisy image | Use shorter wires. Or lower the SPI speed in the sketch: change `#define SPI_HZ 20000000` to `10000000`. |
| Serial says `LVGL draw buffer REJECTED` | Don't remove `__attribute__((aligned(16)))` from `drawBuf` in the sketch. |
| ESP32 keeps restarting | Make sure you use the `lv_conf.h` from this repository (`LV_MEM_SIZE` 40 KB). Check the 5 V supply is steady. |
| Shows `SENSOR ERROR` with 12 V connected | Check the `S` wire goes to GPIO 34, the sensor `−` goes to ESP32 GND, the screw terminal has 12 V (measure it), and the fuse isn't blown. |
| Reading is 0 or stuck | Make sure the signal wire is on GPIO 34 (or 32, 33, 35, 36, 39). Check the common ground. |
| Reading jumps around | Add a small capacitor (100 nF) between `S` and GND. Keep the signal wire short. |
| Reading is a bit off | Do the [calibration](#calibration). |
| ESP32 doesn't start on the DC-DC converter | Measure the converter output, it should be 5 V. Check it goes to the **5V/VIN** pin, not 3V3. Check the relay actually switches (you should hear a click). |

---

## How the measurement works

Every 375 ms (so the 160-point graph covers 60 seconds) the sketch:

1. Takes 32 readings from the sensor pin with `analogReadMilliVolts()`, which uses the ESP32's built-in ADC calibration, and averages them.
2. Multiplies by 5 (the sensor's divider) and by `CAL_FACTOR`.
3. If the result is below 3 V, it shows `SENSOR ERROR`, because a real 12 V battery never reads that low but a disconnected sensor does.

Settings at the top of `car_voltmeter_lvgl/car_voltmeter_lvgl.ino`:

```cpp
const int   SENSOR_PIN   = 34;     // ADC1 pin
const float DIVIDER      = 5.0f;   // 0-25 V module is 5:1
const float CAL_FACTOR   = 1.021f; // see Calibration
const int   ADC_SAMPLES  = 32;     // readings averaged per sample
const float SENSOR_MIN_V = 3.0f;   // below this = SENSOR ERROR
```

The warning limits are 11.8 V and 15.2 V (`WARN_LOW_CV = 1180` and `WARN_HIGH_CV = 1520`, in hundredths of a volt).

The ESP32 can only read a little over 3 V on the pin, so readings above about 15.5 V aren't accurate. They still show red.

---

## Project files

| File | What it is |
|---|---|
| `car_voltmeter_lvgl/car_voltmeter_lvgl.ino` | The sketch (display UI and voltage measurement) |
| `lv_conf.h` | LVGL settings, copy it into your Arduino `libraries` folder |
| `images/` | Pictures of the display screens |
| `README.md` | This guide |
