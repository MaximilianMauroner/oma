#!/bin/sh
# Checks the sound processing on this computer; no phone needed.
set -e
cd "$(dirname "$0")/.."; mkdir -p out
${CXX:-c++} -std=c++17 -O2 -Wall -o out/sound test/sound.cpp
out/sound
