"""Size report: parsers, and the README's memory table against a fresh
measurement (v4.2, W6).

The drift test needs an ARM GCC on PATH. Without one it is skipped and says
so -- it never passes on a number it could not measure.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

from graphify import size_report as sr

ROOT = Path(__file__).resolve().parents[2]

SIZE_SAMPLE = """\
   text\t   data\t    bss\t    dec\t    hex\tfilename
   3251\t      0\t      0\t   3251\t    cb3\tx.o
"""
NM_SAMPLE = """\
00000000 0000013c R probe_SM_Context_t
00000000 00000050 R probe_SM_EventQueue_t
         U SM_Platform_GetTimeMs
"""


class Parsers(unittest.TestCase):
    def test_size_line(self):
        self.assertEqual(sr.parse_size_line(SIZE_SAMPLE), (3251, 0, 0))

    def test_size_line_sums_rows(self):
        two = SIZE_SAMPLE + "   10\t 2\t 3\t 15\t f\ty.o\n"
        self.assertEqual(sr.parse_size_line(two), (3261, 2, 3))

    def test_size_line_empty_raises(self):
        with self.assertRaises(ValueError):
            sr.parse_size_line("text data bss dec hex filename\n")

    def test_nm_sizes_ignore_undefined(self):
        got = sr.parse_nm_sizes(NM_SAMPLE)
        self.assertEqual(got, {"probe_SM_Context_t": 0x13c,
                               "probe_SM_EventQueue_t": 0x50})

    def test_render_has_every_config(self):
        files = {"a.c": {"text": 1, "data": 0, "bss": 0}}
        cfgs = {}
        for key, label, _ in sr.CONFIGS:
            cfgs[key] = {"label": label, "files": files, "context_bytes": 1,
                         "static_ram_bytes": 2, "flash_bytes": 3,
                         "sizeof": {t: 4 for t in sr.PROBE_TYPES}}
        text = sr.render({"toolchain": "t", "flags": "f", "dimensions": "d",
                          "configs": cfgs})
        for _, label, _ in sr.CONFIGS:
            self.assertIn(label, text)


class ReadmeMatchesMeasurement(unittest.TestCase):
    def test_memory_table_is_current(self):
        data = sr.generate(ROOT)
        if data is None:
            self.skipTest("arm-none-eabi-gcc not on PATH: cannot measure")
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        # Flash depends on the compiler version the README table was taken with.
        flash_comparable = "14.3.1" in data["toolchain"]
        for key, label, _ in sr.CONFIGS:
            row = next((ln for ln in readme.splitlines()
                        if ln.startswith(f"| {label} |")), None)
            self.assertIsNotNone(row, f"README memory table lacks row {label!r}")
            cells = [c.strip() for c in row.strip("|").split("|")]
            m = data["configs"][key]
            self.assertEqual(cells[1], f"{m['context_bytes']} B",
                             f"{label}: SM_Context_t figure drifted; "
                             f"run python -m graphify.size_report")
            self.assertEqual(cells[2], f"{m['static_ram_bytes']} B",
                             f"{label}: static RAM figure drifted")
            if flash_comparable:
                self.assertEqual(cells[3], f"{m['flash_bytes']} B",
                                 f"{label}: flash figure drifted")


if __name__ == "__main__":
    unittest.main()
