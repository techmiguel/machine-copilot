#!/usr/bin/env python3
"""Raw serial capture command line.

The USB CDC protocol and the .npz writer are implemented in MC-C2. This file
defines the planned interface so the capture workflow has a stable entry point.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path
from typing import Sequence


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Capture raw audio, vibration and temperature frames over USB CDC."
    )
    parser.add_argument("--port", required=True, help="Serial port, for example COM5")
    parser.add_argument("--seconds", type=float, default=60.0, help="Capture duration")
    parser.add_argument("--label", required=True, help="Dataset label")
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Output .npz path; defaults to data/<label>.npz",
    )
    parser.add_argument(
        "--metadata",
        action="append",
        default=[],
        metavar="KEY=VALUE",
        help="Recording metadata; can be repeated",
    )
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    output = args.output if args.output is not None else Path("data") / f"{args.label}.npz"
    print(
        "Raw capture is implemented in MC-C2; "
        f"planned output would be {output} for {args.seconds:g} s on {args.port}.",
        file=sys.stderr,
    )
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
