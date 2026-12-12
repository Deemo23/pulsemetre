# Pulse Oximeter on STM32 (MAX30102 + OLED)

A finger pulse oximeter built from scratch on an STM32L476RG. It measures heart rate (BPM) and blood oxygen saturation (SpO2) with a MAX30102 optical sensor and shows the results on a 0.96" OLED.

> **Status:** 🚧 Work in progress. Board bring-up is done (firmware upload, UART logging, SSD1306 OLED over I2C at 400 kHz, checked with a logic analyzer). The first MAX30102 module is soldered and power-tested. Next: pull-up modification and first sensor reads.

The idea comes from my **TÜBİTAK 2209-A** undergraduate research proposal *"OLED Display Pulse Oximeter Design"* (2023). That project was never built as hardware; this is an independent, personal build of the design and is not an official TÜBİTAK deliverable.

<!-- TODO: Add a photo or GIF of the working device here -->

---

## Features

- [ ] Heart rate (BPM) from the PPG signal
- [ ] SpO2 estimation from red/IR absorption ratio
- [ ] Live display on SSD1306 OLED
- [ ] Interrupt-driven sensor reading (no polling)
- [ ] Raw signal streaming over UART for plotting
- [ ] Validation against a commercial pulse oximeter

## Hardware

| Part | Role |
| --- | --- |
| NUCLEO-L476RG (Cortex-M4F, 80 MHz) | Main controller, onboard ST-Link debugger |
| MAX30102 module | Red (660 nm) + IR (880 nm) LEDs and photodetector, 18-bit ADC, I2C |
| 0.96" SSD1306 OLED (I2C) | Display |
| 4.7 kΩ resistors | I2C pull-ups |
| 3D-printed finger clip | Blocks ambient light, keeps finger pressure constant |

### Wiring

| Signal | Nucleo pin | Connected to |
| --- | --- | --- |
| I2C1 SCL | PB8 (D15) | MAX30102 SCL, OLED SCL |
| I2C1 SDA | PB9 (D14) | MAX30102 SDA, OLED SDA |
| Sensor interrupt | PA0 (A0), EXTI0 | MAX30102 INT |
| UART (ST-Link virtual COM) | PA2 / PA3 | PC, 115200 8N1 |
| 5 V | 5V | MAX30102 VIN (LEDs need ≥ 3.1 V) |
| 3.3 V | 3V3 | OLED VCC, I2C pull-ups |

<!-- TODO: Add schematic image (e.g. docs/schematic.png) -->

| Device | I2C address |
| --- | --- |
| MAX30102 | 0x57 |
| SSD1306 | 0x3C |

I2C runs in Fast Mode (400 kHz).

## How it works

```
MAX30102 ──I2C──► STM32L476 ──► filter ──► peak detection ──► BPM ─┐
   │ INT                                 └──► AC/DC ratio ──► SpO2 ─┼──► OLED
   └──► EXTI0 (flag only, FIFO read in main loop)                   └──► UART
```

1. **Sampling:** The sensor runs in SpO2 mode at 100 Hz. When its FIFO has data, it pulls INT low. The interrupt only sets a flag; the main loop reads the FIFO.
2. **Filtering:** A 0.5–5 Hz band-pass filter (30–300 BPM) removes baseline drift and high-frequency noise. The filter was first designed and tested in MATLAB on the BIDMC PPG dataset (resampled from 125 Hz to 100 Hz).
3. **Heart rate:** Peaks are detected in the filtered IR signal. BPM = 60 / (time between peaks).
4. **SpO2:** For each channel, AC (pulse amplitude) and DC (baseline) are measured:

   R = (AC/DC)<sub>red</sub> / (AC/DC)<sub>IR</sub>

   R is converted to SpO2 with an empirical curve.
5. **Output:** Values are shown on the OLED a few times per second and streamed over UART.

## Build log

### 2026-12-12 — First bring-up and first soldering

<table>
<tr>
<td align="center"><img src="docs/images/max30102-before.jpg" width="230"><br><sub>MAX30102 module before soldering</sub></td>
<td align="center"><img src="docs/images/max30102-first-solder.jpg" width="230"><br><sub>My first solder joints, all tests passed</sub></td>
<td align="center"><img src="docs/images/bench-setup.jpg" width="230"><br><sub>Bench: Nucleo, OLED, MAX30102, logic analyzer</sub></td>
</tr>
</table>

- Flashed the board, got UART output, and brought up the SSD1306 OLED at `0x3C` (I2C scanner, then text and a live counter).
- Checked the I2C bus with a logic analyzer: decoded `Start → AW 0x3C → ACK`, measured SCL at **~390 kHz**, one full screen update takes **~23 ms**.
- Soldered the header onto the MAX30102 module (first time soldering). Found two cold joints by measurement and fixed them.
- Measured **1.8 V** on SDA/SCL with the module powered: confirms the on-board pull-ups go to the sensor's 1.8 V rail.
- Found a regulated **5.0 V** LED supply on the module: it stays at 5.0 V whether the input is 4.7 V or 3.3 V, so the board has its own step-up converter.

## Results

<!-- TODO: Fill in after validation -->

Compared side by side with a commercial pulse oximeter:

| # | Reference BPM | My BPM | Reference SpO2 | My SpO2 |
| --- | --- | --- | --- | --- |
| 1 | | | | |

Mean BPM error: _TBD_ · Mean SpO2 error: _TBD_

> This is an educational project, **not a medical device**. SpO2 conversion is uncalibrated, so readings may differ from clinical devices by a few percentage points.

## Problems I ran into

<!-- Keep adding entries: symptom → cause → fix -->

**MAX30102 module I2C pull-ups tied to 1.8 V**
- *Symptom:* Measured 1.8 V on SDA and SCL with only VIN and GND connected.
- *Cause:* The breakout pulls SDA/SCL/INT up to the sensor's 1.8 V rail with three 4.7 kΩ resistors (marked `472`). That level is marginal for a 3.3 V MCU, and sharing the bus with the OLED's 3.3 V pull-ups would back-feed the 1.8 V rail.
- *Fix (in progress):* Remove the three resistors (the board has no voltage selector pads), add 4.7 kΩ pull-ups to 3.3 V on SDA/SCL, and use the MCU's internal pull-up on INT. The sensor's I2C pins tolerate up to 6 V.

**Cold solder joints on the sensor header**
- *Symptom:* 4.7 V on the VIN header pin, but 0 V everywhere on the module.
- *Cause:* Solder had wetted the pin but not the pad, so the pin was not connected to the board. Later, reheating a neighbouring pin broke the VIN joint again.
- *Fix:* Located each bad joint with continuity tests to the decoupling capacitors and resistance checks through the pull-ups (4.7 kΩ expected), then re-soldered with flux and by heating the pad, not just the pin. Lesson: re-test every pin after any rework.

**"Impossible" 5.0 V on the module**
- *Symptom:* One capacitor read 5.01 V while the module's input was only 4.7 V.
- *Cause:* An on-board regulated step-up converter that supplies the LEDs.
- *Fix:* None needed. Confirmed by powering the module from 3.3 V: that rail stayed at 5.0 V. The datasheet allows 3.1–5.0 V for the LED supply.

## Tools

- **STM32CubeMX + STM32CubeIDE**: pin configuration, HAL code generation, build and debug
- **Tera Term**: UART debug output
- **SerialPlot**: live plotting of raw PPG data
- **PulseView + 24 MHz logic analyzer**: I2C bus inspection
- **MATLAB**: filter design and algorithm prototyping

## Repository structure

```
pulsemetre/
├── Core/            # Application code (main.c, drivers)
├── Drivers/         # STM32 HAL and BSP (generated)
├── matlab/          # Filter design and tests on PPG data
├── docs/            # Schematic, photos, plots
└── pulsemetre.ioc   # CubeMX configuration
```

## Build and flash

1. Open `pulsemetre.ioc` in STM32CubeMX and generate code (Toolchain: STM32CubeIDE).
2. Import the project into STM32CubeIDE: *File → Import → Existing Projects into Workspace*.
3. Connect the Nucleo board over Mini-USB and click **Run**.
4. Open the ST-Link virtual COM port at 115200 baud to see the output.

## Author

**Edis Yaşin** · Electrical & Electronics Engineering, Fırat University
GitHub: [@Deemo23](https://github.com/Deemo23)
