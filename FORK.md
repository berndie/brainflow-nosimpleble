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
* `.github/workflows/deploy.yml` runs `tools/fork/apply_package_names.py` before packaging (see
  "Package names" below).
* A few lines in `src/board_controller/build.cmake`, `src/tests/build.cmake`, the workflows
  (Rust setup, `-DBUILD_BLE=ON` in release builds), package library lists (`brainflow_ble`
  instead of `simpleble-c`), `LICENSE`, Android AAR scripts and build docs.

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
