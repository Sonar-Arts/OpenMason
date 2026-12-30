#!/usr/bin/env bash
# Prints how many files to compile at once: one for each 1.5 GB of memory that is free now (the largest of the editor take 1.3), and no more than there are cores.
# `cmake --build --parallel` without a number has no limit at all with make: it starts a compiler for every file there is. MASON_BUILD_JOBS=<n> overrides it.
set -u
if [[ "${MASON_BUILD_JOBS:-}" =~ ^[1-9][0-9]*$ ]]; then echo "$MASON_BUILD_JOBS"; exit 0; fi
cores="$(getconf _NPROCESSORS_ONLN 2>/dev/null || nproc 2>/dev/null || echo 4)"
free_kb="$(awk '/^MemAvailable:/ { print $2 }' /proc/meminfo 2>/dev/null)"
# Elsewhere (macOS) half of what is installed.
[[ -n "$free_kb" ]] || free_kb="$(( $(sysctl -n hw.memsize 2>/dev/null || echo 17179869184) / 2048 ))"
jobs=$(( free_kb / 1572864 ))
(( jobs > cores )) && jobs="$cores"
(( jobs < 1 )) && jobs=1
echo "$jobs"
