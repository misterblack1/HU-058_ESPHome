# Instrukcja programowania HU-058D (`STC8G1K17` + `ESP-01S`) na macOS

Ten plik opisuje sprawdzony w praktyce sposób wgrania obu firmware'ów na fabryczne układy zegara **HU-058D** przy użyciu:
- konwertera **USB–UART `FT232RL`** (ustawionego na **5V**),
- adaptera **USB `ESP-01 Link V1 CH340`**.

> **Uwaga:** Oryginalnego wsadu z układu `STC8G1K17` nie da się zgrać (brak komendy odczytu w protokole STC ISP). Wgranie nowego programu nieodwracalnie nadpisuje fabryczne oprogramowanie tego układu.

---

## Wymagane narzędzia na Macu

```zsh
brew install sdcc
uv tool install stcgal
```

*(ESPHome instalujemy lokalnie w `.venv` w katalogu `firmware/esphome-esp01s/` w Kroku 2).*

---

## Krok 1: Kompilacja i wgranie `STC8G1K17` (konwerter `FT232RL`)

### Przygotowanie płytki
1. **Odłącz** zasilanie Micro-USB zegara (`USB1`).
2. **Wyjmij** moduł `ESP-01S` z gniazda `P5`.
3. Na konwerterze **`FT232RL`** ustaw zworkę napięcia na **`5V`** (nie `3.3V`).
4. Podczas wgrywania **nie naciskaj przycisków** na obudowie (`SW1`/`SW2`).

### Połączenie przewodów do złącza `P3`
Patrząc na płytkę HU-058D **od lewej do prawej**, styki złącza `P3` mają układ: **`RXD`, `TXD`, `GND`, `VCC`**:

| Pin `P3` (od lewej) | Układ `STC8G1K17` | Pin na `FT232RL` (`5V`) |
| --- | --- | --- |
| **1. `RXD`** | `P3.0 / S1` (pin 9) | **`TXD`** |
| **2. `TXD`** | `P3.1 / S2` (pin 10) | **`RXD`** |
| **3. `GND`** | `GND` (pin 8) | **`GND`** *(zostaw ODŁĄCZONE do chwili komunikatu!)* |
| **4. `VCC`** | `+5V` (pin 6) | **`VCC` (5V)** |

> **Dlaczego `GND` odłączamy zamiast `VCC`?**
> Gdy `GND` jest podpięte, a `VCC` odłączone, stan wysoki (`+5V`) na linii `TXD` konwertera `FT232RL` zasila układ pasożytniczo przez diodę zabezpieczającą na pinie `P3.0`. Zegar uruchamia wtedy stary program jeszcze przed startem `stcgal` i nie wchodzi w bootloader. Odłączenie **`GND`** odcina obwód (ekran jest całkowicie ciemny) aż do chwili podpięcia masy.

### Kompilacja i flashowanie
1. Podepnij **`RXD` (`P3`) ↔ `TXD` (`FT232RL`)**, **`TXD` (`P3`) ↔ `RXD` (`FT232RL`)** oraz **`VCC` (`P3`) ↔ `VCC 5V` (`FT232RL`)**. Przewód **`GND` trzymaj odłączony**.
2. Zbuduj wsad i sprawdź port `FT232RL`:
   ```zsh
   make -C firmware/stc8g1k17 test
   make -C firmware/stc8g1k17
   ls /dev/cu.usbserial-*
   ```
3. Uruchom `stcgal` (obowiązkowo **`-P stc8g`**, ponieważ `-P auto` używa `PARITY_NONE`, a `STC8G1K17` wymaga `PARITY_EVEN`):
   ```zsh
   make -C firmware/stc8g1k17 flash PORT=/dev/cu.usbserial-XXXXXXXX
   ```
   *(Lub bezpośrednio: `stcgal -P stc8g -t 24000 -p /dev/cu.usbserial-XXXXXXXX firmware/stc8g1k17/build/hu058_stc8g.ihx`)*
4. Gdy pojawi się **`Waiting for MCU, please cycle power:`**, szybkim, pewnym ruchem podłącz **`GND`** do pinu `GND` na `P3`.
   - Jeśli wyświetlacz zacznie migać diodami (okno bootloadera minęło), nie przerywaj `stcgal` — odepnij `GND` na 1–2 sekundy i wepnij je ponownie.
5. Po komunikacie **`Disconnected!`** odłącz wszystkie przewody od `P3` i podłącz zwykłe zasilanie zegara kablem Micro-USB (`USB1`). Wyświetlacz powinien pokazać bursztynowe **`----`**.

### Szybka diagnostyka UART (gdyby `stcgal` nie reagował)
- **Test pętli na samym `FT232RL`** (zegar odłączony, pin `TXD` zwarty z `RXD` na `FT232RL`) — powinno sypać `RX: 7f 7f ...`:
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
- **Test odpowiedzi `STC8G1K17`** (`RXD`/`TXD`/`VCC` podpięte do `P3`, `GND` dopinane w trakcie) — poprawna odpowiedź zaczyna się od `46 b9 68 ...`:
  ```zsh
  ~/.local/share/uv/tools/stcgal/bin/python3 -c '
  import serial, time
  s = serial.Serial("/dev/cu.usbserial-XXXXXXXX", 2400, parity=serial.PARITY_EVEN, timeout=0.05)
  print("Podlacz teraz GND (czekam 10s)...")
  t0 = time.time()
  while time.time() - t0 < 10:
      s.write(b"\x7f" * 8)
      d = s.read(64)
      if d: print("RX:", d.hex(" "))
      time.sleep(0.01)
  '
  ```

---

## Krok 2: Kompilacja i wgranie `ESP-01S` (adapter `ESP-01 Link V1 CH340`)

1. **Włóż `ESP-01S` do adaptera `Link V1 CH340`:**
   - Antena PCB na module `ESP-01S` musi być skierowana **do wewnątrz nad płytkę adaptera** (zgodnie z obrysem na PCB).
   - Włącz tryb programowania (`GPIO0` zwarte do `GND` przy starcie): ustaw przełącznik na **`PROG`** (lub przytrzymaj przycisk `FLASH` przy podłączaniu do USB; w wersji bez przełącznika zewrzyj tymczasowo `IO0` do `GND` podczas podpinania USB).
2. **Skonfiguruj środowisko ESPHome i `secrets.yaml`:**
   ```zsh
   cd firmware/esphome-esp01s
   uv venv -p 3.12 .venv
   source .venv/bin/activate
   uv pip install esphome

   cp secrets.yaml.example secrets.yaml
   python3 -c "import base64,os;print(base64.b64encode(os.urandom(32)).decode())"
   ```
   Wpisz w `secrets.yaml`: `wifi_ssid`, `wifi_password`, `ap_password`, `ota_password`, wygenerowany `api_key` oraz `timezone` (np. `"Europe/Warsaw"`).
3. **Wgraj firmware po USB:**
   ```zsh
   esphome run clock.yaml
   ```
   Wybierz port USB adaptera `CH340`.

---

## Krok 3: Uruchomienie i aktualizacje OTA

1. Odłącz zasilanie, wyjmij `ESP-01S` z adaptera `CH340` i wsuń go w gniazdo **`P5`** na zegarze HU-058D (zgodnie z obrysem na płytce).
2. Podłącz zegar kablem **Micro-USB (`USB1`)**.
3. Dodaj odkryte urządzenie w Home Assistant (**Ustawienia → Urządzenia oraz usługi**) używając `api_key` z `secrets.yaml`.
4. Kolejne zmiany w `clock.yaml` wgrywasz już bezprzewodowo po Wi-Fi:
   ```zsh
   cd firmware/esphome-esp01s
   source .venv/bin/activate
   esphome run clock.yaml --device wifi-clock.local
   ```
5. **Nie usuwaj `logger: baud_rate: 0` z `clock.yaml`** — `GPIO3` (`U0RX`) służy do odbioru ramek z `STC8G1K17`, a logi są dostępne bezprzewodowo przez `esphome logs clock.yaml --device wifi-clock.local`.
