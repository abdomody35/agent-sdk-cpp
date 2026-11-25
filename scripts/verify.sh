#!/usr/bin/env bash
#
# Full local verification: formatting-independent build, unit/contract tests,
# ODR check, standalone-header check, and amalgamation drift detection.
#
# Usage:
#   scripts/verify.sh            # Debug build into build/
#   scripts/verify.sh --asan     # AddressSanitizer + UBSan build into build-asan/
#   scripts/verify.sh --release  # Release build into build-release/
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

BUILD_DIR="${BUILD_DIR:-build}"
BUILD_TYPE="${BUILD_TYPE:-Debug}"
SANITIZE="OFF"
EXTRA_ARGS=()

for arg in "$@"; do
    case "$arg" in
        --asan)
            SANITIZE="ON"
            BUILD_DIR="${BUILD_DIR_OVERRIDE:-build-asan}"
            ;;
        --release)
            BUILD_TYPE="Release"
            BUILD_DIR="${BUILD_DIR_OVERRIDE:-build-release}"
            ;;
        *)
            EXTRA_ARGS+=("$arg")
            ;;
    esac
done

PYTHON="${PYTHON:-python3}"
CMAKE="${CMAKE:-cmake}"
CTEST="${CTEST:-ctest}"
CXX="${CXX:-c++}"

if [[ "$SANITIZE" == "ON" ]]; then
    probe_dir="$(mktemp -d)"
    printf 'int main() { return 0; }\n' > "$probe_dir/probe.cpp"
    if ! "$CXX" -fsanitize=address,undefined "$probe_dir/probe.cpp" -o "$probe_dir/probe" >/dev/null 2>&1; then
        echo "warning: AddressSanitizer runtime is unavailable; continuing without sanitizers" >&2
        SANITIZE="OFF"
    fi
    rm -rf "$probe_dir"
fi

echo "==> Checking generated single-file headers"
"$PYTHON" tools/amalgamate.py --check

echo "==> Configuring ($BUILD_TYPE, sanitizers: $SANITIZE)"
"$CMAKE" -S . -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -DBUILD_TESTING=ON \
    -DAGENT_SDK_BUILD_EXAMPLES=ON \
    -DAGENT_SDK_SANITIZE="$SANITIZE" \
    "${EXTRA_ARGS[@]}"

echo "==> Building"
"$CMAKE" --build "$BUILD_DIR" --parallel

echo "==> Running tests"
"$CTEST" --test-dir "$BUILD_DIR" --output-on-failure

echo "==> Verification succeeded"
