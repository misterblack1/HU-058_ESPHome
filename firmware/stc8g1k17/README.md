# HU-058D STC8G1K17 Firmware

Cooperative C firmware for the stock **STC8G1K17-38I-DIP16** (1T 8051 core) on an unmodified **HU-058D** board. It runs at **24.000 MHz** (internal IRC) and acts as a deterministic I/O co-processor for the **ESP-01S** ESPHome bridge:

- Dual-bus **AiP33628** display scanning with 3-bit BAM RGB color mixing (~446 Hz, 1/4 duty, `IS[3:0]` bit reversal).
- `9600 bps, 8N1` software UART on `P3.6/INT2` (RX via `Timer0`) and `P3.7` (TX via `Timer2`).
- 10-bit right-aligned ADC averaging on `ADC6` (`P1.6`, NTC) and `ADC7` (`P1.7`, LDR).
- Debounced button input (`S1`/`P3.0` = `Button 1` / schematic `SW2`, `S2`/`P3.1` = `Button 2` / schematic `SW1`) with immediate local alarm silencing.
- Active-LOW buzzer drive (`P3.2`, active DC or ~2.08 kHz passive tone) with a **10-second UART watchdog** mute.

> **Warning:** The stock STC8G1K17 firmware cannot be read back or backed up. Flashing erases the factory firmware permanently. Develop on a spare `STC8G1K17-38I-DIP16` if you want to keep the original chip untouched.

## Prerequisites (macOS)

Install `sdcc` and `stcgal` (or `stc8prog` if preferred):

```bash
brew install sdcc
uv tool install stcgal   # or install stcgal inside a Python venv
```

## Build & Host Unit Tests

Run the host unit tests (uses `cc`, does not require `sdcc`):

```bash
make -C firmware/stc8g1k17 test
```

Compile the 8051 firmware image (`build/hu058_stc8g.ihx`):

```bash
make -C firmware/stc8g1k17
```

Verify from the printed `.mem` summary that flash fits inside **17 KB** and internal RAM fits comfortably inside **256 B** (large buffers such as double-buffered `ScanSchedule`, UART queues, and ADC windows are placed in `__xdata` out of the 1024 B XRAM).

## Flashing via Header `P3`

On the HU-058D PCB, the 4-pin header **`P3`** (reading left to right on the board) is labeled **`RXD`, `TXD`, `GND`, `VCC`**:

| `P3` pin (L → R) | HU-058D net | MCU pin | USB-UART adapter (`5V`) |
| --- | --- | --- | --- |
| `RXD` | `S1` (`P3.0`) | Pin 9 | **TXD** |
| `TXD` | `S2` (`P3.1`) | Pin 10 | **RXD** |
| `GND` | `GND` | Pin 8 | **GND** *(leave disconnected until `stcgal` prompts!)* |
| `VCC` | `+5V` | Pin 6 | **5V** *(disconnect `USB1` while flashing)* |

> **Important (Parasitic Powering & `stcgal` Protocol):**
> - Set your USB-UART adapter (e.g. `FT232RL`) jumper to **`5V`**, and unplug the clock's own Micro-USB cable (`USB1`).
> - Leaving `GND` connected while `TXD` is idle-high (`+5V`) back-powers the MCU through `P3.0`'s ESD diode and boots the stock clock before `stcgal` starts. To get a clean `0V → 5V` cold power-on reset, connect `RXD`, `TXD`, and `VCC` first and **leave `GND` disconnected** until `stcgal` waits for the power cycle.
> - Always pass **`-P stc8g`** (not `-P stc8`, and not `-P auto` which defaults to `PARITY_NONE` whereas `STC8G` requires `PARITY_EVEN`).

1. Unplug the clock's Micro-USB power (`USB1`) and remove the **ESP-01S** from socket `P5`.
2. Connect `FT232RL TXD → P3 RXD`, `FT232RL RXD → P3 TXD`, and `FT232RL 5V → P3 VCC`. Keep **`GND` disconnected** so the display stays dark.
3. Find your serial port (`ls /dev/cu.usbserial-*`) and run:

   ```bash
   make -C firmware/stc8g1k17 flash PORT=/dev/cu.usbserial-XXXX
   ```

   This runs:

   ```bash
   stcgal -P stc8g -t 24000 -p /dev/cu.usbserial-XXXX build/hu058_stc8g.ihx
   ```

4. When `stcgal` prints **`Waiting for MCU, please cycle power:`**, firmly plug in **`GND`** (`FT232RL GND → P3 GND`). If the display starts flashing LEDs instead of programming, unplug `GND` for 1–2 seconds and plug it in again without stopping `stcgal`.
5. Leave `P5.4` configured as normal **I/O** (default — do **not** enable `P5.4` as `RESET`), because `P5.4` carries display bus 1 `DATA`.
6. Once flashing completes (`Disconnected!`), disconnect the USB-UART adapter and power the clock via `USB1`. Without an ESP-01S connected, the display shows **`----`** in warm amber (`IS = 5`) with the buzzer off.

If `stcgal` still gets no response, run with `-D` (`stcgal -D -P stc8g ...`) and double-check `TXD`/`RXD` orientation (some USB-UART boards label pins from the target perspective). Alternatively, use `stc8prog` with `24.000 MHz` IRC and `build/hu058_stc8g.ihx`.
