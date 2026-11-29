#!/usr/bin/env bash
# Toolchains for building and testing BrainFlow packaging inside the devcontainer:
#   - Rust cross targets for the btleplug BLE adapter (cargo check/build per platform)
#   - Android SDK + NDK (set BRAINFLOW_DEVCONTAINER_SKIP_ANDROID=1 to skip, about 3 GB)
#   - gh-act, to run GitHub Actions Linux jobs locally (needs docker-in-docker)
# Re-running is safe: every step skips work that is already done.
set -euo pipefail

ANDROID_HOME="${ANDROID_HOME:-$HOME/android-sdk}"
ANDROID_CMDLINE_TOOLS_VERSION="${ANDROID_CMDLINE_TOOLS_VERSION:-11076708}"
ANDROID_NDK_VERSION="${ANDROID_NDK_VERSION:-27.2.12479018}"
ANDROID_PLATFORM="${ANDROID_PLATFORM:-android-34}"
ANDROID_BUILD_TOOLS="${ANDROID_BUILD_TOOLS:-34.0.0}"

log() { printf '\n==> %s\n' "$*"; }

install_rust_targets() {
    if ! command -v rustup >/dev/null 2>&1; then
        echo "rustup not found; is the rust devcontainer feature enabled?" >&2
        return 1
    fi
    log "Rust targets for the BLE adapter"
    # check/build only: linking Apple/MSVC targets still needs their native SDKs
    rustup target add \
        x86_64-pc-windows-msvc i686-pc-windows-msvc x86_64-pc-windows-gnu \
        x86_64-apple-darwin aarch64-apple-darwin \
        aarch64-apple-ios aarch64-apple-ios-sim x86_64-apple-ios \
        aarch64-linux-android armv7-linux-androideabi x86_64-linux-android i686-linux-android \
        aarch64-unknown-linux-gnu
}

install_android() {
    if [[ "${BRAINFLOW_DEVCONTAINER_SKIP_ANDROID:-0}" == "1" ]]; then
        log "Skipping Android SDK/NDK (BRAINFLOW_DEVCONTAINER_SKIP_ANDROID=1)"
        return 0
    fi
    local sdkmanager="$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager"
    if [[ ! -x "$sdkmanager" ]]; then
        log "Android command-line tools"
        local tmp
        tmp="$(mktemp -d)"
        curl -fsSL -o "$tmp/cmdline-tools.zip" \
            "https://dl.google.com/android/repository/commandlinetools-linux-${ANDROID_CMDLINE_TOOLS_VERSION}_latest.zip"
        mkdir -p "$ANDROID_HOME/cmdline-tools"
        unzip -q "$tmp/cmdline-tools.zip" -d "$tmp"
        rm -rf "$ANDROID_HOME/cmdline-tools/latest"
        mv "$tmp/cmdline-tools" "$ANDROID_HOME/cmdline-tools/latest"
        rm -rf "$tmp"
    fi
    log "Android SDK packages (platform ${ANDROID_PLATFORM}, NDK ${ANDROID_NDK_VERSION})"
    yes | "$sdkmanager" --sdk_root="$ANDROID_HOME" --licenses >/dev/null || true
    "$sdkmanager" --sdk_root="$ANDROID_HOME" \
        "platform-tools" "platforms;${ANDROID_PLATFORM}" "build-tools;${ANDROID_BUILD_TOOLS}" \
        "ndk;${ANDROID_NDK_VERSION}" >/dev/null
    ln -sfn "$ANDROID_HOME/ndk/${ANDROID_NDK_VERSION}" "$ANDROID_HOME/ndk-current"
}

install_gh_act() {
    if ! command -v gh >/dev/null 2>&1; then
        return 0
    fi
    if gh extension list 2>/dev/null | grep -q nektos/gh-act; then
        return 0
    fi
    log "gh act (run GitHub Actions locally)"
    # needs GH_TOKEN or `gh auth login`; skip quietly otherwise
    gh extension install nektos/gh-act || echo "gh-act not installed (run 'gh auth login' first)"
}

install_rust_targets
install_android
install_gh_act
log "Toolchains ready"
