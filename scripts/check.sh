#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

echo "==> [1/5] clang-format check"
mapfile -t CPP_FILES < <(find native/include native/src native/tests -type f \( -name '*.h' -o -name '*.hpp' -o -name '*.cpp' \) | sort)
if [ "${#CPP_FILES[@]}" -gt 0 ]; then
  clang-format --dry-run --Werror "${CPP_FILES[@]}"
fi

echo "==> [2/5] Host CMake build & GoogleTest (ctest)"
cmake -S native -B build-host -G Ninja -DCMAKE_BUILD_TYPE=Debug -DWE_BUILD_TESTS=ON
cmake --build build-host
ctest --test-dir build-host --output-on-failure

echo "==> [3/5] clang-tidy check (all host C++20 sources under native/src/)"
mapfile -t CORE_SRCS < <(
  find native/src -type f -name '*.cpp' \
    ! -name 'android_main.cpp' \
    ! -name 'gles_renderer.cpp' \
    ! -name 'oboe_driver.cpp' | sort
)
if [ "${#CORE_SRCS[@]}" -gt 0 ]; then
  clang-tidy -p build-host "${CORE_SRCS[@]}"
fi

echo "==> [4/5] ktlint check"
ktlint "app/src/**/*.kt" "*.gradle.kts" "app/*.gradle.kts" "assets-graphics/*.gradle.kts" "assets-audio/*.gradle.kts"

echo "==> [5/5] Android Gradle lintBaseDebug & lintFdDebug"
./gradlew :app:lintBaseDebug :app:lintFdDebug

echo "ALL CHECKS PASSED."
