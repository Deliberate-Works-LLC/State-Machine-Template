#!/usr/bin/env python3
"""Feature matrix for the state machine framework (v4.2, W8 / D22).

Builds the library and examples under every configuration the framework
claims to support, with -Werror, and runs the full ctest suite on the three
configurations that matter most. The CI workflow runs this same script, so a
green local run and a green CI run mean the same thing.

    python tools/feature_matrix.py                 # everything
    python tools/feature_matrix.py --list
    python tools/feature_matrix.py --only minimal --only assert-off
    python tools/feature_matrix.py --work C:/smfb  # keep build trees there

Standard library only. Needs cmake, a C compiler and (optionally) ninja.
Unity is fetched by tests/CMakeLists.txt, so the ctest runs need network the
first time.

Each configuration passes its definitions through SM_EXTRA_DEFS (root
CMakeLists.txt), which reaches the library, the examples and the tests alike,
so the application can never disagree with the library about them.
"""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


@dataclass
class Config:
    name: str
    what: str
    defs: list[str] = field(default_factory=list)   # NAME=VALUE for SM_EXTRA_DEFS
    cmake: list[str] = field(default_factory=list)  # extra -D arguments
    run_tests: bool = False


ALL_FEATURES = [
    "SM_FEATURE_PARENT_FALLBACK=1U",
    "SM_FEATURE_STATISTICS=1U",
    "SM_FEATURE_DEFER=1U",
    "SM_FEATURE_RUNTIME_TRANSITIONS=1U",
    "SM_FEATURE_WATCHDOG=1U",
]

MINIMAL = [
    "SM_FEATURE_PARENT_FALLBACK=0U",
    "SM_FEATURE_ASSERT=0U",
    "SM_FEATURE_DEBUG=0U",
    "SM_FEATURE_TIME_EVENTS=0U",
    "SM_FEATURE_DEFER=0U",
    "SM_FEATURE_STATISTICS=0U",
    "SM_FEATURE_RUNTIME_TRANSITIONS=0U",
    "SM_MAX_EVENTS_PER_PROCESS=1U",
    "SM_EVENT_QUEUE_SIZE=1U",
]

CONFIGS = [
    Config("default", "shipped defaults, full ctest", run_tests=True),
    Config("all-features", "every optional feature on", ALL_FEATURES),
    Config("minimal", "every optional feature off, queue of 1", MINIMAL, run_tests=True),
    Config("parent-fallback", "SM_FEATURE_PARENT_FALLBACK=1", ["SM_FEATURE_PARENT_FALLBACK=1U"]),
    Config("assert-off", "SM_FEATURE_ASSERT=0 only, full ctest",
           ["SM_FEATURE_ASSERT=0U"], run_tests=True),
    Config("debug-off", "SM_FEATURE_DEBUG=0 only", ["SM_FEATURE_DEBUG=0U"]),
    Config("extremes", "255 states, 65534 events, queue 64, 64 time events",
           ["SM_EVENT_QUEUE_SIZE=64U", "SM_FEATURE_MAX_TIME_EVENTS=64U"],
           ["-DSM_STATE_COUNT=255", "-DSM_EVENT_COUNT=65534"]),
    Config("watchdog", "SM_FEATURE_WATCHDOG=1", ["SM_FEATURE_WATCHDOG=1U"]),
]


def run(cmd: list[str], log: Path, cwd: Path | None = None) -> int:
    with log.open("w", encoding="utf-8", errors="replace") as fh:
        fh.write("$ " + " ".join(cmd) + "\n")
        fh.flush()
        return subprocess.call(cmd, cwd=cwd, stdout=fh, stderr=subprocess.STDOUT)


def tail(log: Path, n: int = 12) -> str:
    return "\n".join(log.read_text(encoding="utf-8", errors="replace").splitlines()[-n:])


def run_config(cfg: Config, work: Path, jobs: int) -> tuple[bool, str]:
    build = work / cfg.name
    if build.exists():
        shutil.rmtree(build)
    args = [
        "cmake", "-S", str(ROOT), "-B", str(build),
        "-DCMAKE_BUILD_TYPE=Debug",
        "-DCMAKE_C_FLAGS=-Werror",
        "-DBUILD_EXAMPLES=ON",
        f"-DBUILD_TESTS={'ON' if cfg.run_tests else 'OFF'}",
    ]
    if shutil.which("ninja"):
        args += ["-G", "Ninja"]
    if cfg.defs:
        args.append("-DSM_EXTRA_DEFS=" + ";".join(cfg.defs))
    args += cfg.cmake
    build.parent.mkdir(parents=True, exist_ok=True)
    cfg_log = work / f"{cfg.name}.configure.log"
    if run(args, cfg_log) != 0:
        return False, "configure failed\n" + tail(cfg_log)
    bld_log = work / f"{cfg.name}.build.log"
    if run(["cmake", "--build", str(build), "--parallel", str(jobs)], bld_log) != 0:
        return False, "build failed (-Werror)\n" + tail(bld_log, 25)
    note = "built"
    if cfg.run_tests:
        t_log = work / f"{cfg.name}.ctest.log"
        if run(["ctest", "--output-on-failure"], t_log, cwd=build) != 0:
            return False, "ctest failed\n" + tail(t_log, 30)
        summary = [ln for ln in t_log.read_text(errors="replace").splitlines()
                   if "tests passed" in ln]
        note = "built, " + (summary[-1].strip() if summary else "ctest ok")
    return True, note


def static_assert_check(work: Path) -> tuple[bool, str]:
    """The compile-time dimension checks must hold on BOTH SM_STATIC_ASSERT
    paths: _Static_assert (C11) and the negative-array typedef (C99, which is
    what the project builds with). Each out-of-range value must stop the
    compile; the in-range value must not."""
    cc = shutil.which("gcc") or shutil.which("cc") or shutil.which("clang")
    if cc is None:
        return False, "no C compiler on PATH"
    src = work / "static_assert_probe.c"
    src.write_text('#include "sm_framework/sm_framework.h"\nint main(void){return 0;}\n')
    inc = ["-I", str(ROOT / "include"), "-DSM_PLATFORM_SIM=1",
           "-DSM_STATE_COUNT=4U", "-DSM_EVENT_COUNT=8U",
           "-DSM_FEATURE_DEFER=1U"]  # the defer-queue bound is only checked when DEFER is on
    problems = []
    for std in ("c99", "c11"):
        ok_log = work / f"sa_{std}_ok.log"
        if run([cc, f"-std={std}", "-fsyntax-only", "-Werror", "-Wall", "-Wextra",
                "-Wpedantic", *inc, str(src)], ok_log) != 0:
            problems.append(f"{std}: in-range configuration did not compile\n" + tail(ok_log, 6))
        for bad in ("SM_EVENT_QUEUE_SIZE=65U", "SM_EVENT_QUEUE_SIZE=0U",
                    "SM_FEATURE_MAX_TIME_EVENTS=65U", "SM_DEFER_QUEUE_SIZE=33U"):
            bad_log = work / f"sa_{std}_{bad.replace('=', '_')}.log"
            if run([cc, f"-std={std}", "-fsyntax-only", *inc, f"-D{bad}", str(src)], bad_log) == 0:
                problems.append(f"{std}: {bad} was accepted")
    if problems:
        return False, "\n".join(problems)
    return True, "c99 (typedef fallback) and c11 (_Static_assert) both reject out-of-range values"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--list", action="store_true", help="list configurations and exit")
    ap.add_argument("--only", action="append", default=[], metavar="NAME",
                    help="run just this configuration (repeatable; 'static-assert' for the C99/C11 check)")
    ap.add_argument("--work", type=Path, help="directory for build trees and logs (default: a temp dir)")
    ap.add_argument("--jobs", type=int, default=4)
    ns = ap.parse_args()

    names = [c.name for c in CONFIGS] + ["static-assert"]
    if ns.list:
        for c in CONFIGS:
            print(f"{c.name:16} {'ctest ' if c.run_tests else 'build '} {c.what}")
        print(f"{'static-assert':16} check  SM_STATIC_ASSERT rejects out-of-range values on the C99 and C11 paths")
        return 0
    for n in ns.only:
        if n not in names:
            ap.error(f"unknown configuration {n!r}; --list shows them")

    work = ns.work or Path(tempfile.mkdtemp(prefix="smfm_"))
    work.mkdir(parents=True, exist_ok=True)
    print(f"work dir: {work}")
    results = []
    for cfg in CONFIGS:
        if ns.only and cfg.name not in ns.only:
            continue
        print(f"[{cfg.name}] {cfg.what} ...", flush=True)
        ok, note = run_config(cfg, work, ns.jobs)
        results.append((cfg.name, ok, note))
        print(f"    {'PASS' if ok else 'FAIL'}: {note}", flush=True)
    if not ns.only or "static-assert" in ns.only:
        print("[static-assert] compile-time dimension checks ...", flush=True)
        ok, note = static_assert_check(work)
        results.append(("static-assert", ok, note))
        print(f"    {'PASS' if ok else 'FAIL'}: {note}", flush=True)

    failed = [r for r in results if not r[1]]
    print("\nsummary: " + ", ".join(f"{n}={'ok' if ok else 'FAIL'}" for n, ok, _ in results))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
