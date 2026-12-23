# STC8G1K17 + ESP-01S ESPHome Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Implement cooperative C firmware for the stock `STC8G1K17-38I-DIP16` (8051) and an ESPHome external component + configuration for the stock `ESP-01S` (`esp01_1m`) so the unmodified HU-058D clock integrates with Home Assistant (time, per-digit RGB colors, brightness, NTC temperature, LDR light level, buttons, and alarm with physical button silence).

**Architecture:** `ESP-01S` runs ESPHome (`GPIO2` `UART1 TX`, `GPIO3` `UART0 RX`, `logger: baud_rate: 0`), owning Wi-Fi, NTP/HA time, alarm schedule, Home Assistant entities, and NTC/LDR engineering-unit math. `STC8G1K17` runs a 24 MHz C firmware (`sdcc`) acting as a deterministic I/O co-processor: 3-bit BAM display scan of both AiP33628 drivers at ~446 Hz, 9600 bps software UART (`P3.6/INT2` + `Timer0` RX, `P3.7` + `Timer2` TX), 10-bit ADC sampling (`ADC6` NTC, `ADC7` LDR), button debouncing (`P3.0/P3.1`), and local alarm buzzer silencing (`P3.2`).

**Tech Stack:** C89/C99 (`sdcc` for 8051, `cc`/`clang` for host tests), `stcgal`/`stc8prog`, Python 3.11+ & ESPHome (`esp8266` / `esp01_1m`, Arduino framework), C++ (ESPHome component), `pytest` / `unittest`.

**Spec:** `docs/superpowers/specs/2026-12-23-stc8g1k17-esp01s-esphome-design.md`

## Global Constraints

- **No PCB/pinout changes:** Existing HU-058D wiring stays untouched (`P1.0=CLK_1`, `P1.1=DATA_1`, `P1.6=ADC6/NTC`, `P1.7=ADC7/LDR`, `P5.4=DATA`, `P3.0=S1/SW2`, `P3.1=S2/SW1`, `P3.2=Buzzer`, `P3.5=CLK`, `P3.6=RXD_2`, `P3.7=TXD_2`; ESP-01S `GPIO2=TX`, `GPIO3=RX`, `GPIO1` unconnected).
- **Existing ESP32 firmware untouched:** Do not modify `firmware/esphome/` or `firmware/esp32/`.
- **UART link:** `9600 bps, 8N1`, CRC-8/MAXIM (`0x31` reflected `0x8C`, init `0x00`), 24-byte `0xAA 0x55` command frames (ESP → STC), 10-byte `0x55 0xAA` status frames (STC → ESP).
- **ESP8266 constraints:** Target `esp01_1m`, `logger: baud_rate: 0`, keep RAM footprint small (single `Display` RGB light + `set_digit_color` / `clear_digit_colors` actions).
- **Buzzer safety:** `P3.2` active LOW (`1`/high-Z = OFF); local button press immediately silences active `alarm_seq` on 8051; 10-second UART watchdog mutes buzzer if ESP-01S stops sending frames.

## Review Focus

- **Misaligned/corrupt UART stream on ESP-01S boot:** Parser must drop bootloader chatter/garbage bytes and resynchronize cleanly on the next valid `0xAA 0x55` or `0x55 0xAA` frame without corrupting state (pinned in Task 1 & Task 4).
- **Button-silence race condition against periodic heartbeat:** Re-receiving the same `alarm_seq` after `silenced_seq == alarm_seq` must keep the buzzer muted until a new non-zero `alarm_seq` arrives (pinned in Task 1 & Task 4).
- **12-hour clock formatting boundaries:** `00:05`, `12:00`, `13:05` must format leading space/digits and `AM` annunciator properly without out-of-range chars (pinned in Task 2 & Task 4).
- **Disconnected/saturated ADC values (`0` or `1023`):** NTC and LDR conversion math must never divide by zero or overflow when ADC hits `0` or `1023` (pinned in Task 4).
- **BAM sub-frame collapse & `IS[3:0]` bit-reversal:** Saturated/off channels (`0` or `7`) must collapse all 3 BAM steps (`80/160/320 µs`) into 1 step of 7 units (`560 µs`), and `IS[3:0]` must reverse bits on the wire (`1 -> 0x8`, `11 -> 0xD`) (pinned in Task 2).

---

## File Structure

- `firmware/stc8g1k17/src/protocol.h` / `protocol.c` — Pure C CRC-8, frame structs, RX stream parser, TX status builder, and alarm-silence state logic (shared with host unit tests).
- `firmware/stc8g1k17/src/display_map.h` / `display_map.c` — Pure C segment glyph table, `IS_WIRE[16]`, COM/SEG mapping, and 3-bit BAM `ScanBuf` renderer with adjacent-step merging.
- `firmware/stc8g1k17/src/stc8g.h` — SDCC SFR/bit definitions for `STC8G1K17`.
- `firmware/stc8g1k17/src/hw_io.h` / `hw_io.c` — 8051 port setup, AiP33628 dual-bus bit-bang, `INT2`/`Timer0` RX, `Timer2` TX, `Timer1` 80 µs scan + passive buzzer tone, `ADC6`/`ADC7` sampling.
- `firmware/stc8g1k17/src/main.c` — Main event loop (initial `"----"`, frame handling, 50 ms ADC averaging, 10 ms button debounce, 2000 ms status heartbeat, 10 s buzzer watchdog).
- `firmware/stc8g1k17/tests/test_stc_logic.c` — Host C unit test suite compiled with `cc`.
- `firmware/stc8g1k17/Makefile` & `README.md` — Build (`sdcc`), host test (`cc`), and flash (`stcgal`) instructions.
- `firmware/esphome-esp01s/components/hu058_uart_bridge/__init__.py`, `light.py`, `hu058_uart_bridge.h`, `hu058_uart_bridge.cpp` — ESPHome component, `LightOutput`, UART bridge, alarm scheduler, and NTC/LDR conversion.
- `firmware/esphome-esp01s/clock.yaml`, `secrets.yaml.example`, `README.md` — Complete `esp01_1m` configuration and Mac flashing guide.
- `firmware/esphome-esp01s/tests/test_bridge_protocol.py` — Host Python tests verifying wire compatibility, CRC-8, 12h formatting, and NTC/LDR conversion edge cases.

---

### Task 1: STC8G1K17 Binary UART Protocol, CRC-8 & Alarm Silence State

**Files:**
- Create: `firmware/stc8g1k17/src/protocol.h`
- Create: `firmware/stc8g1k17/src/protocol.c`
- Test: `firmware/stc8g1k17/tests/test_stc_logic.c`

**Interfaces:**
- Produces:
  - `#define HU058_CMD_FRAME_LEN 24`
  - `#define HU058_STATUS_FRAME_LEN 10`
  - `typedef struct { uint8_t digits[4]; uint8_t annunciators; uint8_t brightness; uint8_t display_on; uint8_t rgb[4][3]; uint8_t buzzer_pattern; uint8_t buzzer_passive; uint8_t alarm_seq; } Hu058Cmd;`
  - `typedef struct { uint8_t state; uint8_t idx; uint8_t buf[HU058_CMD_FRAME_LEN]; } Hu058RxParser;`
  - `typedef struct { uint8_t active_alarm_seq; uint8_t silenced_seq; } Hu058AlarmState;`
  - `uint8_t hu058_crc8(const uint8_t *data, uint8_t len);`
  - `void hu058_rx_init(Hu058RxParser *p);`
  - `uint8_t hu058_rx_push(Hu058RxParser *p, uint8_t byte, Hu058Cmd *out);` (returns `1` when a valid CRC frame is decoded into `out`, `0` otherwise)
  - `void hu058_build_status_frame(uint8_t *out10, uint8_t buttons, uint8_t silenced_seq, uint16_t ntc_adc, uint16_t ldr_adc);`
  - `void hu058_alarm_on_button_press(Hu058AlarmState *st);`
  - `uint8_t hu058_alarm_should_ring(const Hu058AlarmState *st, uint8_t buzzer_pattern);`

- [ ] **Step 1: Write the failing host C test file `firmware/stc8g1k17/tests/test_stc_logic.c` for CRC-8, RX stream parsing (including leading garbage + bad CRC recovery), TX status framing, and alarm-silence race condition**

```c
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/protocol.h"

static void build_test_cmd_frame(uint8_t *f, uint8_t alarm_seq, uint8_t buzzer_ctrl) {
  memset(f, 0, HU058_CMD_FRAME_LEN);
  f[0] = 0xAA; f[1] = 0x55; f[2] = 0x01;
  f[3] = '1'; f[4] = '2'; f[5] = '3'; f[6] = '4';
  f[7] = 0x03;        /* colon upper+lower */
  f[8] = 0x80 | 11;   /* display_on=1, brightness=11 */
  f[9] = 7; f[10] = 0; f[11] = 0; /* digit 0 red */
  f[21] = buzzer_ctrl;
  f[22] = alarm_seq;
  f[23] = hu058_crc8(&f[2], 21);
}

static void test_crc_and_rx_parser(void) {
  Hu058RxParser p;
  Hu058Cmd cmd;
  uint8_t f[HU058_CMD_FRAME_LEN];
  uint8_t i;

  hu058_rx_init(&p);
  build_test_cmd_frame(f, 5, 0x01);

  /* Corrupt CRC must be rejected, then valid frame with leading garbage accepted */
  f[23] ^= 0xFF;
  for (i = 0; i < HU058_CMD_FRAME_LEN; i++) {
    assert(hu058_rx_push(&p, f[i], &cmd) == 0);
  }
  /* Leading bootloader noise including false 0xAA byte */
  assert(hu058_rx_push(&p, 0xAA, &cmd) == 0);
  assert(hu058_rx_push(&p, 0x13, &cmd) == 0);
  f[23] = hu058_crc8(&f[2], 21);
  for (i = 0; i < HU058_CMD_FRAME_LEN - 1; i++) {
    assert(hu058_rx_push(&p, f[i], &cmd) == 0);
  }
  assert(hu058_rx_push(&p, f[HU058_CMD_FRAME_LEN - 1], &cmd) == 1);
  assert(cmd.digits[0] == '1' && cmd.digits[3] == '4');
  assert(cmd.display_on == 1 && cmd.brightness == 11);
  assert(cmd.alarm_seq == 5 && cmd.buzzer_pattern == 1);
}

static void test_status_frame_and_alarm_silence(void) {
  uint8_t tx[HU058_STATUS_FRAME_LEN];
  Hu058AlarmState st = {7, 0};

  assert(hu058_alarm_should_ring(&st, 1) == 1);
  hu058_alarm_on_button_press(&st);
  assert(st.silenced_seq == 7);
  /* Stale heartbeat with same alarm_seq=7 must NOT re-enable ringing */
  assert(hu058_alarm_should_ring(&st, 1) == 0);
  /* Next alarm_seq=8 rings again */
  st.active_alarm_seq = 8;
  assert(hu058_alarm_should_ring(&st, 1) == 1);

  hu058_build_status_frame(tx, 0x01, st.silenced_seq, 512, 1000);
  assert(tx[0] == 0x55 && tx[1] == 0xAA && tx[2] == 0x02);
  assert(tx[3] == 0x01 && tx[4] == 7);
  assert(tx[5] == 0x00 && tx[6] == 0x02); /* 512 LE */
  assert(tx[7] == 0xE8 && tx[8] == 0x03); /* 1000 LE */
  assert(tx[9] == hu058_crc8(&tx[2], 7));
}

int main(void) {
  test_crc_and_rx_parser();
  test_status_frame_and_alarm_silence();
  printf("test_stc_logic: protocol PASS\n");
  return 0;
}
```

- [ ] **Step 2: Run host compiler to verify it fails before implementation**

Run: `cc -Wall -Wextra -Werror firmware/stc8g1k17/tests/test_stc_logic.c -o /tmp/test_stc_logic`
Expected: FAIL because `../src/protocol.h` does not exist yet.

- [ ] **Step 3: Implement `firmware/stc8g1k17/src/protocol.h` and `firmware/stc8g1k17/src/protocol.c`**

Implement CRC-8/MAXIM (`0x8C` reflected loop), state-machine RX parser that resynchronizes on `0xAA` followed by `0x55` (note: if byte `0xAA` repeats, stay ready for `0x55` so `0xAA 0xAA 0x55` is never missed!), field extraction clamping `rgb` to `0..7` and `brightness` to `0..15`, little-endian 10-byte status builder, and `hu058_alarm_on_button_press` / `hu058_alarm_should_ring`.

- [ ] **Step 4: Run host unit tests to verify they pass**

Run: `cc -Wall -Wextra -Werror firmware/stc8g1k17/tests/test_stc_logic.c firmware/stc8g1k17/src/protocol.c -o /tmp/test_stc_logic && /tmp/test_stc_logic`
Expected: `test_stc_logic: protocol PASS`

- [ ] **Step 5: Commit**

```bash
git add firmware/stc8g1k17/src/protocol.h firmware/stc8g1k17/src/protocol.c firmware/stc8g1k17/tests/test_stc_logic.c
git commit -m "feat(stc8g1k17): add binary UART protocol, CRC-8, and alarm silence logic"
```

---

### Task 2: STC8G1K17 Display Map, Glyphs & 3-Bit BAM Renderer

**Files:**
- Create: `firmware/stc8g1k17/src/display_map.h`
- Create: `firmware/stc8g1k17/src/display_map.c`
- Modify: `firmware/stc8g1k17/tests/test_stc_logic.c`

**Interfaces:**
- Consumes: `Hu058Cmd` from `protocol.h`
- Produces:
  - `extern const uint8_t IS_WIRE[16];`
  - `extern const uint8_t COM_SEQ[4];`
  - `typedef struct { uint8_t units; uint8_t cs; uint16_t ss0; uint16_t ss1; } BamStep;` (max 12 steps: 4 COM pairs × up to 3 BAM sub-frames `1, 2, 4` units of `80 µs`)
  - `typedef struct { BamStep step[12]; uint8_t count; uint8_t is_wire; } ScanSchedule;`
  - `uint8_t hu058_glyph(uint8_t ch);`
  - `void hu058_render_schedule(const Hu058Cmd *cmd, ScanSchedule *out);`

- [ ] **Step 1: Add failing display-map & BAM tests to `firmware/stc8g1k17/tests/test_stc_logic.c`**

Add `test_is_wire_and_glyphs()` and `test_bam_render_and_collapse()` verifying:
1. `IS_WIRE[0] == 0x0`, `IS_WIRE[1] == 0x8`, `IS_WIRE[2] == 0x4`, `IS_WIRE[11] == 0xD`, `IS_WIRE[15] == 0xF`.
2. `hu058_glyph('0') == 0x3F`, `hu058_glyph('-') == 0x40`, `hu058_glyph(' ') == 0x00`, `hu058_glyph('?') == 0x00`.
3. Saturated color (`rgb[0..3] = {7, 0, 0}` red) collapses each COM pair into 1 `BamStep` with `units == 7`, yielding `out.count == 4`, and for digit 0 (`'1'` -> segments B & C on COM high `0xC0`), Driver 1 (`ss0`) lights only red SEG lines (`SEG12` for B, `SEG9` for C, i.e. `(1U << 12) | (1U << 9)`).
4. Mixed color (`rgb[0] = {5, 2, 0}`) keeps distinct BAM steps whose `units` sum to `7` (`1 + 2 + 4`) for that COM pair.
5. `display_on == 0` renders `ss0 == 0` and `ss1 == 0` for all 4 collapsed steps (`out.count == 4`).

- [ ] **Step 2: Run host compiler to verify new tests fail**

Run: `cc -Wall -Wextra -Werror firmware/stc8g1k17/tests/test_stc_logic.c firmware/stc8g1k17/src/protocol.c -o /tmp/test_stc_logic`
Expected: FAIL (`../src/display_map.h` missing).

- [ ] **Step 3: Implement `firmware/stc8g1k17/src/display_map.h` and `firmware/stc8g1k17/src/display_map.c`**

Implement `COM_SEQ[4] = {0x30, 0x0C, 0x03, 0xC0}`, `IS_WIRE[16]`, 7-segment `hu058_glyph()` covering `'0'..'9'`, `'-'`, `' '`, `'A'`, `'b'`, `'C'`, `'c'`, `'d'`, `'E'`, `'F'`, `'H'`, `'h'`, `'L'`, `'n'`, `'o'`, `'P'`, `'r'`, `'t'`, `'U'`, `'u'`, `'y'`, and `hu058_render_schedule()` mapping digits 0–3 + 5 annunciators (`colon upper/lower`, `AM`, `dash`, `degree`) into 3 BAM bitplanes (`weight 1, 2, 4`) per COM pair and merging consecutive identical `(ss0, ss1)` pairs.

- [ ] **Step 4: Run host unit tests to verify they pass**

Run: `cc -Wall -Wextra -Werror firmware/stc8g1k17/tests/test_stc_logic.c firmware/stc8g1k17/src/protocol.c firmware/stc8g1k17/src/display_map.c -o /tmp/test_stc_logic && /tmp/test_stc_logic`
Expected: PASS for protocol, glyphs, `IS_WIRE`, and BAM collapse tests.

- [ ] **Step 5: Commit**

```bash
git add firmware/stc8g1k17/src/display_map.h firmware/stc8g1k17/src/display_map.c firmware/stc8g1k17/tests/test_stc_logic.c
git commit -m "feat(stc8g1k17): add AiP33628 display map, glyphs, and 3-bit BAM renderer"
```

---

### Task 3: STC8G1K17 8051 Hardware Drivers, Main Loop & Build Setup

**Files:**
- Create: `firmware/stc8g1k17/src/stc8g.h`
- Create: `firmware/stc8g1k17/src/hw_io.h`
- Create: `firmware/stc8g1k17/src/hw_io.c`
- Create: `firmware/stc8g1k17/src/main.c`
- Create: `firmware/stc8g1k17/Makefile`
- Create: `firmware/stc8g1k17/README.md`

**Interfaces:**
- Consumes: `protocol.h`, `display_map.h`
- Produces:
  - `void hw_init(void);`
  - `void hw_set_schedule(const ScanSchedule *next);` (double-buffered swap)
  - `void hw_set_buzzer(uint8_t active, uint8_t passive_tone);`
  - `uint8_t hw_uart_read_byte(uint8_t *out);`
  - `void hw_uart_send_buf(const uint8_t *buf, uint8_t len);`
  - `uint16_t hw_adc_read(uint8_t channel);`
  - `uint8_t hw_read_buttons(void);` (`bit 0 = S1/P3.0`, `bit 1 = S2/P3.1`, active high when pressed)
  - `uint32_t hw_millis(void);`

- [ ] **Step 1: Write `firmware/stc8g1k17/src/stc8g.h` and `firmware/stc8g1k17/Makefile`**

Define exact `STC8G1K17` SFR addresses (using SDCC `__sfr` / `__sbit`, verifying `P1`, `P3`, `P5`, `P1M0/1`, `P3M0/1`, `P5M0/1`, `AUXR`, `INTCLKO`, `AUXINTIF`, `T2H/T2L`, `IE2`, `IP/IPH`, `ADC_CONTR/ADC_RES/ADC_RESL`, `P_SW2` for `EAXFR` if needed) and create `Makefile` with targets `all` (`sdcc --model-small --opt-code-speed`), `test` (host `cc`), and `flash` (`stcgal -P stc8 -t 24000`).

- [ ] **Step 2: Implement `firmware/stc8g1k17/src/hw_io.h` and `firmware/stc8g1k17/src/hw_io.c`**

Implement:
- `24.000 MHz` timer setups:
  - `Timer0` (1T mode, priority high): triggered by `INT2` falling edge (`P3.6` start bit) at half-bit (`52 µs` = 1248 ticks), then reloads `104.17 µs` (`2500` ticks) for 8 data bits + stop bit into a 32-byte RX ring buffer.
  - `Timer1` (1T mode, 80 µs auto-reload = 1920 ticks): steps through active `ScanSchedule`, clocks both AiP33628 buses (`CLK/DATA` on `P3.5/P5.4` and `CLK_1/DATA_1` on `P1.0/P1.1`), increments `g_ms` every 12/13 ticks (accurate 1 ms accumulator via `+80 µs` sub-ms counter), and toggles `P3.2` when `g_passive_tone_on` (~2.5 kHz, every 2 ticks = 160 µs half-period? Wait: 1/(2×200µs)=2.5kHz -> toggle every 2 or 3 ticks: 3 ticks = 240 µs -> 2.08 kHz, 2 ticks = 160 µs -> 3.125 kHz; 3 ticks = **2.08 kHz** is loud and crisp on 12mm magnetic buzzers!).
  - `Timer2` (1T mode, `9600 Hz` = 2500 ticks): non-blocking TX state machine driving `P3.7` from a 16-byte TX queue.
- `hw_adc_read(channel)`: reads `ADC6` (`P1.6`) or `ADC7` (`P1.7`) with `ADC_POWER | ADC_START` and right-aligned 10-bit result.
- Note on shared `P5.4` / AiP33628 timing: wait `300 µs` after power-up before first frame (`docs/aip33628-protocol.md` requires 200 µs POR delay).

- [ ] **Step 3: Implement `firmware/stc8g1k17/src/main.c` and `firmware/stc8g1k17/README.md`**

Implement main loop:
- Boot default `"----"` (`IS = 5`, warm amber `rgb = {7, 3, 0}`), buzzer OFF.
- Process RX bytes via `hu058_rx_push`: on valid frame, update `Hu058AlarmState.active_alarm_seq`, render `ScanSchedule`, swap buffer, reset 10 s watchdog timer.
- Every 10 ms: debounce `S1`/`S2` (30 ms stability). On rising press edge, call `hu058_alarm_on_button_press` and immediately transmit a status frame.
- Every 50 ms: sample `ADC6` and `ADC7` into 8-sample rolling averages.
- Every 20 ms: update buzzer cadence (`200 ms ON, 150 ms OFF, 200 ms ON, 650 ms OFF` when `pattern == 1`, steady when `pattern == 2`, muted if `rx_age > 10000 ms` or `!hu058_alarm_should_ring`).
- Every 2000 ms (or immediately on button change): build & send 10-byte status frame.
- Write `firmware/stc8g1k17/README.md` documenting `sdcc` installation, `stcgal` flashing over header `P3` (`+5V`, `GND`, `S2/TXD`, `S1/RXD`), and cold-power-cycle handshake.

- [ ] **Step 4: Run `make test` and check `sdcc` compilation (install `sdcc` via brew if missing, or verify C syntax/compilation if user installs later — check availability first)**

Run: `make -C firmware/stc8g1k17 test && (which sdcc && make -C firmware/stc8g1k17 || echo "sdcc not installed")`
Expected: `make test` PASS; if `sdcc` is installed, `build/hu058_stc8g.ihx` compiles with 0 errors and fits within 17 KB flash / 256 B IRAM.

- [ ] **Step 5: Commit**

```bash
git add firmware/stc8g1k17/
git commit -m "feat(stc8g1k17): add 8051 hardware drivers, main loop, and build docs"
```

---

### Task 4: ESPHome `hu058_uart_bridge` Component & Python Protocol Tests

**Files:**
- Create: `firmware/esphome-esp01s/components/hu058_uart_bridge/__init__.py`
- Create: `firmware/esphome-esp01s/components/hu058_uart_bridge/light.py`
- Create: `firmware/esphome-esp01s/components/hu058_uart_bridge/hu058_uart_bridge.h`
- Create: `firmware/esphome-esp01s/components/hu058_uart_bridge/hu058_uart_bridge.cpp`
- Test: `firmware/esphome-esp01s/tests/test_bridge_protocol.py`

**Interfaces:**
- Consumes: UART protocol & NTC/LDR specs from `docs/superpowers/specs/2026-12-23-stc8g1k17-esp01s-esphome-design.md`
- Produces:
  - ESPHome component `hu058_uart_bridge::Hu058UartBridge` + light `hu058_uart_bridge::Hu058BridgeLight`
  - Methods exposed for YAML lambdas/actions:
    - `set_twelve_hour(bool)`
    - `set_blink_colon(bool)`
    - `set_online(bool)`
    - `set_digit_color(int digit, float r, float g, float b)`
    - `clear_digit_colors()`
    - `lamp_test(uint32_t duration_ms)`
    - `set_alarm_enabled(bool)` / `set_alarm_hour(int)` / `set_alarm_minute(int)` / `set_alarm_ringing(bool)` / `set_buzzer_passive(bool)`
    - `register_button1(binary_sensor::BinarySensor *)` / `register_button2(binary_sensor::BinarySensor *)`
    - `register_temperature_sensor(sensor::Sensor *)` / `register_light_sensor(sensor::Sensor *)`
    - `add_alarm_ringing_callback(std::function<void(bool)> cb)` (syncs HA `switch.wifi_clock_alarm_ringing` when scheduled alarm triggers, times out, or is silenced by a physical button)

- [ ] **Step 1: Write `firmware/esphome-esp01s/tests/test_bridge_protocol.py` testing CRC-8, 24-byte TX encoding, 10-byte RX decoding with noise, 12h/24h formatting, and NTC/LDR edge cases (`0` and `1023`)**

Write Python tests verifying:
1. Exact CRC-8/MAXIM match with the C implementation (cross-check against `/tmp/test_stc_logic` or known vectors).
2. 12-hour formatting: `00:05` -> `"1205"` with `AM=1`, `12:00` -> `"1200"` with `AM=0`, `13:05` -> `" 105"` with `AM=0`, `23:59` in 24h -> `"2359"` with `AM=0`.
3. NTC conversion from 10-bit ADC (`R_pullup = 10000`, `R0 = 10000`, `Beta = 3950`): `adc = 512` -> `~25.0 °C`; `adc = 0` or `adc >= 1023` -> `math.isnan(...)` (never crashes).
4. LDR conversion: `adc = 0` -> `100.0%`, `adc = 1023` -> `0.0%` (clamped `0..100%`).

- [ ] **Step 2: Run the Python test script to verify it fails before component/helper creation**

Run: `python3 -m unittest firmware/esphome-esp01s/tests/test_bridge_protocol.py`
Expected: FAIL (helper/reference module or parsing logic not created yet).

- [ ] **Step 3: Implement `firmware/esphome-esp01s/components/hu058_uart_bridge/` (`__init__.py`, `light.py`, `hu058_uart_bridge.h`, `hu058_uart_bridge.cpp`)**

Implement:
- `ESP_PLATFORMS = [PLATFORM_ESP8266, PLATFORM_ESP32]` in `__init__.py` (so `esp01_1m` works seamlessly), `DEPENDENCIES = ["uart"]`, with optional entity references wired in `__init__.py` schema (`uart_id`, `time_id`, `button1_id`, `button2_id`, `temperature_id`, `light_level_id`, `max_current`, `twelve_hour`, `blink_colon`, `ntc_beta`, `ntc_r0`, `alarm_timeout_ms`).
- In C++:
  - Gamma-mapped perceived brightness: `IS` `0..15` (capped by `max_current_`) + 3-bit `0..7` R/G/B per digit (with per-digit overrides when set).
  - Alarm scheduler: checks `time_->now()` once per second; triggers when `alarm_enabled_ && t.hour == alarm_hour_ && t.minute == alarm_minute_` AND `(t.hour * 60 + t.minute) != last_triggered_hhmm_`, allocating a new `alarm_seq_` (`1..255`), recording `alarm_started_ms_`, and invoking `alarm_ringing_callbacks_(true)`. Automatically stops after `alarm_timeout_ms_` (default 300000 ms = 5 min), or immediately when incoming status frame reports `silenced_seq == alarm_seq_`, invoking `alarm_ringing_callbacks_(false)`.
  - TX every state change or `2000 ms`; RX stream parser handles arbitrary leading noise before `0x55 0xAA` and CRC-8 check; NTC Steinhart-Hart Beta equation guarded for `adc <= 0 || adc >= 1023`; LDR `% = 100.0f * (1023.0f - adc) / 1023.0f`.
  - Also provide a small pure-Python mirror/helper in `tests/test_bridge_protocol.py` (or `protocol_spec.py`) and cross-verify against C `protocol.c` compiled on host via `ctypes` or subprocess!

- [ ] **Step 4: Run `test_bridge_protocol.py` (including cross-check against C `protocol.c`)**

Run: `python3 -m unittest -v firmware/esphome-esp01s/tests/test_bridge_protocol.py`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add firmware/esphome-esp01s/components/ firmware/esphome-esp01s/tests/
git commit -m "feat(esp01s): add hu058_uart_bridge ESPHome component and protocol tests"
```

---

### Task 5: ESPHome `esp01_1m` Configuration, Docs & Full Verification

**Files:**
- Create: `firmware/esphome-esp01s/clock.yaml`
- Create: `firmware/esphome-esp01s/secrets.yaml.example`
- Create: `firmware/esphome-esp01s/README.md`

**Interfaces:**
- Consumes: `hu058_uart_bridge` component from Task 4
- Produces: Ready-to-flash `clock.yaml` for `esp01_1m` and complete Mac commissioning guide

- [ ] **Step 1: Create `firmware/esphome-esp01s/secrets.yaml.example` and `firmware/esphome-esp01s/clock.yaml`**

Configure:
- `esp8266: board: esp01_1m`
- `logger: baud_rate: 0`
- `uart: id: uart_bus, tx_pin: GPIO2, rx_pin: GPIO3, baud_rate: 9600`
- `api:` with encryption key + actions `set_digit_color`, `clear_digit_colors`, `lamp_test`
- `ota:` + `wifi:` (`ap:` fallback + `on_connect`/`on_disconnect` -> `set_online`) + `captive_portal:`
- `time:` (`homeassistant` without timezone + `sntp` with `!secret timezone`)
- `hu058_uart_bridge`, `light` (`Display`), `switch` (`12 Hour Time`, `Blink Colon`, `Alarm Enabled`, `Alarm Ringing`), `number` (`Alarm Hour`, `Alarm Minute`), `select` (`Buzzer Mode`: `Active (DC)` / `Passive (Tone)`), `binary_sensor` (`Button 1`, `Button 2`), `sensor` (`Temperature` °C, `Light Level` % with moving-average/throttle filters), `button` (`Lamp Test`).

- [ ] **Step 2: Create `firmware/esphome-esp01s/README.md`**

Document:
- Required hardware (USB-UART 5V adapter + ESP-01S USB programmer)
- Step 1: Compiling & flashing `STC8G1K17` via `P3` (`+5V`, `GND`, `S2/TXD`, `S1/RXD`)
- Step 2: Flashing `ESP-01S` over USB adapter + OTA updates thereafter (and keeping `UART0` disabled)
- Step 3: Home Assistant entities, alarm setup, and NTC/LDR calibration hints (`ntc_beta`, `ntc_r0`, `filters: offset`)

- [ ] **Step 3: Verify `clock.yaml` compilation with `esphome` (if installed) and re-run all host tests**

Run: `make -C firmware/stc8g1k17 test && python3 -m unittest -v firmware/esphome-esp01s/tests/test_bridge_protocol.py`
And check `esphome compile firmware/esphome-esp01s/clock.yaml` (using a temporary `secrets.yaml` if `esphome` is available, removing temporary `secrets.yaml` afterwards).

- [ ] **Step 4: Commit**

```bash
git add firmware/esphome-esp01s/clock.yaml firmware/esphome-esp01s/secrets.yaml.example firmware/esphome-esp01s/README.md
git commit -m "feat(esp01s): add esp01_1m ESPHome config, secrets example, and setup docs"
```
