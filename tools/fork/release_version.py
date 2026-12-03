#!/usr/bin/env python3
"""Map a brainflow-nosimpleble release version to the version string each package registry accepts.

    python3 tools/fork/release_version.py 5.24.0.post1            # prints the mapping
    python3 tools/fork/release_version.py 5.24.0.post1 --github-output

Fork releases follow the upstream version they are built from, plus an optional PEP 440
post-release number: `5.24.0` or `5.24.0.post1`, `5.24.0.post2`, ... (bump postN to re-release
the same upstream version). Not every registry accepts `.postN`, so each one gets an equivalent:

    pypi, maven, native, tag   5.24.0.post1   (PEP 440; Maven and CMake accept it as is)
    nuget                      5.24.0.1       (4-part numeric version, a normal release)
    semver (npm, cargo, julia) 5.24.0-post1   (SemVer has no 4th part; -post1 is a pre-release
                                               tag, so `npm install pkg@^5.24.0-post1` does not
                                               pick up 5.25.0-post1 automatically)

With --github-output the values are appended to $GITHUB_OUTPUT as `<key>=<value>` lines.
"""

import argparse
import os
import re
import sys

VERSION_RE = re.compile(r'^(\d+)\.(\d+)\.(\d+)(?:\.post(\d+))?$')


def mapping(version):
    m = VERSION_RE.match(version)
    if m is None:
        raise ValueError('version must look like 5.24.0 or 5.24.0.post1, got %r' % version)
    base = '%s.%s.%s' % m.group(1, 2, 3)
    post = m.group(4)
    return {
        'pypi': version,
        'maven': version,
        'native': version,
        'tag': version,
        'nuget': '%s.%s' % (base, post) if post else base,
        'semver': '%s-post%s' % (base, post) if post else base,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('version')
    parser.add_argument('--github-output', action='store_true')
    args = parser.parse_args()
    try:
        versions = mapping(args.version.strip())
    except ValueError as err:
        sys.exit('error: %s' % err)
    lines = ['%s=%s' % kv for kv in versions.items()]
    print('\n'.join(lines))
    if args.github_output:
        with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as out:
            out.write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
