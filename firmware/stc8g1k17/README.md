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
python3 -m pip install --user stcgal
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

The HU-058D board exposes the STC ISP pins on 4-pin header **`P3`**:

| `P3` pin | HU-058D net | MCU pin | USB-UART adapter |
| --- | --- | --- | --- |
| `+5V` | `+5V` | Pin 6 (`VCC`) | **5V** (disconnect USB1 while flashing) |
| `S2` | `TXD` (`P3.1`) | Pin 10 | **RXD** |
| `S1` | `RXD` (`P3.0`) | Pin 9 | **TXD** |
| `GND` | `GND` | Pin 8 (`GND`) | **GND** |

> Check the silkscreen on your PCB revision before connecting power; `docs/hardware.md` lists `P3` order as `+5V, S2, S1, GND`.

1. Unplug the clock's USB power and connect only `GND`, `TXD -> S1`, and `RXD -> S2` first (keep `+5V` disconnected for the cold power cycle).
2. Remove the **ESP-01S** from socket `P5` if you see serial interference (optional; normally safe because `P3.0`/`P3.1` are separate from `P3.6`/`P3.7`).
3. Find your serial port (`ls /dev/cu.usbserial-*`) and run:

   ```bash
   make -C firmware/stc8g1k17 flash PORT=/dev/cu.usbserial-XXXX
   ```

   This runs:

   ```bash
   stcgal -P stc8 -t 24000 -p /dev/cu.usbserial-XXXX build/hu058_stc8g.ihx
   ```

4. When `stcgal` prints **`Waiting for MCU, please cycle power:`**, connect **`+5V`** (or plug in power) to perform the cold power-cycle handshake.
5. Leave the `P5.4` pin configured as normal **I/O** (default — do **not** enable `P5.4` as `RESET`), because `P5.4` carries display bus 1 `DATA`.
6. Once flashing completes, disconnect the USB-UART adapter and power the clock normally. Until valid frames arrive from the ESP-01S, the display shows **`----`** in warm amber (`IS = 5`) with the buzzer off.

If your `STC8G1K17` silicon revision is not supported by your installed `stcgal` version, use `stc8prog` with the same `24.000 MHz` IRC setting and `build/hu058_stc8g.ihx`.
