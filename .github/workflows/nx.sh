#!/usr/bin/env bash
# Cross-compiles bms-nx.nro with devkitPro. Works locally and inside the
# devkitpro/devkita64 container:
#
#   docker run --rm -v "$PWD:/work" -w /work devkitpro/devkita64:latest \
#     bash -lc 'bash tools/build-switch.sh'
set -euo pipefail

: "${DEVKITPRO:=/opt/devkitpro}"
export DEVKITPRO

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

if [[ ! -f "$DEVKITPRO/cmake/Switch.cmake" ]]; then
  echo 'devkitPro toolchain not found: install switch-dev (or run in the devkitpro/devkita64 image).' >&2
  exit 1
fi

cmake -S "$project_root" -B "$project_root/build-switch" \
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$project_root/build-switch" --parallel "$(nproc 2>/dev/null || echo 4)"

echo "Built: $project_root/build-switch/bms-nx.nro"
