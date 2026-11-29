# brainflow-nosimpleble BLE: port and adapters

This is the BLE layer of brainflow-nosimpleble: cross-platform BLE for BrainFlow without
SimpleBLE.

BrainFlow's Bluetooth Low Energy boards (Ganglion native, Muse 2/S, Muse S Athena, BrainAlive,
AAVAA v3) no longer depend on a specific BLE library. They talk to a **port**, a small C ABI
owned by BrainFlow. A BLE stack plugs in as an **adapter** that implements it.

```
 board drivers (ganglion_native.cpp, muse.cpp, ...)    unchanged from upstream BrainFlow
        │  simpleble_* helpers, simplecble/types.h       src/ble/compat (type aliases only)
        ▼
 BLELibBoard ──► ble_port (C++): function table, bound once      src/ble/port/ble_port.cpp
        │
        ▼  brainflow_ble.h  (the port: C ABI, versioned)          src/ble/include/brainflow_ble/
 ┌──────────────┬───────────────────┐
 │ btleplug     │ mock              │  adapters
 │ (Rust)       │ (C++, simulated)  │  src/ble/adapters/*
 └──────────────┴───────────────────┘
```

## Why this design

* **Licensing.** SimpleBLE moved to BUSL-1.1, which needs a paid licence for commercial use. The
  default adapter uses [btleplug](https://github.com/deviceplug/btleplug) (MIT / Apache-2.0 /
  BSD-3-Clause). `tools/ble/check_adapter_licenses.py` fails if any linked crate on any shipped
  platform stops being permissive.
* **Swapping stacks costs one adapter, not five drivers.** The port mirrors the subset of the
  SimpleBLE C API that BrainFlow used (`simpleble_X` became `bf_ble_X`). `BLELibBoard` keeps
  upstream's `simpleble_*` helper names and `src/ble/compat/simplecble/*.h` aliases the types,
  so the drivers are upstream's files and new upstream BLE boards compile unchanged.
* **Testing without hardware.** The mock adapter simulates a Ganglion, so the contract suite
  and real driver code run in CI.
* **A C ABI at the boundary.** It keeps the existing runtime-loaded layout (`BoardController`
  plus one BLE library next to it), works across compilers and languages (the adapter is
  Rust), and is versioned via `bf_ble_get_api_version`.

## The contract

The contract is written out at the top of
[`brainflow_ble.h`](include/brainflow_ble/brainflow_ble.h). Its main rules:

* The caller owns every handle (including peripherals passed to scan callbacks) and releases it
  exactly once. Strings and buffers are malloc'd and freed with `bf_ble_free`.
* Callbacks never run inside the registering call. They run on an adapter thread, in order.
* After `unsubscribe` or `*_release_handle` returns, the matching callbacks are not running and
  never run again.
* `scan_stop` does not wait for running scan callbacks. Drivers may call it while holding a lock
  that their scan callback takes.
* `connect` returns once services are discovered.

[`src/ble/tests/ble_port_contract_test.cpp`](tests/ble_port_contract_test.cpp) checks
these rules against any adapter.

## Adapters

| Adapter  | Library                                              | Purpose                                          |
|----------|------------------------------------------------------|--------------------------------------------------|
| btleplug | `libbrainflow_ble.so` / `.dylib`, `brainflow_ble.dll` (`brainflow_ble32.dll` for 32-bit Windows) | production: BlueZ, WinRT, CoreBluetooth, Android |
| mock     | `libbrainflow_ble_mock.so` (built with `BUILD_TESTS`)  | tests: simulated Ganglion (firmware 3)           |

Adapter selection at runtime: `BRAINFLOW_BLE_LIB=<full path>` overrides the default library
next to `BoardController`. `BRAINFLOW_BLE_DEBUG=1` makes the btleplug adapter log errors to
stderr.

## Building and testing

```bash
cmake -G Ninja -DBUILD_BLE=ON -DBUILD_TESTS=ON -DWARNINGS_AS_ERRORS=ON ..   # needs cargo (Rust >= 1.85)
ninja

build/tests/brainflow_tests --gtest_filter='BlePort*'                       # contract tests, mock adapter
BRAINFLOW_BLE_LIB=$PWD/compiled/libbrainflow_ble.so \
  build/tests/brainflow_tests --gtest_filter='BlePort*'                     # same suite, btleplug adapter
BRAINFLOW_BLE_LIB=$PWD/compiled/libbrainflow_ble_mock.so \
  python3 src/ble/tests/ganglion_mock_e2e.py                                # Ganglion driver end-to-end via Python
(cd src/ble/adapters/btleplug && cargo test)                                # adapter unit tests
python3 tools/ble/check_adapter_licenses.py                                 # licence gate
```

Pass `-DCARGO_EXECUTABLE=...` if cargo is not on `PATH`, and
`-DBRAINFLOW_BLE_RUST_TARGET=<triple>` to cross-compile the adapter.

## Platform status

| Platform        | State                                                                                  |
|-----------------|----------------------------------------------------------------------------------------|
| Linux x64       | Builds and links. Contract and end-to-end tests pass on the mock adapter. The btleplug adapter loads and reports "no adapter" cleanly without BlueZ. Not yet tested against a real device. |
| Windows         | Code paths exist (WinRT via btleplug). Built in CI (`run_windows.yml`, `deploy_cpp_libs.yml`) for x64 and Win32 (`i686-pc-windows-msvc`); `MSVC_RUNTIME=static` builds the adapter with `+crt-static`. Not tested against a device. |
| macOS           | Code paths exist (CoreBluetooth). Each `CMAKE_OSX_ARCHITECTURES` entry is a separate cargo build, merged with `lipo`; `CMAKE_OSX_DEPLOYMENT_TARGET` is passed to cargo (at least 11.0 for arm64). Built in CI; the btleplug contract run is skipped there because TCC can kill unbundled binaries that touch CoreBluetooth. |
| iOS             | Static linking is wired (`STATIC_BRAINFLOW_BLE`). Not built yet.                       |
| Android         | Static linking is wired, but **not functional**: `bf_ble_android_set_jvm` must call `btleplug::platform::init` with a `JNIEnv`, and btleplug's droidplug Java classes must be packaged into the AAR (this replaces the old SimpleBLE bridge jar). |

## Follow-ups

* CI: upstream workflows install Rust through `.github/actions/setup-rust-ble` (or
  `tools/ble/install_rust.sh` in manylinux); the BLE checks live in `.github/workflows/fork_ble.yml`.
* Android: implement the JVM hook and package droidplug (`tools/build_android_aar.py` has a
  TODO; `tools/package_android_aar.py --extra-jar` ships extra jars). The SimpleBLE bridge jar
  and `libsimpleble-c.so` are no longer packaged.
* Apple: universal macOS dylib, iOS XCFramework slices (`tools/apple/*`).
* manylinux: CI installs rustup inside the container (`dbus-devel` was already installed). Run
  `cargo vendor` for offline builds.
