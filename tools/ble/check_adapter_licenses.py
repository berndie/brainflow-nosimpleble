#!/usr/bin/env python3
"""Fail if any crate linked into the btleplug BLE adapter has a non-permissive license.

Evaluates each crate's SPDX expression (AND/OR/WITH, legacy "A/B") against an allowlist of
licenses that permit commercial, closed-source redistribution. Checks every platform BrainFlow
ships to, and only normal (linked) dependencies, not build tools.

    python3 tools/ble/check_adapter_licenses.py [--cargo cargo] [--manifest path/Cargo.toml]
"""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

ALLOWED = {
    'MIT', 'Apache-2.0', 'BSD-2-Clause', 'BSD-3-Clause', 'ISC', 'Zlib', 'BSL-1.0',
    'Unicode-3.0', 'Unicode-DFS-2016', 'Unlicense', 'CC0-1.0', '0BSD',
}
TARGETS = [
    'x86_64-unknown-linux-gnu', 'aarch64-unknown-linux-gnu',
    'x86_64-pc-windows-msvc', 'i686-pc-windows-msvc',
    'x86_64-apple-darwin', 'aarch64-apple-darwin', 'aarch64-apple-ios', 'aarch64-apple-ios-sim',
    'aarch64-linux-android', 'armv7-linux-androideabi', 'x86_64-linux-android',
]


def is_permissive(expr):
    if not expr:
        return False
    expr = expr.replace('/', ' OR ')
    expr = re.sub(r'\s+WITH\s+[A-Za-z0-9.\-]+', '', expr)
    tokens = re.findall(r'\(|\)|[A-Za-z0-9.\-+]+', expr)
    py = []
    for t in tokens:
        if t in ('(', ')'):
            py.append(t)
        elif t == 'AND':
            py.append('and')
        elif t == 'OR':
            py.append('or')
        else:
            py.append(str(t in ALLOWED))
    try:
        return bool(eval(' '.join(py), {'__builtins__': {}}))
    except SyntaxError:
        return False


def crates_for_target(cargo, manifest, target):
    out = subprocess.run(
        [cargo, 'tree', '--manifest-path', str(manifest), '--target', target, '-e', 'normal',
         '--prefix', 'none', '--format', '{p}\t{l}'],
        check=True, capture_output=True, text=True).stdout
    crates = {}
    for line in out.splitlines():
        if '\t' not in line:
            continue
        pkg, lic = line.split('\t', 1)
        name = ' '.join(pkg.split()[:2])
        # cargo tree marks already-printed subtrees with a trailing "(*)"
        crates[name] = re.sub(r'\s*\(\*\)$', '', lic.strip())
    return crates


def main():
    root = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser()
    parser.add_argument('--cargo', default='cargo')
    parser.add_argument('--manifest', default=root / 'src/ble/adapters/btleplug/Cargo.toml')
    parser.add_argument('--json', help='write the crate -> license map to this file')
    args = parser.parse_args()

    all_crates = {}
    for target in TARGETS:
        all_crates.update(crates_for_target(args.cargo, args.manifest, target))
    own = 'brainflow_ble'
    bad = {c: l for c, l in sorted(all_crates.items())
           if not c.startswith(own + ' ') and not is_permissive(l)}
    if args.json:
        Path(args.json).write_text(json.dumps(all_crates, indent=2, sort_keys=True))
    print('checked %d crates across %d targets' % (len(all_crates), len(TARGETS)))
    if bad:
        for c, l in bad.items():
            print('NOT PERMISSIVE: %s: %s' % (c, l or '<no license field>'))
        return 1
    print('all adapter dependencies are permissively licensed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
