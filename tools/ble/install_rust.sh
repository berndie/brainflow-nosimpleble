#!/bin/sh
# Installs stable Rust with rustup for the btleplug BLE adapter inside build containers
# (manylinux) that have no Rust. CMake finds cargo in ~/.cargo/bin without changing PATH.
set -eu
if command -v cargo >/dev/null 2>&1 || [ -x "$HOME/.cargo/bin/cargo" ]; then
    exit 0
fi
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal --default-toolchain stable
"$HOME/.cargo/bin/cargo" --version
