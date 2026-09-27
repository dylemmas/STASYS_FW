#!/usr/bin/env python3
"""Reject insecure production configuration and embedded fallback credentials."""
from __future__ import annotations
import argparse
from pathlib import Path

FORBIDDEN = (
    "ESP_SPP_SEC_NONE",
    "CONFIG_SECURE_BOOT is not set",
    "CONFIG_SECURE_FLASH_ENC_ENABLED is not set",
    "STASYS_SECRET_KEY",
)


def scan(paths: list[Path], production: bool) -> list[str]:
    if not production:
        return []
    errors: list[str] = []
    for path in paths:
        if not path.is_file():
            continue
        try:
            text = path.read_text(encoding="utf-8", errors="ignore")
        except OSError as exc:
            errors.append(f"{path}: cannot read: {exc}")
            continue
        for marker in FORBIDDEN:
            if marker in text:
                errors.append(f"{path}: forbidden production marker: {marker}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--production", action="store_true")
    args = parser.parse_args()
    errors = scan(args.paths, args.production)
    if errors:
        for error in errors:
            print(f"ERROR: {error}")
        return 1
    print("OK: release scan passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
