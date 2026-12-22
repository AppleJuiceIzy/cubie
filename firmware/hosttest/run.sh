#!/bin/sh
# Host tests for firmware logic that doesn't need the hardware (shims in shim/):
#  1. sessions logged offline (boot A, no clock, power cut mid-session) reach /cube-sessions
#     after boot B's NTP sync (mock server written from PROTOCOL.md)
#  2. /cube-battery body is valid JSON with the PROTOCOL.md fields, "acked" parsing
#  3. shake detection on synthetic accel traces
set -e
cd "$(dirname "$0")"
mkdir -p out && rm -f out/*
CXX="c++ -std=c++17 -Wall -Ishim -I../src"
$CXX -o out/cubesim cubesim.cpp ../src/sessionlog.cpp ../src/sessionsync.cpp
$CXX -o out/wiretest wiretest.cpp ../src/sessionlog.cpp ../src/sessionsync.cpp ../src/gesture.cpp
echo "== 1. offline sessions: boot A (no clock, power cut mid-session)"; ./out/cubesim A
echo "== 1. offline sessions: boot B (NTP sync + upload)"; ./out/cubesim B
echo "== 2/3. wire formats and shake"; ./out/wiretest
echo "== 2. /cube-battery bodies as JSON"; python3 check_battery.py
echo "ALL HOST TESTS PASSED"
