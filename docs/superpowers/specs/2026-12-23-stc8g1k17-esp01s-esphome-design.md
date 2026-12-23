# HU-058D Firmware Design: STC8G1K17 + ESP-01S (ESPHome)

## Overview

This design enables the stock **HU-058D** hardware—using its built-in **STC8G1K17-38I-DIP16** (8051 MCU) and **ESP-01S** (ESP8266EX)—to integrate with **ESPHome** and **Home Assistant** without any PCB modifications or pinout changes.

### Goals and Scope
- Keep the existing HU-058D PCB intact (no cut traces, no extra jumper wires on the clock board).
- Use **ESP-01S** (`esp01_1m`) running **ESPHome** for Wi-Fi, NTP/Home Assistant time sync, alarm scheduling, sensor conversion, and Home Assistant API/OTA.
- Use **STC8G1K17** running custom C firmware (compiled with `sdcc`) as a deterministic hardware co-processor for AiP33628 display scanning, RGB color mixing, ADC sampling (NTC & LDR), button debouncing, and buzzer control.
- Expose in Home Assistant:
  - Clock display (12h/24h, blinking/steady colon, offline indicator dot, global brightness `0–15`).
  - RGB color control via a single `Display` light entity plus `set_digit_color` / `clear_digit_colors` actions (no complex animations/gradients).
  - Built-in alarm scheduled from ESPHome (`Alarm Enabled`, `Alarm Hour`, `Alarm Minute`, `Alarm Ringing`, `Buzzer Mode`), with immediate local silencing via either physical front-panel button (`SW1` or `SW2`).
  - Temperature sensor (`NTC` on `P1.6/ADC6`) and ambient light sensor (`LDR` on `P1.7/ADC7`), reported to Home Assistant without showing them on the clock display.
  - Physical button binary sensors (`Button 1`, `Button 2`).
- Keep existing ESP32 firmware (`firmware/esphome/` and `firmware/esp32/`) untouched.

---

## Hardware Architecture & Pinout (HU-058D Unmodified)

All signals remain on their factory pins as documented in `docs/hardware.md` and `docs/images/schematic-hu058d.jpg`:

| Chip | Pin / Port | Net | Function |
| --- | --- | --- | --- |
| STC8G1K17 | Pin 1 (`P1.0`) | `CLK_1` | AiP33628 Driver 2 clock (minutes) |
| STC8G1K17 | Pin 2 (`P1.1`) | `DATA_1` | AiP33628 Driver 2 data (minutes) |
| STC8G1K17 | Pin 3 (`P1.6/ADC6`) | `R_T` | NTC divider (`R2 10K` to +5V, `R4 NTC` to GND) |
| STC8G1K17 | Pin 4 (`P1.7/ADC7`) | `R_P` | LDR divider (`R1 10K` to +5V, `R3 LDR` to GND) |
| STC8G1K17 | Pin 5 (`P5.4`) | `DATA` | AiP33628 Driver 1 data (hours) |
| STC8G1K17 | Pin 9 (`P3.0/RXD`) | `S1` | Button `SW2` to GND (active low, internal pull-up); also `P3` pin 4 / ISP RX |
| STC8G1K17 | Pin 10 (`P3.1/TXD`) | `S2` | Button `SW1` to GND (active low, internal pull-up); also `P3` pin 3 / ISP TX |
| STC8G1K17 | Pin 11 (`P3.2`) | `R_B` | Buzzer via `R5 10K` to PNP `Q1 (S8550)` base (`0` = ON, `1` = OFF) |
| STC8G1K17 | Pin 14 (`P3.5`) | `CLK` | AiP33628 Driver 1 clock (hours) |
| STC8G1K17 | Pin 15 (`P3.6/INT2`) | `RXD_2` | Software UART RX from ESP-01S `GPIO2` (via `330R`) |
| STC8G1K17 | Pin 16 (`P3.7/INT3`) | `TXD_2` | Software UART TX to ESP-01S `GPIO3/RXD` (via `330R`) |
| ESP-01S | Pin 2 (`GPIO2`) | `U1TX` | `UART1 TX` to STC8G1K17 `P3.6` |
| ESP-01S | Pin 4 (`GPIO3`) | `U0RX` | `UART0 RX` from STC8G1K17 `P3.7` |
| ESP-01S | Pin 8 (`GPIO1`) | `TXD` | Unconnected stub on PCB (UART0 logging disabled via `baud_rate: 0`) |

---

## Subsystem 1: STC8G1K17 Firmware (`firmware/stc8g1k17/`)

### Clock & Peripherals
- **System Clock:** Internal IRC set to **24.000 MHz** (selected via `stcgal -t 24000` / STC IRC configuration; provides 1T 8051 execution and exact integer division for 9600 bps UART: `24,000,000 / 9600 = 2500` clocks/bit).
- **Port Modes:**
  - `P1.0, P1.1, P3.5, P5.4`: Push-pull outputs for AiP33628 `CLK_1, DATA_1, CLK, DATA`.
  - `P1.6, P1.7`: High-impedance inputs (`PxM1=1, PxM0=0`) for `ADC6` and `ADC7`.
  - `P3.0, P3.1, P3.6`: Quasi-bidirectional inputs with weak pull-up (`SW2`, `SW1`, `RXD_2`).
  - `P3.2`: Push-pull or open-drain output initialized HIGH (`1` = buzzer off).
  - `P3.7`: Push-pull output initialized HIGH (idle mark state for `TXD_2`).

### Display Scanning & RGB Color Mixing
- Uses the exact 30-bit LSB-first frame, `IS[3:0]` bit reversal, and `DATA` rising-edge-while-`CLK`-high latch described in `docs/aip33628-protocol.md` and `docs/display-map.md`.
- **3-bit Binary Angle Modulation (BAM) per digit:**
  - Each of the 4 `COM` pairs (`0x30, 0x0C, 0x03, 0xC0`) is split into 3 binary-weighted sub-frames of **80 µs, 160 µs, and 320 µs** (560 µs per COM slot, 2240 µs full cycle = **446.4 Hz** refresh rate).
  - Each RGB channel per digit takes a 3-bit duty level (`0..7`), yielding **512 colors per digit**.
  - Adjacent sub-frames with identical `SS` masks for a driver are merged into a single dwell window before hitting the scan timer, minimizing bus writes for saturated or blank digits.
  - Note: Digit 0 (hour tens) shares its color with the `AM` annunciator; Digit 1 (hour ones) shares its color with both colon dots; Digit 2 (minute tens) shares its color with the date dash; Digit 3 (minute ones) shares its color with the degree mark.
- **Timer 1 (80 µs tick, 12.5 kHz):** Drives the display scan state machine, the 1 ms software system tick counter (every 12–13 ticks), and the optional passive buzzer toggle (~2.5 kHz square wave).

### Software UART (`9600 bps, 8N1`)
- **RX (`P3.6 / INT2` + `Timer0`):**
  - Falling edge on `INT2` detects the start bit, disables `INT2`, and arms `Timer0` for half-bit (`52 µs`) to verify the start bit is still low, then samples 8 data bits + stop bit every `104.17 µs` (`2500` cycles at 24 MHz).
  - `Timer0` has higher interrupt priority than `Timer1` so RX bit sampling never drifts; because `Timer0` ISR executes in ~1–2 µs, it introduces negligible jitter to the 80 µs shortest display sub-frame.
  - Received bytes are pushed into a 32-byte ring buffer and parsed in the main loop.
- **TX (`P3.7` + `Timer2`):**
  - Non-blocking state machine driven by `Timer2` at `9600 Hz` (`104.17 µs`), sending 1 start bit + 8 data bits + 1 stop bit per byte from a 16-byte TX queue without blocking display scanning.

### ADC, Buttons, and Buzzer (Main Loop)
- **ADC (`ADC6` / NTC, `ADC7` / LDR):** Sampled in the main loop every 50 ms (8-sample rolling average per channel, 10-bit right-aligned `0..1023`).
- **Buttons (`SW1` on `P3.1`, `SW2` on `P3.0`):** Debounced in the main loop (30 ms stability window). On a new press of either `SW1` or `SW2`:
  - If an alarm is currently active (`active_alarm_seq != 0`), immediately set `silenced_seq = active_alarm_seq`, turn off the buzzer locally, and queue an immediate TX status packet to ESP-01S.
  - Always report current debounced button states in TX packets.
- **Buzzer (`P3.2`):**
  - Driven only when `buzzer_mode != OFF` and `alarm_seq != silenced_seq`.
  - Pattern: `1` = alarm cadence (200 ms ON, 150 ms OFF, 200 ms ON, 650 ms OFF), `2` = continuous ON.
  - Driver type: `0` = Active DC (holds `P3.2 = 0` during ON phase), `1` = Passive tone (`Timer1` toggles `P3.2` at ~2.5 kHz during ON phase).
  - Safety watchdog: if no valid UART frame arrives from ESP-01S within **10 seconds**, mute the buzzer automatically so a crashed or rebooting ESP-01S cannot leave the alarm ringing indefinitely.
- **Power-On Default:** Until the first valid frame is received from ESP-01S, display `"----"` at moderate brightness (`IS = 0x5`) in warm amber/red with the buzzer off.

---

## Subsystem 2: UART Binary Protocol (`9600 bps, 8N1`)

CRC-8/MAXIM (polynomial `0x31`, reflected `0x8C`, initial value `0x00`) covers all payload bytes after the 2-byte header and before the CRC byte. Invalid frames are discarded silently.

### ESP-01S → STC8G1K17 (24 bytes)
Sent on any display/alarm state change and every **2000 ms** as a heartbeat.

| Offset | Size | Field | Description |
| --- | --- | --- | --- |
| `0..1` | 2 B | `header` | `0xAA, 0x55` |
| `2` | 1 B | `type` | `0x01` |
| `3..6` | 4 B | `digits[4]` | ASCII character per digit (`'0'..'9'`, `'-'`, `' '`, etc.) |
| `7` | 1 B | `annunciators` | Bit 0: colon upper, Bit 1: colon lower, Bit 2: AM, Bit 3: dash, Bit 4: degree |
| `8` | 1 B | `display_ctrl` | Bits `0..3`: `IS` brightness (`0..15`), Bit 7: `display_on` (`1` = on, `0` = off) |
| `9..20` | 12 B | `rgb[4][3]` | Gamma-corrected 3-bit (`0..7`) R, G, B levels for digits `0..3` |
| `21` | 1 B | `buzzer_ctrl` | Bits `0..1`: pattern (`0`=off, `1`=alarm cadence, `2`=continuous); Bit 2: driver (`0`=active, `1`=passive) |
| `22` | 1 B | `alarm_seq` | `0` = no active alarm; `1..255` = active alarm instance ID |
| `23` | 1 B | `crc8` | CRC-8 over bytes `2..22` |

### STC8G1K17 → ESP-01S (10 bytes)
Sent immediately when button state or `silenced_seq` changes, and every **2000 ms** for fresh ADC readings.

| Offset | Size | Field | Description |
| --- | --- | --- | --- |
| `0..1` | 2 B | `header` | `0x55, 0xAA` |
| `2` | 1 B | `type` | `0x02` |
| `3` | 1 B | `buttons` | Bit 0: `S1` / `P3.0` (`Button 1`, top button, schematic `SW2`); Bit 1: `S2` / `P3.1` (`Button 2`, bottom button, schematic `SW1`); `1` = pressed |
| `4` | 1 B | `silenced_seq` | Last `alarm_seq` silenced by a physical button (`0` if none; pressing a button when `alarm_seq == 0` leaves this unchanged) |
| `5..6` | 2 B | `ntc_adc` | Little-endian 10-bit ADC average (`0..1023`) from `P1.6` |
| `7..8` | 2 B | `ldr_adc` | Little-endian 10-bit ADC average (`0..1023`) from `P1.7` |
| `9` | 1 B | `crc8` | CRC-8 over bytes `2..8` |

---

## Subsystem 3: ESP-01S ESPHome Firmware (`firmware/esphome-esp01s/`)

### ESPHome Board & Component Architecture
- **Board:** `esp8266` / `board: esp01_1m`, `framework: arduino`.
- **Serial / UART:**
  - `logger: baud_rate: 0` (keeps `GPIO1`/`GPIO3` free from console log output).
  - `uart:` with `tx_pin: GPIO2`, `rx_pin: GPIO3`, `baud_rate: 9600`.
- **Custom External Component (`components/hu058_uart_bridge/`):**
  - Exposes a custom ESPHome `LightOutput` (`hu058_uart_bridge` light platform) for the main `Display` RGB light (`gamma_correct: 1.0` in YAML; component applies perceived brightness curve onto `IS` `0..15` and 3-bit `0..7` RGB scaling).
  - Manages per-digit RGB overrides (`set_digit_color(digit, r, g, b)` where `digit` is `0..3` or `-1`, and `clear_digit_colors()`).
  - Formats time every second (from `homeassistant` time with `sntp` fallback), handling 12h/24h, `AM` annunciator, colon blink, and dropping the upper colon dot when Wi-Fi/time sync is unavailable.
  - Evaluates the built-in alarm schedule once per minute (triggering only once per matching `HH:MM` so silencing with a button never re-triggers within the same minute), tracks `alarm_seq` (`1..255` wrap skipping `0`), enforces a 5-minute auto-timeout, and clears `Alarm Ringing` when `silenced_seq == alarm_seq` arrives from the 8051.
  - Parses incoming 10-byte status frames, updates `Button 1` / `Button 2` binary sensors, and forwards smoothed `ntc_adc` and `ldr_adc` values to template/component sensors.

### Home Assistant Entities & Actions
- `light.wifi_clock_display` — Main RGB light (on/off, brightness, global color).
- `switch.wifi_clock_12_hour_time` — 12h / 24h mode.
- `switch.wifi_clock_blink_colon` — Blinking vs steady colon.
- `switch.wifi_clock_alarm_enabled` — Enable/disable daily alarm (`restore_mode: RESTORE_DEFAULT_OFF`).
- `number.wifi_clock_alarm_hour` — Alarm hour (`0..23`, restored across reboot).
- `number.wifi_clock_alarm_minute` — Alarm minute (`0..59`, restored across reboot).
- `switch.wifi_clock_alarm_ringing` — Active alarm state (also allows manual trigger/stop from HA; turning it on allocates a new `alarm_seq` so physical buttons can silence it too).
- `select.wifi_clock_buzzer_mode` — `Active (DC)` / `Passive (Tone)` (restored across reboot).
- `binary_sensor.wifi_clock_button_1` (`S1` / `P3.0`, top button) & `binary_sensor.wifi_clock_button_2` (`S2` / `P3.1`, bottom button).
- `sensor.wifi_clock_temperature` — Converted in YAML/component from `ntc_adc` (`R2 10kΩ` pull-up to +5V, `R4 10kΩ B3950` NTC to GND: lower ADC reading = higher temperature; easily calibrated in YAML) with smoothing filter.
- `sensor.wifi_clock_light_level` — Ambient light `%` (`0–100%`) derived from `ldr_adc` (`R1 10kΩ` pull-up to +5V, `R3` LDR to GND: lower ADC reading = brighter light), with smoothing filter.
- API Actions: `set_digit_color`, `clear_digit_colors`, `lamp_test`.

---

## Testing & Verification Strategy
1. **Host Unit Tests (C & Python):**
   - Test CRC-8 calculation/validation and encode/decode symmetry for both 24-byte and 10-byte UART frames.
   - Test AiP33628 segment bitmask generation, `IS[3:0]` bit reversal, BAM sub-frame merging, and NTC/LDR conversion math.
2. **Build Verification:**
   - Compile `firmware/stc8g1k17/` cleanly with `sdcc` (generating `.ihx` / `.hex` within `STC8G1K17` flash/RAM limits).
   - Compile `firmware/esphome-esp01s/clock.yaml` cleanly with `esphome compile` targeting `esp01_1m`.
3. **Hardware Commissioning Documentation (`firmware/esphome-esp01s/README.md` & `firmware/stc8g1k17/README.md`):**
   - Step-by-step instructions for flashing `STC8G1K17` via header `P3` (`+5V`, `GND`, `S2/TXD`, `S1/RXD`) using `stcgal`/`stc8prog` and flashing `ESP-01S` using a USB-ESP01 adapter + future OTA updates.
