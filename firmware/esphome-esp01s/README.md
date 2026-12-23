# ESPHome Firmware for Stock HU-058D (STC8G1K17 + ESP-01S)

Runs **ESPHome** on the stock **ESP-01S** (`esp01_1m`) inside an unmodified **HU-058D** clock, while custom C firmware on the factory **STC8G1K17-38I-DIP16** handles deterministic display scanning, 3-bit BAM RGB mixing (~446 Hz, 512 colors per digit), debounced button input, ADC sampling (NTC & LDR), and buzzer drive.

The existing ESP32 replacement firmware in `../esphome/` and `../esp32/` is unchanged. For a quick macOS flashing walkthrough tailored to `FT232RL` + `ESP-01 Link V1 CH340`, see `FLASHING.md`.

```
ESP-01S (esp01_1m, 3.3V)                       STC8G1K17-38I-DIP16 (5V, 24 MHz)
  GPIO2 (U1TX) ---- 330R ----> P3.6 (RXD_2)    AiP33628 Dual-Bus Display (BAM)
  GPIO3 (U0RX) <--- 330R ----- P3.7 (TXD_2)    ADC6 (P1.6) NTC, ADC7 (P1.7) LDR
  GPIO1 (TXD)  unconnected (logger off)        S1/P3.0 & S2/P3.1 Buttons, P3.2 Buzzer
```

UART link: `9600 bps, 8N1`, CRC-8/MAXIM framed binary protocol (24-byte ESP→MCU command frames, 10-byte MCU→ESP status frames).

> **Warning:**
> - The stock STC8G1K17 firmware cannot be dumped or backed up. Flashing erases it permanently. Develop on a spare `STC8G1K17-38I-DIP16` if you want to keep the original MCU intact.
> - **ESP-01S removal & case fit:** Programming the `ESP-01S` over USB requires removing it from the PCB—flash it **before soldering**, or desolder it first if already soldered directly. Mounting the `ESP-01S` on a 2×4 pin-header socket (`P5`) is ideal for removal/reprogramming, **but the stock HU-058D case cannot fit the socketed module**, so either solder the `ESP-01S` directly after flashing (relying on OTA afterwards) or cut an opening in the back of the case.

## Required Hardware

- **Unmodified HU-058D** clock (with socketed `STC8G1K17-38I-DIP16` and `ESP-01S` in socket `P5`).
- **5V USB-UART adapter** (e.g., CH340/CP2102/FT232 selectable to **5V** output) for flashing the `STC8G1K17` via 4-pin header `P3`.
- **ESP-01S USB programmer** (CH340/CP2104 adapter with a flash/program switch or `GPIO0`→`GND` jumper) for the initial ESP-01S flash.
- Female-to-female jumper wires.

## Step 1: Compile & Flash `STC8G1K17` via Header `P3`

Full details are in `../stc8g1k17/README.md`. On macOS:

```bash
brew install sdcc
uv tool install stcgal   # or install stcgal inside a Python venv
```

Run host unit tests and build `build/hu058_stc8g.ihx`:

```bash
make -C firmware/stc8g1k17 test
make -C firmware/stc8g1k17
```

Wire the **5V** USB-UART adapter (`FT232RL` jumper set to `5V`) to header **`P3`** (reading left to right on the HU-058D PCB: **`RXD`, `TXD`, `GND`, `VCC`**):

| `P3` pin (L → R) | Net / MCU pin | USB-UART adapter (`5V`) |
| --- | --- | --- |
| `RXD` | `S1` / `P3.0` (Pin 9) | **TXD** |
| `TXD` | `S2` / `P3.1` (Pin 10) | **RXD** |
| `GND` | `GND` (Pin 8) | **GND** *(leave disconnected until `stcgal` prompts!)* |
| `VCC` | `+5V` (Pin 6) | **5V** *(disconnect `USB1` while flashing)* |

1. Unplug the clock's Micro-USB power (`USB1`) and remove the `ESP-01S` from socket `P5`. Connect `TXD → P3 RXD`, `RXD → P3 TXD`, and `5V → P3 VCC`, leaving **`GND` disconnected** (leaving `GND` attached allows `TXD` idle-high to parasitically boot the MCU).
2. Find your adapter port (`ls /dev/cu.usbserial-*`) and flash with **`-P stc8g`** (required for `STC8G1K17` `PARITY_EVEN`; `-P auto` defaults to `PARITY_NONE`):

   ```bash
   make -C firmware/stc8g1k17 flash PORT=/dev/cu.usbserial-XXXX
   ```

   This runs `stcgal -P stc8g -t 24000 -p /dev/cu.usbserial-XXXX build/hu058_stc8g.ihx`.
3. When `stcgal` prints `Waiting for MCU, please cycle power:`, firmly connect **`GND`** to trigger the clean `0V → 5V` ISP handshake.
4. Keep **`P5.4` configured as I/O** (default — do **not** enable `P5.4` as `RESET`), because `P5.4` carries display bus 1 `DATA`.
5. Disconnect the USB-UART adapter. When powered via `USB1` without an ESP-01S (or before valid UART frames arrive), the display shows **`----`** in warm amber (`IS = 5`) with the buzzer off.

If your silicon revision is not supported by `stcgal`, use `stc8prog` with the same `24.000 MHz` IRC clock and `firmware/stc8g1k17/build/hu058_stc8g.ihx`.

## Step 2: Flash `ESP-01S` Over USB & Use OTA Afterwards

Install ESPHome inside a virtual environment (avoid installing into system Python on macOS/Homebrew):

```bash
cd firmware/esphome-esp01s
uv venv -p 3.12 .venv   # or python3.12 -m venv .venv (requires Python 3.11+)
source .venv/bin/activate
uv pip install --upgrade esphome   # or pip install --upgrade esphome
```

Create `secrets.yaml` (gitignored) from the example template:

```bash
cp secrets.yaml.example secrets.yaml
```

Generate an API encryption key and fill in `wifi_ssid`, `wifi_password`, `ap_password`, `ota_password`, `api_key`, and fallback `timezone`:

```bash
python3 -c "import base64,os;print(base64.b64encode(os.urandom(32)).decode())"
```

> Do **not** add a `timezone:` key to the `homeassistant` time platform in `clock.yaml`. Home Assistant pushes its timezone and DST rules on sync only when that field is absent. The `sntp` platform uses `!secret timezone` as a fallback during boots without Home Assistant.

Compile and flash the ESP-01S using the USB programmer (put the adapter in **PROG/UART** mode so `GPIO0` is pulled to `GND` during reset):

```bash
esphome compile clock.yaml
esphome run clock.yaml
```

1. Remove power, seat the **ESP-01S** back into socket `P5` (check antenna/pin orientation against the PCB marking), and power the HU-058D via Micro USB.
2. Adopt the discovered device in Home Assistant (**Settings → Devices & Services**) using `api_key` from `secrets.yaml`.
3. Subsequent updates run over the air, with logs streamed over the API:

   ```bash
   esphome run clock.yaml --device wifi-clock.local
   esphome logs clock.yaml --device wifi-clock.local
   ```

> **Important: keep `logger: baud_rate: 0`.** The ESP-01S receives STC8G1K17 status frames on `GPIO3` (`U0RX`) and `GPIO1` (`U0TX`) is unconnected on the HU-058D PCB. Re-enabling UART0 serial logging interferes with the MCU link. Also leave the `ap:` fallback enabled in `clock.yaml` so you can recover over Wi-Fi if credentials change.

Note: `clock.yaml` sets `restore_from_flash: true` under `esp8266:` so alarm and display switches/numbers persist across power cuts. ESPHome batches flash writes on `preferences.flash_write_interval` (default `1min`), so wait a minute after changing settings before unplugging power.

## Step 3: Home Assistant Entities, Actions & Alarm Setup

### Entities

| Entity (`wifi_clock_*`) | Type | Notes |
| --- | --- | --- |
| `Display` | `light` | RGB color + brightness (`IS 0..15`, capped by `max_current`). `gamma_correct: 1.0` in YAML because perceived gamma runs inside the bridge component to account for the 2.5 mA `IS[0]` floor. |
| `12 Hour Time` | `switch` | `ON` = 12-hour with `AM` mark; `OFF` = 24-hour. Restored on boot. |
| `Blink Colon` | `switch` | `ON` = 1 Hz blink; `OFF` = steady colon. Upper colon dot drops while Wi-Fi is offline. |
| `Alarm Enabled` | `switch` | Arms the daily alarm (`RESTORE_DEFAULT_OFF`). |
| `Alarm Hour` | `number` | `0..23`, restored across reboot. |
| `Alarm Minute` | `number` | `0..59`, restored across reboot. |
| `Alarm Ringing` | `switch` | Reflects active ringing; turning `ON` triggers manually, turning `OFF` silences. Always `OFF` after reboot (`ALWAYS_OFF`). |
| `Buzzer Mode` | `select` | `Active (DC)` or `Passive (Tone)` (~2.08 kHz square wave from STC8G1K17 Timer1). Restored across reboot. |
| `Button 1` | `binary_sensor` | `S1` / `P3.0` (top button, schematic `SW2`). |
| `Button 2` | `binary_sensor` | `S2` / `P3.1` (bottom button, schematic `SW1`). |
| `Temperature` | `sensor` | °C from NTC (`P1.6/ADC6`), 5-sample moving average, throttled to `30s`. |
| `Light Level` | `sensor` | `%` (`0..100`) from LDR (`P1.7/ADC7`), 4-sample moving average, throttled to `10s`. |
| `Lamp Test` | `button` | Lights every populated LED white at 50% brightness for 3 seconds. |

Each digit's annunciator shares its RGB color: Digit 0 carries `AM`, Digit 1 carries both colon dots, Digit 2 carries the dash, and Digit 3 carries the degree mark.

### API Actions

- `esphome.wifi_clock_set_digit_color` (`digit`: `0..3` or `-1` for all, `red`/`green`/`blue`: `0..255`) — overrides individual digit colors at runtime (not persisted across reboot). Picking a new master color on `Display` clears overrides; brightness-only changes keep them.
- `esphome.wifi_clock_clear_digit_colors` — returns all digits to the `Display` light color.
- `esphome.wifi_clock_lamp_test` (`duration` in ms, clamped to `100..600000`) — white test flash across all populated LEDs.

### Alarm Behavior

- Checked once per second against `ha_time` (triggers at most once per matching `HH:MM`, so silencing never re-triggers within the same minute).
- **Local silence:** Pressing either `Button 1` or `Button 2` immediately stops the buzzer on the STC8G1K17, latches `silenced_seq = alarm_seq`, sends a status frame immediately, and clears `Alarm Ringing` in Home Assistant.
- **Auto-timeout:** `alarm_timeout_ms` defaults to `300000` (5 minutes).
- **UART watchdog:** If no valid command frame arrives from the ESP-01S for **10 seconds**, the STC8G1K17 mutes the buzzer automatically.
- **Buzzer type:** Choose `Active (DC)` for an active magnetic/piezo buzzer with an internal oscillator, or `Passive (Tone)` (~2.08 kHz drive) if your board uses a passive buzzer.
- `on_boot` (`priority: -100`) registers `add_alarm_ringing_callback` using `publish_state()` guarded by a state-equality check so scheduled alarms, timeouts, and button silences update `Alarm Ringing` without feedback loops.

## NTC & LDR Calibration Hints

Both sensors sit in 10 kΩ pull-up dividers to +5V (`R2`/`R4` NTC on `P1.6/ADC6`, `R1`/`R3` LDR on `P1.7/ADC7`). The STC8G1K17 averages 8 samples at 50 ms intervals and sends status frames every 2 seconds (and immediately on button changes).

- **Temperature (`NTC`):** Converted via:
  - `R_ntc = 10000 * adc / (1023 - adc)` (lower ADC = hotter)
  - `1/T = 1/298.15 + ln(R_ntc / ntc_r0) / ntc_beta`
  - Adjust `ntc_r0` (default `10000.0` Ω at 25 °C) and `ntc_beta` (default `3950.0` K) under `hu058_uart_bridge:` if your thermistor differs from a 10K B3950 part.
  - Because the PCB and LED drivers warm the enclosure slightly, uncomment and tune `- offset: -1.5` inside `sensor` (`id: temperature`) `filters:` against a reference thermometer.
- **Light Level (`LDR`):** Converted via `pct = 100 * (1023 - adc) / 1023` (lower ADC = brighter room = higher `%`). Tune `sliding_window_moving_average`, `throttle`, or add a `calibrate_linear` / `offset` filter under `sensor` (`id: light_level`) if you want a narrower range for Home Assistant brightness automations.

## Host Verification Commands

From the repository root:

```bash
make -C firmware/stc8g1k17 test
python3 -m unittest -v firmware/esphome-esp01s/tests/test_bridge_protocol.py
```

When `sdcc` and `esphome` are installed:

```bash
make -C firmware/stc8g1k17
esphome compile firmware/esphome-esp01s/clock.yaml
```
