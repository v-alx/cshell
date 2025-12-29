#!/usr/bin/env bash

set -euo pipefail 
export USER="user"
export HOSTNAME="hostname"

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER_LAUNCHER=ccache 
cmake --build build 
./build/cshell
