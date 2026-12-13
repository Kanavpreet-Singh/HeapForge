#!/usr/bin/env bash
# Build and test inside the Linux development container.
# Usage: scripts/dev.sh [command...]   (default: configure, build, test)
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
docker image inspect systems-dev >/dev/null 2>&1 || docker build -t systems-dev "$root/docker"
cmd="${*:-cmake -S . -B /build -G Ninja && cmake --build /build && ctest --test-dir /build --output-on-failure}"
if command -v cygpath >/dev/null; then root="$(cygpath -w "$root")"; fi
MSYS_NO_PATHCONV=1 docker run --rm -v "$root:/src" -v heapforge-build:/build -w /src systems-dev bash -c "$cmd"
