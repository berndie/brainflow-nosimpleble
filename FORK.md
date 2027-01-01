# brainflow-nosimpleble

brainflow-nosimpleble is BrainFlow with cross-platform Bluetooth Low Energy support, but without
SimpleBLE. It is a fork of [brainflow-dev/brainflow](https://github.com/brainflow-dev/brainflow)
that replaces SimpleBLE (BUSL-1.1, which needs a paid licence for commercial use) with
[btleplug](https://github.com/deviceplug/btleplug) (MIT / Apache-2.0 / BSD-3-Clause) behind a
BrainFlow-owned BLE port. The BrainFlow API is unchanged. Everything else, including new boards,
comes from upstream.

BLE runs on Linux (BlueZ), Windows (WinRT) and macOS (CoreBluetooth). Android and iOS are in
progress; [src/ble/README.md](src/ble/README.md#platform-status) has the per-platform status.

## How the fork is laid out

The fork keeps its changes in its own files so that merging upstream rarely conflicts.

| Fork-owned (never in upstream)                     | Purpose                                                    |
|----------------------------------------------------|------------------------------------------------------------|
| `src/ble/`                                         | BLE port, btleplug and mock adapters, compat headers, tests ([README](src/ble/README.md)) |
| `tools/ble/`                                       | adapter licence check, Rust installer for build containers |
| `tools/fork/`                                      | upstream sync script, SimpleBLE guard                      |
| `.github/actions/setup-rust-ble/`                  | Rust setup used by the upstream workflows                  |
| `.github/workflows/fork_*.yml`                     | BLE checks and the weekly upstream sync                    |
| `FORK.md`                                          | this file                                                  |

Changes to upstream files, kept as small as possible:

* `third_party/SimpleBLE` is deleted.
* `README.md` starts with a fork notice between `fork-notice` markers. The sync script keeps
  it on top if upstream rewrites the README opening.
* `src/board_controller/ble_lib_board.{h,cpp}` keep upstream's `simpleble_*` driver API but
  forward to the BLE port. `src/ble/compat/simplecble/*.h` provide the type names, so the BLE
  drivers are upstream's files.
* Three driver bug fixes (scan-stop deadlock in Ganglion, Muse, AAVAA; Ganglion firmware read).
  They do not depend on the fork and should be sent upstream.
* Release workflows (see "Releasing" below): `deploy.yml` builds its libraries through
  `deploy_cpp_libs.yml` (now also `workflow_call`) instead of upstream's S3 bucket, applies the
  package names, ships `THIRD-PARTY-NOTICES.txt` and publishes to the fork's registries;
  `deploy_julia.yml` points Julia at the fork's GitHub Release; `test_release.yml` installs
  `brainflow-nosimpleble`; `dockerhub.yml` only runs in upstream's repository.
* A few lines in `src/board_controller/build.cmake`, `src/tests/build.cmake`, the workflows
  (Rust setup, `-DBUILD_BLE=ON` in release builds), package library lists (`brainflow_ble`
  instead of `simpleble-c`), `LICENSE`, Android AAR scripts and build docs.
* Upstream workflow steps that build SimpleBLE stay in place, but their `if:` also requires
  `hashFiles('third_party/SimpleBLE/...') != ''`, so they never run in the fork. Disable such
  steps this way instead of deleting them: a one-line change rarely conflicts when upstream edits
  the steps around it. `tools/fork/check_no_simpleble.sh` allows only these steps.

## Package names

Published packages are named `brainflow-nosimpleble`, so they do not clash with upstream's
`brainflow` on PyPI, npm, NuGet, crates.io and GitHub Packages (Maven artifact
`org.brainflow:brainflow-nosimpleble`). Switching from upstream is a package swap:

| Language | Install                                   | Code                                        |
|----------|-------------------------------------------|---------------------------------------------|
| Python   | `pip install brainflow-nosimpleble`        | unchanged (`import brainflow`)              |
| Java     | artifact `org.brainflow:brainflow-nosimpleble` | unchanged (`import brainflow.*`)         |
| C#       | NuGet `brainflow-nosimpleble`               | unchanged (`using brainflow;`)              |
| Rust     | `brainflow-nosimpleble = "<version>"`       | unchanged (`use brainflow::...`)            |
| Node.js  | `npm install brainflow-nosimpleble`         | `require('brainflow-nosimpleble')` / `from 'brainflow-nosimpleble'` |

Install one or the other, not both: except on npm they provide the same import name.

The names live only in `tools/fork/package_names.json`. The package files in git keep upstream's
names; `tools/fork/apply_package_names.py` rewrites them at release time, as upstream's
`deploy.yml` already does for version numbers. It also points repository URLs and Maven
publishing at the fork (from `GITHUB_REPOSITORY`) and puts the README fork notice on the PyPI
page. Each edit must match exactly once, and `fork_ble.yml` runs it with `--check`, so an upstream
change that moves one of those lines fails CI instead of publishing under the wrong name.

To build packages with the fork names locally:

```bash
python3 tools/fork/apply_package_names.py --repository <owner>/brainflow-nosimpleble
```

(this edits the working tree; `git checkout -- python_package nodejs_package java_package csharp_package rust_package` undoes it).

## Following upstream

```bash
tools/fork/sync_upstream.sh            # merge upstream master into the current branch
```

The script merges (never rebases), drops upstream changes to `third_party/SimpleBLE`
automatically, stops on any other conflict, and runs `tools/fork/check_no_simpleble.sh`.
`.github/workflows/fork_sync_upstream.yml` does the same weekly and opens a pull request from
`sync/upstream`. Add a `FORK_SYNC_TOKEN` secret so that pull request triggers CI. Merge it with a
merge commit, not a squash.

When upstream adds a BLE board, it compiles against the compat layer unchanged. If it uses a
SimpleBLE function the port does not have yet, the guard or the build fails. Add the function to
the port (`brainflow_ble.h`, both adapters, `ble_port_fields.inc`) and to `BLELibBoard`.

## Releasing

Versions follow the upstream release the fork is built from, plus `.postN` when the fork releases
the same upstream version again: `5.24.0`, `5.24.0.post1`, `5.24.0.post2`.
`tools/fork/release_version.py` maps it to what each registry accepts:

| Where                        | `5.24.0.post1` becomes |
|------------------------------|------------------------|
| PyPI, Maven, git tag, native | `5.24.0.post1`         |
| NuGet                        | `5.24.0.1`             |
| npm, Julia (SemVer)          | `5.24.0-post1` (a SemVer pre-release; `deploy.yml` still tags it `latest`) |

Steps:

1. Merge the upstream release (`tools/fork/sync_upstream.sh`) and make sure CI is green.
2. Actions → **Run Deploy** → `version` = e.g. `5.24.0.post1`, `publish` = `false`. Check the
   `release_<version>` workflow artifact (wheel, jar, nupkg, npm tgz, MATLAB tar,
   `compiled_libs.tar`, `THIRD-PARTY-NOTICES.txt`).
3. Run it again with `publish` = `true`. This creates the GitHub Release and tag, then publishes
   to PyPI, npm, NuGet and GitHub Packages (Maven). The tag must not exist yet.
4. Actions → **Bump Julia Version** with the same version and `publish` = `true` (commits the
   Julia artifact pointing at the new release's `compiled_libs.tar`).
5. Actions → **Test Release** with the same version.

Not published: crates.io (the crate bundles all native libraries, far above the 10 MB crates.io
limit), Docker Hub, the Android AAR and Apple XCFrameworks (BLE not ready there yet).

### Secrets and settings

Secrets and variables live in the fork on GitHub under **Settings → Secrets and variables →
Actions** (tabs "Secrets" and "Variables").

No long-lived registry tokens: PyPI, npm and NuGet use trusted publishing (GitHub OIDC), the
GitHub Release and Maven use the workflow's `GITHUB_TOKEN`. Each registry trusts this repository
and the workflow file `deploy.yml` (renaming the file breaks publishing until the policies are
updated). Leave "environment" empty in every policy.

| Secret / variable | Used for | How to get it |
|-------------------|----------|---------------|
| `NUGET_USER` (variable) | NuGet login | your nuget.org profile name (not the e-mail address) |
| `NPM_TOKEN` (secret, first release only) | first npm publish | npm cannot trust a package that does not exist yet: npmjs.com → Access Tokens → Granular token, read and write packages. Delete it after the first release. |
| `FORK_SYNC_TOKEN` (secret, optional) | weekly upstream sync PR triggers CI | GitHub → Settings → Developer settings → Fine-grained token for the fork with Contents and Pull requests read/write. |

PyPI: pypi.org → Account settings → **Publishing** → "Add a new pending publisher" → GitHub:
PyPI project name `brainflow-nosimpleble`, owner = your GitHub user/org, repository
`brainflow-nosimpleble`, workflow `deploy.yml`. The pending publisher creates the project on the
first release (no manual upload); it does not reserve the name until then.

npm: after the first release (published with `NPM_TOKEN`), npmjs.com → package
`brainflow-nosimpleble` → **Settings** → Trusted Publisher → GitHub Actions: owner, repository
`brainflow-nosimpleble`, workflow `deploy.yml`. Then delete the `NPM_TOKEN` secret and the token
on npmjs.com, and optionally set "Publishing access" to disallow tokens.

NuGet:

1. nuget.org → your account → **Trusted Publishing** → add a GitHub Actions policy: repository
   owner = your GitHub user/org, repository = `brainflow-nosimpleble`, workflow file =
   `deploy.yml`, environment empty.
2. In the fork: **Settings → Secrets and variables → Actions → Variables** → `NUGET_USER`.

Also check:

* **Settings → Actions → General → Workflow permissions**: "Read and write permissions" (or
  keep read-only; `deploy.yml` requests `contents: write` and `packages: write` itself, which
  works unless an organization policy blocks it).
* Only repository admins can run the deploy workflows (permission check step).
* Maven users need a GitHub token with `read:packages` to download from GitHub Packages; the
  release notes list the coordinates.

### Third-party notices

`tools/fork/generate_third_party_notices.py` writes `THIRD-PARTY-NOTICES.txt` (BrainFlow's
license, every C/C++ component under `third_party/`, and every Rust crate linked into the BLE
adapter with its license files). `deploy.yml` puts it next to the libraries in every package and
on the GitHub Release; `fork_ble.yml` runs it on every push. When upstream adds a
`third_party/` directory, the script fails until it is added to `CPP_COMPONENTS`.
