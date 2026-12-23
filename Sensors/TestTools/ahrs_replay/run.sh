#!/bin/bash
# Build and run the recording replay. VERSION 1.0.0
#   ./run.sh /Volumes/<card>/LOGS/LOG0001.TXT [start-end=km/h ...]
# The old filter comes from the Arduino library folder (Adafruit AHRS); set AHRS_LIB if it is somewhere else.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
LIB="${AHRS_LIB:-$HOME/Documents/Arduino/libraries/Adafruit_AHRS/src}"
NEW="$HERE/../../Libraries/AttitudeFilter"
B="$HERE/build"
mkdir -p "$B"
printf '#pragma once\n#include <math.h>\n#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n' > "$B/Arduino.h"
cc -O2 -w -I"$B" -I"$LIB" -c "$LIB/Adafruit_AHRS_NXPmatrix.c" -o "$B/matrix.o"
c++ -std=c++17 -O2 -w -I"$B" -I"$LIB" -I"$NEW" "$HERE/ahrs_replay.cpp" "$NEW/AttitudeFilter.cpp" "$LIB/Adafruit_AHRS_NXPFusion.cpp" "$B/matrix.o" -o "$B/ahrs_replay"
"$B/ahrs_replay" "$B/replay.csv" "$@"
