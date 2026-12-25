#!/usr/bin/env python3
"""Fail if src/ calls an obs_*/gs_* symbol absent from the installed SDK headers.

The symbol set is derived from EXPORT and static inline declarations in the
SDK and explicitly supplied companion headers at runtime -- never hand-maintained -- so this gate cannot drift with API changes
or false-flag real functions (e.g. obs_scene_release).

Usage:
    check_api_surface.py [--sdk-dir DIR] [--header-dir DIR ...] [--src DIR ...]

Exit 0: every called obs_*/gs_* symbol exists in the headers.
Exit 1: unknown symbols found (printed) or headers not found.
"""
import argparse
import re
import sys
from pathlib import Path

EXPORT_RE = re.compile(
    r"\b(?:EXPORT|MODULE_EXTERN)\b[^;{]*?\b((?:obs|gs)_[A-Za-z0-9_]+)\s*\(")
INLINE_RE = re.compile(
    r"^\s*static\s+inline\s+[^;]*?\b((?:obs|gs)_[A-Za-z0-9_]+)\s*\(", re.MULTILINE)
CALL_RE = re.compile(r"\b((?:obs|gs)_[A-Za-z0-9_]+)\s*\(")
DEFINE_RE = re.compile(r"^\s*#\s*define\s+\w+")
# Module-plugin callbacks are declared by the plugin, not exported by libobs.
MODULE_CALLBACKS = {"obs_module_load", "obs_module_unload", "obs_module_post_load"}
# Macros defined in our own headers, not libobs exports.
LOCAL_MACROS = {"obs_module_config_path"}


def header_symbols(sdk_dir: Path) -> set[str]:
    symbols: set[str] = set()
    for header in sdk_dir.rglob("*.h"):
        try:
            text = header.read_text(encoding="utf-8", errors="ignore")
        except OSError:
            continue
        for line in text.splitlines():
            if DEFINE_RE.match(line):
                continue
            for match in EXPORT_RE.finditer(line):
                symbols.add(match.group(1))
        for match in INLINE_RE.finditer(text):
            symbols.add(match.group(1))
    return symbols


def called_symbols(src_dirs: list[Path]) -> dict[str, list[str]]:
    calls: dict[str, list[str]] = {}
    for src_dir in src_dirs:
        for source in sorted(src_dir.rglob("*")):
            if source.suffix not in {".cpp", ".h"}:
                continue
            text = source.read_text(encoding="utf-8", errors="ignore")
            for match in CALL_RE.finditer(text):
                calls.setdefault(match.group(1), []).append(str(source))
    return calls


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk-dir", type=Path, default=None,
                        help="obs include dir (default: /usr/include/obs or $OBS_INCLUDE_DIR)")
    parser.add_argument("--header-dir", type=Path, action="append", default=[],
                        help="additional declaration roots (e.g. the pinned obs-websocket API)")
    parser.add_argument("--src", type=Path, nargs="+", default=[Path("src")])
    parser.add_argument("--allow", nargs="*", default=[],
                        help="extra symbols to treat as known (e.g. locally defined)")
    args = parser.parse_args()

    sdk_dir = args.sdk_dir
    if sdk_dir is None:
        import os
        env = os.environ.get("OBS_INCLUDE_DIR")
        sdk_dir = Path(env) if env else Path("/usr/include/obs")
    if not sdk_dir.is_dir():
        print(f"error: SDK header dir not found: {sdk_dir}", file=sys.stderr)
        return 1

    declared = header_symbols(sdk_dir)
    if not declared:
        print(f"error: no declared SDK symbols parsed from {sdk_dir}", file=sys.stderr)
        return 1
    for header_dir in args.header_dir:
        if not header_dir.is_dir():
            print(f"error: companion header dir not found: {header_dir}", file=sys.stderr)
            return 1
        companion = header_symbols(header_dir)
        if not companion:
            print(f"error: no declared companion header symbols parsed from {header_dir}", file=sys.stderr)
            return 1
        declared.update(companion)
    known = declared | LOCAL_MACROS | MODULE_CALLBACKS | set(args.allow)

    unknown = {name: files for name, files in called_symbols(args.src).items()
               if name not in known}
    if unknown:
        print("error: symbols called but absent from declared API headers:")
        for name in sorted(unknown):
            print(f"  {name}  ({sorted(set(unknown[name]))[0]})")
        return 1

    print(f"ok: all obs_*/gs_* calls in {', '.join(str(s) for s in args.src)} "
          f"exist in {', '.join(str(root) for root in [sdk_dir, *args.header_dir])} ({len(known)} known symbols)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
