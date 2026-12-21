#!/bin/sh
# SPDX-FileCopyrightText: 2024-2026 Michael Schmiedgen
# SPDX-License-Identifier: 0BSD

set -e

if [ "${1:-}" = "clean" ] || [ "${1:-}" = "--clean" ]; then
  rm -rf build
fi
if [ ! -f build/Makefile ]; then
  cmake -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -S . -B build
fi
cmake --build build --parallel
