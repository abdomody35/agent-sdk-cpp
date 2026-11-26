#!/usr/bin/env bash
#
# Full local verification: formatting-independent build, unit/contract tests,
# ODR check, standalone-header check, and amalgamation drift detection.
#
# Usage:
#   scripts/verify.sh            # Debug build into build/
#   scripts/verify.sh --asan     # AddressSanitizer + UBSan build into build-asan/
#   scripts/verify.sh --release  # Release build into build-release/
#   scripts/verify.sh --jobs N   # Override parallel build job count
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

BUILD_DIR="${BUILD_DIR:-build}"
BUILD_TYPE="${BUILD_TYPE:-Debug}"
SANITIZE="OFF"
BUILD_JOBS="${JOBS:-${CMAKE_BUILD_PARALLEL_LEVEL:-}}"
EXTRA_ARGS=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --asan)
            SANITIZE="ON"
            BUILD_DIR="${BUILD_DIR_OVERRIDE:-build-asan}"
            ;;
        --release)
            BUILD_TYPE="Release"
            BUILD_DIR="${BUILD_DIR_OVERRIDE:-build-release}"
            ;;
        --jobs)
            shift
            if [[ $# -eq 0 ]]; then
                echo "error: --jobs requires an argument" >&2
                exit 2
            fi
            BUILD_JOBS="$1"
            ;;
        --jobs=*)
            BUILD_JOBS="${1#--jobs=}"
            ;;
        *)
            EXTRA_ARGS+=("$1")
            ;;
    esac
    shift
done

if [[ -z "$BUILD_JOBS" ]]; then
    cpu_count="$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
    if [[ -r /proc/meminfo ]]; then
        mem_kb="$(awk '/^MemAvailable:/ { print $2; exit }' /proc/meminfo)"
        if [[ -n "$mem_kb" && "$mem_kb" =~ ^[0-9]+$ ]]; then
            # Header-only TUs with nlohmann/json + cpp-httplib take ~1.5-2 GiB under -O3/ASan.
            mem_jobs=$(( mem_kb / 4194304 ))
            if (( mem_jobs < 1 )); then
                mem_jobs=1
            fi
        else
            mem_jobs=4
        fi
    else
        mem_jobs=4
    fi
    BUILD_JOBS="$mem_jobs"
    if (( BUILD_JOBS > 6 )); then
        BUILD_JOBS=6
    fi
    if (( BUILD_JOBS > cpu_count )); then
        BUILD_JOBS="$cpu_count"
    fi
    if (( BUILD_JOBS < 1 )); then
        BUILD_JOBS=1
    fi
elif ! [[ "$BUILD_JOBS" =~ ^[1-9][0-9]*$ ]]; then
    echo "error: invalid job count '$BUILD_JOBS'" >&2
    exit 2
fi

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

echo "==> Building (jobs: $BUILD_JOBS)"
"$CMAKE" --build "$BUILD_DIR" --parallel "$BUILD_JOBS"

echo "==> Running tests"
"$CTEST" --test-dir "$BUILD_DIR" --output-on-failure

echo "==> Verification succeeded"
