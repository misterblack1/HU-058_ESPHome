# Flashing Guide for HU-058D (`STC8G1K17` + `ESP-01S`) on macOS

This step-by-step guide covers flashing both stock chips on an unmodified **HU-058D** clock using:
- An **FT232RL USB–UART adapter** (jumper set to **5V**)
- An **ESP-01 Link V1 CH340 USB programmer**

> **Warning:**
> - The factory firmware inside the `STC8G1K17` cannot be read back or backed up (the STC ISP protocol has no read command). Flashing overwrites the stock firmware permanently.
> - **ESP-01S removal & case fit:** To flash the `ESP-01S` over USB, you must remove it from the clock PCB (`TXD`/`IO0` are not exposed on the board). Flash the `ESP-01S` **before soldering** it in, or desolder it if it is already soldered directly. Using a 2×4 pin-header socket (`P5`) makes removal easy, **but the stock HU-058D case cannot close over a socketed `ESP-01S`**—so either solder the `ESP-01S` permanently after flashing it (using Wi-Fi OTA for future updates) or cut a clearance opening in the back of the case.

---

## Prerequisites on macOS

```zsh
brew install sdcc
uv tool install stcgal
```

*(ESPHome is installed inside a local `.venv` under `firmware/esphome-esp01s/` in Step 2.)*

---

## Step 1: Build and Flash `STC8G1K17` (`FT232RL`)

### Prepare the Board
1. **Unplug** the clock's Micro-USB power cable (`USB1`).
2. **Remove** the `ESP-01S` module from socket `P5`.
3. Set the voltage jumper on your **`FT232RL`** adapter to **`5V`** (not `3.3V`).
4. Do **not** press the front-panel buttons (`SW1`/`SW2`) while flashing—they short the ISP lines to `GND`.

### Header `P3` Wiring
Reading left to right on the HU-058D PCB, the 4-pin header `P3` is labeled **`RXD`, `TXD`, `GND`, `VCC`**:

| `P3` pin (L → R) | `STC8G1K17` pin | `FT232RL` (`5V`) |
| --- | --- | --- |
| **1. `RXD`** | `P3.0 / S1` (pin 9) | **`TXD`** |
| **2. `TXD`** | `P3.1 / S2` (pin 10) | **`RXD`** |
| **3. `GND`** | `GND` (pin 8) | **`GND`** *(leave DISCONNECTED until prompted!)* |
| **4. `VCC`** | `+5V` (pin 6) | **`VCC` (`5V`)** |

> **Why leave `GND` disconnected instead of `VCC`?**
> When `GND` is connected with `VCC` unplugged, the idle-high (`+5V`) `TXD` line from the `FT232RL` parasitically powers the MCU through `P3.0`'s ESD clamping diode. The clock boots its existing firmware before `stcgal` starts and misses the ISP bootloader. Leaving **`GND`** disconnected keeps the circuit open (display completely dark) until you attach ground for a clean `0V → 5V` cold boot.

### Compile and Flash
1. Connect **`P3 RXD` ↔ `FT232RL TXD`**, **`P3 TXD` ↔ `FT232RL RXD`**, and **`P3 VCC` ↔ `FT232RL 5V`**. Keep **`GND` disconnected**.
2. Build the firmware and find your `FT232RL` serial device:
   ```zsh
   make -C firmware/stc8g1k17 test
   make -C firmware/stc8g1k17
   ls /dev/cu.usbserial-*
   ```
3. Run `stcgal` with **`-P stc8g`** (`-P auto` defaults to `PARITY_NONE`, whereas `STC8G1K17` requires `PARITY_EVEN`):
   ```zsh
   make -C firmware/stc8g1k17 flash PORT=/dev/cu.usbserial-XXXXXXXX
   ```
   *(Or directly: `stcgal -P stc8g -t 24000 -p /dev/cu.usbserial-XXXXXXXX firmware/stc8g1k17/build/hu058_stc8g.ihx`)*
4. When `stcgal` prints **`Waiting for MCU, please cycle power:`**, firmly plug **`GND`** onto `P3 GND`.
   - If the display starts running LEDs instead of programming (missed bootloader window), leave `stcgal` running, unplug `GND` for 1–2 seconds until dark, and plug `GND` back in.
5. Once `stcgal` prints **`Disconnected!`**, disconnect all wires from `P3` and power the clock via Micro-USB (`USB1`). Without an `ESP-01S`, the display should immediately show **`----`** in warm amber.

### UART Troubleshooting (`PARITY_EVEN`)
- **Adapter loopback test** (`FT232RL` disconnected from clock, `TXD` shorted to `RXD` on `FT232RL`) — should print `RX: 7f 7f ...`:
  ```zsh
  ~/.local/share/uv/tools/stcgal/bin/python3 -c '
  import serial, time
  s = serial.Serial("/dev/cu.usbserial-XXXXXXXX", 2400, parity=serial.PARITY_EVEN, timeout=0.05)
  for _ in range(20):
      s.write(b"\x7f" * 8)
      d = s.read(64)
      if d: print("RX:", d.hex(" "))
      time.sleep(0.05)
  '
  ```
- **Raw `STC8G1K17` bootloader check** (`RXD`/`TXD`/`VCC` wired to `P3`, attach `GND` after starting) — a valid response starts with `46 b9 68 ...`:
  ```zsh
  ~/.local/share/uv/tools/stcgal/bin/python3 -c '
  import serial, time
  s = serial.Serial("/dev/cu.usbserial-XXXXXXXX", 2400, parity=serial.PARITY_EVEN, timeout=0.05)
  print("Connect GND now (waiting 10s)...")
  t0 = time.time()
  while time.time() - t0 < 10:
      s.write(b"\x7f" * 8)
      d = s.read(64)
      if d: print("RX:", d.hex(" "))
      time.sleep(0.01)
  '
  ```

---

## Step 2: Build and Flash `ESP-01S` (`ESP-01 Link V1 CH340`)

1. **Insert `ESP-01S` into the `Link V1 CH340` adapter:**
   - Orient the PCB antenna inward over the adapter board (matching the PCB outline).
   - Enable bootloader mode (`GPIO0` pulled to `GND` at power-on): set the switch to **`PROG`** (or hold `FLASH` while plugging into USB; if your adapter has no switch or button, momentarily bridge `IO0` to `GND` as you plug in USB).
2. **Set up ESPHome and `secrets.yaml`:**
   ```zsh
   cd firmware/esphome-esp01s
   uv venv -p 3.12 .venv
   source .venv/bin/activate
   uv pip install esphome

   cp secrets.yaml.example secrets.yaml
   python3 -c "import base64,os;print(base64.b64encode(os.urandom(32)).decode())"
   ```
   Fill in `secrets.yaml`:
   - `wifi_ssid` and `wifi_password` (2.4 GHz Wi-Fi)
   - `ap_password` (password for the fallback `"WiFi Clock Setup"` hotspot if Wi-Fi fails, >= 8 chars)
   - `ota_password` (password protecting future wireless OTA updates)
   - `api_key` (the 32-byte base64 key generated above)
   - `timezone` (fallback timezone, e.g. `"Europe/Warsaw"`)
3. **Flash over USB:**
   ```zsh
   esphome run clock.yaml
   ```
   Select the `CH340` serial port when prompted.

---

## Step 3: Reassemble, Adopt in Home Assistant & OTA Updates

1. Unplug the USB adapter, remove `ESP-01S`, and seat it back into socket **`P5`** on the HU-058D PCB (matching the PCB outline).
2. Disconnect any wires from `P3` and power the clock via its Micro-USB port (`USB1`).
3. In Home Assistant, go to **Settings → Devices & services**, select the discovered **`WiFi Clock`** (`ESPHome`) device, and enter `api_key` from `secrets.yaml`.
   - If mDNS discovery does not appear (e.g., across VLANs), click **+ Add integration → ESPHome**, enter `wifi-clock.local` (or the clock's IP) on port `6053`, and paste `api_key`.
   - If the clock cannot join your Wi-Fi, connect to the `"WiFi Clock Setup"` hotspot with `ap_password` and configure Wi-Fi at `192.168.4.1`.
4. Push future updates wirelessly over Wi-Fi:
   ```zsh
   cd firmware/esphome-esp01s
   source .venv/bin/activate
   esphome run clock.yaml --device wifi-clock.local
   ```
5. **Keep `logger: baud_rate: 0` in `clock.yaml`** — `GPIO3` (`U0RX`) receives status frames from `STC8G1K17`; view logs over Wi-Fi with `esphome logs clock.yaml --device wifi-clock.local`.
