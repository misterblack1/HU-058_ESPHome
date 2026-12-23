import ctypes
import math
import os
import subprocess
import sys
import tempfile
import unittest

TESTS_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(TESTS_DIR, "..", "..", ".."))
PROTOCOL_C = os.path.join(REPO_ROOT, "firmware", "stc8g1k17", "src", "protocol.c")
PROTOCOL_INC = os.path.join(REPO_ROOT, "firmware", "stc8g1k17", "src")

if TESTS_DIR not in sys.path:
    sys.path.insert(0, TESTS_DIR)

import protocol_spec  # noqa: E402


class _CHu058Cmd(ctypes.Structure):
    _fields_ = [
        ("digits", ctypes.c_uint8 * 4),
        ("annunciators", ctypes.c_uint8),
        ("brightness", ctypes.c_uint8),
        ("display_on", ctypes.c_uint8),
        ("rgb", (ctypes.c_uint8 * 3) * 4),
        ("buzzer_pattern", ctypes.c_uint8),
        ("buzzer_passive", ctypes.c_uint8),
        ("alarm_seq", ctypes.c_uint8),
    ]


class _CHu058RxParser(ctypes.Structure):
    _fields_ = [
        ("state", ctypes.c_uint8),
        ("idx", ctypes.c_uint8),
        ("buf", ctypes.c_uint8 * 24),
    ]


class TestBridgeProtocol(unittest.TestCase):
    _tmpdir = None
    _lib = None

    @classmethod
    def setUpClass(cls):
        cls._tmpdir = tempfile.TemporaryDirectory()
        lib_ext = ".dylib" if sys.platform == "darwin" else ".so"
        lib_path = os.path.join(cls._tmpdir.name, f"libhu058_protocol{lib_ext}")
        subprocess.run(
            [
                "cc",
                "-shared",
                "-fPIC",
                "-O2",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{PROTOCOL_INC}",
                PROTOCOL_C,
                "-o",
                lib_path,
            ],
            check=True,
        )
        cls._lib = ctypes.CDLL(lib_path)
        cls._lib.hu058_crc8.argtypes = [ctypes.c_char_p, ctypes.c_uint8]
        cls._lib.hu058_crc8.restype = ctypes.c_uint8
        cls._lib.hu058_rx_init.argtypes = [ctypes.POINTER(_CHu058RxParser)]
        cls._lib.hu058_rx_init.restype = None
        cls._lib.hu058_rx_push.argtypes = [
            ctypes.POINTER(_CHu058RxParser),
            ctypes.c_uint8,
            ctypes.POINTER(_CHu058Cmd),
        ]
        cls._lib.hu058_rx_push.restype = ctypes.c_uint8
        cls._lib.hu058_build_status_frame.argtypes = [
            ctypes.c_char_p,
            ctypes.c_uint8,
            ctypes.c_uint8,
            ctypes.c_uint16,
            ctypes.c_uint16,
        ]
        cls._lib.hu058_build_status_frame.restype = None

    @classmethod
    def tearDownClass(cls):
        cls._lib = None
        if cls._tmpdir is not None:
            cls._tmpdir.cleanup()
            cls._tmpdir = None

    def test_crc8_matches_known_vectors_and_c_impl(self):
        # Standard CRC-8/MAXIM check value for "123456789" is 0xA1.
        self.assertEqual(protocol_spec.crc8_maxim(b"123456789"), 0xA1)
        samples = [
            b"",
            b"\x00",
            b"\xFF",
            b"123456789",
            bytes(range(21)),
            b"\x02\x03\x2A\x00\x02\xFF\x03",
        ]
        for data in samples:
            c_crc = self._lib.hu058_crc8(data, len(data))
            py_crc = protocol_spec.crc8_maxim(data)
            self.assertEqual(py_crc, c_crc, f"CRC mismatch for {data.hex()}")

    def test_tx_cmd_frame_24_bytes_accepted_by_c_parser(self):
        rgb = [(7, 3, 0), (1, 5, 7), (0, 7, 2), (4, 4, 4)]
        frame = protocol_spec.encode_cmd_frame(
            digits="1205",
            annunciators=0x07,  # colon_up | colon_lo | AM
            brightness=11,
            display_on=True,
            rgb=rgb,
            buzzer_pattern=1,
            buzzer_passive=True,
            alarm_seq=42,
        )
        self.assertEqual(len(frame), 24)
        self.assertEqual(frame[0:3], b"\xAA\x55\x01")
        self.assertEqual(frame[23], self._lib.hu058_crc8(frame[2:23], 21))

        parser = _CHu058RxParser()
        cmd = _CHu058Cmd()
        self._lib.hu058_rx_init(ctypes.byref(parser))
        decoded = 0
        for b in b"\x00\xAA\xAA" + frame:
            decoded += self._lib.hu058_rx_push(
                ctypes.byref(parser), b, ctypes.byref(cmd)
            )
        self.assertEqual(decoded, 1)
        self.assertEqual(bytes(cmd.digits), b"1205")
        self.assertEqual(cmd.annunciators, 0x07)
        self.assertEqual(cmd.brightness, 11)
        self.assertEqual(cmd.display_on, 1)
        for d in range(4):
            self.assertEqual(tuple(cmd.rgb[d]), rgb[d])
        self.assertEqual(cmd.buzzer_pattern, 1)
        self.assertEqual(cmd.buzzer_passive, 1)
        self.assertEqual(cmd.alarm_seq, 42)

    def test_tx_cmd_frame_clamps_fields_and_display_off(self):
        frame = protocol_spec.encode_cmd_frame(
            digits=" 1",  # short string pads with spaces
            annunciators=0x1F,
            brightness=99,
            display_on=False,
            rgb=[(9, 0, 7)] * 4,
            buzzer_pattern=7,
            buzzer_passive=False,
            alarm_seq=255,
        )
        self.assertEqual(frame[3:7], b" 1  ")
        self.assertEqual(frame[8], 0x0F)  # display_on bit 7 clear, IS clamped to 15
        self.assertEqual(frame[9:12], bytes([7, 0, 7]))
        self.assertEqual(frame[21], 0x03)  # pattern masked to 2 bits, passive=0
        self.assertEqual(frame[22], 255)

    def test_rx_status_frame_matches_c_builder_with_noise(self):
        out = ctypes.create_string_buffer(10)
        self._lib.hu058_build_status_frame(out, 0x03, 17, 512, 1020)
        valid_frame = out.raw
        self.assertEqual(valid_frame[0:3], b"\x55\xAA\x02")

        bad_crc = bytearray(valid_frame)
        bad_crc[9] ^= 0x55
        bad_type = bytearray(valid_frame)
        bad_type[2] = 0x99
        bad_type[9] = protocol_spec.crc8_maxim(bytes(bad_type[2:9]))

        stream = (
            b"\x12\x34\x55\x55\x00"  # leading noise with repeated 0x55
            + bytes(bad_crc)  # corrupted CRC ignored
            + b"\x55\xAA\x55\xAA\x02"  # false header before real header
            + valid_frame[3:]  # remainder of real frame after 0x55 0xAA 0x02
            + bytes(bad_type)  # wrong frame type ignored
            + b"\x55\x55"
            + valid_frame  # second valid frame after repeated 0x55
        )
        parser = protocol_spec.StatusRxParser()
        frames = []
        for byte in stream:
            parsed = parser.push(byte)
            if parsed is not None:
                frames.append(parsed)

        self.assertEqual(len(frames), 2)
        for st in frames:
            self.assertEqual(st.buttons, 0x03)
            self.assertEqual(st.button1, True)
            self.assertEqual(st.button2, True)
            self.assertEqual(st.silenced_seq, 17)
            self.assertEqual(st.ntc_adc, 512)
            self.assertEqual(st.ldr_adc, 1020)

    def test_12h_and_24h_time_formatting(self):
        # 00:05 in 12h -> "1205" with AM=1
        digits, annun = protocol_spec.format_time(
            hour=0, minute=5, twelve_hour=True, colon=True, online=True
        )
        self.assertEqual(digits, "1205")
        self.assertEqual(annun & protocol_spec.ANNUN_AM, protocol_spec.ANNUN_AM)
        self.assertEqual(annun & protocol_spec.ANNUN_COLON_UP, protocol_spec.ANNUN_COLON_UP)
        self.assertEqual(annun & protocol_spec.ANNUN_COLON_LO, protocol_spec.ANNUN_COLON_LO)

        # 12:00 in 12h -> "1200" with AM=0
        digits, annun = protocol_spec.format_time(
            hour=12, minute=0, twelve_hour=True, colon=True, online=False
        )
        self.assertEqual(digits, "1200")
        self.assertEqual(annun & protocol_spec.ANNUN_AM, 0)
        self.assertEqual(annun & protocol_spec.ANNUN_COLON_UP, 0)
        self.assertEqual(annun & protocol_spec.ANNUN_COLON_LO, protocol_spec.ANNUN_COLON_LO)

        # 13:05 in 12h -> " 105" with AM=0, colon off
        digits, annun = protocol_spec.format_time(
            hour=13, minute=5, twelve_hour=True, colon=False, online=True
        )
        self.assertEqual(digits, " 105")
        self.assertEqual(annun, 0)

        # 23:59 in 24h -> "2359" with AM=0
        digits, annun = protocol_spec.format_time(
            hour=23, minute=59, twelve_hour=False, colon=True, online=True
        )
        self.assertEqual(digits, "2359")
        self.assertEqual(annun & protocol_spec.ANNUN_AM, 0)

        # 00:05 in 24h -> " 005" with AM=0 (matches aip33628 leading-zero suppression)
        digits, annun = protocol_spec.format_time(
            hour=0, minute=5, twelve_hour=False, colon=True, online=True
        )
        self.assertEqual(digits, " 005")
        self.assertEqual(annun & protocol_spec.ANNUN_AM, 0)

    def test_gamma_brightness_and_3bit_duty_curve(self):
        self.assertEqual(protocol_spec.current_for(0.0), 0)
        self.assertEqual(protocol_spec.current_for(1.0), 15)
        self.assertEqual(protocol_spec.current_for(-0.5), 0)
        self.assertEqual(protocol_spec.current_for(1.5), 15)
        steps = [protocol_spec.current_for(i / 20.0) for i in range(21)]
        self.assertEqual(steps, sorted(steps))

        self.assertEqual(protocol_spec.duty_level_3bit(0.0), 0)
        self.assertEqual(protocol_spec.duty_level_3bit(1.0), 7)
        self.assertEqual(protocol_spec.duty_level_3bit(-1.0), 0)
        self.assertEqual(protocol_spec.duty_level_3bit(2.0), 7)
        self.assertEqual(protocol_spec.duty_level_3bit(0.5), 1)

    def test_ntc_conversion_and_edge_cases(self):
        temp_mid = protocol_spec.ntc_adc_to_celsius(
            512, r_pullup=10000.0, r0=10000.0, beta=3950.0
        )
        self.assertAlmostEqual(temp_mid, 25.0, delta=0.1)

        temp_hot = protocol_spec.ntc_adc_to_celsius(
            300, r_pullup=10000.0, r0=10000.0, beta=3950.0
        )
        temp_cold = protocol_spec.ntc_adc_to_celsius(
            700, r_pullup=10000.0, r0=10000.0, beta=3950.0
        )
        self.assertGreater(temp_hot, temp_mid)
        self.assertGreater(temp_mid, temp_cold)

        for bad_adc in (-1, 0, 1023, 1024):
            self.assertTrue(math.isnan(protocol_spec.ntc_adc_to_celsius(bad_adc)))
        self.assertTrue(math.isnan(protocol_spec.ntc_adc_to_celsius(512, r0=0.0)))
        self.assertTrue(math.isnan(protocol_spec.ntc_adc_to_celsius(512, beta=0.0)))

    def test_ldr_conversion_and_clamping(self):
        self.assertEqual(protocol_spec.ldr_adc_to_percent(0), 100.0)
        self.assertEqual(protocol_spec.ldr_adc_to_percent(1023), 0.0)
        self.assertEqual(protocol_spec.ldr_adc_to_percent(-10), 100.0)
        self.assertEqual(protocol_spec.ldr_adc_to_percent(1500), 0.0)
        self.assertAlmostEqual(protocol_spec.ldr_adc_to_percent(512), 49.95, delta=0.1)


if __name__ == "__main__":
    unittest.main()
