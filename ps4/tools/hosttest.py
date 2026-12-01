#!/usr/bin/env python3
"""Host-only offline checks for the PS4 client's local PSN preflight.

The test includes the real ``ps4/psn.cpp``. PS4/Orbis, Chiaki, curl and
json-c are replaced by small stubs under ``tests/host``. No PS4 SDK, network
or real PSN token is needed.

Usage:
    python ps4/tools/hosttest.py
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

APP_DIR = Path(__file__).resolve().parents[1]
TEST_DIR = APP_DIR / "tests" / "host"
BUILD_DIR = APP_DIR / "build" / "hosttest"
RUNTIME_DIR = BUILD_DIR / "runtime"
BINARY = BUILD_DIR / ("offline_psn_test.exe" if os.name == "nt" else "offline_psn_test")


def find_zig() -> str:
    override = os.environ.get("ZIG")
    if override:
        path = Path(override)
        if path.exists():
            return str(path.resolve())
        raise RuntimeError(f"ZIG zeigt auf keine Datei: {override}")

    try:
        import ziglang
    except ImportError:
        ziglang = None

    if ziglang:
        candidate = Path(ziglang.__file__).parent / ("zig.exe" if os.name == "nt" else "zig")
        if candidate.exists():
            return str(candidate)

    found = shutil.which("zig")
    if found:
        return found
    raise RuntimeError("Zig fehlt: 'python -m pip install ziglang' oder ZIG setzen")


def run(command: list[str], cwd: Path) -> int:
    print("  $ " + " ".join(command), flush=True)
    result = subprocess.run(command, cwd=str(cwd), text=True)
    return result.returncode


def main() -> int:
    try:
        zig = find_zig()
    except RuntimeError as exc:
        print(f"Fehler: {exc}", file=sys.stderr)
        return 1

    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    shutil.rmtree(RUNTIME_DIR, ignore_errors=True)

    sources = [
        str(TEST_DIR / "offline_psn_test.cpp"),
        str(TEST_DIR / "stubs.cpp"),
    ]
    command = [
        zig, "c++", "-std=c++17", "-O2", "-g", "-Wall", "-Wextra",
        "-pthread",
        "-I", str(TEST_DIR / "include"),
        "-I", str(APP_DIR),
        *sources,
        "-o", str(BINARY),
    ]

    print("Host-Test: Token-Datei, Account-ID, DUID, Preflight, Stack", flush=True)
    if run(command, APP_DIR) != 0:
        print("\nFEHLER: Host-Test konnte nicht gebaut werden.", file=sys.stderr)
        return 1

    print("\nHost-Test ausfuehren:", flush=True)
    result = subprocess.run([str(BINARY)], cwd=str(APP_DIR), text=True)
    if result.returncode != 0:
        print("\nFEHLER: Host-Test ist fehlgeschlagen.", file=sys.stderr)
        return result.returncode

    shutil.rmtree(RUNTIME_DIR, ignore_errors=True)
    print("\nOK: Offline-Verifikation bestanden.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
