#!/bin/sh
# SPDX-FileCopyrightText: 2024-2026 Michael Schmiedgen
# SPDX-License-Identifier: 0BSD

set -e

if ! command -v emcmake >/dev/null 2>&1 && [ -d /clang64/lib/emscripten ]; then
  PATH="$PATH:/clang64/lib/emscripten"
  export PATH
fi

if [ "${1:-}" = "clean" ] || [ "${1:-}" = "--clean" ]; then
  rm -rf build-web
fi
if [ ! -f build-web/Makefile ]; then
  emcmake cmake -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -S . -B build-web
fi
cmake --build build-web --parallel

# browsers block .wasm over file:// therefore:
# python -m http.server -d build-web 8000
# open http://localhost:8000 in the browser
