"""Generated size report: flash and RAM measured, not remembered (v4.2, W6).

Finding 6.1 of the 2026-08-22 dossier: the README and CLAUDE.md claimed
~544 B RAM; a measurement said 316 B. This module is the measurement, so the
next drift is caught by a test instead of by a reviewer.

What it does, when an ARM GCC is on PATH:

  * compiles the four library translation units for Cortex-M4 (-Os,
    -ffunction-sections) once per configuration row and sums
    `arm-none-eabi-size` over them  -> flash (text+data) and static RAM
    (data+bss) of the library
  * compiles a probe translation unit whose only content is one const array
    per type, `sizeof(T)` bytes long, and reads the sizes back with
    `arm-none-eabi-nm -S`        -> sizeof(SM_Context_t) and friends AS THE
    TARGET COMPILER SEES THEM (a host build has 8-byte pointers and lies)

Nothing is linked and nothing runs on hardware: these are compiler numbers,
not a hardware measurement. Without the toolchain `generate` returns None and
callers say so; it never invents numbers.

Output: graphify-out/SIZE_REPORT.md (+ size_report.json).
CLI:    python -m graphify.size_report [repo-root]
"""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

CC = "arm-none-eabi-gcc"
CPU_FLAGS = ["-mcpu=cortex-m4", "-mthumb", "-Os", "-ffunction-sections",
             "-fdata-sections", "-std=c99", "-ffreestanding"]
BASE_DEFS = ["SM_STATE_COUNT=4U", "SM_EVENT_COUNT=8U"]   # CMake cache defaults
LIB_SOURCES = ["src/core/sm_engine.c", "src/core/sm_error.c",
               "src/core/sm_debug.c", "src/platform/sm_platform_weak.c"]
PROBE_TYPES = ["SM_Context_t", "SM_EventQueue_t", "SM_EventItem_t",
               "SM_ErrorHandler_t", "SM_TimeEvt_t", "SM_Transition_t",
               "SM_StateDesc_t", "SM_Config_t"]

# (key, label, extra -D flags). "default" is the library's own defaults.
CONFIGS = [
    ("default", "Defaults (no optional features)", []),
    ("defer", "+ SM_FEATURE_DEFER=1", ["SM_FEATURE_DEFER=1U"]),
    ("stats", "+ SM_FEATURE_STATISTICS=1", ["SM_FEATURE_STATISTICS=1U"]),
    ("nodebug", "SM_FEATURE_DEBUG=0", ["SM_FEATURE_DEBUG=0U"]),
]


def toolchain() -> dict | None:
    """Locate the ARM toolchain on PATH; None if it is not installed."""
    gcc = shutil.which(CC)
    size = shutil.which("arm-none-eabi-size")
    nm = shutil.which("arm-none-eabi-nm")
    if not (gcc and size and nm):
        return None
    ver = subprocess.run([gcc, "--version"], capture_output=True, text=True,
                         check=True).stdout.splitlines()[0].strip()
    return {"gcc": gcc, "size": size, "nm": nm, "version": ver}


def parse_size_line(text: str) -> tuple[int, int, int]:
    """Parse the data row of `arm-none-eabi-size` Berkeley output.

    Header: text data bss dec hex filename -> (text, data, bss)."""
    rows = [ln.split() for ln in text.strip().splitlines()[1:] if ln.strip()]
    if not rows:
        raise ValueError("no size rows in output")
    t, d, b = (0, 0, 0)
    for r in rows:
        t += int(r[0]); d += int(r[1]); b += int(r[2])
    return t, d, b


def parse_nm_sizes(text: str) -> dict[str, int]:
    """Parse `arm-none-eabi-nm -S` output into {symbol: size}."""
    out: dict[str, int] = {}
    for ln in text.splitlines():
        parts = ln.split()
        if len(parts) == 4 and re.fullmatch(r"[0-9a-fA-F]+", parts[1]):
            out[parts[3]] = int(parts[1], 16)
    return out


def _compile(tc: dict, root: Path, src: Path, obj: Path,
             defs: list[str]) -> None:
    cmd = [tc["gcc"], *CPU_FLAGS, "-c", str(src), "-o", str(obj),
           f"-I{root / 'include'}"]
    cmd += [f"-D{d}" for d in BASE_DEFS + defs]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"{src.name}: compile failed\n{r.stderr}")


def generate(root: Path) -> dict | None:
    """Measure every configuration. None when the toolchain is absent."""
    tc = toolchain()
    if tc is None:
        return None
    root = root.resolve()
    result: dict = {"toolchain": tc["version"],
                    "flags": " ".join(CPU_FLAGS),
                    "dimensions": " ".join(BASE_DEFS), "configs": {}}
    with tempfile.TemporaryDirectory(prefix="smsize") as tmp:
        tdir = Path(tmp)
        probe = tdir / "probe.c"
        probe.write_text(
            '#include "sm_framework/sm_framework.h"\n' +
            "".join(f"const unsigned char probe_{t}[sizeof({t})] = {{0}};\n"
                    for t in PROBE_TYPES), encoding="utf-8")
        for key, label, defs in CONFIGS:
            cfg: dict = {"label": label, "defs": defs, "files": {}}
            tot = [0, 0, 0]
            for rel in LIB_SOURCES:
                obj = tdir / f"{key}_{Path(rel).stem}.o"
                _compile(tc, root, root / rel, obj, defs)
                r = subprocess.run([tc["size"], str(obj)], capture_output=True,
                                   text=True, check=True)
                t, d, b = parse_size_line(r.stdout)
                cfg["files"][Path(rel).name] = {"text": t, "data": d, "bss": b}
                tot[0] += t; tot[1] += d; tot[2] += b
            cfg["flash_bytes"] = tot[0] + tot[1]
            cfg["static_ram_bytes"] = tot[1] + tot[2]
            pobj = tdir / f"{key}_probe.o"
            _compile(tc, root, probe, pobj, defs)
            r = subprocess.run([tc["nm"], "-S", str(pobj)], capture_output=True,
                               text=True, check=True)
            sizes = parse_nm_sizes(r.stdout)
            cfg["sizeof"] = {t: sizes[f"probe_{t}"] for t in PROBE_TYPES}
            cfg["context_bytes"] = cfg["sizeof"]["SM_Context_t"]
            result["configs"][key] = cfg
    return result


def render(data: dict) -> str:
    c = data["configs"]
    lines = [
        "# Size report (generated)", "",
        "Generated by `python -m graphify.size_report`; do not edit.",
        "",
        f"- Toolchain: `{data['toolchain']}`",
        f"- Flags: `{data['flags']}`; dimensions `{data['dimensions']}`",
        "- Compiler output only (objects are not linked, nothing ran on "
        "hardware).", "",
        "## RAM and flash per configuration", "",
        "| Configuration | `sizeof(SM_Context_t)` (per instance) | Library "
        "static RAM (data+bss) | Library flash (text+data) |",
        "|---|---|---|---|",
    ]
    for key, label, _ in CONFIGS:
        v = c[key]
        lines.append(f"| {label} | {v['context_bytes']} B | "
                     f"{v['static_ram_bytes']} B | {v['flash_bytes']} B |")
    lines += ["", "## `sizeof` of the main types (defaults)", "",
              "| Type | Bytes |", "|---|---|"]
    for t in PROBE_TYPES:
        lines.append(f"| `{t}` | {c['default']['sizeof'][t]} |")
    lines += ["", "## Library objects (defaults)", "",
              "| Object | text | data | bss |", "|---|---|---|---|"]
    for name, v in c["default"]["files"].items():
        lines.append(f"| `{name}` | {v['text']} | {v['data']} | {v['bss']} |")
    lines.append("")
    return "\n".join(lines)


def write(root: Path, out_dir: Path) -> dict | None:
    data = generate(root)
    if data is None:
        return None
    out_dir.mkdir(exist_ok=True)
    (out_dir / "SIZE_REPORT.md").write_text(render(data), encoding="utf-8")
    (out_dir / "size_report.json").write_text(json.dumps(data, indent=1),
                                              encoding="utf-8")
    return data


if __name__ == "__main__":
    base = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(".")
    res = write(base.resolve(), base.resolve() / "graphify-out")
    if res is None:
        print("size report skipped: arm-none-eabi-gcc/size/nm not on PATH")
        sys.exit(0)
    d = res["configs"]["default"]
    print(f"size report: context {d['context_bytes']} B, library "
          f"{d['flash_bytes']} B flash / {d['static_ram_bytes']} B static RAM "
          f"-> graphify-out/SIZE_REPORT.md")
