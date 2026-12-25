#!/bin/sh
# Build the Linux Fairy Cursor binary.
# Needs: gcc, pkg-config, wayland-scanner, and dev packages for
#   cairo, x11, xfixes, xext, wayland-client
# On Debian/Ubuntu/Mint: sudo apt install gcc pkg-config libcairo2-dev libx11-dev \
#   libxfixes-dev libxext-dev libwayland-dev
set -e
cd "$(dirname "$0")"
wayland-scanner client-header wlr-layer-shell-unstable-v1.xml layer-shell-client-protocol.h
wayland-scanner private-code wlr-layer-shell-unstable-v1.xml layer-shell-protocol.c
gcc -O2 -std=gnu11 -Wextra -Wall -o ../FairyCursor-linux-x86_64 \
    fairycursor.c layer-shell-protocol.c \
    $(pkg-config --cflags --libs cairo x11 xfixes xext wayland-client) -lm
echo "Built ../FairyCursor-linux-x86_64"
