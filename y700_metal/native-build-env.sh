# SPDX-License-Identifier: LicenseRef-MITNC-1.0
# Source from the native-metal/ tree. Keep a normal Rust installation usable on fresh hosts.
if [[ -d "$PWD/build/rustup/toolchains" ]]; then
    export RUSTUP_HOME="$PWD/build/rustup"
fi
if [[ -d "$PWD/build/cargo-nightly" ]]; then
    export CARGO_HOME="$PWD/build/cargo-nightly"
fi
export CARGO_NET_OFFLINE="${CARGO_NET_OFFLINE:-true}"
export CARGO_PROFILE_RELEASE_LTO=off CARGO_PROFILE_RELEASE_CODEGEN_UNITS=1
export SDKROOT="$(xcrun --sdk macosx --show-sdk-path)"
export PATH="$PWD/build/.mesa-venv/bin:$PWD/build/bison/bin:$PATH"
# Compatibility for the local Command Line Tools Python plus a separate 3.12 interpreter.
if [[ -d "$PWD/build/.mesa-venv/lib/python3.9/site-packages" ]]; then
    export PYTHONPATH="$PWD/build/.mesa-venv/lib/python3.9/site-packages"
fi
