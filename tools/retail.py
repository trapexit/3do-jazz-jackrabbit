#!/usr/bin/env python3
"""Locate and verify the user-supplied retail Jazz Jackrabbit CD files.

This repository contains no game data. Run this file directly to check that
orig/Jazz/ holds the exact files the converters were written against.
"""

import argparse
import hashlib
from pathlib import Path
import sys

BASE = Path(__file__).resolve().parent.parent
ORIGINAL = BASE / 'orig' / 'Jazz'
MANIFEST = BASE / 'docs' / 'evidence' / 'oracle-jazz-files.sha256'
SHOWN = 20


def require(original=ORIGINAL):
    """Stop with directions, not a traceback, when the retail files are absent."""
    if not (Path(original) / 'FILE0001.EXE').is_file():
        raise SystemExit(
            f'Retail game files not found in {original}\n'
            'Copy the JAZZ directory of your Jazz Jackrabbit CD there, with upper-case\n'
            'names, then run: python3 -B tools/retail.py\n'
            'See docs/ASSETS.md.')


def verify(original=ORIGINAL):
    """Return (missing, changed) names against the pinned CD release."""
    missing, changed = [], []
    for line in MANIFEST.read_text().splitlines():
        expected, name = line.split(maxsplit=1)
        name = name.removeprefix('./')
        path = Path(original) / name
        if not path.is_file():
            missing.append(name)
            continue
        with path.open('rb') as stream:
            if hashlib.file_digest(stream, 'sha256').hexdigest() != expected:
                changed.append(name)
    return missing, changed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--original', type=Path, default=ORIGINAL)
    args = parser.parse_args()
    require(args.original)
    missing, changed = verify(args.original)
    for label, names in (('missing', missing), ('different', changed)):
        for name in names[:SHOWN]:
            print(f'{label}: {name}')
        if len(names) > SHOWN:
            print(f'{label}: {len(names) - SHOWN} more')
    if missing or changed:
        sys.exit(f'{len(missing)} files missing, {len(changed)} different. '
                 'See docs/ASSETS.md.')
    print(f'All retail files verified in {args.original}')


if __name__ == '__main__':
    main()
