# ESP32 4WD Bluetooth Robotic Car (`ESP32_4WD_BT`)

Firmware and hardware documentation for a 4-wheel drive (4WD) Bluetooth-controlled robotic car built around an **ESP32** microcontroller and a single **L298N** dual H-bridge motor driver.

## Overview
- **Microcontroller:** ESP32 (`ESP32 Dev Module`) with Classic Bluetooth (SPP)
- **Bluetooth Device Name:** `ESP32_4WD_BT`
- **Motor Driver:** Single L298N module (left motors paired in parallel on `OUT1/OUT2`, right motors paired in parallel on `OUT3/OUT4`)
- **Power Supply:** 12V Li-ion battery pack for motors + independent 5V supply for ESP32, sharing a **Common GND**
- **Features:**
  - Smooth PWM speed regulation (`1000 Hz`, 8-bit resolution)
  - Differential drive steering (forward, backward, pivot turns, and diagonal turns)
  - Front and rear LED control
  - Software direction/command calibration flags (no rewiring needed)
  - Automatic fail-safe stop when Bluetooth disconnects

---

## Pinout Wiring

| Component | Pin / Channel | ESP32 GPIO |
| :--- | :--- | :--- |
| **L298N Driver** | `ENA` (Left PWM) | `GPIO 14` |
| **L298N Driver** | `IN1` (Left Dir A) | `GPIO 27` |
| **L298N Driver** | `IN2` (Left Dir B) | `GPIO 26` |
| **L298N Driver** | `IN3` (Right Dir A) | `GPIO 25` |
| **L298N Driver** | `IN4` (Right Dir B) | `GPIO 33` |
| **L298N Driver** | `ENB` (Right PWM) | `GPIO 32` |
| **Front LEDs** | Anode (+ resistor) | `GPIO 18` |
| **Rear LEDs** | Anode (+ resistor) | `GPIO 21` |

> **Note:** Remove the `ENA` and `ENB` jumpers on the L298N to enable PWM speed control, and ensure **Common GND** is connected across the battery, L298N, and ESP32.

---

## Bluetooth Control Protocol

Compatible with standard Bluetooth RC car protocols (and custom Android control apps):

| Command | Action |
| :--- | :--- |
| `F` / `B` | Move Forward / Backward |
| `L` / `R` | Turn Left / Right (Pivot) |
| `G` / `I` | Forward-Left / Forward-Right |
| `H` / `J` | Backward-Left / Backward-Right |
| `S` / `D` | Stop Motors |
| `0` – `9`, `q` | Speed Levels (`0` = minimum, `q` = maximum) |
| `W` / `w` | Front LEDs ON / OFF |
| `U` / `u` | Rear LEDs ON / OFF |

---

## Direction Calibration (USB Serial)

With the wheels lifted off the ground, open the **Arduino Serial Monitor** at `115200 baud` (`No line ending`) and send:
- `l` — Spins left wheels forward for 1 second
- `r` — Spins right wheels forward for 1 second
- `f` — Spins both sides forward for 1 second

If any side spins in reverse or controls are mirrored, adjust the boolean flags at the top of `ESP32_4WD_BT.ino` (`INVERT_LEFT`, `INVERT_RIGHT`, `SWAP_SIDES`, `SWAP_FORWARD_BACK`, `SWAP_STEERING`).

---

## How to Upload
1. Open `ESP32_4WD_BT.ino` in the **Arduino IDE**.
2. Select **Board:** `ESP32 Dev Module`.
3. Disconnect the 5V wire between the L298N and ESP32 while uploading via USB.
4. Upload the sketch, reconnect power, pair your Android phone with **`ESP32_4WD_BT`**, and connect from the control app.
## Circuit Diagram

![ESP32 4WD L298N Wiring Diagram](2228de3b-fd34-42d7-b0b7-2c5d8086d47e.jfif
)
[Watch Demo Video](https://github.com/mkrd2k/esp32-4wd-bluetooth-car/blob/main/video_2026-12-10_08-59-23.mp4)
