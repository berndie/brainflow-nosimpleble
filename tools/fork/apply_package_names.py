#!/usr/bin/env python3
"""Give the language packages their brainflow-nosimpleble names, at release time.

    python3 tools/fork/apply_package_names.py [--repository owner/name] [--root DIR] [--check]

Package files in git keep upstream BrainFlow's names, so upstream merges never conflict on
them. Run this right before building release packages (deploy.yml does it after checkout). It
changes only published identifiers: the PyPI, npm, Maven artifact, NuGet and crates.io names,
the repository URLs (from --repository or GITHUB_REPOSITORY) and the Maven publishing target.
Import names stay `brainflow`. The PyPI long description gets the README fork notice on top.

Every edit must match exactly once; if upstream reformats a file, the script fails instead of
publishing under the wrong name. --check runs all edits on a temporary copy (used in CI).
"""

import argparse
import json
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
UPSTREAM_REPOSITORY = 'brainflow-dev/brainflow'
FILES = (
    'python_package/setup.py',
    'python_package/README.md',
    'nodejs_package/package.json',
    'java_package/brainflow/pom.xml',
    'csharp_package/brainflow/brainflow/brainflow.csproj',
    'rust_package/brainflow/Cargo.toml',
    'README.md',
)
NOTICE = re.compile(r'^<!-- fork-notice:start.*?^<!-- fork-notice:end -->\n', re.M | re.S)


class Edits:
    def __init__(self, root):
        self.root = root

    # Files are edited with LF line endings and written back with the ones they had (Windows
    # runners check out with CRLF).
    def _read(self, rel):
        raw = (self.root / rel).read_bytes().decode('utf-8')
        return raw.replace('\r\n', '\n'), '\r\n' in raw

    def _write(self, rel, text, crlf):
        if crlf:
            text = text.replace('\n', '\r\n')
        (self.root / rel).write_bytes(text.encode('utf-8'))

    def replace(self, rel, old, new, count=1):
        text, crlf = self._read(rel)
        found = text.count(old)
        if new in text and found == 0:
            return  # already applied
        if found != count:
            raise RuntimeError('%s: expected %d occurrence(s) of %r, found %d' % (rel, count, old, found))
        self._write(rel, text.replace(old, new), crlf)

    def prepend_notice(self, rel, notice):
        text, crlf = self._read(rel)
        if not NOTICE.search(text):
            self._write(rel, notice + '\n' + text, crlf)


def apply(root, names, repository):
    e = Edits(root)
    url = 'https://github.com/%s' % repository if repository else None

    readme, _ = e._read('README.md')
    notice = NOTICE.search(readme)
    if notice is None:
        raise RuntimeError('README.md: fork notice block not found')

    # Python / PyPI (import name stays brainflow)
    e.replace('python_package/setup.py', "name='brainflow',", "name='%s'," % names['python'])
    e.prepend_notice('python_package/README.md', notice.group(0))
    # npm
    e.replace('nodejs_package/package.json', '"name": "brainflow",', '"name": "%s",' % names['npm'])
    # Maven: artifact and publishing target (deploy.yml publishes to distributionManagement)
    e.replace('java_package/brainflow/pom.xml', '<groupId>org.brainflow</groupId>\n  <artifactId>brainflow</artifactId>',
              '<groupId>org.brainflow</groupId>\n  <artifactId>%s</artifactId>' % names['maven_artifact_id'])
    e.replace('java_package/brainflow/pom.xml', '<name>brainflow</name>', '<name>%s</name>' % names['maven_artifact_id'])
    # NuGet (namespace stays brainflow)
    e.replace('csharp_package/brainflow/brainflow/brainflow.csproj', '<PackageId>brainflow</PackageId>',
              '<PackageId>%s</PackageId>\n    <PackageLicenseExpression>MIT</PackageLicenseExpression>\n'
              '    <PackageProjectUrl>%s</PackageProjectUrl>\n'
              '    <Description>BrainFlow without SimpleBLE: Bluetooth Low Energy via btleplug. Import namespace: brainflow.</Description>'
              % (names['nuget'], url or 'https://github.com/%s' % UPSTREAM_REPOSITORY))
    # crates.io: keep the library name so `use brainflow::...` still works
    e.replace('rust_package/brainflow/Cargo.toml', '[package]\nname = "brainflow"\n',
              '[lib]\nname = "brainflow"\n\n[package]\nname = "%s"\n' % names['cargo'])

    if url and repository != UPSTREAM_REPOSITORY:
        upstream_url = 'https://github.com/%s' % UPSTREAM_REPOSITORY
        e.replace('python_package/setup.py', "url='%s'," % upstream_url, "url='%s'," % url)
        e.replace('nodejs_package/package.json', '"url": "%s"' % upstream_url, '"url": "%s"' % url)
        e.replace('rust_package/brainflow/Cargo.toml', 'repository = "%s"' % upstream_url, 'repository = "%s"' % url)
        e.replace('java_package/brainflow/pom.xml', 'https://maven.pkg.github.com/%s' % UPSTREAM_REPOSITORY,
                  'https://maven.pkg.github.com/%s' % repository)
        e.replace('java_package/brainflow/pom.xml', 'GitHub brainflow-dev Apache Maven Packages',
                  'GitHub %s Apache Maven Packages' % repository.split('/')[0])


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--repository', default=os.environ.get('GITHUB_REPOSITORY'),
                        help='owner/name of the fork on GitHub (default: GITHUB_REPOSITORY)')
    parser.add_argument('--root', type=Path, default=ROOT)
    parser.add_argument('--check', action='store_true', help='apply to a temporary copy only')
    args = parser.parse_args()
    names = json.loads((Path(__file__).with_name('package_names.json')).read_text(encoding='utf-8'))

    if not args.repository:
        print('note: no --repository or GITHUB_REPOSITORY; repository URLs stay unchanged')
    try:
        if args.check:
            with tempfile.TemporaryDirectory() as tmp:
                for rel in FILES:
                    (Path(tmp) / rel).parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(args.root / rel, Path(tmp) / rel)
                apply(Path(tmp), names, args.repository or 'example/brainflow-nosimpleble')
            print('package renames apply cleanly')
        else:
            apply(args.root, names, args.repository)
            print('applied %s package names' % names['fork_name'])
    except RuntimeError as err:
        sys.exit('error: %s (update tools/fork/apply_package_names.py for the new upstream layout)' % err)


if __name__ == '__main__':
    main()
