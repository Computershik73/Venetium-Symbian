#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# tests/grow-test.cpp with what host/symbian/port.cpp (or the file given) does when a
# file grows. On any Linux: it is made for the PC.
set -e
cd "$(dirname "$0")"; T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
sed -n '/^\/\/ Symbian leaves in a file/,/^static vsk_i64 Ns/p' "${1:-../host/symbian/port.cpp}" | sed '$d' > "$T/grow-part.inc"
grep -q vsk_port_pwrite "$T/grow-part.inc"
g++ -O1 -std=c++17 -pthread -I"$T" -o "$T/test" grow-test.cpp && "$T/test"
