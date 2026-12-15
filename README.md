# Pulse Oximeter on STM32 (MAX30102 + OLED)

A finger pulse oximeter built from scratch on an STM32L476RG. It measures heart rate (BPM) and blood oxygen saturation (SpO2) with a MAX30102 optical sensor and shows the results on a 0.96" OLED.

> **Status:** 🚧 Work in progress. Board bring-up is done (firmware upload, UART logging, SSD1306 OLED over I2C at 400 kHz, checked with a logic analyzer). The MAX30102 is configured over I2C and streams raw red/IR PPG at 100 Hz; the pulse wave matches a manual pulse count. Next: band-pass filter design in MATLAB on my own recordings.

The idea comes from my **TÜBİTAK 2209-A** undergraduate research proposal *"OLED Display Pulse Oximeter Design"* (2023). That project was never built as hardware; this is an independent, personal build of the design and is not an official TÜBİTAK deliverable.

<!-- TODO: Add a photo or GIF of the working device here -->

---

## Features

- [ ] Heart rate (BPM) from the PPG signal
- [ ] SpO2 estimation from red/IR absorption ratio
- [ ] Live display on SSD1306 OLED
- [ ] Interrupt-driven sensor reading (no polling)
- [x] Raw signal streaming over UART for plotting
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

I2C runs in Standard Mode (100 kHz). It started at 400 kHz, but on a breadboard the bus was out of spec at that speed (see *Problems I ran into*).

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

### 2026-12-15 — Pull-up fix and first sensor response

<table>
<tr>
<td align="center"><img src="docs/images/max30102-pullups-before.jpg" width="230"><br><sub>Before: the three <code>472</code> pull-ups to 1.8 V (circled)</sub></td>
<td align="center"><img src="docs/images/max30102-pullups-removed.jpg" width="185"><br><sub>After: empty pads, no solder bridges</sub></td>
</tr>
</table>

- Removed the module's three `472` pull-ups (SDA, SCL, INT) in the university lab.
- Checked the module with a multimeter before connecting it to anything:
  - No shorts between VIN, GND, SDA, SCL and INT.
  - SDA/SCL/INT to the 1.8 V rail: **open** (was 4.7 kΩ).
  - Power rails unchanged at **4.7 / 1.8 / 5.0 V**, so the heat did not damage the regulators.
  - With power applied, SDA and SCL dropped from **1.8 V to 0 V**: no pull-up left on the module.
- Added 4.7 kΩ pull-ups from SDA and SCL to 3.3 V on the breadboard. The idle bus now sits at **3.3 V**.
- The I2C scanner finds both devices, `0x3C` (OLED) and `0x57` (MAX30102). Reading register `0xFF` returns Part ID **`0x15`**, which confirms the chip is a MAX30102 (a MAX30100 would return `0x11`).

```c
HAL_I2C_Mem_Read(&hi2c1, 0x57 << 1, 0xFF, I2C_MEMADD_SIZE_8BIT, &part_id, 1, 100);
```

<img src="docs/images/part-id-0x15.png" width="460"><br><sub>UART output: both devices found, Part ID 0x15</sub>

### 2026-12-15 — First PPG signal

<table>
<tr>
<td align="center"><img src="docs/images/live-ppg.gif" width="200"><br><sub>Live: finger on the sensor, pulse wave in SerialPlot</sub></td>
<td align="center"><img src="docs/images/raw-ppg.png" width="480"><br><sub>8 s of raw, unfiltered PPG from my fingertip (red and IR)</sub></td>
</tr>
</table>

- Configured the sensor by writing its registers and verified every value by reading it back: `0x09 = 0x03` (SpO2 mode), `0x0A = 0x27` (4096 nA range, 100 Hz, 18-bit), `0x0C/0x0D = 0x24` (LED current ≈ 7.2 mA). The FIFO write pointer advanced by exactly 10 samples in 100 ms, confirming 100 Hz sampling.
- Read the FIFO (6 bytes per sample, two 18-bit values assembled from 3 bytes each) and streamed `red,ir` lines over UART to SerialPlot.
- Signal levels: DC ≈ 130,000 counts (about 50 % of full scale, no saturation), pulsatile AC ≈ 1 % of DC.
- **Validation:** manual pulse count at the wrist was 92 BPM; beat spacing in the plot was ≈ 65 samples → 60 × 100 / 65 ≈ 92 BPM. An 89 s recording averages ≈ 86 BPM.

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
- *Fix:* Removed the three resistors (the board has no voltage selector pads) and added 4.7 kΩ pull-ups to 3.3 V on SDA/SCL. INT will use the MCU's internal pull-up. The sensor's I2C pins tolerate up to 6 V.
- *Result:* The idle bus sits at 3.3 V and the sensor returns Part ID `0x15` (see build log, 2026-12-15).

**Cold solder joints on the sensor header**
- *Symptom:* 4.7 V on the VIN header pin, but 0 V everywhere on the module.
- *Cause:* Solder had wetted the pin but not the pad, so the pin was not connected to the board. Later, reheating a neighbouring pin broke the VIN joint again.
- *Fix:* Located each bad joint with continuity tests to the decoupling capacitors and resistance checks through the pull-ups (4.7 kΩ expected), then re-soldered with flux and by heating the pad, not just the pin. Lesson: re-test every pin after any rework.

**"Impossible" 5.0 V on the module**
- *Symptom:* One capacitor read 5.01 V while the module's input was only 4.7 V.
- *Cause:* An on-board regulated step-up converter that supplies the LEDs.
- *Fix:* None needed. Confirmed by powering the module from 3.3 V: that rail stayed at 5.0 V. The datasheet allows 3.1–5.0 V for the LED supply.

**Negative and changing resistance readings**
- *Symptom:* Measuring SDA to 3.3 V on the unpowered board gave −3.83 kΩ, then 10.5 kΩ, instead of a value at or below 4.7 kΩ.
- *Cause:* The logic analyzer was still plugged into USB. Its powered input circuitry was part of the measured path, and an ohmmeter only works on a circuit with no voltage in it.
- *Fix:* Unplugged both the board and the analyzer. The reading settled at a steady 3.42 kΩ: the 4.7 kΩ pull-up in parallel with ~12.6 kΩ of other paths through the unpowered circuit. Rule: unplug every USB cable before measuring resistance.

**Data stream stops for good: a full FIFO looks empty**
- *Symptom:* Samples streamed normally, then stopped permanently until reset.
- *Cause:* The FIFO has 32 slots. When it fills up, the write pointer wraps around onto the read pointer, so `WR == RD`, exactly like an empty FIFO. A short I2C stall (more than 0.32 s) was enough to fill it, after which the code read “0 samples” forever.
- *Fix:* Also read the overflow counter (`0x05`). If the pointers are equal but samples have been lost, the FIFO is full: read all 32 samples.

**I2C bus lock-up: SDA stuck low**
- *Symptom:* Every read failed with `HAL_ERROR`; a reset of the MCU did not help. Measured SDA = 0 V, SCL = 3.3 V.
- *Cause:* A glitch interrupted a read while the sensor was sending a `0` bit. The sensor kept SDA low, waiting for clock pulses that never came. An MCU reset does not reset the sensor, which stays powered.
- *Fix:* A recovery routine: release the I2C peripheral, toggle SCL as a GPIO up to 9 times until SDA is released, generate a STOP, then re-initialise I2C. The code now detects the lock-up, recovers and continues without losing samples (the FIFO buffers 0.32 s).

**Corrupted samples: values from 32 samples earlier**
- *Symptom:* In recorded data, the same value repeated several times, equal to the sample exactly 32 positions earlier.
- *Cause:* The code was reading an empty FIFO, which returns stale data from old slots. Two reasons: only the last of three pointer reads was checked for errors, and some reads “succeeded” with wrong bytes. With 2.35 kΩ pull-ups and roughly 150–200 pF of breadboard, jumper and probe capacitance, the rise time is about 0.85 × R × C ≈ 300–400 ns, at or above the 300 ns limit for 400 kHz I2C.
- *Fix:* A sticky error flag covering every read, discarding failed FIFO reads, and lowering I2C to 100 kHz (rise-time limit 1000 ns; still ~15× more bandwidth than the 600 B/s needed). Corrupted events dropped from 5.6 to 0.7 per minute. Next step: interrupt-driven reads instead of constant polling, which cuts I2C traffic by orders of magnitude.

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
