"""Pure-Python mirror of the HU-058 STC8G1K17 <-> ESP-01S UART protocol and math."""

from dataclasses import dataclass
import math
from typing import Iterable, Optional, Sequence, Tuple

CMD_HDR0 = 0xAA
CMD_HDR1 = 0x55
CMD_TYPE = 0x01
CMD_FRAME_LEN = 24

STATUS_HDR0 = 0x55
STATUS_HDR1 = 0xAA
STATUS_TYPE = 0x02
STATUS_FRAME_LEN = 10

ANNUN_COLON_UP = 0x01
ANNUN_COLON_LO = 0x02
ANNUN_AM = 0x04
ANNUN_DASH = 0x08
ANNUN_DEGREE = 0x10

PANEL_GAMMA = 2.8
IS_MA = (25, 51, 76, 101, 126, 152, 177, 202, 227, 253, 278, 303, 328, 354, 379, 404)


def _clamp(value: float, lo: float, hi: float) -> float:
    if value < lo:
        return lo
    if value > hi:
        return hi
    return value


def crc8_maxim(data: bytes) -> int:
    """CRC-8/MAXIM (init 0x00, reflected polynomial 0x8C)."""
    crc = 0x00
    for byte in data:
        crc ^= byte
        for _ in range(8):
            if crc & 0x01:
                crc = ((crc >> 1) ^ 0x8C) & 0xFF
            else:
                crc = (crc >> 1) & 0xFF
    return crc


def current_for(brightness: float) -> int:
    """Map linear slider brightness [0..1] to AiP33628 IS step [0..15]."""
    p_min = (IS_MA[0] / IS_MA[15]) ** (1.0 / PANEL_GAMMA)
    p = p_min + _clamp(brightness, 0.0, 1.0) * (1.0 - p_min)
    want = (p ** PANEL_GAMMA) * IS_MA[15]
    best = 0
    for i in range(1, 16):
        if abs(IS_MA[i] - want) < abs(IS_MA[best] - want):
            best = i
    return best


def duty_level_3bit(component: float) -> int:
    """Gamma-linearize color component [0..1] to 3-bit BAM duty [0..7]."""
    return int(round((_clamp(component, 0.0, 1.0) ** PANEL_GAMMA) * 7.0))


def format_time(
    hour: int,
    minute: int,
    twelve_hour: bool,
    colon: bool,
    online: bool,
) -> Tuple[str, int]:
    """Format HH:MM into 4 ASCII characters and annunciator bitmask."""
    pm = hour >= 12
    display_hour = hour
    if twelve_hour:
        display_hour %= 12
        if display_hour == 0:
            display_hour = 12

    d0 = chr(ord("0") + display_hour // 10) if display_hour >= 10 else " "
    d1 = chr(ord("0") + display_hour % 10)
    d2 = chr(ord("0") + minute // 10)
    d3 = chr(ord("0") + minute % 10)

    annunciators = 0
    if colon:
        if online:
            annunciators |= ANNUN_COLON_UP
        annunciators |= ANNUN_COLON_LO
    if twelve_hour and not pm:
        annunciators |= ANNUN_AM

    return f"{d0}{d1}{d2}{d3}", annunciators


def encode_cmd_frame(
    digits: str,
    annunciators: int,
    brightness: int,
    display_on: bool,
    rgb: Sequence[Iterable[int]],
    buzzer_pattern: int = 0,
    buzzer_passive: bool = False,
    alarm_seq: int = 0,
) -> bytes:
    """Encode a 24-byte ESP-01S -> STC8G1K17 command frame."""
    padded = (digits + "    ")[:4].encode("ascii")
    frame = bytearray(CMD_FRAME_LEN)
    frame[0] = CMD_HDR0
    frame[1] = CMD_HDR1
    frame[2] = CMD_TYPE
    frame[3:7] = padded
    frame[7] = annunciators & 0xFF

    br = max(0, min(15, int(brightness)))
    frame[8] = (0x80 if display_on else 0x00) | br

    for d in range(4):
        channels = list(rgb[d])
        for c in range(3):
            val = max(0, min(7, int(channels[c])))
            frame[9 + d * 3 + c] = val

    frame[21] = (int(buzzer_pattern) & 0x03) | (0x04 if buzzer_passive else 0x00)
    frame[22] = int(alarm_seq) & 0xFF
    frame[23] = crc8_maxim(bytes(frame[2:23]))
    return bytes(frame)


@dataclass(frozen=True)
class StatusFrame:
    buttons: int
    silenced_seq: int
    ntc_adc: int
    ldr_adc: int

    @property
    def button1(self) -> bool:
        return bool(self.buttons & 0x01)

    @property
    def button2(self) -> bool:
        return bool(self.buttons & 0x02)


class StatusRxParser:
    """Streaming parser for 10-byte STC8G1K17 -> ESP-01S status frames."""

    _WAIT_HDR0 = 0
    _WAIT_HDR1 = 1
    _COLLECT = 2

    def __init__(self) -> None:
        self._state = self._WAIT_HDR0
        self._idx = 0
        self._buf = bytearray(STATUS_FRAME_LEN)

    def push(self, byte: int) -> Optional[StatusFrame]:
        b = byte & 0xFF
        if self._state == self._WAIT_HDR0:
            if b == STATUS_HDR0:
                self._buf[0] = b
                self._state = self._WAIT_HDR1
        elif self._state == self._WAIT_HDR1:
            if b == STATUS_HDR1:
                self._buf[1] = b
                self._idx = 2
                self._state = self._COLLECT
            elif b != STATUS_HDR0:
                self._state = self._WAIT_HDR0
        elif self._state == self._COLLECT:
            if self._idx == 2 and b != STATUS_TYPE:
                if b == STATUS_HDR0:
                    self._buf[0] = b
                    self._state = self._WAIT_HDR1
                else:
                    self._state = self._WAIT_HDR0
                self._idx = 0
                return None

            self._buf[self._idx] = b
            self._idx += 1
            if self._idx >= STATUS_FRAME_LEN:
                self._state = self._WAIT_HDR0
                self._idx = 0
                if self._buf[2] == STATUS_TYPE and self._buf[9] == crc8_maxim(
                    bytes(self._buf[2:9])
                ):
                    ntc_adc = self._buf[5] | (self._buf[6] << 8)
                    ldr_adc = self._buf[7] | (self._buf[8] << 8)
                    return StatusFrame(
                        buttons=self._buf[3],
                        silenced_seq=self._buf[4],
                        ntc_adc=ntc_adc,
                        ldr_adc=ldr_adc,
                    )
        else:
            self._state = self._WAIT_HDR0
            self._idx = 0
        return None


def ntc_adc_to_celsius(
    adc: int,
    r_pullup: float = 10000.0,
    r0: float = 10000.0,
    beta: float = 3950.0,
) -> float:
    """Convert 10-bit NTC divider ADC reading to Celsius via Beta equation."""
    if adc <= 0 or adc >= 1023 or r_pullup <= 0.0 or r0 <= 0.0 or beta <= 0.0:
        return math.nan
    r_ntc = r_pullup * float(adc) / (1023.0 - float(adc))
    inv_t = (1.0 / 298.15) + math.log(r_ntc / r0) / beta
    return (1.0 / inv_t) - 273.15


def ldr_adc_to_percent(adc: int) -> float:
    """Convert 10-bit LDR divider ADC reading to ambient light percentage [0..100]."""
    pct = 100.0 * (1023.0 - float(adc)) / 1023.0
    return _clamp(pct, 0.0, 100.0)
