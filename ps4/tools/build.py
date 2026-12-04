#!/usr/bin/env python3
"""Baut aus ``ps4/`` ein installierbares PS4-PKG.

Die App nutzt libchiaki (AGPL) als Protokoll-Engine. Die fertig uebersetzten
libchiaki-, Jerasure- und GF-Complete-Objekte sowie die PacBrew-Bibliotheken
liegen im Arbeitsverzeichnis ``.tmp``. Das Skript baut daraus zusammen mit dem
App-Code ein ELF, ein FSELF und ein Fake-PKG.

Voraussetzungen (einmalig):
    # Toolchain/Abhaengigkeiten liegen entweder unter <repo>/.tmp oder werden gesetzt:
    #   PS4_REMOTE_PLAY_DEPS, PS4_SDK_DIR, PS4_CHIAKI_SRC, PS4_CHIAKI_BUILD,
    #   PS4_CHIAKI_PB, PS4_PACBREW, PS4_PSN_BUILD, ZIG
    # Details: ps4/README.md

Befehle:
    python ps4/tools/build.py check
    python ps4/tools/build.py build [--out DIR]
    python ps4/tools/build.py verify PFAD/ZUR/DATEI.pkg
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
APP_DIR = ROOT / "ps4"
BUILD_DIR = APP_DIR / "build"
DEFAULT_OUT = APP_DIR / "dist"
PSN_DIR = APP_DIR / "psn"

# Die PS4-Toolchain und die voruebersetzten Abhaengigkeiten liegen nicht im
# Repository. Standard ist <repo>/.tmp; jeder Pfad laesst sich per Umgebung
# umbiegen, damit ein vorhandener Build-Baum wiederverwendet werden kann.
DEPS_DIR = Path(os.environ.get("PS4_REMOTE_PLAY_DEPS", ROOT / ".tmp")).resolve()
SDK_DIR = Path(os.environ.get("PS4_SDK_DIR", DEPS_DIR.parent / "ps4sdk")).resolve()
TC_DIR = SDK_DIR / "OpenOrbis" / "PS4Toolchain"

CHIAKI_SRC = Path(os.environ.get("PS4_CHIAKI_SRC", DEPS_DIR / "chiaki-ng")).resolve()
CHIAKI_BUILD = Path(os.environ.get("PS4_CHIAKI_BUILD", DEPS_DIR / "chiaki-build")).resolve()
CHIAKI_PB = Path(os.environ.get("PS4_CHIAKI_PB", DEPS_DIR / "chiaki-pb")).resolve()
PACBREW = Path(os.environ.get("PS4_PACBREW", DEPS_DIR / "ps4libs" / "root" / "opt" / "pacbrew" / "ps4" / "openorbis" / "usr")).resolve()
PSN_BUILD = Path(os.environ.get("PS4_PSN_BUILD", DEPS_DIR / "chiaki-psn-build")).resolve()

TITLE = "Play Together"
TITLE_ID = "BREW00091"
CONTENT_ID = "IV0000-BREW00091_00-PLAYTOGETHER0000"
APP_VER = "01.11"
CATEGORY = "gd"
PAID = "0x3800000000000011"
PKG_NAME = f"PlayTogether-{TITLE_ID}.pkg"
ELF_NAME = f"PlayTogether-{TITLE_ID}.elf"

# Alle Objekte, die libchiaki fuer den LAN-Betrieb braucht. Die Liste wird
# dynamisch aus dem Build-Verzeichnis gelesen; so bleiben neue Objekte nach
# einem libchiaki-Update automatisch dabei.
def chiaki_objects(psn: bool = True) -> list[Path]:
    paths: list[Path] = []
    for folder in (CHIAKI_BUILD / "obj", CHIAKI_BUILD / "jer", CHIAKI_BUILD / "gf"):
        if folder.exists():
            for path in sorted(folder.glob("*.o")):
                if psn and path.name == "chiaki_lan_stubs.o":
                    continue
                paths.append(path)
    return paths


class BuildError(RuntimeError):
    pass


def run(cmd: list[str], cwd: Path | None = None, env: dict | None = None) -> str:
    print("  $ " + " ".join(cmd))
    proc = subprocess.run(
        cmd,
        cwd=str(cwd) if cwd else None,
        env=env,
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0:
        detail = ((proc.stdout or "") + (proc.stderr or "")).strip()
        raise BuildError(f"Befehl fehlgeschlagen ({proc.returncode}): {' '.join(cmd)}\n{detail}")
    return proc.stdout


def find_zig() -> str:
    override = os.environ.get("ZIG")
    if override and Path(override).exists():
        return str(Path(override).resolve())
    try:
        import ziglang
    except ImportError as exc:  # pragma: no cover
        raise BuildError("Python-Paket 'ziglang' fehlt: python -m pip install ziglang") from exc
    zig = Path(ziglang.__file__).parent / ("zig.exe" if os.name == "nt" else "zig")
    if zig.exists():
        return str(zig)
    found = shutil.which("zig")
    if not found:
        raise BuildError(f"zig nicht gefunden (erwartet: {zig})")
    return found


def require_inputs(psn: bool = True) -> None:
    missing = []
    if not (TC_DIR / "link.x").exists():
        missing.append(f"OpenOrbis-Toolchain: {TC_DIR}")
    if not (CHIAKI_SRC / "lib" / "include" / "chiaki" / "session.h").exists():
        missing.append(f"libchiaki-ng: {CHIAKI_SRC}")
    if not (CHIAKI_BUILD / "include" / "chiaki" / "config.h").exists():
        missing.append(f"libchiaki-Build: {CHIAKI_BUILD}")
    if not (CHIAKI_BUILD / "obj" / "session.o").exists():
        missing.append(f"libchiaki-Objekte: {CHIAKI_BUILD / 'obj'}")
    if not (CHIAKI_PB / "takion.pb.h").exists():
        missing.append(f"nanopb-Dateien: {CHIAKI_PB}")
    if not (PACBREW / "lib" / "libavcodec.a").exists():
        missing.append(f"PacBrew-Bibliotheken: {PACBREW}")
    if psn:
        if not (PACBREW / "lib" / "libcurl.a").exists() or not (PACBREW / "include" / "curl" / "websockets.h").exists():
            missing.append(f"PSN-libcurl (WebSocket, PacBrew/Build): {PACBREW}")
        if not (PACBREW / "lib" / "libjson-c.a").exists():
            missing.append(f"PSN-json-c (PacBrew): {PACBREW}")
        if not (PSN_DIR / "aia_stub.c").exists() or not (PSN_DIR / "include" / "miniupnpc" / "miniupnpc.h").exists():
            missing.append(f"PSN-Kompatibilitätsquellen: {PSN_DIR}")
    if missing:
        raise BuildError(
            "Folgende Build-Bausteine fehlen:\n  - " + "\n  - ".join(missing) +
            "\n\nSiehe ps4/README.md, Abschnitt 'Building'."
        )


def current_epoch() -> int:
    value = os.environ.get("SOURCE_DATE_EPOCH")
    if value:
        try:
            return int(value)
        except ValueError as exc:
            raise BuildError("SOURCE_DATE_EPOCH ist keine Unix-Zeit") from exc
    try:
        result = subprocess.run(
            ["git", "-C", str(ROOT), "log", "-1", "--format=%ct"],
            capture_output=True, text=True, check=True,
        )
        return int(result.stdout.strip())
    except (OSError, subprocess.SubprocessError, ValueError):
        return 0


def normalize_gp4(gp4_path: Path, epoch: int) -> str:
    stamp = time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(epoch))
    data = gp4_path.read_bytes()
    normalized, count = re.subn(
        rb"<volume_ts>[^<]*</volume_ts>",
        f"<volume_ts>{stamp}</volume_ts>".encode("ascii"),
        data,
    )
    if count != 1:
        raise BuildError("volume_ts im GP4 nicht gefunden")
    gp4_path.write_bytes(normalized)
    return stamp


def tool_path(name: str) -> Path:
    suffix = ".exe" if os.name == "nt" else ""
    path = TC_DIR / "bin" / "windows" / f"{name}{suffix}"
    if not path.exists():
        raise BuildError(f"Tool fehlt: {path}")
    return path


def pkgtool(*args: str, cwd: Path | None = None) -> str:
    dll = TC_DIR / "bin" / "windows" / "PkgTool.Core.dll"
    if not dll.exists():
        raise BuildError(f"PkgTool fehlt: {dll}")
    env = dict(os.environ)
    env.setdefault("DOTNET_ROLL_FORWARD", "LatestMajor")
    return run(["dotnet", str(dll), *args], cwd=cwd, env=env)


def fself_env() -> dict:
    env = dict(os.environ)
    env["OO_PS4_TOOLCHAIN"] = str(TC_DIR)
    return env


def sfo_entries() -> list[tuple[str, str, int, str]]:
    return [
        ("APP_TYPE", "Integer", 4, "1"),
        ("APP_VER", "Utf8", 8, APP_VER),
        ("ATTRIBUTE", "Integer", 4, "0"),
        ("CATEGORY", "Utf8", 4, CATEGORY),
        ("CONTENT_ID", "Utf8", 48, CONTENT_ID),
        ("DOWNLOAD_DATA_SIZE", "Integer", 4, "0"),
        ("SYSTEM_VER", "Integer", 4, "0"),
        ("TITLE", "Utf8", 128, TITLE),
        ("TITLE_ID", "Utf8", 12, TITLE_ID),
        ("VERSION", "Utf8", 8, APP_VER),
    ]


def build(out_dir: Path, psn: bool = True) -> Path:
    require_inputs(psn)
    zig = find_zig()

    sources = sorted(APP_DIR.glob("*.cpp"))
    if not sources:
        raise BuildError(f"Keine C++-Quellen in {APP_DIR}")

    if BUILD_DIR.exists():
        shutil.rmtree(BUILD_DIR)
    obj_dir = BUILD_DIR / "obj"
    pkgroot = BUILD_DIR / "pkgroot"
    (pkgroot / "sce_sys").mkdir(parents=True)
    obj_dir.mkdir(parents=True)

    include = TC_DIR / "include"
    common_includes = [
        "-isystem", str(include),
        "-isystem", str(include / "c++" / "v1"),
        "-isystem", str(include / "stb"),
        "-isystem", str(PACBREW / "include"),
        "-isystem", str(CHIAKI_SRC / "lib" / "include"),
        "-isystem", str(CHIAKI_BUILD / "include"),
        "-isystem", str(CHIAKI_SRC / "lib" / "src"),
        "-isystem", str(CHIAKI_PB),
        "-I", str(CHIAKI_SRC / "third-party" / "jerasure" / "include"),
        "-I", str(CHIAKI_SRC / "third-party" / "gf-complete" / "include"),
        "-I", str(APP_DIR),
        "-I", str(APP_DIR / "third_party" / "quirc"),
        "-I", str(PSN_DIR),
        "-I", str(PSN_DIR / "include"),
    ]

    print("1/6 App-Quellen uebersetzen")
    objects: list[str] = []
    for source in sources:
        obj = obj_dir / f"{source.stem}.o"
        run([
            zig, "c++", "--target=x86_64-freebsd", "-fPIC", "-funwind-tables",
            "-nostdinc", "-nostdinc++", *common_includes,
            "-DCHIAKI_PS4=1", "-DCHIAKI_DISABLE_AIA=1",
            "-DRP_ENABLE_PSN=1",
            "-O2", "-std=c++17", "-c", "-o", str(obj), str(source),
        ])
        objects.append(str(obj))

    quirc_dir = APP_DIR / "third_party" / "quirc"
    quirc_sources = sorted(quirc_dir.glob("*.c"))
    if not quirc_sources:
        raise BuildError(f"quirc-Quellen fehlen: {quirc_dir}")
    for source in quirc_sources:
        obj = obj_dir / f"quirc_{source.stem}.o"
        run([
            zig, "cc", "--target=x86_64-freebsd", "-fPIC", "-funwind-tables",
            "-nostdinc", *common_includes,
            "-O2", "-std=gnu11", "-c", "-o", str(obj), str(source),
        ])
        objects.append(str(obj))

    print("2/6 libchiaki-Objekte sammeln")
    chiaki = [str(path) for path in chiaki_objects(psn)]
    if not chiaki:
        raise BuildError(f"Keine libchiaki-Objekte in {CHIAKI_BUILD}")
    print(f"  {len(chiaki)} Objekte")

    psn_objects: list[str] = []
    if psn:
        psn_obj_dir = PSN_BUILD / "obj"
        psn_obj_dir.mkdir(parents=True, exist_ok=True)
        print("2b/6 PSN-Transport uebersetzen")
        psn_flags = [
            zig, "cc", "--target=x86_64-freebsd", "-fPIC", "-funwind-tables",
            "-nostdinc", *common_includes,
            "-DCHIAKI_PS4=1", "-DCHIAKI_DISABLE_AIA=1", "-DCHIAKI_LIB_ENABLE_MBEDTLS=1",
            "-D__ANDROID__=1", "-O2", "-std=gnu11",
        ]
        holepunch_obj = psn_obj_dir / "holepunch.o"
        run([*psn_flags, "-c", "-o", str(holepunch_obj), str(CHIAKI_SRC / "lib" / "src" / "remote" / "holepunch.c")])
        aia_obj = psn_obj_dir / "aia_stub.o"
        run([
            zig, "cc", "--target=x86_64-freebsd", "-fPIC", "-funwind-tables",
            "-nostdinc", *common_includes,
            "-DCHIAKI_PS4=1", "-DCHIAKI_DISABLE_AIA=1", "-DCHIAKI_LIB_ENABLE_MBEDTLS=1",
            "-O2", "-std=gnu11", "-c", "-o", str(aia_obj), str(PSN_DIR / "aia_stub.c"),
        ])
        psn_objects = [str(holepunch_obj), str(aia_obj)]

    print("3/6 ELF linken")
    elf = BUILD_DIR / f"{TITLE_ID}.elf"
    run([
        zig, "ld.lld", "-m", "elf_x86_64", "-pie",
        "--script", str(TC_DIR / "link.x"), "--eh-frame-hdr",
        "-o", str(elf), f"-L{TC_DIR / 'lib'}", f"-L{PACBREW / 'lib'}",
        str(TC_DIR / "lib" / "crt1.o"), *objects, *chiaki, *psn_objects,
        "--start-group",
        "-lc++", "-lc", "-lkernel",
        "-lSceVideoOut", "-lScePad", "-lSceUserService", "-lSceAudioOut",
        "-lSceSysmodule", "-lSceGnmDriver", "-lSceNet", "-lSceLibcInternal",
        "-lavcodec", "-lswscale", "-lswresample", "-lavutil", "-lopus",
        "-lmbedtls", "-lmbedx509", "-lmbedcrypto", "-lz",
        "-lpthread", "-lm",
        *(["-lcurl", "-ljson-c"] if psn else []),
        "--end-group",
    ])

    # Das ELF ist kein Ersatz fuer das PKG: Es hat keinen Startmenue-
    # Eintrag, kein Icon und keine Installation. Es ist das Artefakt fuer
    # ELF-Loader (z. B. ps4-elfldr) und fuer Link-/Debug-Pruefungen.
    out_dir.mkdir(parents=True, exist_ok=True)
    elf_out = out_dir / ELF_NAME
    shutil.copyfile(elf, elf_out)
    print(f"  ELF: {elf_out} ({elf_out.stat().st_size} Bytes)")

    print("4/6 eboot.bin (FSELF) erzeugen")
    eboot = pkgroot / "eboot.bin"
    run([
        str(tool_path("create-fself")), "-in", str(elf),
        "--out", str(BUILD_DIR / f"{TITLE_ID}.oelf"),
        "--eboot", str(eboot), "--paid", PAID,
    ], env=fself_env())

    if psn:
        ca = APP_DIR / "cacert.pem"
        if not ca.exists():
            raise BuildError(f"CA-Bundle fehlt: {ca}")
        shutil.copyfile(ca, pkgroot / "sce_sys" / "cacert.pem")

    artwork = ["icon0.png", "pic0.png", "pic1.png"]
    for name in artwork:
        source = APP_DIR / "sce_sys" / name
        if not source.exists():
            raise BuildError(f"Artwork fehlt: {source}")
        shutil.copyfile(source, pkgroot / "sce_sys" / name)

    print("5/6 param.sfo und GP4 schreiben")
    sfo = pkgroot / "sce_sys" / "param.sfo"
    pkgtool("sfo_new", str(sfo))
    for key, kind, maxsize, value in sfo_entries():
        pkgtool("sfo_setentry", str(sfo), key, "--type", kind,
                "--maxsize", str(maxsize), "--value", value)
    files = "eboot.bin sce_sys/param.sfo " + " ".join(f"sce_sys/{name}" for name in artwork)
    if psn:
        files += " sce_sys/cacert.pem"
    run([
        str(tool_path("create-gp4")), "-out", "pkg.gp4",
        f"--content-id={CONTENT_ID}",
        "--files", files,
    ], cwd=pkgroot)
    stamp = normalize_gp4(pkgroot / "pkg.gp4", current_epoch())
    print(f"  GP4-Zeitstempel: {stamp} UTC")

    print("6/6 PKG bauen")
    pkgtool("pkg_build", "pkg.gp4", ".", cwd=pkgroot)
    built = pkgroot / f"{CONTENT_ID}.pkg"
    if not built.exists():
        raise BuildError(f"PkgTool hat kein Paket erzeugt ({built})")

    out_dir.mkdir(parents=True, exist_ok=True)
    target = out_dir / PKG_NAME
    shutil.copyfile(built, target)
    print(f"\nPKG: {target} ({target.stat().st_size} Bytes)")
    print(f"ELF: {elf_out} ({elf_out.stat().st_size} Bytes, fuer ELF-Loader/Debug)")
    return target


def parse_sfo(data: bytes) -> dict[str, object]:
    if data[:4] != b"\x00PSF":
        raise BuildError("param.sfo hat keine PSF-Signatur")
    key_table, data_table, count = struct.unpack_from("<III", data, 8)
    values: dict[str, object] = {}
    for index in range(count):
        entry = 20 + index * 16
        key_offset, fmt, length, _max, data_offset = struct.unpack_from("<HHIII", data, entry)
        key = data[key_table + key_offset:data.index(b"\x00", key_table + key_offset)].decode()
        raw = data[data_table + data_offset:data_table + data_offset + length]
        if fmt == 0x0404:
            values[key] = struct.unpack("<I", raw)[0]
        else:
            values[key] = raw.split(b"\x00", 1)[0].decode("utf-8", "replace")
    return values


def verify(pkg_path: Path) -> bool:
    data = pkg_path.read_bytes()
    problems: list[str] = []
    print(f"Datei:        {pkg_path} ({len(data)} Bytes)")
    print(f"SHA-256:      {hashlib.sha256(data).hexdigest()}")

    if data[:4] != b"\x7fCNT":
        problems.append("PKG-Signatur fehlt")
    content_id = data[0x40:0x40 + 36].decode("ascii", "replace")
    declared_size = struct.unpack_from(">Q", data, 0x430)[0]
    entry_count = struct.unpack_from(">I", data, 0x10)[0]
    table_offset = struct.unpack_from(">I", data, 0x18)[0]
    pfs_offset = struct.unpack_from(">Q", data, 0x410)[0]
    pfs_size = struct.unpack_from(">Q", data, 0x418)[0]

    print(f"Content-ID:   {content_id}")
    print(f"Eintraege:    {entry_count}")
    if content_id != CONTENT_ID:
        problems.append(f"Content-ID weicht ab: {content_id}")
    if declared_size != len(data):
        problems.append(f"Header-Groesse {declared_size} != Dateigroesse {len(data)}")
    if pfs_offset + pfs_size > len(data):
        problems.append("PFS-Bereich liegt ausserhalb der Datei")

    entries: dict[int, tuple[int, int]] = {}
    for index in range(entry_count):
        base = table_offset + index * 32
        entry_id, _name, _f1, _f2, offset, size = struct.unpack_from(">IIIIII", data, base)
        entries[entry_id] = (offset, size)

    for needed, label in ((0x1000, "param.sfo"), (0x1200, "icon0.png"),
                          (0x1220, "pic0.png"), (0x1006, "pic1.png"),
                          (0x0409, "keystone")):
        if needed not in entries:
            problems.append(f"Eintrag 0x{needed:04x} ({label}) fehlt")

    for entry_id, label in ((0x1200, "icon0.png"), (0x1220, "pic0.png"),
                            (0x1006, "pic1.png")):
        if entry_id in entries:
            offset, size = entries[entry_id]
            if data[offset:offset + 8] != b"\x89PNG\r\n\x1a\n":
                problems.append(f"{label} ist kein PNG")

    if 0x1000 in entries:
        offset, size = entries[0x1000]
        sfo = parse_sfo(data[offset:offset + size])
        print("param.sfo:")
        for key in ("TITLE", "TITLE_ID", "CONTENT_ID", "CATEGORY", "APP_VER", "VERSION"):
            print(f"  {key:<11} {sfo.get(key)}")
        if sfo.get("CONTENT_ID") != CONTENT_ID:
            problems.append("CONTENT_ID in param.sfo weicht ab")
        if sfo.get("TITLE_ID") != TITLE_ID:
            problems.append("TITLE_ID in param.sfo weicht ab")
        if sfo.get("APP_VER") != APP_VER:
            problems.append(f"APP_VER {sfo.get('APP_VER')!r} != {APP_VER!r}")

    if problems:
        for problem in problems:
            print(f"FEHLER: {problem}")
        return False
    print("\nOK: Struktur, Eintraege und param.sfo sind stimmig.")
    return True


def check() -> int:
    zig = None
    try:
        zig = find_zig()
    except BuildError as exc:
        print(f"zig:        FEHLT - {exc}")
    print(f"zig:        {zig or 'FEHLT'}")
    print(f"SDK:        {'OK' if (TC_DIR / 'link.x').exists() else 'FEHLT'} ({TC_DIR})")
    print(f"libchiaki:  {'OK' if (CHIAKI_SRC / 'lib' / 'include' / 'chiaki' / 'session.h').exists() else 'FEHLT'}")
    print(f"Objekte:    {len(chiaki_objects(True))} (PSN) / {len(chiaki_objects(False))} (LAN)")
    print(f"nanopb:     {'OK' if (CHIAKI_PB / 'takion.pb.h').exists() else 'FEHLT'}")
    print(f"PacBrew:    {'OK' if (PACBREW / 'lib' / 'libavcodec.a').exists() else 'FEHLT'}")
    print(f"PSN-curl:   {'OK' if (PACBREW / 'lib' / 'libcurl.a').exists() and (PACBREW / 'include' / 'curl' / 'websockets.h').exists() else 'FEHLT'}")
    print(f"PSN-json-c: {'OK' if (PACBREW / 'lib' / 'libjson-c.a').exists() else 'FEHLT'}")
    print(f"App:        {', '.join(p.name for p in sorted(APP_DIR.glob('*.cpp'))) or 'keine C++-Quellen'}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("check")
    build_parser = sub.add_parser("build")
    build_parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    build_parser.add_argument("--no-verify", action="store_true")
    verify_parser = sub.add_parser("verify")
    verify_parser.add_argument("pkg", type=Path)

    args = parser.parse_args(argv)
    try:
        if args.command == "check":
            return check()
        if args.command == "build":
            target = build(args.out.resolve())
            return 0 if args.no_verify or verify(target) else 1
        if args.command == "verify":
            return 0 if verify(args.pkg.resolve()) else 1
    except BuildError as exc:
        print(f"\nFehler: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
