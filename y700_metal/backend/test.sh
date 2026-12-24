#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -eu
cd "$(dirname "$0")"
base="${1:-../native-metal}"
test -d "$base/rust/backend-xnu-adreno"
scratch="$(mktemp -d /private/tmp/a830-wire.XXXXXXXX)"
trap 'rm -rf -- "$scratch"' EXIT
mkdir -p "$scratch/rust" "$scratch/schema"
cp -R "$base/schema/rust" "$scratch/schema/"
cp -R "$base/rust/backend-xnu-adreno" "$base/rust/metal-plan" "$scratch/rust/"
cat > "$scratch/Cargo.toml" <<'TOML'
[workspace]
resolver = "2"
members = ["schema/rust", "rust/metal-plan", "rust/backend-xnu-adreno"]
[workspace.package]
version = "0.1.0"
edition = "2024"
license = "BSD-2-Clause-Patent"
TOML
bash host.sh "$scratch"
# Use exactly the A8XX chip dispatch compiled for the host bundle.
xcrun clang++ -dynamiclib "$base"/build/host-full/obj/pm4-a740/*.o -o "$scratch/libemitter.dylib"
export RUSTFLAGS="-L native=$scratch"
export NATIVE_METAL_XNU_TRANSPORT=tunnel
export HOSTSIM_GPU=a830 HOSTSIM_VA=16 HOSTSIM_SLOT=4
mkdir -p "$scratch/rust/backend-xnu-adreno/tests"
cp wire.rs "$scratch/rust/backend-xnu-adreno/tests/"
cd "$scratch"
export CARGO_TARGET_DIR="$scratch/target" CARGO_INCREMENTAL=0 CARGO_PROFILE_TEST_DEBUG=0
cargo test --offline -p backend-xnu-adreno --quiet
HOSTSIM_SLOT=0 cargo test --offline -p backend-xnu-adreno --quiet --test wire -- --nocapture
