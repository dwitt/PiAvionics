#!/bin/bash
# Build and run the attitude filter simulator. VERSION 1.0.1
# The old and the Madgwick filter come from the Arduino library folder (Adafruit AHRS); set AHRS_LIB if it is somewhere else.
set -e
cd "$(dirname "$0")"
LIB="${AHRS_LIB:-$HOME/Documents/Arduino/libraries/Adafruit_AHRS/src}"
NEW=../../Libraries/AttitudeFilter
mkdir -p build
printf '#pragma once\n#include <math.h>\n#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n' > build/Arduino.h
cc -O2 -w -Ibuild -I"$LIB" -c "$LIB/Adafruit_AHRS_NXPmatrix.c" -o build/matrix.o
c++ -std=c++17 -O2 -w -Ibuild -I"$LIB" -I"$NEW" ahrs_sim.cpp "$NEW/AttitudeFilter.cpp" "$LIB/Adafruit_AHRS_NXPFusion.cpp" "$LIB/Adafruit_AHRS_Madgwick.cpp" build/matrix.o -o build/ahrs_sim
cd build && ./ahrs_sim "$@"
