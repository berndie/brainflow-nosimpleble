#!/usr/bin/env python3
"""Write THIRD-PARTY-NOTICES.txt for brainflow-nosimpleble release packages.

    python3 tools/fork/generate_third_party_notices.py [--out FILE] [--cargo cargo]

Release packages (wheel, jar, npm, NuGet, MATLAB, compiled_libs.tar) ship native libraries that
contain or link third-party code. MIT, BSD and Apache-2.0 require their copyright and license
text to travel with binary copies, so deploy.yml runs this script and copies the result next to
the libraries in every package.

Two sources:
  * Rust crates linked into the btleplug BLE adapter, for every target BrainFlow ships to (the
    same crate set tools/ble/check_adapter_licenses.py checks). License files are read from the
    crate sources cargo has downloaded.
  * C/C++ code under third_party/, from the list in CPP_COMPONENTS below. When upstream adds a
    third_party directory that the libraries use, add it there; the script fails on directories
    it does not know about.

Fails if a crate ships no license file, so a release never goes out with a silent gap.
"""

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'ble'))
from check_adapter_licenses import TARGETS  # noqa: E402

ADAPTER_MANIFEST = ROOT / 'src/ble/adapters/btleplug/Cargo.toml'
OWN_CRATE = 'brainflow_ble'
LICENSE_FILE = re.compile(r'^(LICEN[CS]E|COPYING|COPYRIGHT|NOTICE|UNLICENSE)([-_.].*)?$', re.I)

MIT_TEMPLATE = '''MIT License

{copyright}

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
'''

# third_party directory -> (component, license, sources). A source is a file path relative to
# third_party/, a (file, first_line_marker, last_line_marker) excerpt, or ('text', literal).
CPP_COMPONENTS = {
    'DSPFilters': ('DSPFilters by Vinnie Falco', 'MIT', [
        ('DSPFilters/source/Filter.cpp', 'License: MIT License', 'THE SOFTWARE.')]),
    'Eigen': ('Eigen', 'MPL-2.0', [('text',
        'Eigen headers are used unmodified under the Mozilla Public License 2.0\n'
        '(https://mozilla.org/MPL/2.0/). Source code: https://gitlab.com/libeigen/eigen\n'
        'and third_party/Eigen in https://github.com/brainflow-dev/brainflow.\n')]),
    'ant_neuro': ('eego amplifier Interface SDK (eemagine Medical Imaging Solutions GmbH)',
                  'eego SDK license (BSD-style with advertising clause)', ['ant_neuro/LICENSE']),
    'fmt': ('{fmt}', 'MIT', ['fmt/LICENSE.rst']),
    'gForceSDKCXX': ('gForce SDK (OYMotion)', 'Apache-2.0', ['gForceSDKCXX/LICENSE']),
    'http': ('http.h by Mattias Gustavsson', 'MIT OR Unlicense', [
        ('http/http.h', 'ALTERNATIVE A - MIT License', 'SOFTWARE.')]),
    'json': ('JSON for Modern C++ by Niels Lohmann', 'MIT', [
        ('json/json.hpp', 'JSON for Modern C++', 'SOFTWARE.')]),
    'kdtree': ('kdtree by gishi523', 'MIT', ['kdtree/LICENSE']),
    'kissfft': ('KISS FFT', 'BSD-3-Clause', ['kissfft/COPYING', 'kissfft/LICENSES/BSD-3-Clause']),
    'libsvm': ('LIBSVM', 'BSD-3-Clause', ['libsvm/COPYRIGHT']),
    'neurosdk': ('NeuroSDK (Callibri & BrainBit)', 'MIT', ['neurosdk/LICENSE.txt']),
    'onnxruntime': ('ONNX Runtime (Microsoft)', 'MIT', [
        'onnxruntime/LICENSE.txt', 'onnxruntime/ThirdPartyNotices.txt']),
    'oscpp': ('oscpp by Stefan Kersten', 'MIT', ['oscpp/LICENSE']),
    'periphery': ('c-periphery by Ivan (Vanya) A. Sergeev', 'MIT', ['periphery/LICENSE']),
    'spdlog': ('spdlog by Gabi Melman', 'MIT', [
        ('text', MIT_TEMPLATE.format(copyright='Copyright (c) 2016 Gabi Melman.')),
        'spdlog/fmt/bundled/LICENSE.rst']),
    'synchroni': ('Synchroni sensor SDK (OYMotion)', 'BSD-2-Clause (headers)', [
        ('synchroni/inc/export.h', 'Copyright 2017, OYMotion Inc.', 'DAMAGE.')]),
    'unicorn': ('Unicorn SDK (g.tec neurotechnology GmbH)', 'MIT', ['unicorn/LICENSE']),
    'wavelib': ('wavelib by Rafat Hussain', 'BSD-3-Clause', ['wavelib/COPYRIGHT']),
}


def read_source(src):
    if isinstance(src, str):
        return (ROOT / 'third_party' / src).read_text(encoding='utf-8', errors='replace')
    if src[0] == 'text':
        return src[1]
    path, first, last = src
    lines = (ROOT / 'third_party' / path).read_text(encoding='utf-8', errors='replace').splitlines()
    start = next(i for i, l in enumerate(lines) if first in l)
    end = next(i for i in range(start, len(lines)) if lines[i].rstrip().endswith(last))
    return '\n'.join(re.sub(r'^\s*(\*|//)? ?', '', l) for l in lines[start:end + 1]) + '\n'


def cargo_crates(cargo):
    """name -> (version, license, crate dir) for crates linked into the adapter on any target."""
    linked = set()
    for target in TARGETS:
        out = subprocess.run(
            [cargo, 'tree', '--manifest-path', str(ADAPTER_MANIFEST), '--target', target,
             '-e', 'normal', '--prefix', 'none', '--format', '{p}'],
            check=True, capture_output=True, text=True).stdout
        for line in out.splitlines():
            parts = line.split()
            if len(parts) >= 2:
                linked.add((parts[0], parts[1].lstrip('v')))
    meta = json.loads(subprocess.run(
        [cargo, 'metadata', '--format-version', '1', '--manifest-path', str(ADAPTER_MANIFEST)],
        check=True, capture_output=True, text=True).stdout)
    crates = {}
    for pkg in meta['packages']:
        key = (pkg['name'], pkg['version'])
        if key in linked and pkg['name'] != OWN_CRATE:
            crates[key] = (pkg.get('license') or '', Path(pkg['manifest_path']).parent,
                           pkg.get('repository') or '', pkg.get('authors') or [])
    return crates


def section(title, body):
    bar = '=' * 79
    return '%s\n%s\n%s\n\n%s\n' % (bar, title, bar, body.rstrip() + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--out', type=Path, default=ROOT / 'THIRD-PARTY-NOTICES.txt')
    parser.add_argument('--cargo', default='cargo')
    args = parser.parse_args()

    unknown = sorted(p.name for p in (ROOT / 'third_party').iterdir()
                     if p.is_dir() and p.name not in CPP_COMPONENTS)
    if unknown:
        sys.exit('error: third_party/%s not listed in CPP_COMPONENTS of %s'
                 % (', third_party/'.join(unknown), Path(__file__).name))

    crates = cargo_crates(args.cargo)
    missing = []
    parts = [
        'brainflow-nosimpleble third-party notices\n\n'
        'brainflow-nosimpleble (https://github.com/brainflow-dev/brainflow fork without SimpleBLE)\n'
        'is distributed under the MIT License below. Its native libraries include or link the\n'
        'third-party components listed after it, each under its own license.\n\n'
        'Summary:\n'
    ]
    summary = ['  %-45s %s' % (name, lic) for name, lic, _ in CPP_COMPONENTS.values()]
    summary += ['  %-45s %s' % ('%s %s (Rust)' % k, v[0]) for k, v in sorted(crates.items())]
    parts[0] += '\n'.join(summary) + '\n'
    parts.append(section('brainflow-nosimpleble / BrainFlow', (ROOT / 'LICENSE').read_text(encoding='utf-8')))

    for name, lic, sources in CPP_COMPONENTS.values():
        parts.append(section('%s  (%s)' % (name, lic), '\n'.join(read_source(s) for s in sources)))

    # Many crates ship byte-identical license files (mostly the Apache-2.0 text). Texts used by
    # more than one crate are printed once at the end, which keeps the file a fraction of the size.
    def license_files(crate_dir):
        return sorted(p for p in crate_dir.iterdir() if p.is_file() and LICENSE_FILE.match(p.name))

    def text_of(f):
        return f.read_text(encoding='utf-8', errors='replace').strip() + '\n'

    uses = {}
    for _, crate_dir, _, _ in crates.values():
        for f in license_files(crate_dir):
            uses[text_of(f)] = uses.get(text_of(f), 0) + 1
    shared = {}

    def crate_file(f):
        text = text_of(f)
        if uses[text] < 2:
            return text
        ref = shared.setdefault(text, 'shared license text %d' % (len(shared) + 1))
        return '(identical to %s, at the end of this file)\n' % ref

    for (name, version), (lic, crate_dir, repo, authors) in sorted(crates.items()):
        files = license_files(crate_dir)
        body = 'License: %s\n%s\n' % (lic, ('Source: %s\n' % repo) if repo else '')
        if files:
            for f in files:
                body += '\n--- %s ---\n\n%s' % (f.name, crate_file(f))
        elif re.search(r'\bMIT\b', lic) and ' AND ' not in lic:
            # The published crate has no license file (it lives at the repository root), but MIT
            # is one of its licenses: use the MIT terms with the authors from Cargo.toml.
            holders = ', '.join(re.sub(r'\s*<[^>]*>', '', a) for a in authors) or 'the %s contributors' % name
            body += ('\nUsed under the MIT option. The crate package ships no license file; terms\n'
                     'from its Cargo.toml license field, copyright holders from its authors field.\n\n')
            body += MIT_TEMPLATE.format(copyright='Copyright (c) %s' % holders)
        else:
            missing.append('%s %s (%s)' % (name, version, lic))
            continue
        parts.append(section('Rust crate %s %s  (%s)' % (name, version, lic), body))

    if missing:
        sys.exit('error: these crates ship no license file; add their notice by hand to %s:\n  %s'
                 % (Path(__file__).name, '\n  '.join(missing)))

    for text, ref in shared.items():
        parts.append(section(ref[0].upper() + ref[1:], text))

    args.out.write_text('\n'.join(parts), encoding='utf-8')
    print('wrote %s (%d C/C++ components, %d Rust crates)' % (args.out, len(CPP_COMPONENTS), len(crates)))


if __name__ == '__main__':
    main()
