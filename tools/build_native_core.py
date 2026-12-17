#!/usr/bin/env python3
"""Build the portable core as a shared library for the Python equivalence test.

This is a development helper, not part of the firmware build. PlatformIO
compiles the same sources for the ESP32-S3 targets.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path


def library_suffix() -> str:
    if sys.platform == "win32":
        return ".dll"
    if sys.platform == "darwin":
        return ".dylib"
    return ".so"


def _compiler() -> str:
    candidates = [os.environ.get("CXX", ""), "g++", "c++", "clang++"]
    for candidate in candidates:
        if not candidate:
            continue
        resolved = shutil.which(candidate)
        if resolved:
            return resolved
        if Path(candidate).exists():
            return candidate
    raise RuntimeError(
        "No C++ compiler found. Set CXX or install g++/clang++."
    )


def build_native_core(output_dir: Path | None = None) -> Path:
    root = Path(__file__).resolve().parents[1]
    target_dir = output_dir if output_dir is not None else root / "build" / "native"
    target_dir.mkdir(parents=True, exist_ok=True)
    target_dir = target_dir.resolve()
    library_name = "mccore" if sys.platform == "win32" else "libmccore"
    output = target_dir / f"{library_name}{library_suffix()}"
    compiler = _compiler()

    sources = [
        root / "lib" / "core" / "src" / "fft.cpp",
        root / "lib" / "core" / "src" / "features.cpp",
        root / "lib" / "core" / "src" / "checksum.cpp",
        root / "tools" / "native" / "features_c.cpp",
    ]
    if sys.platform == "darwin":
        link_flags = ["-dynamiclib"]
    else:
        link_flags = ["-shared"]
        if sys.platform != "win32":
            link_flags.append("-fPIC")
        else:
            # ctypes loads the DLL without the MinGW runtime directory on PATH.
            link_flags.append("-static")

    command = [
        compiler,
        "-std=gnu++17",
        "-O2",
        *link_flags,
        f"-I{root / 'lib' / 'core' / 'include'}",
        *[str(source) for source in sources],
        "-o",
        str(output),
    ]
    subprocess.run(command, check=True)
    return output


def main() -> int:
    try:
        output = build_native_core()
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
